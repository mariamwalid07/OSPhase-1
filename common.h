/*
 * common.h - definitions SHARED BY THE WHOLE TEAM.
 *
 * Everything that the process generator, the scheduler and the processes must
 * agree on lives here: IPC keys, message layouts, algorithm numbers and the
 * command-line contract between the programs.
 */
#ifndef COMMON_H
#define COMMON_H

#include <stdlib.h>

/* ---------- IPC keys ----------
 * The generator creates "keyfile" in the current folder if it is missing.
 * Every IPC type has its own key space, but we use different ids anyway.
 * (SHKEY = 300 is already used by the clock's shared memory in headers.h.)        */
#define IPC_KEYFILE "keyfile"
#define MSG_PROJ_ID 65 /* message queue : generator/process -> scheduler            */
#define SEM_PROJ_ID 66 /* semaphore     : generator -> scheduler ("second t is done") */

/* ---------- Algorithm numbers (what the user types, what the scheduler gets) ---------- */
#define ALGO_SJF 1
#define ALGO_RR 2
#define ALGO_HPF 3
#define ALGO_HPF_AGING 4 /* bonus */

/* ---------- Message types (the "mtype" of every message in the queue) ---------- */
#define MSG_PROCESS 1  /* generator -> scheduler : a process has arrived        */
#define MSG_RESOURCE 2 /* generator -> scheduler : one line of resources.txt    */
#define MSG_FINISH 3   /* process   -> scheduler : "I finished my burst"        */

#define MAX_RES_NAME 16

/* One line of processes.txt. The scheduler builds its own PCB from this. */
typedef struct
{
    int id;
    int arrival;
    int runtime;
    int priority; /* 0 = highest, 10 = lowest */
} ProcessInfo;

/* One line of resources.txt (capture/release are in the process's OWN executed time). */
typedef struct
{
    int processId;
    char name[MAX_RES_NAME];
    int captureTime;
    int releaseTime;
} ResourceInfo;

/* The three message layouts. The first field must always be "long mtype". */
typedef struct
{
    long mtype;
    ProcessInfo info;
} ProcessMsg;
typedef struct
{
    long mtype;
    ResourceInfo info;
} ResourceMsg;
typedef struct
{
    long mtype;
    int id;
} FinishMsg;

/*
 * The generator starts the scheduler as:
 *   ./scheduler.out <algorithm> <quantum> <contextSwitch> <numProcesses> <numResources>
 * numResources is the number of MSG_RESOURCE messages that will be waiting in the
 * queue (it is 0 unless the algorithm is HPF / HPF-aging).
 */
typedef struct
{
    int algorithm;
    int quantum; /* only meaningful for RR */
    int contextSwitch;
    int numProcesses;
    int numResources;
} SchedulerConfig;

/* Call this at the start of scheduler.c main(). */
static inline SchedulerConfig config_from_argv(int argc, char *argv[])
{
    SchedulerConfig cfg = {ALGO_SJF, 0, 1, 0, 0};
    if (argc >= 6)
    {
        cfg.algorithm = atoi(argv[1]);
        cfg.quantum = atoi(argv[2]);
        cfg.contextSwitch = atoi(argv[3]);
        cfg.numProcesses = atoi(argv[4]);
        cfg.numResources = atoi(argv[5]);
    }
    return cfg;
}

#endif
