/*
 * ipc.h - all inter-process communication helpers in one place (System V IPC, as in Lab 5).
 *
 * Mechanisms used:
 *   1. ONE message queue (key = ftok("keyfile", MSG_PROJ_ID)), with a different "mtype" per kind of message:
 *        generator -> scheduler : MSG_PROCESS  (process arrived), MSG_RESOURCE (resources.txt line)
 *        process   -> scheduler : MSG_FINISH   (process finished)
 *   2. ONE counting SEMAPHORE (key = ftok("keyfile", SEM_PROJ_ID)) for generator -> scheduler synchronisation:
 *        every time the generator has sent ALL the processes that arrive up to clock second s,
 *        it does up() once for that second.  The scheduler does down() until it has consumed
 *        t credits, i.e. until second t has been fully handled by the generator
 *        (see ipc_announce_time / ipc_wait_for_arrivals).
 *   3. Signals scheduler -> process:  SIGUSR1 = pause, SIGCONT = resume (see process.c).
 *
 * All functions are static inline, so just  #include "ipc.h"  (no extra .c file needed).
 * Include it AFTER headers.h.
 */
#ifndef IPC_H
#define IPC_H

#include <sys/types.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <sys/sem.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"

/* arg for semctl system calls (glibc does not define it; same union as in the lab's sem.c). */
union Semun
{
    int val;               /* Value for SETVAL */
    struct semid_ds *buf;  /* Buffer for IPC_STAT, IPC_SET */
    unsigned short *array; /* Array for GETALL, SETALL */
    struct seminfo *__buf; /* Buffer for IPC_INFO (Linux-specific) */
};

static int ipcMsgId = -1;
static int ipcSemId = -1;
static int ipcAnnounced = 0; /* generator side: seconds already announced with up()   */
static int ipcConsumed = 0;  /* scheduler side: seconds already consumed with down()  */

/* ===================== keys ===================== */

static inline key_t ipc_make_key(int projId)
{
    key_t key = ftok(IPC_KEYFILE, projId);
    if (key == -1)
        perror("ftok (is 'keyfile' in the current folder?)");
    return key;
}

/* ===================== setup / cleanup ===================== */

/* GENERATOR ONLY: create fresh IPC objects (removes leftovers of a crashed run first). */
static inline int ipc_create(void)
{
    FILE *keyFile = fopen(IPC_KEYFILE, "a"); /* ftok needs an existing file */
    if (keyFile == NULL)
    {
        perror("cannot create keyfile");
        return -1;
    }
    fclose(keyFile);

    key_t msgKey = ipc_make_key(MSG_PROJ_ID);
    key_t semKey = ipc_make_key(SEM_PROJ_ID);
    if (msgKey == -1 || semKey == -1)
        return -1;

    int old = msgget(msgKey, 0666);
    if (old != -1)
        msgctl(old, IPC_RMID, NULL);
    old = semget(semKey, 1, 0666);
    if (old != -1)
        semctl(old, 0, IPC_RMID);

    ipcMsgId = msgget(msgKey, IPC_CREAT | 0666);
    ipcSemId = semget(semKey, 1, IPC_CREAT | 0666);
    if (ipcMsgId == -1 || ipcSemId == -1)
    {
        perror("ipc_create");
        return -1;
    }

    union Semun semun;
    semun.val = 0; /* no second has been announced yet */
    if (semctl(ipcSemId, 0, SETVAL, semun) == -1)
    {
        perror("ipc_create: semctl");
        return -1;
    }
    ipcAnnounced = 0;
    return 0;
}

/* SCHEDULER and PROCESSES: connect to the objects the generator created. */
static inline int ipc_attach(void)
{
    key_t msgKey = ipc_make_key(MSG_PROJ_ID);
    key_t semKey = ipc_make_key(SEM_PROJ_ID);
    if (msgKey == -1 || semKey == -1)
        return -1;

    ipcMsgId = msgget(msgKey, 0666);
    ipcSemId = semget(semKey, 1, 0666);
    if (ipcMsgId == -1 || ipcSemId == -1)
    {
        perror("ipc_attach (is the process generator running?)");
        return -1;
    }
    ipcConsumed = 0;
    return 0;
}

/* GENERATOR ONLY: remove the objects from the system. Safe to call more than once. */
static inline void ipc_destroy(void)
{
    if (ipcSemId != -1)
    {
        semctl(ipcSemId, 0, IPC_RMID);
        ipcSemId = -1;
    }
    if (ipcMsgId != -1)
    {
        msgctl(ipcMsgId, IPC_RMID, NULL);
        ipcMsgId = -1;
    }
}

/* ===================== sending ===================== */

static inline int ipc_send_raw(void *msg, size_t size)
{
    while (msgsnd(ipcMsgId, msg, size - sizeof(long), 0) == -1)
    {
        if (errno == EINTR)
            continue;
        perror("msgsnd");
        return -1;
    }
    return 0;
}

static inline int ipc_send_process(const ProcessInfo *info)
{
    ProcessMsg m;
    m.mtype = MSG_PROCESS;
    m.info = *info;
    return ipc_send_raw(&m, sizeof m);
}

static inline int ipc_send_resource(const ResourceInfo *info)
{
    ResourceMsg m;
    m.mtype = MSG_RESOURCE;
    m.info = *info;
    return ipc_send_raw(&m, sizeof m);
}

