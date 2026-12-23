/* What the core asks of the original Xbox (src/core/lm_platform.h), on nxdk. The console runs Lumen from D:, the folder
 * its XBE was started from (nxdk mounts it), and shows the hard disk's partitions as E:, F: ... */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <threads.h>

#include <hal/xbox.h>
#include <lwip/ip4_addr.h>
#include <lwip/netif.h>
#include <nxdk/mount.h>
#include <nxdk/net.h>
#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>

#include "lm_clock.h"
#include "lm_platform.h"

const char lm_platform_name[] = "xbox";
const char lm_sep = '\\';

const char *const lm_drives[] = { "E:\\", "F:\\", "G:\\", "C:\\", "X:\\", "Y:\\", "Z:\\" };
const size_t lm_drive_count = sizeof lm_drives / sizeof lm_drives[0];

const char lm_native_suffix[] = ".dll";

/* Opened and closed for each line, so a crash keeps what came before it; each starts with the seconds since the console
 * started, which tells a slow start from a restart. One thread at a time: a second can't open the file meanwhile, and its
 * line was lost. */
void lm_log(const char *format, ...)
{
	static volatile LONG busy;
	while (InterlockedExchange(&busy, 1) != 0)
		Sleep(1);
	FILE *f = fopen("D:\\lumen.log", "a");
	if (!f) {
		InterlockedExchange(&busy, 0);
		return;
	}
	const uint64_t ms = (uint64_t)KeQueryInterruptTime() / 10000u;
	fprintf(f, "[%u.%03u] ", (unsigned)(ms / 1000), (unsigned)(ms % 1000));
	va_list args;
	va_start(args, format);
	vfprintf(f, format, args);
	va_end(args);
	fputc('\n', f);
	fclose(f);
	InterlockedExchange(&busy, 0);
}

void lm_thread_background(void)
{
	KeSetBasePriorityThread(KeGetCurrentThread(), -1);
}

uint64_t lm_now_ms(void)
{
	/* The kernel's interrupt time: 100 ns units since boot. */
	return (uint64_t)KeQueryInterruptTime() / 10000u;
}

/* Makes the hard disk's partitions drives (the targets have no trailing backslash, or a drive's root, E:\\, would be one with two): E: is Partition1, C: is 2, X: Y: Z: are 3 to 5, F: and G: are 6 and 7. The
 * main calls it once, before the app looks for games. */
void lm_ogxbox_mount_drives(void)
{
	static const struct { char letter; int partition; } drives[] = {
		{ 'E', 1 }, { 'C', 2 }, { 'X', 3 }, { 'Y', 4 }, { 'Z', 5 }, { 'F', 6 }, { 'G', 7 },
	};
	for (size_t i = 0; i < sizeof drives / sizeof drives[0]; i++) {
		if (nxIsDriveMounted(drives[i].letter))
			continue;
		char path[64];
		snprintf(path, sizeof path, "\\Device\\Harddisk0\\Partition%d", drives[i].partition);
		nxMountDrive(drives[i].letter, path);
	}
}

int lm_launch(const char *path, char *error, size_t error_bytes)
{
	/* The controller would go on reading memory that's the title's by then. The player has stopped (lm_music_stop). */
	lm_audio_close();
	/* Does not return when it works: the kernel restarts into the title. */
	XLaunchXBE(path);
	snprintf(error, error_bytes, "The console would not start %s", path);
	return -1;
}

int lm_launch_package(const char *path, const char *inside, char *error, size_t error_bytes)
{
	(void)path; (void)inside;
	snprintf(error, error_bytes, "Content packages are for the Xbox 360");
	return -1;
}

/* The network comes up on a thread of its own: nxNetInit waits for DHCP, up to ten seconds, and Lumen shouldn't. The address
 * isn't there until it has, and FTP and Game Share, which start when it is (lm_app.c), say so until then. */
static volatile int net_state; /* 0 not started, 1 starting, 2 up, -1 failed */

static int net_thread(void *unused)
{
	(void)unused;
	/* The console's own network settings (the dashboard's, from its config sector) when it has them, else DHCP. */
	int result = nxNetInit(NULL);
	if (result == -1) {
		nx_net_parameters_t dhcp;
		memset(&dhcp, 0, sizeof dhcp);
		dhcp.ipv4_mode = NX_NET_DHCP;
		dhcp.ipv6_mode = NX_NET_AUTO;
		result = nxNetInit(&dhcp);
	}
	if (result == 0) {
		net_state = 2;
		char address[48];
		lm_address(address, sizeof address);
		lm_log("network: up, %s", address);
	} else {
		net_state = -1;
		lm_log("network: didn't come up (%d)", result);
	}
	return 0;
}

