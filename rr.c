
/* Member 2: Round Robin scheduling */

#include "rr.h"

static int quantum = 1;
static int quantumStart = 0;

void rr_init(int q)
{
    quantum = (q < 1) ? 1 : q;
}

void rr_start_quantum(int t)
{
    quantumStart = t;
}

int rr_should_preempt(int t, int readyCount)
{
    if (t - quantumStart < quantum)
        return 0;

    // Renew the quantum if no other process is waiting.
    if (readyCount == 0)
    {
        quantumStart = t;
        return 0;
    }

    return 1;
}

int rr_is_better(const PCB *a, const PCB *b)
{
    // Keep the original FIFO order.
    (void)a;
    (void)b;
    return 0;
}
