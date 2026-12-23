/* lm_platform.h on the console, and the controllers, for Lumen (main.cpp). */
#include <arpa/inet.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "xsdk/audio.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/net.h"
#include "xsdk/system.h"
#include "xsdk/xam.h"

#include "lm_app.h"
#include "lm_clock.h"
#include "xbox_platform.h"

enum {
	STICK_DEADZONE = 16000,
	CONTROLLERS = 4,
};

/* lm_platform.h */

const char lm_platform_name[] = "xbox360";
const char lm_sep = '\\';
const char *const lm_drives[] = { "hdd:\\", "usb0:\\", "usb1:\\", "usb2:\\", "dvd:\\" };
const size_t lm_drive_count = sizeof lm_drives / sizeof lm_drives[0];

void lm_log(const char *format, ...)
{
	char line[1024];
	va_list args;
	va_start(args, format);
	vsnprintf(line, sizeof line, format, args);
	va_end(args);
	xsdk_log_write("%s", line);
}

void lm_thread_background(void)
{
}

uint64_t lm_now_ms(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000;
}

int lm_launch(const char *path, char *error, size_t error_bytes)
{
	xsdk_launch(path, NULL, 0);
	/* Back here only when it couldn't start. */
	snprintf(error, error_bytes, "%s", strerror(errno));
	lm_log("launch: %s failed: %s", path, error);
	return -1;
}

/* The kernel's path for one of Lumen's ("hdd:\\Content\\..." is "\\Device\\Harddisk0\\Partition1\\Content\\..."),
 * which XAM's loader takes after Lumen's drives have gone with it. 0 on success. */
static int device_path(const char *path, char *out, size_t out_bytes)
{
	static const struct {
		const char *drive;
		const char *device;
	} drives[] = {
		{ "hdd:\\", "\\Device\\Harddisk0\\Partition1\\" }, { "usb0:\\", "\\Device\\Mass0\\" },
		{ "usb1:\\", "\\Device\\Mass1\\" }, { "usb2:\\", "\\Device\\Mass2\\" }, { "dvd:\\", "\\Device\\Cdrom0\\" },
	};
	if (path[0] == '\\')
		return snprintf(out, out_bytes, "%s", path) < (int)out_bytes ? 0 : -1;
	for (size_t i = 0; i < sizeof drives / sizeof drives[0]; i++) {
		const size_t length = strlen(drives[i].drive);
		if (strncasecmp(path, drives[i].drive, length) == 0)
			return snprintf(out, out_bytes, "%s%s", drives[i].device, path + length) < (int)out_bytes ? 0 : -1;
	}
	/* game:\ is the folder lumen.xex was started from. */
	const char *const image = ExLoadedImageName ? ExLoadedImageName : "";
	const char *const name = strrchr(image, '\\');
	if (strncasecmp(path, "game:\\", 6) == 0 && name)
		return snprintf(out, out_bytes, "%.*s%s", (int)(name - image + 1), image, path + 6) < (int)out_bytes ? 0 : -1;
	return -1;
}

/* XamContentLaunchImageFromFileInternal: what the dashboard starts a content package with, the package by its kernel
 * path and the file inside it to start. Not among xsdk's imports, so found in xam.xex by its ordinal, which
 * Xenia's table of XAM's exports gives (xenia:src/xenia/kernel/xam/xam_table.inc). */
typedef uint32_t (*launch_from_package)(const char *package, const char *inside);
enum { XAM_CONTENT_LAUNCH_IMAGE_FROM_FILE_INTERNAL = 0x257 };

