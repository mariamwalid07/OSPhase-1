/*
 * sjf.c - MEMBER 2: Shortest Job First (non-preemptive).
 *
 * The scheduler scans the ready queue and keeps the best process so far. This file only
 * answers one question: "is a better than b?". Because SJF is non-preemptive, the running
 * process is never compared with the ready ones: it runs until it finishes.
 *
 * NOTE: like hpf.c, this file must NOT include headers.h (it defines a global variable).
 */
#include "sjf.h"

int sjf_is_better(const PCB *a, const PCB *b)
{
    if (a->info.runtime != b->info.runtime)
        return a->info.runtime < b->info.runtime;     // 1) shortest total runtime first
    if (a->info.arrival != b->info.arrival)
        return a->info.arrival < b->info.arrival;     // 2) tie: earlier arrival first
    return a->info.id < b->info.id;                   // 3) tie: smaller process ID first
}