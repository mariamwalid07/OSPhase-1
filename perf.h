/*
 * perf.h - collects statistics and writes scheduler.perf.
 */
#ifndef PERF_H
#define PERF_H

void perf_init(int numProcesses);
void perf_record_finish(int finishTime, int arrival, int runtime);
int perf_write(const char *path);

#endif