int lm_launch_package(const char *path, const char *inside, char *error, size_t error_bytes)
{
	char device[LM_PATH_BYTES];
	if (device_path(path, device, sizeof device) != 0) {
		snprintf(error, error_bytes, "its drive isn't one the system knows");
		lm_log("launch: %s: no kernel path for it", path);
		return -1;
	}
	HANDLE xam = 0;
	void *address = NULL;
	if (XexGetModuleHandle("xam.xex", &xam) != 0 || xam == 0 ||
		!NT_SUCCESS(XexGetProcedureAddress(xam, XAM_CONTENT_LAUNCH_IMAGE_FROM_FILE_INTERNAL, &address)) || address == NULL) {
		snprintf(error, error_bytes, "this system can't start packages");
		lm_log("launch: xam.xex has no export 0x%X", (unsigned)XAM_CONTENT_LAUNCH_IMAGE_FROM_FILE_INTERNAL);
		return -1;
	}
	/* The log is written line by line, so these lines are kept whatever happens next. */
	lm_log("launch: package %s, its %s", device, inside);
	const uint32_t result = ((launch_from_package)address)(device, inside);
	/* Back here only when it couldn't start. */
	snprintf(error, error_bytes, "the system refused it (%08X)", (unsigned)result);
	lm_log("launch: %s refused: %08X", device, (unsigned)result);
	return -1;
}

int lm_address(char *text, size_t text_bytes)
{
	struct in_addr address;
	if (xsdk_net_address(&address) != 0 || address.s_addr == 0)
		return -1;
	return inet_ntop(AF_INET, &address, text, (socklen_t)text_bytes) ? 0 : -1;
}

void lm_exit(void)
{
	exit(0);
}

void lm_kernel_version(char *text, size_t text_bytes)
{
	snprintf(text, text_bytes, "%u.%u.%u.%u", (unsigned)XboxKrnlVersion->major, (unsigned)XboxKrnlVersion->minor,
		(unsigned)XboxKrnlVersion->build, (unsigned)XboxKrnlVersion->qfe);
}

/* The pages free for the title, of the console's physical memory, 4 KB each. */
int lm_memory(uint64_t *free_bytes, uint64_t *total_bytes)
{
	MM_QUERY_STATISTICS_RESULT mm = { 0 };
	mm.size = sizeof mm;
	if (!NT_SUCCESS(MmQueryStatistics(&mm)))
		return -1;
	*free_bytes = (uint64_t)mm.title.available_pages * 4096;
	*total_bytes = (uint64_t)mm.total_physical_pages * 4096;
	return 0;
}

/* The console's clock and settings. Only the time is set, for now (docs/ROADMAP.md, "The kernel, for plugins"). */
static int not_yet(char *error, size_t error_bytes)
{
	snprintf(error, error_bytes, "not on the Xbox 360 yet");
	return -1;
}

/* What xsdk doesn't import of the kernel, found by its ordinal, which Xenia's table of the kernel's exports gives
 * (xenia:src/xenia/kernel/xboxkrnl/xboxkrnl_table.inc). NtSetSystemTime takes the time in 100 ns since 1601, as the
 * original Xbox's does, and gives the time it was when asked for it. HalSendSMCMessage takes 16 bytes, and 16 to answer
 * in, or NULL for a message without an answer. */
typedef NTSTATUS (*set_system_time)(const uint64_t *time, uint64_t *previous);
typedef void (*send_smc_message)(const uint8_t *message, uint8_t *answer);
enum { HAL_SEND_SMC_MESSAGE = 0x29, NT_SET_SYSTEM_TIME = 0xF9 };

static void *kernel_export(uint32_t ordinal)
{
	HANDLE kernel = 0;
	void *address = NULL;
	if (XexGetModuleHandle("xboxkrnl.exe", &kernel) != 0 || kernel == 0 ||
		!NT_SUCCESS(XexGetProcedureAddress(kernel, ordinal, &address)) || address == NULL) {
		lm_log("clock: xboxkrnl.exe has no export 0x%X", (unsigned)ordinal);
		return NULL;
	}
	return address;
}

/* The clock chip's time. NtSetSystemTime sets only the kernel's, which the console forgets as it's turned off; the
 * system management controller has the one kept, in milliseconds since 2001-11-15, the lowest of five bytes first, up
 * to 2036 (free60.org, "SMC_Command_0x04" and "SMC_Command_0x85"). Of everything the controller does (the fans, the
 * power), only these two messages are ever sent. */
enum { SMC_BYTES = 16, SMC_GET_CLOCK = 0x04, SMC_SET_CLOCK = 0x85, SMC_CLOCK_BYTES = 5 };
static const int64_t SMC_EPOCH_MS = 1005782400000ll;

