/*
 * hpf.c - MEMBER 3: everything specific to the priority algorithms.
 *
 *   Algorithm 3 : preemptive HPF + shared resources + priority inheritance   (mandatory)
 *   Algorithm 4 : algorithm 3 + priority aging and demotion                  (BONUS)
 *
 * Both algorithms run the SAME code. The only thing that turns the bonus on is the check
 *     algorithm == ALGO_HPF_AGING
 * which appears in ONE place: ownPriority().  Search for "BONUS" to find every bonus line.
 *
 * Priority scale: 0 = highest priority, 10 = lowest. A SMALLER number always wins.
 *
 * The file has four parts:
 *   1. module state        - pointers to the scheduler's data + the resource tables
 *   2. resource handling   - load usages, capture, release (hand-over to a waiter)
 *   3. priorities          - aging (BONUS), inheritance, effective priority
 *   4. scheduler interface - the two comparisons scheduler.c calls
 *
 * NOTE: like logger.c and perf.c, this file must NOT include headers.h
 * (headers.h defines a global variable -> linker error if two .c files include it).
 */
#include <stdlib.h>
#include <string.h>
#include "hpf.h"

/* ====================================================================================
 * 1. MODULE STATE
 * ==================================================================================== */

static int algorithm;                        // ALGO_HPF (3) or ALGO_HPF_AGING (4, bonus)
static PCB *pcbs;                            // the scheduler's PCB table (shared with scheduler.c, not owned here)
static const int *arrivedCount;              // scheduler's counter: only pcbs[0 .. *arrivedCount-1] are valid

/* Resources are identified by a NUMBER inside the scheduler; the name from resources.txt
 * ("x", "r1", ...) is only used once, to find that number. */
static char (*resourceNames)[MAX_RES_NAME];  // resourceNames[r] = name of resource r
static int *resourceHolder;                  // resourceHolder[r] = PCB index of the holder (-1 = free)
static int resourceKinds = 0;                // how many distinct resources have been seen so far

/* Called once by the scheduler, after its PCB table exists. */
void hpf_init(int algo, PCB *table, const int *arrived, int numResourceLines)
{
    algorithm = algo;
    pcbs = table;
    arrivedCount = arrived;
    resourceKinds = 0;
    /* There can never be more distinct resources than resources.txt lines (+1 so malloc(0) is avoided). */
    resourceNames = malloc((numResourceLines + 1) * MAX_RES_NAME);
    resourceHolder = malloc((numResourceLines + 1) * sizeof(int));
}

/* Called once at the end: frees the resource tables and every process's usage list. */
void hpf_cleanup(void)
{
    for (int i = 0; i < *arrivedCount; i++)
        free(pcbs[i].usage);                 // allocated in hpf_load_usages()
    free(resourceNames);
    free(resourceHolder);
    resourceNames = NULL;
    resourceHolder = NULL;
}

/* ====================================================================================
 * 2. RESOURCE HANDLING
 * ==================================================================================== */

/* Turn a resource name into its index, registering the name the first time it is seen. */
static int resourceIndex(const char *name)
{
    for (int r = 0; r < resourceKinds; r++)
        if (strcmp(resourceNames[r], name) == 0)
            return r;                            // known name -> reuse its index

    strcpy(resourceNames[resourceKinds], name);  // new name (MAX_RES_NAME already limits its length)
    resourceHolder[resourceKinds] = -1;          // a brand-new resource starts free
    return resourceKinds++;                      // return the index, then count it
}

/*
 * Build p->usage from the resources.txt lines that belong to p.
 * The list is sorted by capture time (insertion sort), so p->nextUsage always points to
 * the next resource p will ask for. Called once, when the process arrives.
 */
void hpf_load_usages(PCB *p, const ResourceInfo *lines, int lineCount)
{
    int count = 0;                               // how many lines belong to p?
    for (int k = 0; k < lineCount; k++)
        if (lines[k].processId == p->info.id)
            count++;

    if (count > 0)
        p->usage = malloc(count * sizeof(Usage));

    for (int k = 0; k < lineCount; k++)
    {
        if (lines[k].processId != p->info.id)
            continue;                            // another process's line

        Usage u = {resourceIndex(lines[k].name), lines[k].captureTime, lines[k].releaseTime};

        int pos = p->usageCount++;               // put it at the end...
        while (pos > 0 && p->usage[pos - 1].capture > u.capture)
        {
            p->usage[pos] = p->usage[pos - 1];   // ...and shift it left past later captures
            pos--;
        }
        p->usage[pos] = u;
    }
}

/*
 * p (PCB index i) has reached its capture time and wants its next resource.
 *   free  -> p becomes the holder and keeps running            (returns 1)
 *   taken -> nothing changes; the scheduler must BLOCK p        (returns 0)
 */
int hpf_try_capture(PCB *p, int i)
{
    int r = p->usage[p->nextUsage].resource;     // the resource p wants
    if (resourceHolder[r] != -1)
        return 0;                                // someone else holds it

    resourceHolder[r] = i;                       // p is the holder now
    p->heldUsage = p->nextUsage++;               // remember which usage it holds, advance to the next one
    return 1;
}

/*
 * p has reached its release time.
 *   1. p lets go of the resource (and so loses any priority it inherited through it).
 *   2. If processes are Blocked on that resource, it is handed DIRECTLY to the best one:
 *        highest priority first (smallest number), then smallest ID.
 *      That process becomes Ready and already holds the resource, but must still be
 *      chosen by the scheduler before it can run.
 *
 * Returns the PCB index of the process that became Ready (the scheduler puts it in the
 * ready queue), or -1 if nobody was waiting.
 */
