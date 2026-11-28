/* Simulated CPU-bound process. SIGUSR1 pauses, SIGCONT resumes.
 * SIGUSR2 acknowledges startup/resumption to the scheduler so a process
 * may safely be started and stopped in the same simulated second.
 */
#include "headers.h"
#include "common.h"
#include "ipc.h"

static int processId;
static volatile int remainingtime;
static volatile int lastClk;
static pid_t schedulerPid;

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

static void onStop(int signum)
{
    (void)signum;
    syncTime();
    if (remainingtime > 0)
        raise(SIGSTOP);
}

static void onContinue(int signum)
{
    (void)signum;
    lastClk = getClk();
    kill(schedulerPid, SIGUSR2);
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
    schedulerPid = getppid();
    initClk();
    lastClk = (argc >= 4) ? atoi(argv[3]) : getClk();
    if (ipc_attach() == -1)
        return 1;

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = onStop;
    if (sigaction(SIGUSR1, &sa, NULL) == -1)
        return 1;
    sa.sa_handler = onContinue;
    if (sigaction(SIGCONT, &sa, NULL) == -1)
        return 1;

    sigset_t usr1Set, oldSet;
    sigemptyset(&usr1Set);
    sigaddset(&usr1Set, SIGUSR1);

    // The scheduler may now pause us, including immediately at startup.
    if (kill(schedulerPid, SIGUSR2) == -1)
        return 1;

    while (remainingtime > 0)
    {
        sigprocmask(SIG_BLOCK, &usr1Set, &oldSet);
        syncTime();
        sigprocmask(SIG_SETMASK, &oldSet, NULL);
    }

    ipc_send_finish(processId);
    destroyClk(false);
    return 0;
}