static int smc_clock_get(uint8_t answer[SMC_BYTES], int64_t *unix_ms)
{
	static send_smc_message send;
	if (send == NULL)
		send = (send_smc_message)kernel_export(HAL_SEND_SMC_MESSAGE);
	if (send == NULL)
		return -1;
	uint8_t message[SMC_BYTES] __attribute__((aligned(16))) = { SMC_GET_CLOCK };
	uint8_t got[SMC_BYTES] __attribute__((aligned(16))) = { 0 };
	send(message, got);
	if (got[0] != SMC_GET_CLOCK)
		return -1;
	memcpy(answer, got, SMC_BYTES);
	int64_t ms = 0;
	for (int i = SMC_CLOCK_BYTES; i >= 1; i--)
		ms = ms << 8 | got[i];
	*unix_ms = SMC_EPOCH_MS + ms;
	return 0;
}

static void smc_clock_log(const char *when)
{
	uint8_t a[SMC_BYTES];
	int64_t ms;
	if (smc_clock_get(a, &ms) != 0)
		lm_log("clock: the clock chip %s: no answer", when);
	else
		lm_log("clock: the clock chip %s: %lld ms from the kernel's (%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x)",
			when, (long long)(ms - lm_time_ms()), a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9]);
}

/* Sets it: its own answer sent back with only the time in it changed, as what the other bytes mean isn't known. */
static int smc_clock_set(int64_t unix_ms)
{
	uint8_t message[SMC_BYTES] __attribute__((aligned(16)));
	uint8_t after[SMC_BYTES];
	int64_t was, now;
	int64_t ms = unix_ms - SMC_EPOCH_MS;
	if (ms < 0 || ms >> (8 * SMC_CLOCK_BYTES) != 0 || smc_clock_get(message, &was) != 0)
		return -1;
	message[0] = SMC_SET_CLOCK;
	for (int i = 1; i <= SMC_CLOCK_BYTES; i++, ms >>= 8)
		message[i] = (uint8_t)ms;
	((send_smc_message)kernel_export(HAL_SEND_SMC_MESSAGE))(message, NULL);
	return smc_clock_get(after, &now) == 0 && now - unix_ms > -2000 && now - unix_ms < 2000 ? 0 : -1;
}

static set_system_time time_setter(void)
{
	static set_system_time setter;
	static int looked;
	if (!looked) {
		looked = 1;
		setter = (set_system_time)kernel_export(NT_SET_SYSTEM_TIME);
		smc_clock_log("at start");
	}
	return setter;
}

int lm_clock_can_set(void) { return time_setter() != NULL; }
int lm_time_zone_can_set(void) { return 0; }

int lm_time_set(int64_t unix_ms, char *error, size_t error_bytes)
{
	const set_system_time setter = time_setter();
	if (setter == NULL)
		return not_yet(error, error_bytes);
	const uint64_t time = (uint64_t)unix_ms * 10000 + 116444736000000000ull;
	uint64_t previous = 0;
	const NTSTATUS status = setter(&time, &previous);
	const int64_t off = lm_time_ms() - unix_ms;
	lm_log("clock: NtSetSystemTime gave %08X; the clock is %lld ms from what was asked", (unsigned)status, (long long)off);
	if (NT_SUCCESS(status) && off > -2000 && off < 2000) {
		/* The kernel's is right either way; without the chip's, only until the console is turned off. */
		if (smc_clock_set(lm_time_ms()) != 0)
			lm_log("clock: the clock chip didn't take the time, so it's kept only until the console is turned off");
		smc_clock_log("now");
		return 0;
	}
	snprintf(error, error_bytes, "the console didn't take the time (%08X)", (unsigned)status);
	return -1;
}

int lm_time_zone_set(const lm_time_zone *zone, char *error, size_t error_bytes)
{
	(void)zone;
	return not_yet(error, error_bytes);
}
int lm_tray_move(int open, char *error, size_t error_bytes) { (void)open; return not_yet(error, error_bytes); }
int lm_power_off(char *error, size_t error_bytes) { return not_yet(error, error_bytes); }
int lm_restart(char *error, size_t error_bytes) { return not_yet(error, error_bytes); }
const char *lm_tray(void) { return NULL; }
const char *lm_region(void) { return NULL; }

