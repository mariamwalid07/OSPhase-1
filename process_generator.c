#include "headers.h"
#include "common.h"
#include "ipc.h"
#include <string.h>
#include <ctype.h>

#define LINE_SIZE 256

static pid_t clockPid = -1;
static pid_t schedulerPid = -1;
static ProcessInfo *processes = NULL;
static int processCount = 0;
static ResourceInfo *resources = NULL;
static int resourceCount = 0;

void clearResources(int);
static const ProcessInfo *findProcess(int id);

/* Blank lines and lines starting with '#' are ignored. */
static int isSkippableLine(const char *line)
{
    while (isspace((unsigned char)*line))
        line++;
    return *line == '\0' || *line == '#';
}

static int compareProcesses(const void *a, const void *b)
{
    const ProcessInfo *p = a, *q = b;
    if (p->arrival != q->arrival)
        return p->arrival - q->arrival;
    return p->id - q->id; /* same arrival -> smaller ID first */
}

/* Read the process information from one line. */
static int parseProcessLine(char *line, ProcessInfo *p)
{
    if (sscanf(line, "%d %d %d %d",
               &p->id, &p->arrival, &p->runtime, &p->priority) != 4)
        return 0;

    if (p->id <= 0 || p->arrival < 1 ||
        p->runtime <= 0 || p->priority < 0 || p->priority > 10)
        return 0;

    return 1;
}

/* Read the resource information from one line. */
static int parseResourceLine(char *line, ResourceInfo *r)
{
    if (sscanf(line, "%d %15s %d %d",
               &r->processId, r->name,
               &r->captureTime, &r->releaseTime) != 4)
        return 0;

    const ProcessInfo *p = findProcess(r->processId);
    if (p == NULL)
        return 0;

    // Resource times are measured in the process's own executed CPU time.
    if (r->captureTime < 1 ||
        r->releaseTime <= r->captureTime ||
        r->releaseTime > p->runtime)
        return 0;

    return 1;
}

/* Check against every previously accepted interval for the same process.
   Adjacent intervals are allowed: release at t, then capture at t. */
static int hasOverlappingResource(const ResourceInfo *r)
{
    for (int i = 0; i < resourceCount; i++)
    {
        const ResourceInfo *other = &resources[i];

        if (other->processId == r->processId &&
            r->captureTime < other->releaseTime &&
            other->captureTime < r->releaseTime)
            return 1;
    }
    return 0;
}

/* Count valid processes before allocating memory. */
static int countProcesses(const char *path)
{
    FILE *file = fopen(path, "r");

    if (file == NULL)
        return -1;

    char line[LINE_SIZE];
    ProcessInfo p;
    int count = 0;

    while (fgets(line, sizeof(line), file))
    {
        if (isSkippableLine(line))
            continue;

        if (parseProcessLine(line, &p))
            count++;
    }

    fclose(file);
    return count;
}

/* Read all valid processes into an allocated array. */
static int readProcesses(const char *path)
{
    int count = countProcesses(path);

    if (count < 0)
    {
        fprintf(stderr, "Cannot open %s\n", path);
        return -1;
    }

    if (count == 0)
    {
        fprintf(stderr, "No valid processes found.\n");
        return 0;
    }

    processes = malloc(count * sizeof(ProcessInfo));

    if (processes == NULL)
    {
        perror("malloc");
        return -1;
    }

    FILE *file = fopen(path, "r");

    if (file == NULL)
    {
        perror("fopen");
        free(processes);
        processes = NULL;
        return -1;
    }

    char line[LINE_SIZE];
    int lineNo = 0;

    while (fgets(line, sizeof(line), file))
    {
        lineNo++;

        if (isSkippableLine(line))
            continue;

        ProcessInfo p;

        if (!parseProcessLine(line, &p))
        {
            fprintf(stderr, "Invalid process at line %d, skipped.\n", lineNo);
            continue;
        }

        /* Ignore duplicate process IDs. */
        if (findProcess(p.id) != NULL)
        {
            fprintf(stderr, "Duplicate process ID at line %d, skipped.\n", lineNo);
            continue;
        }

        processes[processCount++] = p;
    }

    fclose(file);

    qsort(processes, processCount, sizeof(ProcessInfo), compareProcesses);

    return processCount;
}

/* Count all non-comment resource lines before allocating memory.
   Validate them in readResources(), including files with only invalid lines. */
static int countResources(const char *path)
{
    FILE *file = fopen(path, "r");

    if (file == NULL)
        return -1;

    char line[LINE_SIZE];
    int count = 0;

    while (fgets(line, sizeof(line), file))
    {
        if (!isSkippableLine(line))
            count++;
    }

    fclose(file);
    return count;
}

