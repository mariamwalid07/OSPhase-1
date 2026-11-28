/* Member 3: HPF, shared resources and priority inheritance.
 * Algorithm 4 also supports aging and demotion. Priority 0 is the highest.
 */
#include <stdlib.h>
#include <string.h>
#include "hpf.h"

// Shared scheduler data and resource tables
static int algorithm;
static PCB *pcbs;  // Owned by the scheduler
static const int *arrivedCount;  // Number of valid PCBs

// Use integer indexes for resources instead of comparing names repeatedly.
static char (*resourceNames)[MAX_RES_NAME];
static int *resourceHolder;  // Holder PCB index, or -1 if free
static int resourceKinds = 0;

// Set up the resource tables using the scheduler's PCB array.
void hpf_init(int algo, PCB *table, const int *arrived, int numResourceLines)
{
    algorithm = algo;
    pcbs = table;
    arrivedCount = arrived;
    resourceKinds = 0;

    // At most one distinct resource per input line. The extra slot avoids malloc(0).
    resourceNames = malloc((numResourceLines + 1) * MAX_RES_NAME);
    resourceHolder = malloc((numResourceLines + 1) * sizeof(int));
}

// Free resource data when the simulation ends.
void hpf_cleanup(void)
{
    for (int i = 0; i < *arrivedCount; i++)
        free(pcbs[i].usage);
    free(resourceNames);
    free(resourceHolder);
    resourceNames = NULL;
    resourceHolder = NULL;
}

// Reuse an existing resource index or register a new resource.
static int resourceIndex(const char *name)
{
    for (int r = 0; r < resourceKinds; r++)
        if (strcmp(resourceNames[r], name) == 0)
            return r;

    strcpy(resourceNames[resourceKinds], name);
    resourceHolder[resourceKinds] = -1;  // New resource starts free
    return resourceKinds++;
}

// Load this process's resource requests when it arrives.
void hpf_load_usages(PCB *p, const ResourceInfo *lines, int lineCount)
{
    int count = 0;
    for (int k = 0; k < lineCount; k++)
        if (lines[k].processId == p->info.id)
            count++;

    if (count > 0)
        p->usage = malloc(count * sizeof(Usage));

    for (int k = 0; k < lineCount; k++)
    {
        if (lines[k].processId != p->info.id)
            continue;

        Usage u = {resourceIndex(lines[k].name), lines[k].captureTime, lines[k].releaseTime};

        // Insertion sort by capture time so requests are handled in order.
        int pos = p->usageCount++;
        while (pos > 0 && p->usage[pos - 1].capture > u.capture)
        {
            p->usage[pos] = p->usage[pos - 1];
            pos--;
        }
        p->usage[pos] = u;
    }
}

// Return 1 if the resource is acquired, or 0 if the process must block.
int hpf_try_capture(PCB *p, int i)
{
    int r = p->usage[p->nextUsage].resource;
    if (resourceHolder[r] != -1)
        return 0;

    resourceHolder[r] = i;
    p->heldUsage = p->nextUsage++;  // Advance to the next request
    return 1;
}

// Release the resource and pass it directly to the best blocked process.
// Return its PCB index, or -1 if no process is waiting.
int hpf_release(PCB *p, int t)
{
    int r = p->usage[p->heldUsage].resource;
    p->heldUsage = -1;  // Releasing also removes inherited priority
    resourceHolder[r] = -1;

    // Blocked processes do not age. Break priority ties by smaller process ID.
    int best = -1;
    for (int i = 0; i < *arrivedCount; i++)
    {
        if (pcbs[i].state != BLOCKED || pcbs[i].blockedOn != r)
            continue;
        if (best < 0 ||
            pcbs[i].info.priority < pcbs[best].info.priority ||
            (pcbs[i].info.priority == pcbs[best].info.priority && pcbs[i].info.id < pcbs[best].info.id))
            best = i;
    }
    if (best < 0)
        return -1;

    // Give the resource to the waiter and move it back to READY.
    PCB *w = &pcbs[best];
    resourceHolder[r] = best;
    w->heldUsage = w->nextUsage++;
    w->blockedOn = -1;
    w->state = READY;
    w->readySince = t;  // Restart aging after unblocking
    return best;
}

/* Bonus: improve priority after 20 seconds in READY, then every 5 seconds.
 * Context-switch time counts. Running and blocked processes do not age.
 * Dispatch restores the original priority; readySince resets on re-entry to READY.
 */
static int ownPriority(PCB *p, int t)
{
    int priority = p->info.priority;

    if (algorithm == ALGO_HPF_AGING && p->state == READY)
    {
        int w = t - p->readySince;
        if (w >= 20)
        {
            int bonus = (w - 20) / 5 + 1;  // Integer division rounds down
            priority -= bonus;
            if (priority < 0)
                priority = 0;  // Highest possible priority
        }
    }
    return priority;
}

// A resource holder inherits the highest priority of its blocked waiters.
// 11 means there is no inherited priority (valid priorities are 0 to 10).
static int inheritedPriority(PCB *p)
{
    int best = 11;
    if (p->heldUsage < 0)
        return best;

    int r = p->usage[p->heldUsage].resource;
    for (int i = 0; i < *arrivedCount; i++)
        if (pcbs[i].state == BLOCKED && pcbs[i].blockedOn == r && pcbs[i].info.priority < best)
            best = pcbs[i].info.priority;
    return best;
}

// Use the better of the process's own priority and its inherited priority.
int hpf_effective_priority(int i, int t)
{
    PCB *p = &pcbs[i];
    int own = ownPriority(p, t);
    int inherited = inheritedPriority(p);
    return inherited < own ? inherited : own;
}

// Choose by effective priority, then by smaller ID.
int hpf_is_better(int a, int b, int t)
{
    int pa = hpf_effective_priority(a, t);
    int pb = hpf_effective_priority(b, t);
    if (pa != pb)
        return pa < pb;
    return pcbs[a].info.id < pcbs[b].info.id;
}

// Only a strictly higher effective priority can preempt the running process.
// Aging can trigger preemption even if no new process arrives.
int hpf_should_preempt(int best, int running, int t)
{
    return hpf_effective_priority(best, t) < hpf_effective_priority(running, t);
}
