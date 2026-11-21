/*
 * rr.c - MEMBER 2: Round Robin quantum logic.
 *
 * A process runs for at most `quantum` seconds. When the quantum ends:
 *   - someone is waiting in the ready queue -> the process is stopped and goes to the END of the queue
 *   - nobody is waiting                     -> it simply gets another quantum (no stop, no switch, no log)
 * A process that FINISHES exactly when its quantum ends is handled by the scheduler as "finished"
 * BEFORE this function is asked (events of the running process come first in each second).
 *
 * NOTE: like hpf.c, this file must NOT include headers.h.
 */
#include "rr.h"

static int quantum = 1;          // time slice given by the user
static int quantumStart = 0;     // second at which the current quantum began

void rr_init(int q)
{
    quantum = (q < 1) ? 1 : q;   // protect against 0 or negative input
}

void rr_start_quantum(int t)
{
    quantumStart = t;            // the new quantum begins at second t
}

int rr_should_preempt(int t, int readyCount)
{
    if (t - quantumStart < quantum)
        return 0;                // quantum not over yet
    if (readyCount == 0)         // quantum over but nobody waits
    {
        quantumStart = t;        // keep running: start another quantum silently
        return 0;
    }
    return 1;                    // quantum over and someone waits: stop the process
}

int rr_is_better(const PCB *a, const PCB *b)
{
    (void)a;                     // unused: FIFO order is decided by the queue itself
    (void)b;
    return 0;
}