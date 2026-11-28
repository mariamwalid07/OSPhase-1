
/* Member 2: Non-preemptive Shortest Job First */

#include "sjf.h"

int sjf_is_better(const PCB *a, const PCB *b)
{
    // Choose the process with the shortest runtime.
    if (a->info.runtime != b->info.runtime)
        return a->info.runtime < b->info.runtime;

    // Break ties by arrival time, then process ID.
    if (a->info.arrival != b->info.arrival)
        return a->info.arrival < b->info.arrival;

    return a->info.id < b->info.id;
}
