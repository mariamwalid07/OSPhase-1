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
static int processExists(int id);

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

    if (p->id <= 0 || p->arrival < 0 ||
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

    if (r->captureTime < 1 ||
        r->releaseTime <= r->captureTime ||
        !processExists(r->processId))
        return 0;

    return 1;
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
        if (processExists(p.id))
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

/* Count valid resource lines before allocating memory. */
static int countResources(const char *path)
{
    FILE *file = fopen(path, "r");

    if (file == NULL)
        return -1;

    char line[LINE_SIZE];
    ResourceInfo r;
    int count = 0;

    while (fgets(line, sizeof(line), file))
    {
        if (isSkippableLine(line))
            continue;

        if (parseResourceLine(line, &r))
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
            fprintf(stderr, "Invalid resource at line %d, skipped.\n", lineNo);
            continue;
        }

        resources[resourceCount++] = r;
    }

    fclose(file);

    return resourceCount;
}
/* Check whether a process ID exists in processes.txt. */
static int processExists(int id)
{
    for (int i = 0; i < processCount; i++)
        if (processes[i].id == id)
            return 1;
    return 0;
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

static pid_t startClock(void)
{
    pid_t pid = fork();
    if (pid == 0)
    {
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
    signal(SIGINT, clearResources);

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
            return 1;
    }

    // 3. Initiate and create the scheduler and clock processes
    //    (the IPC objects are created first, so both children can connect to them).
    if (ipc_create() == -1)
        return 1;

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

    // 4. Use this function after creating the clock process to initialize clock
    initClk();

    // 5. The process data structure (processes[] / resources[]) was filled in step 1.
    /* Send all resource information first. */
    for (int i = 0; i < resourceCount; i++)
    {
        if (ipc_send_resource(&resources[i]) == -1)
            clearResources(0);
    }

    // 6. Send the information to the scheduler at the appropriate time (generation main loop).
    int sent = 0;

    while (sent < processCount)
    {
        int now = getClk();

        while (sent < processCount && processes[sent].arrival <= now)
        {
            if (ipc_send_process(&processes[sent]) == -1)
                clearResources(0);

            printf("[generator] time %d: process %d sent\n",
                   now, processes[sent].id);

            sent++;
        }

        /* Semaphore up(): tell the scheduler that second `now` is completely handled. */
        ipc_announce_time(now);

        if (sent < processCount)
            usleep(1000);
    }

    /* Wait until the scheduler has finished all processes. Keep announcing every new
       second meanwhile, so the scheduler never blocks on the semaphore. */
    while (waitpid(schedulerPid, NULL, WNOHANG) == 0)
    {
        ipc_announce_time(getClk());
        usleep(1000);
    }

    // 7. Clear IPC resources and the clock resources (destroyClk(true) stops the whole simulation).
    ipc_destroy();
    free(processes);
    free(resources);
    processes = NULL; /* so clearResources() (triggered by destroyClk) never frees twice */
    resources = NULL;
    destroyClk(true);

    return 0;
}

/* Clears all resources in case of interruption (Ctrl+C) and when destroyClk(true) ends the simulation.
   No free() here: it is not safe inside a signal handler, and exit() releases the memory anyway. */
void clearResources(int signum)
{
    (void)signum;

    if (schedulerPid > 0)
        kill(schedulerPid, SIGINT);

    if (clockPid > 0)
        kill(clockPid, SIGINT);

    ipc_destroy();

    exit(0);
}
