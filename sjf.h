
/* Member 2: Shortest Job First */

#ifndef SJF_H
#define SJF_H

#include "pcb.h"

// Compare processes by runtime, arrival time and ID.
int sjf_is_better(const PCB *a, const PCB *b);

#endif
