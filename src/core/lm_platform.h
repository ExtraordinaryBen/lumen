#ifndef LM_PLATFORM_H
#define LM_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

/* What the core needs from the machine it runs on, beyond C and POSIX files: src/xbox/platform.c on the console,
 * src/host/platform.c on a PC. */

/* "xbox360" or "host". */
extern const char lm_platform_name[];
/* The path separator: '\\' on the console, '/' on a PC. */
extern const char lm_sep;

/* A line in the log: the title's log on the console, stderr on a PC. */
void lm_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
/* Milliseconds from a fixed point, never going back. */
uint64_t lm_now_ms(void);
/* Starts the .xex or content package at path, ending Lumen; returns only if it can't, with why in error. */
int lm_launch(const char *path, char *error, size_t error_bytes);
/* The console's IPv4 address as text; 0 when it has one. */
int lm_address(char *text, size_t text_bytes);
/* Ends Lumen, back to the system's dashboard. */
void lm_exit(void);

#endif
