/*
 * readyqueue.h - the Ready Queue (Member 2). Shared by all four algorithms.
 *
 * It stores PCB INDEXES (positions in the scheduler's PCB table), in insertion order:
 *   rq_push   adds at the END   (new arrivals, stopped processes, unblocked processes)
 *   rq_at(0)  is the FRONT      (the next process for Round Robin)
 * SJF and HPF scan the whole queue and pick the best one with rq_at(k), then rq_remove it.
 */
#ifndef READYQUEUE_H
#define READYQUEUE_H

void rq_init(int capacity);   // allocate room for `capacity` processes (call once)
void rq_free(void);           // release the memory (call once at the end)
void rq_push(int i);          // add process i at the END of the queue
void rq_remove(int i);        // remove process i, keeping the order of the others
int  rq_count(void);          // how many processes are waiting
int  rq_at(int k);            // PCB index at position k (0 = front)

#endif