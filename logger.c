/*
 * logger.c - writes scheduler.log.
 *
 * NOTE: this file must NOT include headers.h. headers.h defines a global variable,
 * and defining it in two .c files (scheduler.c and logger.c) is a linker error.
 */
#include <stdio.h>
#include "logger.h"

static FILE *logFile = NULL; /* the open scheduler.log */

/* Open the file and write the header line. Returns 0 on success, -1 on error. */
int logger_init(const char *path)
{
    logFile = fopen(path, "w");
    if (logFile == NULL)
    {
        perror("logger_init");
        return -1;
    }
    fprintf(logFile, "#At time x process y state arr w total z remain y wait k\n");
    return 0;
}

/* One line for started / resumed / stopped. */
void log_event(int time, int id, const char *state, int arrival, int total, int remain, int wait)
{
    if (logFile == NULL)
        return;
    fprintf(logFile, "At time %d process %d %s arr %d total %d remain %d wait %d\n",
            time, id, state, arrival, total, remain, wait);
    fflush(logFile); /* write it now, so nothing is lost if the program is interrupted */
}

/* One line for finished: it is the only state that also prints TA and WTA. */
void log_finished(int time, int id, int arrival, int total, int wait)
{
    if (logFile == NULL)
        return;
    int turnaround = time - arrival;              /* TA  = finish time - arrival time */
    double wta = (double)turnaround / total;      /* WTA = TA / runtime */
    fprintf(logFile, "At time %d process %d finished arr %d total %d remain 0 wait %d TA %d WTA %.2f\n",
            time, id, arrival, total, wait, turnaround, wta);
    fflush(logFile);
}

void logger_close(void)
{
    if (logFile != NULL)
    {
        fclose(logFile);
        logFile = NULL;
    }
}
