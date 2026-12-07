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
/* Starts the .xex at path, ending Lumen; returns only if it can't, with why in error. */
int lm_launch(const char *path, char *error, size_t error_bytes);
/* Starts what the content package at path holds, inside its file at its root ("default.xex", or an original Xbox
 * game's "default.xbe"), as the system's dashboard starts Games on Demand, arcade and original Xbox games, ending
 * Lumen; returns only if it can't, with why in error. */
int lm_launch_package(const char *path, const char *inside, char *error, size_t error_bytes);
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
/* Sound out, for the music player (lm_player.c), from its thread: stereo at 48 kHz, interleaved floats from -1 to 1.
 * lm_audio_open readies it, 0 when it's there; lm_audio_write queues frames, waiting while the queue is full, so it
 * returns about as fast as they play; lm_audio_close stops it. The console's speakers, a PC's through SDL in lumen_sdl,
 * and nowhere in lumen_host, which keeps the time they'd take. */
enum { LM_AUDIO_RATE = 48000 };
int lm_audio_open(void);
void lm_audio_write(const float *frames, size_t count);
void lm_audio_close(void);
/* CDs in the disc drive. A sector of CD audio is 2352 bytes, 1/75 s of 44.1 kHz 16-bit stereo, little-endian;
 * sectors are counted from the disc's start. lm_cd_read_toc reads the disc's table of contents, 0 when there's a CD
 * to read; lm_cd_read reads count sectors from sector into out, 0 when it could. Either may take a while, so they're
 * called from threads of their own: the disc's watcher and the music player's. The console's drive through the
 * kernel's CD-ROM requests; on a PC, the image in the folder $LUMEN_CD names (tests/run_host.sh, "Music CDs"), or in
 * lumen_sdl the PC's drive. lm_cd.h makes the music tracks and the disc's MusicBrainz ID of it. */
enum { LM_CD_SECTOR = 2352, LM_CD_MAX_TRACKS = 99, LM_CD_FRAMES_PER_SECTOR = LM_CD_SECTOR / 4 };
typedef struct lm_cd_toc {
	/* The first and last tracks' numbers, and the sector after the last track: the lead-out. */
	uint8_t first;
	uint8_t last;
	uint32_t leadout;
	int count;
	struct {
		uint8_t number;
		/* A data track, not music. */
		uint8_t data;
		uint32_t start;
	} tracks[LM_CD_MAX_TRACKS];
} lm_cd_toc;
int lm_cd_read_toc(lm_cd_toc *toc);
int lm_cd_read(uint32_t sector, uint32_t count, void *out);
/* Temperatures in degrees Celsius: the CPU, the GPU, the memory and the board; 0 when read, -1 when this platform
 * can't yet. */
int lm_temperatures(float celsius[4]);

#endif
