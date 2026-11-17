/*
 * process.c - a simulated CPU-bound process.
 *
 * Started by the scheduler as:   ./process.out <id> <runtime> [<startTime>]
 *
 * How it works:
 *   - It keeps `remainingtime`. Every time the simulated clock advances by one second WHILE
 *     THE PROCESS IS RUNNING, remainingtime goes down by one.
 *   - The scheduler pauses it with SIGUSR1 and resumes it with SIGCONT.
 *       SIGUSR1 handler : bring remainingtime up to date, then freeze (raise SIGSTOP).
 *       SIGCONT handler : forget the time that passed while frozen (restart the "last seen" clock).
 *   - When remainingtime reaches 0 it sends MSG_FINISH to the scheduler and exits on its own
 *     (the scheduler never kills it).
 */
#include "headers.h"
#include "common.h"
#include "ipc.h"

static int processId;
static volatile int remainingtime;
static volatile int lastClk; /* the clock value up to which time has already been counted */

/* Count every clock second that passed since the last call. */
static void syncTime(void)
{
    int now = getClk();
    if (now > lastClk)
    {
        remainingtime -= now - lastClk;
        lastClk = now;
        if (remainingtime < 0)
            remainingtime = 0;
    }
}

/* SIGUSR1 = "scheduler wants me to stop". */
static void onStop(int signum)
{
    (void)signum;
    syncTime(); /* count the seconds I ran so far, so remainingtime is exact */
    if (remainingtime > 0)
        raise(SIGSTOP); /* freeze until the scheduler sends SIGCONT */
}

/* SIGCONT = "you are running again": the seconds spent frozen must NOT be counted. */
static void onContinue(int signum)
{
    (void)signum;
    lastClk = getClk();
}

int main(int argc, char *argv[])
{
    if (argc < 3)
    {
        fprintf(stderr, "usage: %s <id> <runtime> [<startTime>]\n", argv[0]);
        return 1;
    }
    processId = atoi(argv[1]);
    remainingtime = atoi(argv[2]);

    initClk();
    /* startTime (given by the scheduler) is the exact second it dispatched us. */
    lastClk = (argc >= 4) ? atoi(argv[3]) : getClk();

    if (ipc_attach() == -1)
        return 1;

    /* From here on the scheduler may pause/resume us. */
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = onStop;
    sigaction(SIGUSR1, &sa, NULL);
    sa.sa_handler = onContinue;
    sigaction(SIGCONT, &sa, NULL);

    /* Block SIGUSR1 while the main loop updates the counters, so the handler
       can never interrupt it half-way. */
    sigset_t usr1Set, oldSet;
    sigemptyset(&usr1Set);
    sigaddset(&usr1Set, SIGUSR1);

    while (remainingtime > 0) /* busy loop: the process acts as CPU-bound */
    {
        sigprocmask(SIG_BLOCK, &usr1Set, &oldSet);
        syncTime();
        sigprocmask(SIG_SETMASK, &oldSet, NULL);
    }

    ipc_send_finish(processId); /* notify the scheduler, then terminate by ourselves */
    destroyClk(false);
    return 0;
}
