#ifndef LM_PLATFORM_HOST_H
#define LM_PLATFORM_HOST_H

#include "lm_platform.h"

/* The simulated clock main.c advances, what lm_launch last started, and whether lm_exit ran. */
extern uint64_t host_now_ms;
extern char host_launched[512];
extern int host_exited;

#endif