void lm_ogxbox_net_start(void)
{
	thrd_t thread;
	net_state = 1;
	if (thrd_create(&thread, net_thread, NULL) != thrd_success) {
		net_state = -1;
		lm_log("network: no thread for it");
		return;
	}
	thrd_detach(thread);
}

int lm_address(char *text, size_t text_bytes)
{
	if (text_bytes)
		text[0] = 0;
	if (net_state != 2 || netif_default == NULL)
		return 1;
	const ip4_addr_t *address = netif_ip4_addr(netif_default);
	if (ip4_addr_isany_val(*address))
		return 1;
	ip4addr_ntoa_r(address, text, (int)text_bytes);
	return 0;
}

void lm_exit(void)
{
	/* Lumen is the dashboard, so ending is starting over. */
	XReboot();
}

void lm_kernel_version(char *text, size_t text_bytes)
{
	snprintf(text, text_bytes, "%u.%u.%u.%u", (unsigned)XboxKrnlVersion.Major, (unsigned)XboxKrnlVersion.Minor,
		(unsigned)XboxKrnlVersion.Build, (unsigned)XboxKrnlVersion.Qfe);
}

int lm_memory(uint64_t *free_bytes, uint64_t *total_bytes)
{
	MM_STATISTICS stats;
	memset(&stats, 0, sizeof stats);
	stats.Length = sizeof stats;
	if (!NT_SUCCESS(MmQueryStatistics(&stats))) {
		*free_bytes = *total_bytes = 0;
		return 1;
	}
	*total_bytes = (uint64_t)stats.TotalPhysicalPages * 4096;
	*free_bytes = (uint64_t)stats.AvailablePages * 4096;
	return 0;
}

int lm_system_ui_open(void) { return 0; }
const char *lm_disc_root(void) { return NULL; }

void *lm_native_open(const char *path, char *error, size_t error_bytes)
{
	(void)path;
	snprintf(error, error_bytes, "Native plugins are for the Xbox 360 and the PC");
	return NULL;
}
void *lm_native_entry(void *module, char *error, size_t error_bytes)
{
	(void)module;
	snprintf(error, error_bytes, "Native plugins are for the Xbox 360 and the PC");
	return NULL;
}
void lm_native_close(void *module) { (void)module; }

/* The line the core asks for is typed on the keyboard src/ogxbox/osk.cpp draws: main.cpp takes the question from
 * lm_ogxbox_text_wanted and gives the answer to lm_ogxbox_text_done. */
static struct {
	int pending;
	int shown;
	int state; /* 1 answered, -1 cancelled, 0 not yet */
	char title[128];
	char initial[1024];
	char reply[1024];
	size_t max;
} ask;

int lm_text_ask(const char *title, const char *initial, size_t max_bytes)
{
	if (ask.pending)
		return -1;
	snprintf(ask.title, sizeof ask.title, "%s", title);
	snprintf(ask.initial, sizeof ask.initial, "%s", initial ? initial : "");
	ask.max = max_bytes < sizeof ask.reply ? max_bytes : sizeof ask.reply - 1;
	ask.state = 0;
	ask.shown = 0;
	ask.pending = 1;
	return 0;
}

int lm_text_answer(char *text, size_t text_bytes)
{
	if (!ask.pending || ask.state == 0)
		return 0;
	const int state = ask.state;
	if (state == 1)
		snprintf(text, text_bytes, "%s", ask.reply);
	else if (text_bytes)
		text[0] = 0;
	ask.pending = 0;
	return state;
}

int lm_ogxbox_text_wanted(const char **title, const char **initial, size_t *max_bytes)
{
	if (!ask.pending || ask.shown)
		return 0;
	ask.shown = 1;
	*title = ask.title;
	*initial = ask.initial;
	*max_bytes = ask.max;
	return 1;
}

void lm_ogxbox_text_done(const char *text)
{
	if (text) {
		snprintf(ask.reply, sizeof ask.reply, "%s", text);
		ask.state = 1;
	} else {
		ask.state = -1;
	}
}

/* CDs: not yet. Sound is audio.c's. */
int lm_cd_read_toc(lm_cd_toc *toc) { (void)toc; return 1; }
int lm_cd_read(uint32_t sector, uint32_t count, void *out) { (void)sector; (void)count; (void)out; return 1; }

/* The system management controller, on the SMBus: its registers and the tray's states as xboxdevwiki.net's "System
 * Management Controller" has them. */
