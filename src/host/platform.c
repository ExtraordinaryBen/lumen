/* lm_platform.h on a PC, for the headless runner (main.c): the clock is simulated, so tests are repeatable, and
 * launching only records what would have started. */
#include "platform_host.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

const char lm_platform_name[] = "host";
const char lm_sep = '/';
const char *const lm_drives[] = { "/" };
const size_t lm_drive_count = 1;

uint64_t host_now_ms = 1000;
char host_launched[512];
int host_exited;

void lm_log(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	fputs("log: ", stderr);
	vfprintf(stderr, format, args);
	fputc('\n', stderr);
	va_end(args);
}

uint64_t lm_now_ms(void)
{
	return host_now_ms;
}

int lm_launch(const char *path, char *error, size_t error_bytes)
{
	FILE *file = fopen(path, "rb");
	if (file == NULL) {
		snprintf(error, error_bytes, "no such file");
		return -1;
	}
	fclose(file);
	snprintf(host_launched, sizeof host_launched, "%s", path);
	printf("launched: %s\n", path);
	return 0;
}

int lm_address(char *text, size_t text_bytes)
{
	struct ifaddrs *list;
	if (getifaddrs(&list) != 0)
		return -1;
	int found = -1;
	for (struct ifaddrs *entry = list; entry; entry = entry->ifa_next) {
		if (entry->ifa_addr == NULL || entry->ifa_addr->sa_family != AF_INET)
			continue;
		const struct in_addr *address = &((const struct sockaddr_in *)entry->ifa_addr)->sin_addr;
		if (ntohl(address->s_addr) >> 24 == 127)
			continue;
		if (inet_ntop(AF_INET, address, text, (socklen_t)text_bytes))
			found = 0;
		break;
	}
	freeifaddrs(list);
	return found;
}

void lm_exit(void)
{
	host_exited = 1;
	printf("exited\n");
}

void lm_kernel_version(char *text, size_t text_bytes)
{
	struct utsname name;
	if (uname(&name) == 0)
		snprintf(text, text_bytes, "%s %s", name.sysname, name.release);
	else
		snprintf(text, text_bytes, "unknown");
}

/* Linux's MemAvailable, which counts the cache it would give back, when /proc/meminfo has it; else what sysconf
 * calls free. */
int lm_memory(uint64_t *free_bytes, uint64_t *total_bytes)
{
	const long page = sysconf(_SC_PAGESIZE), total = sysconf(_SC_PHYS_PAGES), available = sysconf(_SC_AVPHYS_PAGES);
	if (page <= 0 || total <= 0 || available < 0)
		return -1;
	*free_bytes = (uint64_t)available * (uint64_t)page;
	*total_bytes = (uint64_t)total * (uint64_t)page;
	FILE *meminfo = fopen("/proc/meminfo", "r");
	char line[128];
	unsigned long long kb;
	while (meminfo && fgets(line, sizeof line, meminfo)) {
		if (sscanf(line, "MemAvailable: %llu kB", &kb) == 1) {
			*free_bytes = (uint64_t)kb * 1024;
			break;
		}
	}
	if (meminfo)
		fclose(meminfo);
	return 0;
}

int lm_temperatures(float celsius[4])
{
	(void)celsius;
	return -1;
}

int host_text_pending;
char host_text_title[128];
char host_text_initial[1024];
/* 1 answered, -1 cancelled, 0 not yet. */
static int text_state;
static char text_reply[1024];
static size_t text_max;

int lm_text_ask(const char *title, const char *initial, size_t max_bytes)
{
	if (host_text_pending)
		return -1;
	snprintf(host_text_title, sizeof host_text_title, "%s", title);
	snprintf(host_text_initial, sizeof host_text_initial, "%s", initial ? initial : "");
	text_max = max_bytes < sizeof text_reply ? max_bytes : sizeof text_reply;
	text_state = 0;
	host_text_pending = 1;
	printf("asked: %s [%s]\n", host_text_title, host_text_initial);
	return 0;
}

void host_text_reply(const char *text)
{
	if (!host_text_pending)
		return;
	snprintf(text_reply, text_max ? text_max : sizeof text_reply, "%s", text);
	text_state = 1;
}

