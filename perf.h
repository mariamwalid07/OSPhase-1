/*
 * perf.h - collects statistics and writes scheduler.perf.
 *
 * How the scheduler uses it:
 *   perf_init(numProcesses);                           once, at the start
 *   perf_record_finish(finishTime, arrival, runtime);  every time a process finishes
 *   perf_write("scheduler.perf");                      once, after the last process finished
 */
#ifndef PERF_H
#define PERF_H

void perf_init(int numProcesses);
void perf_record_finish(int finishTime, int arrival, int runtime);
int perf_write(const char *path);

#endif