/* Read resource information into an allocated array. */
static int readResources(const char *path)
{
    int count = countResources(path);

    if (count < 0)
    {
        fprintf(stderr, "Warning: cannot open %s. Running with no resources.\n", path);
        return 0;
    }

    if (count == 0)
        return 0;

    resources = malloc(count * sizeof(ResourceInfo));

    if (resources == NULL)
    {
        perror("malloc");
        return -1;
    }

    FILE *file = fopen(path, "r");

    if (file == NULL)
    {
        perror("fopen");
        free(resources);
        resources = NULL;
        return -1;
    }

    char line[LINE_SIZE];
    int lineNo = 0;

    while (fgets(line, sizeof(line), file))
    {
        lineNo++;

        if (isSkippableLine(line))
            continue;

        ResourceInfo r;

        if (!parseResourceLine(line, &r))
        {
            fprintf(stderr, "Invalid resource at line %d: expected an existing process and "
                    "1 <= capture < release <= runtime.\n", lineNo);
            goto invalid_resource_file;
        }

        if (hasOverlappingResource(&r))
        {
            fprintf(stderr, "Overlapping resource intervals for process %d at line %d.\n",
                    r.processId, lineNo);
            goto invalid_resource_file;
        }

        resources[resourceCount++] = r;
    }

    fclose(file);

    return resourceCount;

invalid_resource_file:
    // Reject the invalid resource file instead of silently changing the workload.
    fclose(file);
    free(resources);
    resources = NULL;
    resourceCount = 0;
    return -1;
}

/* Find a process by ID so resource validation can also inspect its runtime. */
static const ProcessInfo *findProcess(int id)
{
    for (int i = 0; i < processCount; i++)
        if (processes[i].id == id)
            return &processes[i];
    return NULL;
}

/* Keeps asking until the user types an integer in [min, max]. Empty line = default (if any). */
static int promptInt(const char *prompt, int min, int max, int hasDefault, int defaultValue)
{
    char line[LINE_SIZE];
    while (1)
    {
        printf("%s", prompt);
        fflush(stdout);
        if (!fgets(line, sizeof line, stdin))
        {
            fprintf(stderr, "\nInput closed, exiting.\n");
            exit(1);
        }
        char *start = line;
        while (isspace((unsigned char)*start) && *start != '\n')
            start++;
        if (*start == '\n' || *start == '\0')
        {
            if (hasDefault)
                return defaultValue;
            printf("Please type a number.\n");
            continue;
        }
        char *end;
        long value = strtol(start, &end, 10);
        while (isspace((unsigned char)*end))
            end++;
        if (*end != '\0' || value < min || value > max)
        {
            printf("Please enter a whole number between %d and %d.\n", min, max);
            continue;
        }
        return (int)value;
    }
}

/* The generator blocks SIGINT during IPC setup and fork/PID registration.
   Children must not execute the generator's inherited cleanup handler. */
static void resetChildInterrupt(void)
{
    signal(SIGINT, SIG_DFL);
    sigset_t interruptSet;
    sigemptyset(&interruptSet);
    sigaddset(&interruptSet, SIGINT);
    sigprocmask(SIG_UNBLOCK, &interruptSet, NULL);
}

static pid_t startClock(void)
{
    pid_t pid = fork();
    if (pid == 0)
    {
        resetChildInterrupt();
        execl("./clk.out", "clk.out", (char *)NULL);
        perror("execl clk.out");
        _exit(1);
    }
    return pid;
}


static pid_t startScheduler(int algorithm, int quantum, int contextSwitch, int numProcesses, int numResources)
{
    pid_t pid = fork();
    if (pid == 0)
    {
        resetChildInterrupt();
        char args[5][16];
        snprintf(args[0], sizeof args[0], "%d", algorithm);
        snprintf(args[1], sizeof args[1], "%d", quantum);
        snprintf(args[2], sizeof args[2], "%d", contextSwitch);
        snprintf(args[3], sizeof args[3], "%d", numProcesses);
        snprintf(args[4], sizeof args[4], "%d", numResources);
        execl("./scheduler.out", "scheduler.out", args[0], args[1], args[2], args[3], args[4], (char *)NULL);
        perror("execl scheduler.out");
        _exit(1);
    }
    return pid;
}