enum {
	SMC_ADDRESS = 0x20,
	SMC_CPU_TEMPERATURE = 0x09,
	SMC_BOARD_TEMPERATURE = 0x0A,
	SMC_TRAY = 0x0C,
	SMC_TRAY_OPEN = 0,
	SMC_TRAY_CLOSE = 1,
	TRAY_OPEN = 0x10,
	TRAY_EMPTY = 0x40,
	TRAY_DISC = 0x60,
};

/* It has a sensor by the CPU and one on the board, none for the GPU or the memory. */
int lm_temperatures(float celsius[4])
{
	ULONG cpu = 0, board = 0;
	if (!NT_SUCCESS(HalReadSMBusValue(SMC_ADDRESS, SMC_CPU_TEMPERATURE, FALSE, &cpu)) ||
		!NT_SUCCESS(HalReadSMBusValue(SMC_ADDRESS, SMC_BOARD_TEMPERATURE, FALSE, &board)) || (cpu | board) == 0)
		return -1;
	celsius[0] = (float)(cpu & 0xFF);
	celsius[1] = celsius[2] = 0;
	celsius[3] = (float)(board & 0xFF);
	return 0;
}

const char *lm_tray(void)
{
	ULONG state = 0;
	if (!NT_SUCCESS(HalReadSMCTrayState(&state, NULL)))
		return NULL;
	switch (state & 0x70) {
	case TRAY_OPEN: return "open";
	case TRAY_EMPTY: return "empty";
	case TRAY_DISC: return "disc";
	default: return "moving";
	}
}

int lm_tray_move(int open, char *error, size_t error_bytes)
{
	const NTSTATUS status = HalWriteSMBusValue(SMC_ADDRESS, SMC_TRAY, FALSE, open ? SMC_TRAY_OPEN : SMC_TRAY_CLOSE);
	if (NT_SUCCESS(status))
		return 0;
	snprintf(error, error_bytes, "the tray didn't answer (%08X)", (unsigned)status);
	return -1;
}

int lm_power_off(char *error, size_t error_bytes)
{
	HalInitiateShutdown();
	/* It comes back when something else has the SMBus, and turns off once that's done. */
	Sleep(3000);
	snprintf(error, error_bytes, "the console didn't turn off");
	return -1;
}

int lm_restart(char *error, size_t error_bytes)
{
	XReboot();
	snprintf(error, error_bytes, "the console didn't restart");
	return -1;
}

static int setting_get(ULONG index, void *value, ULONG bytes)
{
	ULONG type;
	return NT_SUCCESS(ExQueryNonVolatileSetting(index, &type, value, bytes, NULL)) ? 0 : -1;
}

const char *lm_language(void)
{
	static const char *const names[] = { NULL, "en", "ja", "de", "fr", "es", "it", "ko", "zh", "pt" };
	ULONG language = 0;
	if (setting_get(XC_LANGUAGE, &language, sizeof language) != 0 || language >= sizeof names / sizeof names[0])
		return NULL;
	return names[language];
}

const char *lm_region(void)
{
	ULONG region = 0;
	if (setting_get(XC_FACTORY_GAME_REGION, &region, sizeof region) != 0)
		return NULL;
	return region == 1 ? "America" : region == 2 ? "Japan" : region == 4 ? "Europe" : NULL;
}

/* The clock: the kernel's, which NtSetSystemTime writes to the clock chip too, and the time zone in the EEPROM's user
 * section, through the kernel, which keeps the section's checksum. Only the settings named here are ever written: the
 * EEPROM also holds the console's serial number, keys and regions. */
static const uint64_t EPOCH_TICKS = 116444736000000000ull; /* 1601 to 1970, in 100 ns */

int lm_clock_can_set(void) { return 1; }
int lm_time_zone_can_set(void) { return 1; }

