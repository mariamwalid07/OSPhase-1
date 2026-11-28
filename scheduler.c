/*
 * scheduler.c - ONE common scheduler for all four algorithms:
 *   1 = SJF (non-preemptive)        2 = Round Robin
 *   3 = Preemptive HPF with priority inheritance and resources      (logic in hpf.c)
 *   4 = HPF with priority aging and demotion (bonus)                (logic in hpf.c)
 *
 * The scheduler is driven by the simulated clock. Every clock second t it does, in this order
 * (the "order of events at the same second" from the project document):
 *   1. events of the RUNNING process : release a resource, capture a resource, finish
 *   2. arrivals (in ID order)
 *   3. context-switch completion, RR quantum expiry / HPF preemption, choice of the next process
 */
#include "headers.h"   // clock functions (initClk, getClk, destroyClk) + stdio/stdlib/unistd/signal
#include "common.h"    // SchedulerConfig, ProcessInfo, ResourceInfo, algorithm numbers
#include "pcb.h"       // the PCB shared with hpf.c
#include "ipc.h"       // message queue + semaphore helpers, spawn_process / process_stop / process_resume
#include "hpf.h"       // priorities, resources, inheritance, aging (Member 3)
#include "readyqueue.h" // the Ready Queue (Member 2)
#include "sjf.h"       // SJF comparison (Member 2)
#include "rr.h"        // RR quantum logic (Member 2)
#include "logger.h"    // scheduler.log writer
#include <time.h>
#include "perf.h"      // scheduler.perf calculator

/* ============================== global scheduler state ============================== */

static SchedulerConfig cfg;             // algorithm, quantum, context switch, counts (from argv)
static PCB *pcbs;                       // PCB table, filled in arrival order
static int arrivedCount = 0;            // how many processes have arrived so far
static int finishedCount = 0;           // how many processes have finished so far

static int running = -1;                // PCB index of running process (-1 = CPU idle or switching)
static int pending = -1;                // process selected before the switch
static sigset_t dispatchAckSet;          // SIGUSR2 acknowledgment from process.out
static int dispatchAt = -1;             // context switch end time (-1 = no switch in progress)
static ProcessInfo *arrivalBatch;        // temporary buffer for the current second's arrivals

static ResourceInfo *resourceLines;     // raw resources.txt lines received from the generator
static int resourceLineCount = 0;       // how many lines

/* ============================== interrupted simulation cleanup ============================== */

/* Only used on abnormal shutdown, never for normal scheduling or completion.
   A stopped child cannot handle SIGINT until resumed; SIGKILL also reaches it.
   Check ownership with waitpid first to avoid signaling a previously reaped PID. */
static void reapRemainingChildren(void)
{
    if (pcbs != NULL)
    {
        for (int i = 0; i < arrivedCount; i++)
        {
            pid_t pid = pcbs[i].pid;
            if (pid <= 0)
                continue;

            pid_t result;
            do
            {
                result = waitpid(pid, NULL, WNOHANG);
            }
            while (result == -1 && errno == EINTR);

            if (result == 0)
                kill(pid, SIGKILL);
        }
    }

    // Reap every remaining child, including those just killed.
    for (;;)
    {
        pid_t result = waitpid(-1, NULL, 0);
        if (result == -1 && errno != EINTR)
            break;
    }
}

static void shutdownScheduler(int signum)
{
    reapRemainingChildren();
    _exit(signum == SIGINT ? 130 : EXIT_FAILURE);
}

/* ============================== choosing the next process ============================== */

static int isBetter(int a, int b, int t)        // should process a be chosen instead of process b?
{
    if (cfg.algorithm == ALGO_RR)
        return rr_is_better(&pcbs[a], &pcbs[b]);    // FIFO (rr.c)
    if (cfg.algorithm == ALGO_SJF)
        return sjf_is_better(&pcbs[a], &pcbs[b]);   // shortest job first (sjf.c)
    return hpf_is_better(a, b, t);              // HPF (with or without aging): see hpf.c
}

static int pickNext(int t)                      // best process in the ready queue (-1 if it is empty)
{
    int best = -1;                              // nothing chosen yet
    for (int k = 0; k < rq_count(); k++)        // scan the ready queue in order
    {
        int i = rq_at(k);                  // candidate
        if (best < 0 || isBetter(i, best, t))   // first one, or better than the current best
            best = i;
    }
    return best;
}