int main(int argc, char * argv[])
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = clearResources;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGINT, &sa, NULL) == -1)
    {
        perror("generator sigaction");
        return 1;
    }

    const char *processesFile = (argc > 1) ? argv[1] : "processes.txt";
    const char *resourcesFile = (argc > 2) ? argv[2] : "resources.txt";

    // 1. Read the input files.
    if (readProcesses(processesFile) < 0)
        return 1;
    if (processCount == 0)
    {
        fprintf(stderr, "Error: no valid processes found in %s.\n", processesFile);
        return 1;
    }

    // 2. Ask the user for the chosen scheduling algorithm and its parameters, if there are any.
    printf("Scheduling algorithms:\n");
    printf("1) Shortest Job First (SJF)\n");
    printf("2) Round Robin (RR)\n");
    printf("3) Preemptive Highest Priority First (HPF)\n");
    printf("4) HPF with priority aging and demotion (bonus)\n");

    int algorithm = promptInt("Choose an algorithm [1-4]: ", 1, 4, 0, 0);

    int quantum = 0;
    int contextSwitch = 1;

    if (algorithm == ALGO_RR)
    {
        quantum = promptInt("Time quantum: ", 1, 1000000, 0, 0);

        contextSwitch = promptInt(
            "Context-switch time (Enter for default 1): ",
            0, 1000000, 1, 1);
    }

    if (algorithm == ALGO_HPF || algorithm == ALGO_HPF_AGING)
    {
        if (readResources(resourcesFile) < 0)
        {
            free(processes);
            processes = NULL;
            return 1;
        }
    }

    // 3. Initiate and create the scheduler and clock processes
    //    (the IPC objects are created first, so both children can connect to them).
    // Protect IPC creation and both fork/PID assignments against Ctrl+C.
    sigset_t interruptSet, oldSet;
    sigemptyset(&interruptSet);
    sigaddset(&interruptSet, SIGINT);
    sigprocmask(SIG_BLOCK, &interruptSet, &oldSet);

    if (ipc_create() == -1)
        clearResources(0);

    clockPid = startClock();

    if (clockPid < 0)
    {
        perror("fork clock");
        clearResources(0);
    }

    schedulerPid = startScheduler(
        algorithm, quantum, contextSwitch,
        processCount, resourceCount);

    if (schedulerPid < 0)
    {
        perror("fork scheduler");
        clearResources(0);
    }

    sigprocmask(SIG_SETMASK, &oldSet, NULL);

    // 4. Use this function after creating the clock process to initialize clock
    initClk();

    // 5. The process data structure (processes[] / resources[]) was filled in step 1.
    /* Send all resource information first. */
    for (int i = 0; i < resourceCount; i++)
    {
        if (ipc_send_resource(&resources[i]) == -1)
            clearResources(0);
    }

    // 6. Send the information to the scheduler at the appropriate time.
    // Each batch ends with a marker (ID 0, reserved for IPC control).
    // Wait for the scheduler's acknowledgment before sending the next batch.
    int sent = 0;
    int t = 1;

    while (sent < processCount)
    {
        // Send each simulation second separately, even if the clock advances early.
        while (getClk() < t)
            usleep(1000);

        while (sent < processCount && processes[sent].arrival == t)
        {
            if (ipc_send_process(&processes[sent]) == -1)
                clearResources(0);

            printf("[generator] time %d: process %d sent\n",
                   t, processes[sent].id);
            sent++;
        }

        // Send a marker even for an empty batch, including seconds before the first arrival.
        ProcessInfo endMarker = {0, t, 0, 0};
        if (ipc_send_process(&endMarker) == -1)
            clearResources(0);

        // Semaphore down(): wait until the scheduler has handled this batch.
        if (ipc_sem_op(-1) == -1)
            clearResources(0);

        t++;
    }

    // The scheduler knows the total process count, so it needs no further batches.
    // Wait for it to finish naturally.
    pid_t result;
    int schedulerStatus;
    do
    {
        result = waitpid(schedulerPid, &schedulerStatus, 0);
    }
    while (result == -1 && errno == EINTR);

    if (result == -1)
    {
        perror("waitpid scheduler");
        clearResources(0);
    }
    schedulerPid = -1;                           // scheduler has already been reaped

    // 7. Normal shutdown: the scheduler has reaped its own children.
    // Stop only our clock rather than sending a signal to the entire process group.
    sigprocmask(SIG_BLOCK, &interruptSet, NULL);
    destroyClk(false);
    ipc_destroy();
    free(processes);
    free(resources);
    processes = NULL;
    resources = NULL;

    if (clockPid > 0)
    {
        kill(clockPid, SIGINT);
        while (waitpid(clockPid, NULL, 0) == -1 && errno == EINTR)
        {
        }
        clockPid = -1;
    }

    return WIFEXITED(schedulerStatus) && WEXITSTATUS(schedulerStatus) == 0
           ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* Signal only a child still owned by this generator, then reap it. */
static void stopAndReap(pid_t pid)
{
    if (pid <= 0)
        return;

    pid_t result;
    do
    {
        result = waitpid(pid, NULL, WNOHANG);
    }
    while (result == -1 && errno == EINTR);

    if (result == 0)
    {
        kill(pid, SIGINT);
        while (waitpid(pid, NULL, 0) == -1 && errno == EINTR)
        {
        }
    }
}

/* Interrupted simulation: scheduler kills/reaps remaining simulated processes;
   generator waits for scheduler and clock, then removes the queue and semaphore.
   Avoid stdio/free in the signal handler. _exit releases process-local memory. */
void clearResources(int signum)
{
    sigset_t interruptSet;
    sigemptyset(&interruptSet);
    sigaddset(&interruptSet, SIGINT);
    sigprocmask(SIG_BLOCK, &interruptSet, NULL);

    stopAndReap(schedulerPid);
    stopAndReap(clockPid);
    ipc_destroy();
    _exit(signum == SIGINT ? 130 : EXIT_FAILURE);
}
