/*
 * scheduler.c - ONE common scheduler for all four algorithms:
 *   1 = SJF (non-preemptive)        2 = Round Robin
 *   3 = Preemptive HPF with priority inheritance and resources
 *   4 = HPF with priority aging and demotion (bonus)
 *
 * The scheduler is driven by the simulated clock. Every clock second t it does, in this order
 * (the "order of events at the same second" from the project document):
 *   1. events of the RUNNING process : release a resource, capture a resource, finish
 *   2. arrivals (in ID order)
 *   3. context-switch completion, RR quantum expiry / HPF preemption, choice of the next process
 */
#include "headers.h"   // clock functions (initClk, getClk, destroyClk) + stdio/stdlib/unistd/signal
#include "common.h"    // SchedulerConfig, ProcessInfo, ResourceInfo, algorithm numbers
#include "ipc.h"       // message queue + semaphore helpers, spawn_process / process_stop / process_resume
#include "logger.h"    // scheduler.log writer
#include "perf.h"      // scheduler.perf calculator

/* ============================== data structures ============================== */

typedef enum { READY, RUNNING, BLOCKED, FINISHED } State;   // the process states

typedef struct                  // ONE use of a resource by a process (one line of resources.txt)
{
    int resource;               // index of the resource (see resourceNames[])
    int capture;                // captured when the process's executed time reaches this
    int release;                // released when the process's executed time reaches this
} Usage;

typedef struct                  // the PCB (process control block) - one per process
{
    ProcessInfo info;           // id, arrival, runtime, priority (from the generator)
    State state;                // READY / RUNNING / BLOCKED / FINISHED
    pid_t pid;                  // pid of the real process (once it has been forked)
    int started;                // 1 after the first dispatch (to log "started" and not "resumed")
    int executed;               // seconds of CPU time received so far (remaining = runtime - executed)
    int readySince;             // second at which it (re)entered the Ready state (used for aging)
    int blockedOn;              // resource index it waits for (-1 if not blocked)
    Usage *usage;               // this process's resource usages, sorted by capture time
    int usageCount;             // how many usages it has
    int nextUsage;              // index of the next usage it has not captured yet
    int heldUsage;              // index of the usage it holds now (-1 if it holds nothing)
} PCB;

/* ============================== global scheduler state ============================== */

static SchedulerConfig cfg;             // algorithm, quantum, context switch, counts (from argv)
static PCB *pcbs;                       // PCB table, filled in arrival order
static int arrivedCount = 0;            // how many processes have arrived so far
static int finishedCount = 0;           // how many processes have finished so far

static int *readyQueue;                 // indexes (into pcbs) of the Ready processes, in insertion order
static int readyCount = 0;              // number of Ready processes

static int running = -1;                // index of the running process (-1 = CPU idle or switching)
static int pending = -1;                // process chosen during a context switch (-1 = no switch going on)
static int dispatchAt = 0;              // second at which the pending process gets the CPU
static int quantumStart = 0;            // second at which the current RR quantum began

static ResourceInfo *resourceLines;     // raw resources.txt lines received from the generator
static int resourceLineCount = 0;       // how many lines
static char (*resourceNames)[MAX_RES_NAME]; // distinct resource names; position = resource index
static int *resourceHolder;             // resourceHolder[r] = pcb index holding resource r (-1 = free)
static int resourceKinds = 0;           // number of distinct resources seen

/* ============================== ready queue ============================== */

static void rqPush(int i)                       // add process i at the END of the ready queue
{
    readyQueue[readyCount++] = i;               // store it and grow the queue
}

static void rqRemove(int i)                     // remove process i from the ready queue
{
    for (int k = 0; k < readyCount; k++)        // look for it
    {
        if (readyQueue[k] == i)                 // found at position k
        {
            for (int j = k; j < readyCount - 1; j++)
                readyQueue[j] = readyQueue[j + 1];  // shift the rest left (keeps FIFO order)
            readyCount--;                       // the queue is one shorter
            return;                             // done
        }
    }
}

/* ============================== resources ============================== */