/* Called by a PROCESS when its burst is over. */
static inline int ipc_send_finish(int id)
{
    FinishMsg m;
    m.mtype = MSG_FINISH;
    m.id = id;
    return ipc_send_raw(&m, sizeof m);
}

/* ===================== receiving (scheduler side) ===================== */

/* Returns 1 when a message of type `type` was received, 0 otherwise. */
static inline int ipc_recv_raw(long type, void *msg, size_t size, int block)
{
    while (msgrcv(ipcMsgId, msg, size - sizeof(long), type, block ? 0 : IPC_NOWAIT) == -1)
    {
        if (errno == EINTR)
            continue;
        if (errno != ENOMSG && errno != EIDRM && errno != EINVAL)
            perror("msgrcv");
        return 0;
    }
    return 1;
}

/* NON-blocking: is there an arrived process waiting? Call in a loop to drain them all. */
static inline int ipc_recv_process(ProcessInfo *out)
{
    ProcessMsg m;
    //if (!ipc_recv_raw(MSG_PROCESS, &m, sizeof m, 0))
    if (!ipc_recv_raw(MSG_PROCESS, &m, sizeof m, 1))
        return 0;
    *out = m.info;
    return 1;
}

/* BLOCKING: read one resources.txt line (HPF only; there are cfg.numResources of them). */
static inline int ipc_recv_resource(ResourceInfo *out)
{
    ResourceMsg m;
    if (!ipc_recv_raw(MSG_RESOURCE, &m, sizeof m, 1))
        return 0;
    *out = m.info;
    return 1;
}

/*
 * Has a process told us it finished?  block=0 : check and return immediately.
 *                                     block=1 : wait until one finishes.
 * Tip: if your scheduler KNOWS a process must finish now (remaining == 0), use block=1:
 * the process sends its message a few microseconds after the clock ticks.
 */
static inline int ipc_recv_finish(int *id, int block)
{
    FinishMsg m;
    if (!ipc_recv_raw(MSG_FINISH, &m, sizeof m, block))
        return 0;
    *id = m.id;
    return 1;
}

/* ===================== generator <-> scheduler synchronisation (semaphore) ===================== */

/* One semaphore operation (op = +1 is up(), op = -1 is down()), exactly like the lab's up()/down(). */
static inline int ipc_sem_op(int op)
{
    struct sembuf operation;
    operation.sem_num = 0;
    operation.sem_op = op;
    operation.sem_flg = 0; /* !IPC_NOWAIT : block when needed */
    while (semop(ipcSemId, &operation, 1) == -1)
    {
        if (errno == EINTR)
            continue;
        return -1; /* e.g. the semaphore was removed because the simulation is ending */
    }
    return 0;
}

/*
 * GENERATOR: "everything that arrives at or before second `now` has been sent".
 * Call it AFTER sending the arrivals of `now`. It does one up() for every second that
 * was not announced yet (so skipped seconds are also covered).
 */
static inline void ipc_announce_time(int now)
{
    while (ipcAnnounced < now)
    {
        if (ipc_sem_op(+1) == -1)
            return;
        ipcAnnounced++;
    }
}

/*
 * SCHEDULER: call this at the start of every clock second t BEFORE draining
 * ipc_recv_process(). It does down() until the generator has finished second t,
 * so no arrival of this second can be missed. (Safe to skip some seconds or call
 * it twice for the same second.)
 */
static inline void ipc_wait_for_arrivals(int t)
{
    while (ipcConsumed < t)
    {
        if (ipc_sem_op(-1) == -1)
            return;
        ipcConsumed++;
    }
}

/* ===================== controlling the processes (scheduler side) ===================== */

/* Fork + exec a process. startTime = the current clock (getClk()) at dispatch. */
static inline pid_t spawn_process(int id, int runtime, int startTime)
{
    pid_t pid = fork();
    if (pid == 0)
    {
        char idStr[16], runStr[16], startStr[16];
        snprintf(idStr, sizeof idStr, "%d", id);
        snprintf(runStr, sizeof runStr, "%d", runtime);
        snprintf(startStr, sizeof startStr, "%d", startTime);
        execl("./process.out", "process.out", idStr, runStr, startStr, (char *)NULL);
        perror("execl process.out");
        _exit(1);
    }
    return pid;
}

/* Pause a running process (it first updates its remaining time, then freezes). */
static inline void process_stop(pid_t pid)
{
    int status;
    pid_t result;

    if (pid <= 0)
    {
        fprintf(stderr, "Invalid process PID\n");
        exit(EXIT_FAILURE);
    }

    if (kill(pid, SIGUSR1) == -1)
    {
        perror("process_stop: kill");
        exit(EXIT_FAILURE);
    }

    do
    {
        result = waitpid(pid, &status, WUNTRACED);
    }
    while (result == -1 && errno == EINTR);

    if (result == -1)
    {
        perror("process_stop: waitpid");
        exit(EXIT_FAILURE);
    }

    if (!WIFSTOPPED(status))
    {
        fprintf(stderr, "Process exited unexpectedly\n");
        exit(EXIT_FAILURE);
    }
}
/* Let a paused process continue. */
static inline void process_resume(pid_t pid) { kill(pid, SIGCONT); }

#endif
