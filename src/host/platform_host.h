#ifndef LM_PLATFORM_HOST_H
#define LM_PLATFORM_HOST_H

#include "lm_platform.h"

/* The simulated clock main.c advances, what lm_launch last started, and whether lm_exit ran. */
extern uint64_t host_now_ms;
extern char host_launched[512];
extern int host_exited;
/* A question lm_text_ask is waiting on an answer to, for the runners to answer: by script in lumen_host, typed in
 * lumen_sdl. */
extern int host_text_pending;
extern char host_text_title[128];
extern char host_text_initial[1024];
void host_text_reply(const char *text);
void host_text_cancel(void);
/* Whether lm_system_ui_open says the Guide is showing: lumen_host's guide-open and guide-close steps set it. */
extern int host_system_ui;

#endif