const char *lm_language(void)
{
	/* 10 isn't used. */
	static const char *const names[] = { NULL, "en", "ja", "de", "fr", "es", "it", "ko", "zh", "pt", NULL, "pl", "ru" };
	uint8_t language = 0;
	uint16_t bytes = 0;
	if (!NT_SUCCESS(ExGetXConfigSetting(XCONFIG_USER_CATEGORY, XCONFIG_USER_LANGUAGE, &language, sizeof language, &bytes)) ||
		language >= sizeof names / sizeof names[0])
		return NULL;
	return names[language];
}

int64_t lm_time_ms(void)
{
	struct timespec now;
	clock_gettime(CLOCK_REALTIME, &now);
	return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static lm_zone_rule rule_of(const SYSTEMTIME *date)
{
	const lm_zone_rule rule = { (uint8_t)date->month, (uint8_t)date->day, (uint8_t)date->day_of_week,
		(uint8_t)date->hour };
	return rule;
}

int lm_time_zone_get(lm_time_zone *zone)
{
	TIME_ZONE_INFORMATION info = { 0 };
	memset(zone, 0, sizeof *zone);
	if (GetTimeZoneInformation(&info) == 0xFFFFFFFFu)
		return -1;
	zone->offset = -(info.bias + info.standard_bias);
	zone->summer_shift = info.standard_bias - info.daylight_bias;
	for (int i = 0; i < 4; i++) {
		zone->name[i] = (char)info.standard_name[i];
		zone->summer_name[i] = (char)info.daylight_name[i];
	}
	if (zone->name[0] == '\0')
		strcpy(zone->name, "UTC");
	zone->summer_starts = rule_of(&info.daylight_date);
	zone->summer_ends = rule_of(&info.standard_date);
	/* XAM gives no dates when summer time is turned off, which can't be told here from a zone without it. */
	zone->summer_on = zone->summer_starts.month != 0;
	zone->now = lm_zone_offset_at(zone, lm_time_ms() / 1000);
	return 0;
}

/* The SMC has them, through HalSendSMCMessage, which xsdk doesn't import yet. */
int lm_temperatures(float celsius[4])
{
	(void)celsius;
	return -1;
}

/* Sound through xsdk's audio: frames of 256 samples of each of six channels, one channel after another; the music's
 * left and right go to the front left and right, the rest silent. A frame fills from the writes, and is queued once
 * full. */
static float *audio_frame;
static size_t audio_filled;
static int audio_ready;

int lm_audio_open(void)
{
	if (audio_ready)
		return 0;
	const NTSTATUS status = xsdk_audio_open(0);
	if (status < 0) {
		lm_log("audio: xsdk_audio_open failed, %08X", (unsigned)status);
		return -1;
	}
	audio_ready = 1;
	audio_frame = NULL;
	audio_filled = 0;
	return 0;
}

void lm_audio_write(const float *frames, size_t count)
{
	if (!audio_ready)
		return;
	while (count > 0) {
		if (audio_frame == NULL) {
			const NTSTATUS status = xsdk_audio_next_frame(1000, &audio_frame);
			if (status < 0) {
				audio_frame = NULL;
				return;
			}
			memset(audio_frame, 0, sizeof(float) * XSDK_AUDIO_FRAME_FLOATS);
			audio_filled = 0;
		}
		size_t n = XSDK_AUDIO_FRAME_SAMPLES - audio_filled;
		if (n > count)
			n = count;
		float *left = audio_frame + XSDK_AUDIO_FRONT_LEFT * XSDK_AUDIO_FRAME_SAMPLES + audio_filled;
		float *right = audio_frame + XSDK_AUDIO_FRONT_RIGHT * XSDK_AUDIO_FRAME_SAMPLES + audio_filled;
		for (size_t i = 0; i < n; i++) {
			left[i] = frames[2 * i];
			right[i] = frames[2 * i + 1];
		}
		frames += 2 * n;
		count -= n;
		audio_filled += n;
		if (audio_filled == XSDK_AUDIO_FRAME_SAMPLES) {
			xsdk_audio_queue_frame();
			audio_frame = NULL;
		}
	}
}

void lm_audio_close(void)
{
	if (!audio_ready)
		return;
	xsdk_audio_close();
	audio_ready = 0;
	audio_frame = NULL;
}

/* Music CDs through \Device\Cdrom0 and the kernel's CD-ROM requests, as Windows' CD-ROM interface (ntddcdrm.h)
 * numbers and lays them out, which the console's NT-derived kernel is taken to share: unconfirmed until a console run
 * (docs/CONSOLE.md, step 17). Fields are the console's own byte order; the audio comes as the disc holds it,
 * little-endian. */
enum {
	IOCTL_CDROM_READ_TOC = 0x00024000,
	IOCTL_CDROM_RAW_READ = 0x0002403E,
	/* RAW_READ_INFO's TrackMode for audio. */
	CDDA = 2,
	/* A TOC's track entries, and a track's control bit for data. */
	TOC_ENTRIES = 100,
	CONTROL_DATA = 0x04,
	/* The first track starts 2 s (150 sectors) into the disc's minutes, seconds and sectors. */
	MSF_START = 150,
};

typedef struct {
	uint8_t length[2];
	uint8_t first_track;
	uint8_t last_track;
	struct {
		uint8_t reserved;
		uint8_t control_adr;
		uint8_t number;
		uint8_t reserved1;
		uint8_t address[4];
	} tracks[TOC_ENTRIES];
} cdrom_toc;

typedef struct {
	/* The first sector times 2048, as Windows has it. */
	uint64_t disk_offset;
	uint32_t sector_count;
	uint32_t track_mode;
} raw_read_info;

static uint32_t cd_device(void)
{
	static const char device[] = "\\Device\\Cdrom0";
	const ANSI_STRING name = { sizeof device - 1, sizeof device, device };
	uint32_t object = 0;
	if (ObReferenceObjectByName(&name, 0, IoDeviceObjectType, NULL, &object) < 0)
		return 0;
	return object;
}

int lm_cd_read_toc(lm_cd_toc *out)
{
	const uint32_t device = cd_device();
	if (device == 0)
		return -1;
	cdrom_toc *toc = calloc(1, sizeof *toc);
	uint32_t returned = 0;
	const NTSTATUS status = toc ? IoSynchronousDeviceIoControlRequest(IOCTL_CDROM_READ_TOC, device, NULL, 0, toc,
		sizeof *toc, &returned) : -1;
	ObDereferenceObject(device);
	/* Logged as it changes, for the console run: what the drive answers with no disc, a game and a music CD. */
	static NTSTATUS last = 1;
	if (status != last)
		lm_log("cd: the TOC request gave %08X, tracks %u to %u", (unsigned)status, toc ? toc->first_track : 0u,
			toc ? toc->last_track : 0u);
	last = status;
	if (status < 0 || toc->last_track < toc->first_track) {
		free(toc);
		return -1;
	}
	/* Each entry's start in minutes, seconds and sectors; the lead-out's after the last track's. */
	memset(out, 0, sizeof *out);
	out->first = toc->first_track;
	out->last = toc->last_track;
	const int entries = toc->last_track - toc->first_track + 1;
	for (int i = 0; i <= entries && i < TOC_ENTRIES; i++) {
		const uint8_t *a = toc->tracks[i].address;
		const int32_t start = (a[1] * 60 + a[2]) * 75 + a[3] - MSF_START;
		if (start < 0)
			continue;
		if (i == entries) {
			out->leadout = (uint32_t)start;
		} else if (out->count < LM_CD_MAX_TRACKS) {
			out->tracks[out->count].number = toc->tracks[i].number;
			out->tracks[out->count].data = (toc->tracks[i].control_adr & CONTROL_DATA) != 0;
			out->tracks[out->count].start = (uint32_t)start;
			out->count++;
		}
	}
	free(toc);
	return out->count > 0 ? 0 : -1;
}

int lm_cd_read(uint32_t sector, uint32_t count, void *out)
{
	const uint32_t device = cd_device();
	if (device == 0)
		return -1;
	const raw_read_info info = { (uint64_t)sector * 2048, count, CDDA };
	uint32_t returned = 0;
	const NTSTATUS status = IoSynchronousDeviceIoControlRequest(IOCTL_CDROM_RAW_READ, device, &info, sizeof info, out,
		count * LM_CD_SECTOR, &returned);
	ObDereferenceObject(device);
	if (status < 0) {
		static int logged;
		if (!logged++)
			lm_log("cd: reading sector %u failed, %08X", (unsigned)sector, (unsigned)status);
		return -1;
	}
	return 0;
}

/* Native plugins are system DLLs, loaded with XexLoadImage and their table found as export 1, which waits on xsdk:
 * loading a plugin from a title and plugins' exports are an xsdk milestone yet to come (docs/xsdk-plugin-exports.md). */
const char lm_native_suffix[] = ".xex";

void *lm_native_open(const char *path, char *error, size_t error_bytes)
{
	(void)path;
	snprintf(error, error_bytes, "native plugins aren't on the console yet: they wait on xsdk's plugin loading");
	return NULL;
}

void *lm_native_entry(void *module, char *error, size_t error_bytes)
{
	(void)module;
	snprintf(error, error_bytes, "native plugins aren't on the console yet");
	return NULL;
}

void lm_native_close(void *module)
{
	(void)module;
}

int lm_system_ui_open(void)
{
	return xsdk_system_ui_open();
}

const char *lm_disc_root(void)
{
	return "dvd:\\";
}

/* Text from XAM's on-screen keyboard: asked once, then polled once a frame, as XAM shows its dialogs only while the
 * title keeps presenting. */

enum { TEXT_CHARS = 512 };

static XAM_OVERLAPPED text_overlapped;
static int text_asking;
static uint16_t text_title[128], text_initial[TEXT_CHARS], text_typed[TEXT_CHARS + 1];
static size_t text_max_bytes;

/* UTF-8 as UTF-16, cut to fit out_chars with its terminating zero. */
static void utf16_of(const char *in, uint16_t *out, size_t out_chars)
{
	size_t n = 0;
	const unsigned char *p = (const unsigned char *)in;
	while (*p && n + 2 < out_chars) {
		uint32_t c = *p++;
		int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
		c &= more == 3 ? 0x07 : more == 2 ? 0x0F : more == 1 ? 0x1F : 0x7F;
		while (more-- > 0 && (*p & 0xC0) == 0x80)
			c = c << 6 | (*p++ & 0x3F);
		if (c >= 0x10000) {
			c -= 0x10000;
			out[n++] = (uint16_t)(0xD800 | c >> 10);
			out[n++] = (uint16_t)(0xDC00 | (c & 0x3FF));
		} else {
			out[n++] = (uint16_t)c;
		}
	}
	out[n] = 0;
}

/* UTF-16 as UTF-8, cut at a whole character to fit out_bytes. */
static void utf8_of(const uint16_t *in, char *out, size_t out_bytes)
{
	size_t n = 0;
	for (size_t i = 0; in[i]; i++) {
		uint32_t c = in[i];
		if (c >= 0xD800 && c < 0xDC00 && in[i + 1] >= 0xDC00 && in[i + 1] < 0xE000)
			c = 0x10000 + ((c - 0xD800) << 10) + (in[++i] - 0xDC00);
		char bytes[4];
		size_t length;
		if (c < 0x80) {
			bytes[0] = (char)c, length = 1;
		} else if (c < 0x800) {
			bytes[0] = (char)(0xC0 | c >> 6), bytes[1] = (char)(0x80 | (c & 0x3F)), length = 2;
		} else if (c < 0x10000) {
			bytes[0] = (char)(0xE0 | c >> 12), bytes[1] = (char)(0x80 | (c >> 6 & 0x3F));
			bytes[2] = (char)(0x80 | (c & 0x3F)), length = 3;
		} else {
			bytes[0] = (char)(0xF0 | c >> 18), bytes[1] = (char)(0x80 | (c >> 12 & 0x3F));
			bytes[2] = (char)(0x80 | (c >> 6 & 0x3F)), bytes[3] = (char)(0x80 | (c & 0x3F)), length = 4;
		}
		if (n + length >= out_bytes)
			break;
		memcpy(out + n, bytes, length);
		n += length;
	}
	out[n] = '\0';
}

int lm_text_ask(const char *title, const char *initial, size_t max_bytes)
{
	if (text_asking)
		return -1;
	uint32_t user = XSDK_XAM_USER_NONE;
	char gamertag[XSDK_XAM_GAMERTAG_BYTES];
	xsdk_xam_signed_in_user(&user, gamertag);
	utf16_of(title, text_title, sizeof text_title / sizeof text_title[0]);
	utf16_of(initial ? initial : "", text_initial, TEXT_CHARS);
	memset(text_typed, 0, sizeof text_typed);
	text_max_bytes = max_bytes;
	const uint32_t returned = xsdk_xam_keyboard(user == XSDK_XAM_USER_NONE ? 0 : user, text_title, text_title,
		text_initial, text_typed, TEXT_CHARS, &text_overlapped);
	if (returned != ERROR_IO_PENDING) {
		lm_log("text: XAM's keyboard didn't open: 0x%08X", (unsigned)returned);
		return -1;
	}
	text_asking = 1;
	return 0;
}

int lm_text_answer(char *text, size_t text_bytes)
{
	if (!text_asking)
		return 0;
	const uint32_t result = xsdk_xam_wait(&text_overlapped, 0, NULL);
	if (result == ERROR_IO_INCOMPLETE)
		return 0;
	text_asking = 0;
	if (result != ERROR_SUCCESS)
		return -1;
	utf8_of(text_typed, text, text_bytes < text_max_bytes ? text_bytes : text_max_bytes);
	return 1;
}

/* Controllers: every one connected counts, the d-pad and the left stick both move. */

void xbox_read_triggers(int *left, int *right)
{
	*left = *right = 0;
	for (uint32_t user = 0; user < CONTROLLERS; user++) {
		INPUT_STATE input = { 0 };
		if (XamInputGetState(user, 0, &input) != ERROR_SUCCESS)
			continue;
		if (input.gamepad.left_trigger > *left)
			*left = input.gamepad.left_trigger;
		if (input.gamepad.right_trigger > *right)
			*right = input.gamepad.right_trigger;
	}
}

uint32_t xbox_read_buttons(void)
{
	static const struct {
		uint16_t pad;
		uint32_t bit;
	} map[] = {
		{ INPUT_GAMEPAD_DPAD_UP, LM_IN_UP },
		{ INPUT_GAMEPAD_DPAD_DOWN, LM_IN_DOWN },
		{ INPUT_GAMEPAD_DPAD_LEFT, LM_IN_LEFT },
		{ INPUT_GAMEPAD_DPAD_RIGHT, LM_IN_RIGHT },
		{ INPUT_GAMEPAD_A, LM_IN_A },
		{ INPUT_GAMEPAD_B, LM_IN_B },
		{ INPUT_GAMEPAD_X, LM_IN_X },
		{ INPUT_GAMEPAD_Y, LM_IN_Y },
		{ INPUT_GAMEPAD_START, LM_IN_START },
		{ INPUT_GAMEPAD_BACK, LM_IN_BACK },
		{ INPUT_GAMEPAD_LEFT_SHOULDER, LM_IN_LB },
		{ INPUT_GAMEPAD_RIGHT_SHOULDER, LM_IN_RB },
	};
	uint32_t buttons = 0;
	for (uint32_t user = 0; user < CONTROLLERS; user++) {
		INPUT_STATE input = { 0 };
		if (XamInputGetState(user, 0, &input) != ERROR_SUCCESS)
			continue;
		for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
			if (input.gamepad.buttons & map[i].pad)
				buttons |= map[i].bit;
		if (input.gamepad.thumb_ly > STICK_DEADZONE)
			buttons |= LM_IN_UP;
		if (input.gamepad.thumb_ly < -STICK_DEADZONE)
			buttons |= LM_IN_DOWN;
		if (input.gamepad.thumb_lx < -STICK_DEADZONE)
			buttons |= LM_IN_LEFT;
		if (input.gamepad.thumb_lx > STICK_DEADZONE)
			buttons |= LM_IN_RIGHT;
	}
	return buttons;
}