/* ============================== logging helper ============================== */

static void logProcess(int t, PCB *p, const char *state)    // write one started/resumed/stopped line
{
    int wait = t - p->info.arrival - p->executed;           // wait = now - arrival - executed
    log_event(t, p->info.id, state, p->info.arrival, p->info.runtime,
              p->info.runtime - p->executed, wait);         // remain = runtime - executed
}

/* ============================== moving a process on/off the CPU ============================== */

/* A real child must be ready to handle SIGUSR1 before it can be preempted
   at the very same simulated second as dispatch. SIGUSR2 is blocked in the
   scheduler, so acknowledgments cannot be lost before sigtimedwait(). */
static void waitForDispatchAck(pid_t pid)
{
    struct timespec timeout = {5, 0};
    siginfo_t info;
    for (;;)
    {
        int sig = sigtimedwait(&dispatchAckSet, &info, &timeout);
        if (sig == SIGUSR2 && info.si_pid == pid)
            return;
        if (sig < 0 && errno != EINTR)
        {
            perror("dispatch acknowledgment");
            shutdownScheduler(0);
        }
    }
}

static void dispatch(int i, int t)              // give the CPU to process i at second t
{
    PCB *p = &pcbs[i];                          // its PCB
    if (!p->started)                            // first time on the CPU
    {
        // Block cancellation until the new child's PID is recorded in its PCB.
        sigset_t interruptSet, oldSet;
        sigemptyset(&interruptSet);
        sigaddset(&interruptSet, SIGINT);
        sigprocmask(SIG_BLOCK, &interruptSet, &oldSet);
        p->pid = spawn_process(p->info.id, p->info.runtime, t);
        sigprocmask(SIG_SETMASK, &oldSet, NULL);
        if (p->pid < 0)
        {
            perror("spawn_process");
            shutdownScheduler(0);
        }
        waitForDispatchAck(p->pid);              // handlers are installed
        p->started = 1;                         // remember it has been started
        logProcess(t, p, "started");            // log "started"
    }
    else                                        // it already ran before
    {
        process_resume(p->pid);                 // SIGCONT: let the frozen process continue
        waitForDispatchAck(p->pid);              // resumed process has reset its clock
        logProcess(t, p, "resumed");            // log "resumed"
    }
    p->state = RUNNING;                         // it is running now
    running = i;                                // the CPU belongs to it
    rr_start_quantum(t);                        // a new RR quantum starts now (rr.c)
}

static void stopRunning(int t)                  // take the CPU from the running process (preemption / quantum end)
{
    PCB *p = &pcbs[running];                    // the running process
    logProcess(t, p, "stopped");                // log "stopped"
    process_stop(p->pid);                       // SIGUSR1: the process updates its time and freezes
    p->state = READY;                           // it goes back to the Ready state
    p->readySince = t;                          // its aging counter starts from zero
    rq_push(running);                            // it joins the END of the ready queue
    running = -1;                               // the CPU is free
}

static void blockRunning(int t, int r)          // the running process asked for resource r which is taken
{
    PCB *p = &pcbs[running];                    // the running process
    logProcess(t, p, "stopped");                // it leaves the CPU: logged as "stopped"
    process_stop(p->pid);                       // freeze the real process (executed/remaining are kept)
    p->state = BLOCKED;                         // it is Blocked (NOT in the ready queue)
    p->blockedOn = r;                           // remember what it waits for
    running = -1;                               // the CPU is free
}

static void finishRunning(int t)                // the running process has executed all its runtime
{
    PCB *p = &pcbs[running];                    // the running process
    int id;                                     // id sent by the process
    ipc_recv_finish(&id, 1);                    // wait for its "I finished" message (the process notifies us)
    waitpid(p->pid, NULL, 0);                   // reap the child so no zombie stays (we never kill it)
    int wait = t - p->info.arrival - p->executed;   // wait = TA - runtime
    log_finished(t, p->info.id, p->info.arrival, p->info.runtime, wait);  // "finished" + TA + WTA
    perf_record_finish(t, p->info.arrival, p->info.runtime);              // feed scheduler.perf
    p->state = FINISHED;                        // its PCB is no longer needed
    running = -1;                               // the CPU is free
    finishedCount++;                            // one more process done
}

