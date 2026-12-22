/* What the core asks of the original Xbox (src/core/lm_platform.h), on nxdk. The console runs Lumen from D:, the folder
 * its XBE was started from (nxdk mounts it), and shows the hard disk's partitions as E:, F: ... */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <hal/xbox.h>
#include <nxdk/mount.h>
#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>

#include "lm_platform.h"

const char lm_platform_name[] = "xbox";
const char lm_sep = '\\';

const char *const lm_drives[] = { "E:\\", "F:\\", "G:\\", "C:\\", "X:\\", "Y:\\", "Z:\\" };
const size_t lm_drive_count = sizeof lm_drives / sizeof lm_drives[0];

const char lm_native_suffix[] = ".dll";

/* Opened and closed for each line, so a crash keeps what came before it; each starts with the seconds since the console
 * started, which tells a slow start from a restart. */
void lm_log(const char *format, ...)
{
	FILE *f = fopen("D:\\lumen.log", "a");
	if (!f)
		return;
	const uint64_t ms = (uint64_t)KeQueryInterruptTime() / 10000u;
	fprintf(f, "[%u.%03u] ", (unsigned)(ms / 1000), (unsigned)(ms % 1000));
	va_list args;
	va_start(args, format);
	vfprintf(f, format, args);
	va_end(args);
	fputc('\n', f);
	fclose(f);
}

uint64_t lm_now_ms(void)
{
	/* The kernel's interrupt time: 100 ns units since boot. */
	return (uint64_t)KeQueryInterruptTime() / 10000u;
}

/* Makes the hard disk's partitions drives: E: is Partition1, C: is 2, X: Y: Z: are 3 to 5, F: and G: are 6 and 7. The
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
		snprintf(path, sizeof path, "\\Device\\Harddisk0\\Partition%d\\", drives[i].partition);
		nxMountDrive(drives[i].letter, path);
	}
}

int lm_launch(const char *path, char *error, size_t error_bytes)
{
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

int lm_address(char *text, size_t text_bytes)
{
	/* No network yet. */
	if (text_bytes)
		text[0] = 0;
	return 1;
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

int lm_text_ask(const char *title, const char *initial, size_t max_bytes)
{
	(void)title; (void)initial; (void)max_bytes;
	return 1; /* no on-screen keyboard yet */
}
int lm_text_answer(char *text, size_t text_bytes)
{
	if (text_bytes)
		text[0] = 0;
	return -1;
}

/* Sound and CDs: not yet. */
int lm_audio_open(void) { return 1; }
void lm_audio_write(const float *frames, size_t count) { (void)frames; (void)count; }
void lm_audio_close(void) {}
int lm_cd_read_toc(lm_cd_toc *toc) { (void)toc; return 1; }
int lm_cd_read(uint32_t sector, uint32_t count, void *out) { (void)sector; (void)count; (void)out; return 1; }

int lm_temperatures(float celsius[4]) { (void)celsius; return -1; }
