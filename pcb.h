/*
 * pcb.h - the PCB (process control block) shared by the WHOLE team.
 *
 * scheduler.c (Members 1/2: SJF, RR, clock loop) and hpf.c (Member 3: HPF, resources,
 * priority inheritance, aging) both work on this one structure.
 * Do not change a field without telling the team.
 */
#ifndef PCB_H
#define PCB_H

#include <sys/types.h>
#include "common.h"     // ProcessInfo

typedef enum { READY, RUNNING, BLOCKED, FINISHED } State;   // the process states

typedef struct                  // ONE use of a resource by a process (one line of resources.txt)
{
    int resource;               // index of the resource (see hpf.c, resourceNames[])
    int capture;                // captured when the process's executed time reaches this
    int release;                // released when the process's executed time reaches this
} Usage;

typedef struct                  // the PCB - one per process
{
    ProcessInfo info;           // id, arrival, runtime, priority (from the generator)
    State state;                // READY / RUNNING / BLOCKED / FINISHED
    pid_t pid;                  // pid of the real process (once it has been forked)
    int started;                // 1 after the first dispatch (to log "started" and not "resumed")
    int executed;               // seconds of CPU time received so far (remaining = runtime - executed)
    int readySince;             // second at which it (re)entered the Ready state (used for aging)
    int blockedOn;              // resource index it waits for (-1 if not blocked)
    Usage *usage;               // this process's resource usages, sorted by capture time
    int usageCount;             // how many usages it has
    int nextUsage;              // index of the next usage it has not captured yet
    int heldUsage;              // index of the usage it holds now (-1 if it holds nothing)
} PCB;

#endif
