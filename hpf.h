/*
 * hpf.h - everything specific to the priority algorithms (Member 3):
 *   algorithm 3 : preemptive HPF with priority inheritance and shared resources
 *   algorithm 4 : the same + priority aging and demotion (bonus)
 *
 * How scheduler.c uses it:
 *   hpf_init(algorithm, pcbs, &arrivedCount, numResourceLines);   once, after the PCB table exists
 *   hpf_load_usages(p, lines, lineCount);                         when a process arrives
 *   hpf_is_better(a, b, t) / hpf_should_preempt(best, running, t) when choosing / preempting
 *   hpf_try_capture(p, i) / hpf_release(p, t)                     at a capture / release time
 *   hpf_cleanup();                                                once, at the end
 */
#ifndef HPF_H
#define HPF_H

#include "pcb.h"

/* Prepare the resource tables. `arrived` points to the scheduler's "processes arrived so far" counter. */
void hpf_init(int algorithm, PCB *pcbs, const int *arrived, int numResourceLines);

/* Free the resource tables and every process's usage list. */
void hpf_cleanup(void);

/* Build p->usage from the resources.txt lines of p (sorted by capture time). */
void hpf_load_usages(PCB *p, const ResourceInfo *lines, int lineCount);

/* Priority used to compare processes at second t: aged priority (algorithm 4) and inherited priority. */
int hpf_effective_priority(int i, int t);

/* Should process a be chosen instead of process b? (smaller priority number, then smaller ID) */
int hpf_is_better(int a, int b, int t);

/* Should Ready process `best` take the CPU from the Running process `running`? (strictly higher priority) */
int hpf_should_preempt(int best, int running, int t);

/* p (PCB index i) reached its capture time: 1 = captured, 0 = resource taken (the caller blocks p). */
int hpf_try_capture(PCB *p, int i);

/*
 * p reached its release time. Frees the resource, or hands it directly to the best blocked waiter.
 * Returns the PCB index of the waiter that became READY (the caller puts it in the ready queue), or -1.
 */
int hpf_release(PCB *p, int t);

#endif