/* ============================== arrivals ============================== */

static void loadProcess(const ProcessInfo *info)    // a process message arrived from the generator
{
    if (arrivedCount >= cfg.numProcesses)       // safety: never write outside the PCB table
        return;
    int i = arrivedCount++;                     // its PCB index (arrival order)
    PCB *p = &pcbs[i];                          // its PCB (calloc already zeroed it)
    p->info = *info;                            // copy id/arrival/runtime/priority
    p->state = READY;                           // a new process is Ready
    p->readySince = info->arrival;              // it has been Ready since its arrival
    p->blockedOn = -1;                          // not blocked
    p->heldUsage = -1;                          // holds nothing
    p->pid = -1;                                // not forked yet
    hpf_load_usages(p, resourceLines, resourceLineCount);   // its resources.txt lines (hpf.c)
    rq_push(i);                                  // the new process joins the END of the ready queue
}

/* ============================== preemption rule ============================== */

static int shouldTakeCpuAway(int t)             // should the running process leave the CPU now?
{
    if (cfg.algorithm == ALGO_RR)               // ----- Round Robin: quantum expiry (rr.c) -----
        return rr_should_preempt(t, rq_count());
    if (cfg.algorithm == ALGO_HPF || cfg.algorithm == ALGO_HPF_AGING)   // ----- HPF: strictly higher priority -----
    {
        int best = pickNext(t);                 // best Ready process
        return best >= 0 && hpf_should_preempt(best, running, t);
    }
    return 0;                                   // SJF is non-preemptive
}

/* ============================== one clock second ============================== */

static void tick(int t)
{
    int cpuFreed = 0;                           // did a process LEAVE the CPU during this second?

    /* Receive the batch BEFORE running-process events, but do not admit it yet.
       Draining messages while the generator sends them avoids a full-queue deadlock,
       including when the running process needs space to send its finish message. */
    int batchCount = 0;
    int receiving = arrivedCount < cfg.numProcesses;

    if (receiving)
    {
        ProcessInfo info;
        while (1)
        {
            if (!ipc_recv_process(&info))
            {
                fprintf(stderr, "Arrival reception failed\n");
                exit(EXIT_FAILURE);
            }

            if (info.id == 0)                  // end-of-arrivals marker for this second
            {
                if (info.arrival != t)
                {
                    fprintf(stderr, "Unexpected arrival marker at time %d\n", t);
                    exit(EXIT_FAILURE);
                }
                break;
            }

            if (batchCount >= cfg.numProcesses - arrivedCount || info.arrival != t)
            {
                fprintf(stderr, "Invalid arrival batch at time %d\n", t);
                exit(EXIT_FAILURE);
            }

            arrivalBatch[batchCount++] = info;
        }
    }

    /* ---- 1. events of the running process (release, capture, finish) ---- */
    if (running >= 0)
    {
        PCB *p = &pcbs[running];                // the running process
        p->executed++;                          // it ran for one more second
        if (p->heldUsage >= 0 && p->executed == p->usage[p->heldUsage].release)
        {
            int unblocked = hpf_release(p, t);  // release comes first (the resource may go to a waiter)
            if (unblocked >= 0)
                rq_push(unblocked);              // the waiter is Ready again
        }
        if (p->heldUsage < 0 && p->nextUsage < p->usageCount &&
            p->executed == p->usage[p->nextUsage].capture)
        {
            if (!hpf_try_capture(p, running))   // capture comes second; resource taken?
            {
                blockRunning(t, p->usage[p->nextUsage].resource);   // yes: block the process
                cpuFreed = 1;
            }
        }
        if (running >= 0 && p->executed == p->info.runtime)         // finish comes last
        {
            finishRunning(t);
            cpuFreed = 1;
        }
    }

    /* ---- 2. arrivals ---- */
    // Admit the buffered arrivals only after resource and finish events.
    // The generator sends the processes in arrival/ID order.
    for (int i = 0; i < batchCount; i++)
        loadProcess(&arrivalBatch[i]);

    // Acknowledge this batch, including the final batch or an empty batch.
    // Once every process has arrived, no more markers or acknowledgments are needed.
    if (receiving && ipc_sem_op(+1) == -1)
    {
        fprintf(stderr, "Arrival acknowledgment failed\n");
        exit(EXIT_FAILURE);
    }

    /* ---- 3. switch completion / preemption / choosing the next process ---- */
    if (dispatchAt >= 0)
    {
        if (t < dispatchAt)
            return;                            // still switching; arrivals have been handled

        int next = pending;
        pending = -1;
        dispatchAt = -1;
        dispatch(next, t);                      // honor the selection made at switch start
    }
    // At switch completion arrivals have already been admitted. HPF can
    // immediately preempt the dispatched process, logging a zero-length run.
    if (running >= 0 && shouldTakeCpuAway(t))
    {
        stopRunning(t);
        cpuFreed = 1;
    }

    if (running < 0 && rq_count() > 0)
    {
        int next = pickNext(t);
        rq_remove(next);
        if (cpuFreed && cfg.contextSwitch > 0)
        {
            pending = next;                     // reserve the chosen process
            dispatchAt = t + cfg.contextSwitch;
        }
        else
            dispatch(next, t);                  // idle CPU or zero switch overhead
    }
}

