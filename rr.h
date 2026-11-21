/*
 * rr.h - Round Robin (Member 2).
 *
 * The FIFO ready queue itself lives in scheduler.c (shared by all algorithms): new arrivals
 * and stopped processes are pushed at the END, and the process at the FRONT runs next.
 * This module owns the QUANTUM logic only.
 *
 * How scheduler.c uses it:
 *   rr_init(quantum)                  once, at the start
 *   rr_start_quantum(t)               every time a process is dispatched (started / resumed)
 *   rr_should_preempt(t, readyCount)  every second while a process is running
 *   rr_is_better(a, b)                inside the "choose next" comparison
 */
#ifndef RR_H
#define RR_H

#include "pcb.h"

/* Save the quantum given by the user (values below 1 are treated as 1). */
void rr_init(int quantum);

/* A process got the CPU at second t: its quantum starts now. */
void rr_start_quantum(int t);

/*
 * Called at second t for the running process.
 *   quantum not over yet                       -> 0
 *   quantum over and the ready queue is empty  -> 0 (it keeps running: new quantum, no stop, no log)
 *   quantum over and someone is waiting        -> 1 (the scheduler must stop the process)
 */
int rr_should_preempt(int t, int readyCount);

/* FIFO: the process that is already first in the queue is never replaced -> always 0. */
int rr_is_better(const PCB *a, const PCB *b);

#endif