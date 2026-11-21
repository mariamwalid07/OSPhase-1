/*
 * readyqueue.c - MEMBER 2: the Ready Queue (array-based FIFO of PCB indexes).
 *
 * Why an array: the queue never holds more than the number of processes, so one array of
 * that size is enough (no linked list needed). Removing from the middle (SJF / HPF) shifts
 * the later elements left, which keeps the FIFO order that Round Robin needs.
 *
 * NOTE: like hpf.c, this file must NOT include headers.h.
 */
#include <stdlib.h>
#include "readyqueue.h"

static int *queue = NULL;   // PCB indexes of the Ready processes, in insertion order
static int count = 0;       // number of Ready processes

void rq_init(int capacity)
{
    queue = malloc((capacity + 1) * sizeof(int));   // +1 avoids malloc(0)
    count = 0;
}

void rq_free(void)
{
    free(queue);
    queue = NULL;
    count = 0;
}

void rq_push(int i)
{
    queue[count++] = i;                  // store at the end and grow
}

void rq_remove(int i)
{
    for (int k = 0; k < count; k++)
    {
        if (queue[k] == i)               // found at position k
        {
            for (int j = k; j < count - 1; j++)
                queue[j] = queue[j + 1]; // shift the rest left (keeps FIFO order)
            count--;
            return;
        }
    }
}

int rq_count(void)
{
    return count;
}

int rq_at(int k)
{
    return queue[k];
}