static int resourceIndex(const char *name)      // turn a resource name ("x", "r1") into an index
{
    for (int r = 0; r < resourceKinds; r++)     // already known?
        if (strcmp(resourceNames[r], name) == 0)
            return r;                           // yes: reuse its index
    strcpy(resourceNames[resourceKinds], name); // no: register it (names are at most 15 chars)
    resourceHolder[resourceKinds] = -1;         // a new resource starts free
    return resourceKinds++;                     // return its index, then count it
}

/* ============================== priorities ============================== */

static int ownPriority(PCB *p, int t)           // priority without inheritance (0 = highest, 10 = lowest)
{
    int priority = p->info.priority;            // the original priority
    if (cfg.algorithm == ALGO_HPF_AGING && p->state == READY)   // bonus: only READY processes age
    {
        int w = t - p->readySince;              // consecutive seconds spent in the Ready state
        if (w >= 20)                            // nothing changes during the first 19 seconds
        {
            int bonus = (w - 20) / 5 + 1;       // +1 at 20 s, then +1 every additional 5 s (integer floor)
            priority -= bonus;                  // a smaller number = a better priority
            if (priority < 0)
                priority = 0;                   // the effective priority never goes below 0
        }
    }
    return priority;
}

static int inheritedPriority(PCB *p)            // best priority among the processes waiting for p's resource
{
    int best = 11;                              // 11 = "nothing inherited" (worse than any real priority)
    if (p->heldUsage < 0)                       // p holds no resource -> nothing to inherit
        return best;
    int r = p->usage[p->heldUsage].resource;    // the resource p holds
    for (int i = 0; i < arrivedCount; i++)      // look at every process...
        if (pcbs[i].state == BLOCKED && pcbs[i].blockedOn == r && pcbs[i].info.priority < best)
            best = pcbs[i].info.priority;       // ...blocked on that resource: keep the best priority
    return best;
}

static int effectivePriority(PCB *p, int t)     // the priority used to compare processes
{
    int own = ownPriority(p, t);                // original (or aged) priority
    int inherited = inheritedPriority(p);       // priority inherited through a held resource
    return inherited < own ? inherited : own;   // the better (smaller) one wins
}

/* ============================== choosing the next process ============================== */

static int isBetter(int a, int b, int t)        // should process a be chosen instead of process b?
{
    PCB *p = &pcbs[a], *q = &pcbs[b];           // shortcuts to the two PCBs
    if (cfg.algorithm == ALGO_RR)
        return 0;                               // FIFO: the first one in the queue is never replaced
    if (cfg.algorithm == ALGO_SJF)
    {
        if (p->info.runtime != q->info.runtime)
            return p->info.runtime < q->info.runtime;   // shortest total runtime first
        if (p->info.arrival != q->info.arrival)
            return p->info.arrival < q->info.arrival;   // tie: earlier arrival
        return p->info.id < q->info.id;                 // tie: smaller ID
    }
    int pa = effectivePriority(p, t);           // HPF (with or without aging): compare priorities
    int pb = effectivePriority(q, t);
    if (pa != pb)
        return pa < pb;                         // smaller number = higher priority
    return p->info.id < q->info.id;             // tie: smaller ID
}

