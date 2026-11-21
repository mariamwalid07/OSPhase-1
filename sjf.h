/*
 * sjf.h - Shortest Job First (Member 2). Non-preemptive.
 *
 * How scheduler.c uses it:
 *   sjf_is_better(a, b)   when choosing the next process from the ready queue
 * SJF never preempts, so there is no "should preempt" function.
 */
#ifndef SJF_H
#define SJF_H

#include "pcb.h"

/* Should process a be chosen instead of process b?
 * Order: smaller runtime, then earlier arrival, then smaller ID. */
int sjf_is_better(const PCB *a, const PCB *b);

#endif
