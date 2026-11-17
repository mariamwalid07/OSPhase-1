/*
 * perf.c - calculates scheduler.perf.
 *
 * Formulas (from the project document):
 *   TA          = finish time - arrival time
 *   WTA         = TA / runtime
 *   waiting     = TA - runtime
 *   CPU util    = (sum of all runtimes) / (finish time of the last process) * 100, FLOORED
 *   Avg WTA     = average of the WTA values, printed with 2 decimals
 *   Avg Waiting = average of the waiting times, FLOORED
 *   Std WTA     = standard deviation of the WTA values (divide by n), 2 decimals
 *
 * NOTE: like logger.c, this file must NOT include headers.h (linker error otherwise).
 * It uses sqrt(), so the program must be compiled with -lm (the Makefile already does).
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "perf.h"

static double *wtaValues = NULL; /* the WTA of every finished process */
static int count = 0;            /* how many processes finished so far */
static int totalRuntime = 0;     /* sum of all runtimes */
static int totalWaiting = 0;     /* sum of all waiting times */
static int lastFinishTime = 0;   /* finish time of the last process */

void perf_init(int numProcesses)
{
    wtaValues = malloc(numProcesses * sizeof(double));
    if (wtaValues == NULL)
    {
        perror("perf_init");
        exit(1);
    }
    count = totalRuntime = totalWaiting = lastFinishTime = 0;
}

void perf_record_finish(int finishTime, int arrival, int runtime)
{
    int turnaround = finishTime - arrival;
    wtaValues[count++] = (double)turnaround / runtime;
    totalRuntime += runtime;
    totalWaiting += turnaround - runtime;
    if (finishTime > lastFinishTime)
        lastFinishTime = finishTime;
}

int perf_write(const char *path)
{
    FILE *file = fopen(path, "w");
    if (file == NULL)
    {
        perror("perf_write");
        return -1;
    }

    int cpuUtilization = 0, avgWaiting = 0;
    double avgWta = 0, stdWta = 0;

    if (count > 0)
    {
        cpuUtilization = 100 * totalRuntime / lastFinishTime; /* integer division = floor */
        avgWaiting = totalWaiting / count;                    /* integer division = floor */

        double sum = 0;
        for (int i = 0; i < count; i++)
            sum += wtaValues[i];
        avgWta = sum / count;

        double sumOfSquares = 0; /* sum of (WTA - average)^2 */
        for (int i = 0; i < count; i++)
            sumOfSquares += (wtaValues[i] - avgWta) * (wtaValues[i] - avgWta);
        stdWta = sqrt(sumOfSquares / count);
    }

    fprintf(file, "CPU utilization = %d%%\n", cpuUtilization);
    fprintf(file, "Avg WTA = %.2f\n", avgWta);
    fprintf(file, "Avg Waiting = %d\n", avgWaiting);
    fprintf(file, "Std WTA = %.2f\n", stdWta);
    fclose(file);
    free(wtaValues);
    wtaValues = NULL;
    return 0;
}
