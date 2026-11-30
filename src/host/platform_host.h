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
/* Where lm_audio_* send sound: lumen_sdl sets these to SDL's; unset, sound goes nowhere, taking the time it would take
 * to play, and to the file $LUMEN_AUDIO_OUT names, as raw 32-bit floats, for the tests. */
extern int (*host_audio_open)(void);
extern void (*host_audio_write)(const float *frames, size_t count);
extern void (*host_audio_close)(void);
/* The PC's disc drive, for music CDs when $LUMEN_CD names no image: lumen_sdl sets it ($LUMEN_CD_DEVICE, or
 * /dev/sr0); NULL in lumen_host, so the tests never see what's in the drive. */
extern const char *host_cd_device;
/* Whether lm_system_ui_open says the Guide is showing: lumen_host's guide-open and guide-close steps set it. */
extern int host_system_ui;

#endif
