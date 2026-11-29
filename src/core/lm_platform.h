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

/* The drives to offer, as their roots: "hdd:\\", the USB drives and the DVD on the console; "/" on a PC. Those not
 * plugged in are offered too: callers check. */
extern const char *const lm_drives[];
extern const size_t lm_drive_count;
/* The system's kernel version, as text. */
void lm_kernel_version(char *text, size_t text_bytes);
/* The memory free for Lumen, and the machine's; 0 when known. */
int lm_memory(uint64_t *free_bytes, uint64_t *total_bytes);
/* Whether the Guide, or a dialog of XAM's, is showing over Lumen; called once a frame. Lumen mustn't end by itself
 * then: XAM waits for a frame that never comes, and the console hangs (xsdk docs/HARDWARE.md, "The Guide, milestone
 * 37"). Always 0 on a PC. */
int lm_system_ui_open(void);
/* The disc drive's root, "dvd:\\" on the console; on a PC, the folder $LUMEN_DISC names, or NULL for none. */
const char *lm_disc_root(void);
/* Native plugins (include/lumen_native.h): a shared library on a PC, a system DLL on the console. lm_native_suffix is
 * what their files end in. lm_native_open loads one, NULL with why in error; lm_native_entry finds its
 * lumen_native_get, NULL with why; lm_native_close unloads it. */
extern const char lm_native_suffix[];
void *lm_native_open(const char *path, char *error, size_t error_bytes);
void *lm_native_entry(void *module, char *error, size_t error_bytes);
void lm_native_close(void *module);
/* Asks for a line of text, up to max_bytes of UTF-8: the on-screen keyboard on the console. One question at a time;
 * 0 when asked. lm_text_answer then gives 0 while it's being typed, 1 with the text, and -1 when it was cancelled. */
int lm_text_ask(const char *title, const char *initial, size_t max_bytes);
int lm_text_answer(char *text, size_t text_bytes);
/* Temperatures in degrees Celsius: the CPU, the GPU, the memory and the board; 0 when read, -1 when this platform
 * can't yet. */
int lm_temperatures(float celsius[4]);

#endif