int hpf_release(PCB *p, int t)
{
    int r = p->usage[p->heldUsage].resource;     // the resource p holds
    p->heldUsage = -1;                           // p holds nothing now -> its inheritance ends
    resourceHolder[r] = -1;                      // free for the moment

    /* Find the best waiting process (original priorities: blocked processes do not age). */
    int best = -1;
    for (int i = 0; i < *arrivedCount; i++)
    {
        if (pcbs[i].state != BLOCKED || pcbs[i].blockedOn != r)
            continue;                            // not waiting for this resource
        if (best < 0 ||
            pcbs[i].info.priority < pcbs[best].info.priority ||
            (pcbs[i].info.priority == pcbs[best].info.priority && pcbs[i].info.id < pcbs[best].info.id))
            best = i;
    }
    if (best < 0)
        return -1;                               // nobody waiting: the resource stays free

    /* Hand-over: the resource goes straight to the winner. */
    PCB *w = &pcbs[best];
    resourceHolder[r] = best;
    w->heldUsage = w->nextUsage++;               // it now holds the usage it was waiting for
    w->blockedOn = -1;                           // no longer blocked
    w->state = READY;                            // Ready, NOT running
    w->readySince = t;                           // BONUS: its aging counter starts now (see ownPriority)
    return best;
}

/* ====================================================================================
 * 3. PRIORITIES
 *
 *    effective priority = the better (smaller) of
 *        - ownPriority()       : the original priority, improved by aging in algorithm 4  (BONUS)
 *        - inheritedPriority() : the best priority among the processes blocked on a resource p holds
 * ==================================================================================== */

/*
 * ===== BONUS (algorithm 4): priority aging and demotion =====
 *
 * Aging: a process that stays Ready for a long time gets a better priority.
 *     w     = consecutive seconds spent in the Ready state (context-switch time counts)
 *     bonus = 0                       if w < 20
 *     bonus = floor((w - 20)/5) + 1   otherwise        (+1 at 20 s, +1 more every 5 s)
 *     priority = max(0, original - bonus)
 *
 * Only READY processes age. A BLOCKED process is not Ready, so it does not age.
 *
 * Demotion needs no code of its own: when a process is dispatched its state becomes RUNNING,
 * the state check below fails, and the ORIGINAL priority is returned. The counter restarts
 * because scheduler.c / hpf_release() set p->readySince every time the process becomes
 * Ready again.
 *
 * In algorithm 3 this function simply returns the original priority.
 */
static int ownPriority(PCB *p, int t)
{
    int priority = p->info.priority;             // the original priority from processes.txt

    if (algorithm == ALGO_HPF_AGING && p->state == READY)       // <-- BONUS: the only switch for aging
    {
        int w = t - p->readySince;               // BONUS: seconds waited in Ready so far
        if (w >= 20)                             // BONUS: nothing changes during the first 19 seconds
        {
            int bonus = (w - 20) / 5 + 1;        // BONUS: integer division = floor
            priority -= bonus;                   // BONUS: smaller number = better priority
            if (priority < 0)
                priority = 0;                    // BONUS: never better than 0
        }
    }
    return priority;
}

/*
 * Priority inheritance: if p holds a resource, p takes the best (smallest) priority among
 * the processes Blocked waiting for that resource, so a medium-priority process cannot
 * delay p and, through p, the high-priority waiter.
 *
 * Returns 11 ("nothing inherited", worse than any real priority) when there is no one to inherit from.
 * It disappears by itself: when p releases the resource, p->heldUsage becomes -1.
 */
static int inheritedPriority(PCB *p)
{
    int best = 11;
    if (p->heldUsage < 0)
        return best;                             // p holds nothing

    int r = p->usage[p->heldUsage].resource;     // the resource p holds
    for (int i = 0; i < *arrivedCount; i++)
        if (pcbs[i].state == BLOCKED && pcbs[i].blockedOn == r && pcbs[i].info.priority < best)
            best = pcbs[i].info.priority;
    return best;
}

/* The priority used for every comparison: the better of own (aged) and inherited. */
int hpf_effective_priority(int i, int t)
{
    PCB *p = &pcbs[i];
    int own = ownPriority(p, t);                 // BONUS: includes aging in algorithm 4
    int inherited = inheritedPriority(p);
    return inherited < own ? inherited : own;
}

/* ====================================================================================
 * 4. SCHEDULER INTERFACE
 * ==================================================================================== */

/* Should process a be chosen instead of process b?  Smaller priority number wins; tie -> smaller ID. */
int hpf_is_better(int a, int b, int t)
{
    int pa = hpf_effective_priority(a, t);
    int pb = hpf_effective_priority(b, t);
    if (pa != pb)
        return pa < pb;
    return pcbs[a].info.id < pcbs[b].info.id;
}

/*
 * Should Ready process `best` take the CPU from Running process `running`?
 * Only if STRICTLY better: equal priorities never preempt.
 *
 * BONUS note: the scheduler asks this every second, so in algorithm 4 a Ready process whose
 * aged priority becomes strictly better preempts the running one even though nothing arrived.
 * The running process is compared with its original (or inherited) priority, because
 * ownPriority() only ages READY processes.
 */
int hpf_should_preempt(int best, int running, int t)
{
    return hpf_effective_priority(best, t) < hpf_effective_priority(running, t);
}