static int pickNext(int t)                      // best process in the ready queue (-1 if it is empty)
{
    int best = -1;                              // nothing chosen yet
    for (int k = 0; k < readyCount; k++)        // scan the ready queue in order
    {
        int i = readyQueue[k];                  // candidate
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

static void dispatch(int i, int t)              // give the CPU to process i at second t
{
    PCB *p = &pcbs[i];                          // its PCB
    if (!p->started)                            // first time on the CPU
    {
        p->pid = spawn_process(p->info.id, p->info.runtime, t);  // fork + exec process.out
        p->started = 1;                         // remember it has been started
        logProcess(t, p, "started");            // log "started"
    }
    else                                        // it already ran before
    {
        process_resume(p->pid);                 // SIGCONT: let the frozen process continue
        logProcess(t, p, "resumed");            // log "resumed"
    }
    p->state = RUNNING;                         // it is running now
    running = i;                                // the CPU belongs to it
    quantumStart = t;                           // a new RR quantum starts now
}

static void stopRunning(int t)                  // take the CPU from the running process (preemption / quantum end)
{
    PCB *p = &pcbs[running];                    // the running process
    logProcess(t, p, "stopped");                // log "stopped"
    process_stop(p->pid);                       // SIGUSR1: the process updates its time and freezes
    p->state = READY;                           // it goes back to the Ready state
    p->readySince = t;                          // its aging counter starts from zero
    rqPush(running);                            // it joins the END of the ready queue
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

/* ============================== resource capture / release ============================== */

static int tryCapture(PCB *p, int i)            // p (pcb index i) reaches its capture time
{
    int r = p->usage[p->nextUsage].resource;    // the resource it wants
    if (resourceHolder[r] != -1)                // already held by someone else
        return 0;                               // -> the caller blocks the process
    resourceHolder[r] = i;                      // free: p becomes the holder
    p->heldUsage = p->nextUsage++;              // remember the held usage, move to the next one
    return 1;                                   // captured
}

static void releaseResource(PCB *p, int t)      // p reaches its release time
{
    int r = p->usage[p->heldUsage].resource;    // the resource p holds
    p->heldUsage = -1;                          // p holds nothing now (its inherited priority disappears)
    resourceHolder[r] = -1;                     // the resource is free...
    int best = -1;                              // ...unless a blocked process gets it right now
    for (int i = 0; i < arrivedCount; i++)      // find the best waiting process
    {
        if (pcbs[i].state != BLOCKED || pcbs[i].blockedOn != r)
            continue;                           // not waiting for this resource
        if (best < 0 || pcbs[i].info.priority < pcbs[best].info.priority ||
            (pcbs[i].info.priority == pcbs[best].info.priority && pcbs[i].info.id < pcbs[best].info.id))
            best = i;                           // higher priority, or equal priority and smaller ID
    }
    if (best >= 0)                              // somebody was waiting
    {
        PCB *w = &pcbs[best];                   // the winner
        resourceHolder[r] = best;               // the resource is transferred directly to it
        w->heldUsage = w->nextUsage++;          // it now holds that usage
        w->blockedOn = -1;                      // no longer blocked
        w->state = READY;                       // it becomes Ready (it must still be selected to run)
        w->readySince = t;                      // aging counter starts now
        rqPush(best);                           // back into the ready queue
    }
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

    int count = 0;                              // how many resource lines belong to this process?
    for (int k = 0; k < resourceLineCount; k++)
        if (resourceLines[k].processId == info->id)
            count++;
    if (count > 0)
        p->usage = malloc(count * sizeof(Usage));   // room for its usages
    for (int k = 0; k < resourceLineCount; k++)     // copy them, sorted by capture time (insertion sort)
    {
        if (resourceLines[k].processId != info->id)
            continue;                           // someone else's line
        Usage u = {resourceIndex(resourceLines[k].name),
                   resourceLines[k].captureTime, resourceLines[k].releaseTime};
        int pos = p->usageCount++;              // insert at the end, then move left while earlier is later
        while (pos > 0 && p->usage[pos - 1].capture > u.capture)
        {
            p->usage[pos] = p->usage[pos - 1];
            pos--;
        }
        p->usage[pos] = u;
    }
    rqPush(i);                                  // the new process joins the END of the ready queue
}

/* ============================== preemption rule ============================== */

static int shouldTakeCpuAway(int t)             // should the running process leave the CPU now?
{
    PCB *p = &pcbs[running];                    // the running process
    if (cfg.algorithm == ALGO_RR)               // ----- Round Robin: quantum expiry -----
    {
        if (t - quantumStart < cfg.quantum)
            return 0;                           // quantum not over yet
        if (readyCount == 0)                    // nobody is waiting: keep running, no stop/switch/log
        {
            quantumStart = t;                   // it simply gets another quantum
            return 0;
        }
        return 1;                               // quantum over and someone waits: preempt
    }
    if (cfg.algorithm == ALGO_HPF || cfg.algorithm == ALGO_HPF_AGING)   // ----- HPF: strictly higher priority -----
    {
        int best = pickNext(t);                 // best Ready process
        return best >= 0 && effectivePriority(&pcbs[best], t) < effectivePriority(p, t);
    }
    return 0;                                   // SJF is non-preemptive
}

/* ============================== one clock second ============================== */

static void tick(int t)
{
    int cpuFreed = 0;                           // did a process LEAVE the CPU during this second?

    /* ---- 1. events of the running process (release, capture, finish) ---- */
    if (running >= 0)
    {
        PCB *p = &pcbs[running];                // the running process
        p->executed++;                          // it ran for one more second
        if (p->heldUsage >= 0 && p->executed == p->usage[p->heldUsage].release)
            releaseResource(p, t);              // release comes first
        if (p->heldUsage < 0 && p->nextUsage < p->usageCount &&
            p->executed == p->usage[p->nextUsage].capture)
        {
            if (!tryCapture(p, running))        // capture comes second; resource taken?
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
    ipc_wait_for_arrivals(t);                   // semaphore: wait until the generator finished second t
    ProcessInfo info;                           // buffer for one arriving process
    while (ipc_recv_process(&info))             // drain every message of this second (already in ID order)
        loadProcess(&info);

    /* ---- 3. switch completion / preemption / choosing the next process ---- */
    if (pending >= 0)                           // a context switch is going on
    {
        if (t >= dispatchAt)                    // ...and it ends now
        {
            dispatch(pending, t);               // the chosen process gets the CPU
            pending = -1;                       // the switch is over
        }
    }
    else if (running >= 0 && shouldTakeCpuAway(t))   // the CPU is busy: should it be taken away?
    {
        stopRunning(t);
        cpuFreed = 1;
    }

    if (running < 0 && pending < 0)             // the CPU is free: choose who runs next
    {
        int next = pickNext(t);                 // best Ready process
        if (next >= 0)
        {
            rqRemove(next);                     // it leaves the ready queue
            if (cpuFreed && cfg.contextSwitch > 0)   // CPU went directly from one process to another:
            {
                pending = next;                 // ...a context switch happens first (nobody runs)
                dispatchAt = t + cfg.contextSwitch;
            }
            else
                dispatch(next, t);              // idle CPU (or switch time 0): no overhead
        }
    }
}

/* ============================== main ============================== */

int main(int argc, char *argv[])
{
    initClk();                                  // connect to the clock (starter code)
    cfg = config_from_argv(argc, argv);         // algorithm, quantum, context switch, counts
    if (ipc_attach() == -1)                     // connect to the message queue + semaphore
        return 1;
    if (logger_init("scheduler.log") == -1)     // open scheduler.log
        return 1;
    perf_init(cfg.numProcesses);                // prepare the statistics

    pcbs = calloc(cfg.numProcesses, sizeof(PCB));       // PCB table (zero-filled)
    readyQueue = malloc(cfg.numProcesses * sizeof(int));// ready queue (never holds more than n)
    resourceLines = malloc((cfg.numResources + 1) * sizeof(ResourceInfo));
    resourceNames = malloc((cfg.numResources + 1) * MAX_RES_NAME);
    resourceHolder = malloc((cfg.numResources + 1) * sizeof(int));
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
        while (lastTick < now)                  // handle every new second (also any we might have missed)
            tick(++lastTick);
    }

    perf_write("scheduler.perf");               // CPU utilisation, Avg WTA, Avg waiting, Std WTA
    logger_close();                             // close scheduler.log
    for (int i = 0; i < arrivedCount; i++)
        free(pcbs[i].usage);                    // free each process's resource list
    free(pcbs);                                 // free the other tables
    free(readyQueue);
    free(resourceLines);
    free(resourceNames);
    free(resourceHolder);
    destroyClk(false);                          // detach from the clock; the generator removes IPC and stops everything
    return 0;
}
