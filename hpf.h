#ifndef HPF_H
#define HPF_H

#include "pcb.h"

// Initialize the resource tables and access the scheduler's PCB table.
void hpf_init(int algorithm, PCB *pcbs, const int *arrived, int numResourceLines);

// Free allocated resource tables and usage lists.
void hpf_cleanup(void);

// Load a process's resource usages, sorted by capture time.
void hpf_load_usages(PCB *p, const ResourceInfo *lines, int lineCount);

// Calculate the effective priority, including aging and inheritance.
int hpf_effective_priority(int i, int t);

// Compare two processes by priority, then by ID.
int hpf_is_better(int a, int b, int t);

// Preempt only if the ready process has a higher effective priority.
int hpf_should_preempt(int best, int running, int t);

// Return 1 if the resource is acquired, or 0 if it is already held.
int hpf_try_capture(PCB *p, int i);

// Release the resource and hand it to the highest-priority waiter.
// Return the waiter's PCB index, or -1 if nobody is waiting.
int hpf_release(PCB *p, int t);

#endif