int64_t lm_time_ms(void)
{
	FILETIME ft;
	GetSystemTimeAsFileTime(&ft);
	return (int64_t)(((((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime) - EPOCH_TICKS) / 10000);
}

int lm_time_set(int64_t unix_ms, char *error, size_t error_bytes)
{
	LARGE_INTEGER time;
	time.QuadPart = (LONGLONG)((uint64_t)unix_ms * 10000 + EPOCH_TICKS);
	const NTSTATUS status = NtSetSystemTime(&time, NULL);
	const int64_t off = lm_time_ms() - unix_ms;
	if (NT_SUCCESS(status) && off > -2000 && off < 2000)
		return 0;
	snprintf(error, error_bytes, "the console didn't take the time (%08X)", (unsigned)status);
	return -1;
}

/* The zone's settings as they're stored: biases are minutes west of UTC, names four characters without a zero, dates
 * month, week, day and hour. */
typedef struct {
	LONG bias, standard_bias, daylight_bias;
	char standard_name[4], daylight_name[4];
	lm_zone_rule standard_date, daylight_date;
	ULONG misc;
} stored_zone;

static const struct {
	ULONG index, type;
	size_t offset, bytes;
} zone_settings[] = {
	{ XC_TIMEZONE_BIAS, REG_DWORD, offsetof(stored_zone, bias), 4 },
	{ XC_TZ_STD_NAME, REG_BINARY, offsetof(stored_zone, standard_name), 4 },
	{ XC_TZ_STD_DATE, REG_BINARY, offsetof(stored_zone, standard_date), 4 },
	{ XC_TZ_STD_BIAS, REG_DWORD, offsetof(stored_zone, standard_bias), 4 },
	{ XC_TZ_DLT_NAME, REG_BINARY, offsetof(stored_zone, daylight_name), 4 },
	{ XC_TZ_DLT_DATE, REG_BINARY, offsetof(stored_zone, daylight_date), 4 },
	{ XC_TZ_DLT_BIAS, REG_DWORD, offsetof(stored_zone, daylight_bias), 4 },
	{ XC_MISC, REG_DWORD, offsetof(stored_zone, misc), 4 },
};
enum { ZONE_SETTINGS = sizeof zone_settings / sizeof zone_settings[0] };

static int stored_get(stored_zone *stored)
{
	memset(stored, 0, sizeof *stored);
	for (size_t i = 0; i < ZONE_SETTINGS; i++) {
		if (setting_get(zone_settings[i].index, (char *)stored + zone_settings[i].offset, zone_settings[i].bytes) != 0)
			return -1;
	}
	return 0;
}

int lm_time_zone_get(lm_time_zone *zone)
{
	stored_zone stored;
	memset(zone, 0, sizeof *zone);
	if (stored_get(&stored) != 0)
		return -1;
	zone->offset = (int)-(stored.bias + stored.standard_bias);
	zone->summer_shift = (int)(stored.standard_bias - stored.daylight_bias);
	memcpy(zone->name, stored.standard_name, 4);
	memcpy(zone->summer_name, stored.daylight_name, 4);
	zone->summer_starts = stored.daylight_date;
	zone->summer_ends = stored.standard_date;
	zone->summer_on = (stored.misc & XC_MISC_FLAG_DISABLE_DST) == 0;
	/* A new EEPROM's zone is all zeros: UTC, without a name. */
	if (zone->name[0] == '\0')
		strcpy(zone->name, "UTC");
	zone->now = lm_zone_offset_at(zone, lm_time_ms() / 1000);
	return 0;
}

int lm_time_zone_set(const lm_time_zone *zone, char *error, size_t error_bytes)
{
	stored_zone was, wanted, now;
	if (stored_get(&was) != 0) {
		snprintf(error, error_bytes, "the console's settings can't be read");
		return -1;
	}
	wanted = was;
	wanted.bias = -zone->offset;
	wanted.standard_bias = 0;
	wanted.daylight_bias = -zone->summer_shift;
	/* strncpy fills with zeros and leaves none after four characters, as it's stored. */
	strncpy(wanted.standard_name, zone->name, 4);
	strncpy(wanted.daylight_name, zone->summer_name, 4);
	wanted.daylight_date = zone->summer_starts;
	wanted.standard_date = zone->summer_ends;
	wanted.misc = zone->summer_on ? was.misc & ~(ULONG)XC_MISC_FLAG_DISABLE_DST : was.misc | XC_MISC_FLAG_DISABLE_DST;
	for (size_t i = 0; i < ZONE_SETTINGS; i++) {
		char *value = (char *)&wanted + zone_settings[i].offset;
		if (memcmp(value, (char *)&was + zone_settings[i].offset, zone_settings[i].bytes) == 0)
			continue;
		const NTSTATUS status = ExSaveNonVolatileSetting(zone_settings[i].index, zone_settings[i].type, value,
			zone_settings[i].bytes);
		if (!NT_SUCCESS(status)) {
			snprintf(error, error_bytes, "the console didn't take setting %u (%08X)", (unsigned)zone_settings[i].index,
				(unsigned)status);
			return -1;
		}
	}
	if (stored_get(&now) != 0 || memcmp(&now, &wanted, sizeof now) != 0) {
		snprintf(error, error_bytes, "the console's settings don't read back as written");
		return -1;
	}
	return 0;
}