/* ============================== main ============================== */

int main(int argc, char *argv[])
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = shutdownScheduler;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGINT, &sa, NULL) == -1)
    {
        perror("scheduler sigaction");
        return 1;
    }

    sigemptyset(&dispatchAckSet);
    sigaddset(&dispatchAckSet, SIGUSR2);
    if (sigprocmask(SIG_BLOCK, &dispatchAckSet, NULL) == -1)
    {
        perror("block dispatch acknowledgment");
        return 1;
    }

    // Also clean up children if a fatal error calls exit() (e.g. process_stop).
    if (atexit(reapRemainingChildren) != 0)
        return 1;

    initClk();                                  // connect to the clock (starter code)
    cfg = config_from_argv(argc, argv);         // algorithm, quantum, context switch, counts
    if (ipc_attach() == -1)                     // connect to the message queue + semaphore
        return 1;
    if (logger_init("scheduler.log") == -1)     // open scheduler.log
        return 1;
    perf_init(cfg.numProcesses);                // prepare the statistics

    pcbs = calloc(cfg.numProcesses, sizeof(PCB));       // PCB table (zero-filled)
    arrivalBatch = malloc((size_t)cfg.numProcesses * sizeof(ProcessInfo));
    if (pcbs == NULL || arrivalBatch == NULL)
    {
        perror("scheduler allocation");
        // No processes have been started yet.
        PCB *table = pcbs;
        pcbs = NULL;
        free(table);
        free(arrivalBatch);
        logger_close();
        destroyClk(false);
        return 1;
    }
    rq_init(cfg.numProcesses);                          // ready queue (readyqueue.c)
    resourceLines = malloc((cfg.numResources + 1) * sizeof(ResourceInfo));
    hpf_init(cfg.algorithm, pcbs, &arrivedCount, cfg.numResources);   // resource tables (hpf.c)
    rr_init(cfg.quantum);                               // quantum from the user (rr.c)
    for (int k = 0; k < cfg.numResources; k++)          // the generator sent the resource table first
        if (ipc_recv_resource(&resourceLines[resourceLineCount]))
            resourceLineCount++;

    int lastTick = 0;                           // last clock second already handled
    while (finishedCount < cfg.numProcesses)    // run until every process has finished
    {
        int now = getClk();                     // read the simulated clock
        if (now == lastTick)                    // same second as before: nothing to do yet
        {
            usleep(1000);                       // sleep 1 ms instead of burning the CPU
            continue;
        }
        while (lastTick < now && finishedCount < cfg.numProcesses) // handle each new second
            tick(++lastTick);
    }

    // No children remain. Prevent the shutdown handler from reading freed PCBs.
    sigset_t interruptSet;
    sigemptyset(&interruptSet);
    sigaddset(&interruptSet, SIGINT);
    sigprocmask(SIG_BLOCK, &interruptSet, NULL);

    perf_write("scheduler.perf");               // CPU utilisation, Avg WTA, Avg waiting, Std WTA
    logger_close();                             // close scheduler.log
    hpf_cleanup();                              // resource tables + every process's usage list
    free(arrivalBatch);                         // free the arrival buffer
    free(pcbs);                                 // free the other tables
    pcbs = NULL;
    rq_free();
    free(resourceLines);
    destroyClk(false);                          // detach from the clock; the generator removes IPC and stops everything
    return 0;
}
