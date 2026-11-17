/*
 * logger.h - writes scheduler.log in the format required by the project.
 *
 * How the scheduler uses it:
 *   logger_init("scheduler.log");                                   once, at the start
 *   log_event(t, id, "started", arrival, total, remain, wait);      "started", "resumed" or "stopped"
 *   log_finished(t, id, arrival, total, wait);                      when a process finishes
 *   logger_close();                                                 once, at the end
 */
#ifndef LOGGER_H
#define LOGGER_H

int logger_init(const char *path);
void log_event(int time, int id, const char *state, int arrival, int total, int remain, int wait);
void log_finished(int time, int id, int arrival, int total, int wait);
void logger_close(void);

#endif
