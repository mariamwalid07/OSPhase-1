
/* Member 2: Round Robin */

#ifndef RR_H
#define RR_H

#include "pcb.h"

// Set the time quantum.
void rr_init(int quantum);

// Start a new quantum when a process gets the CPU.
void rr_start_quantum(int t);

// Preempt if the quantum expires and another process is ready.
int rr_should_preempt(int t, int readyCount);

// Preserve FIFO order.
int rr_is_better(const PCB *a, const PCB *b);

#endif