void host_text_cancel(void)
{
	if (host_text_pending)
		text_state = -1;
}

int lm_text_answer(char *text, size_t text_bytes)
{
	if (!host_text_pending || text_state == 0)
		return 0;
	const int state = text_state;
	if (state == 1)
		snprintf(text, text_bytes, "%s", text_reply);
	host_text_pending = 0;
	text_state = 0;
	return state;
}

int host_system_ui;

int lm_system_ui_open(void)
{
	return host_system_ui;
}

const char *lm_disc_root(void)
{
	const char *root = getenv("LUMEN_DISC");
	return root && root[0] ? root : NULL;
}

const char lm_native_suffix[] = ".so";

void *lm_native_open(const char *path, char *error, size_t error_bytes)
{
	void *module = dlopen(path, RTLD_NOW | RTLD_LOCAL);
	if (module == NULL)
		snprintf(error, error_bytes, "%s", dlerror());
	return module;
}

void *lm_native_entry(void *module, char *error, size_t error_bytes)
{
	void *entry = dlsym(module, "lumen_native_get");
	if (entry == NULL)
		snprintf(error, error_bytes, "no lumen_native_get in it");
	return entry;
}

void lm_native_close(void *module)
{
	dlclose(module);
}

int (*host_audio_open)(void);
void (*host_audio_write)(const float *frames, size_t count);
void (*host_audio_close)(void);
static FILE *audio_out;

int lm_audio_open(void)
{
	if (host_audio_open)
		return host_audio_open();
	const char *path = getenv("LUMEN_AUDIO_OUT");
	if (path && *path && audio_out == NULL)
		audio_out = fopen(path, "wb");
	return 0;
}

void lm_audio_write(const float *frames, size_t count)
{
	if (host_audio_write) {
		host_audio_write(frames, count);
		return;
	}
	if (audio_out) {
		fwrite(frames, sizeof(float) * 2, count, audio_out);
		fflush(audio_out);
	}
	const uint64_t ns = (uint64_t)count * 1000000000u / LM_AUDIO_RATE;
	struct timespec wait = { (time_t)(ns / 1000000000u), (long)(ns % 1000000000u) };
	nanosleep(&wait, NULL);
}

void lm_audio_close(void)
{
	if (host_audio_close)
		host_audio_close();
	if (audio_out)
		fclose(audio_out);
	audio_out = NULL;
}

/* A music CD's image: $LUMEN_CD names a folder holding toc.txt, a line per track ("<number> audio|data <first sector>
 * <sectors>"), and image.bin, the disc's sectors from the first, LM_CD_SECTOR bytes each. */
static int cd_path(char *path, size_t bytes, const char *name)
{
	const char *folder = getenv("LUMEN_CD");
	if (folder == NULL || folder[0] == '\0')
		return -1;
	return snprintf(path, bytes, "%s/%s", folder, name) < (int)bytes ? 0 : -1;
}

int lm_cd_tracks(lm_cd_track *tracks, int max)
{
	char path[512];
	if (cd_path(path, sizeof path, "toc.txt") != 0)
		return -1;
	FILE *toc = fopen(path, "r");
	if (toc == NULL)
		return -1;
	int count = 0;
	unsigned number, start, sectors;
	char kind[8];
	while (count < max && fscanf(toc, "%u %7s %u %u", &number, kind, &start, &sectors) == 4) {
		if (strcmp(kind, "audio") != 0)
			continue;
		tracks[count].number = (uint8_t)number;
		tracks[count].start = start;
		tracks[count].sectors = sectors;
		count++;
	}
	fclose(toc);
	return count;
}

int lm_cd_read(uint32_t sector, uint32_t count, void *out)
{
	char path[512];
	if (cd_path(path, sizeof path, "image.bin") != 0)
		return -1;
	FILE *image = fopen(path, "rb");
	if (image == NULL)
		return -1;
	const int ok = fseeko(image, (off_t)sector * LM_CD_SECTOR, SEEK_SET) == 0 &&
		fread(out, LM_CD_SECTOR, count, image) == count;
	fclose(image);
	return ok ? 0 : -1;
}
