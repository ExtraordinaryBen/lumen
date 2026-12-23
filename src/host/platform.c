/* lm_platform.h on a PC, for the headless runner (main.c): the clock is simulated, so tests are repeatable, and
 * launching only records what would have started. */
#include "platform_host.h"

#include "lm_clock.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <limits.h>
#ifdef __linux__
#include <linux/cdrom.h>
#include <sys/ioctl.h>
#endif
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

void lm_thread_background(void)
{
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

int lm_launch_package(const char *path, const char *inside, char *error, size_t error_bytes)
{
	FILE *file = fopen(path, "rb");
	if (file == NULL) {
		snprintf(error, error_bytes, "no such file");
		return -1;
	}
	fclose(file);
	snprintf(host_launched, sizeof host_launched, "%s", path);
	printf("launched: %s, its %s\n", path, inside);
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

/* The PC's clock and settings are its own: only read. For tests, $LUMEN_CONSOLE makes a console up: its clock is that
 * many seconds off the PC's, starting in UTC, and what's set, moved or turned off is kept for the run and printed. */
static int64_t clock_off_ms;
static lm_time_zone made_up_zone = { .name = "UTC", .summer_on = 1 };
static int tray_open;

static int made_up(void)
{
	static int known = -1;
	if (known < 0) {
		const char *off = getenv("LUMEN_CONSOLE");
		known = off != NULL && *off != '\0';
		if (known)
			clock_off_ms = atoll(off) * 1000;
	}
	return known;
}

static int not_here(char *error, size_t error_bytes)
{
	snprintf(error, error_bytes, "not on a PC");
	return -1;
}

int lm_clock_can_set(void) { return made_up(); }
/* $LUMEN_CONSOLE_ZONE=no makes up a console whose zone can't be set, as the 360's can't yet. */
int lm_time_zone_can_set(void) { return made_up() && getenv("LUMEN_CONSOLE_ZONE") == NULL; }

int64_t lm_time_ms(void)
{
	struct timespec now;
	made_up();
	clock_gettime(CLOCK_REALTIME, &now);
	return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000 + clock_off_ms;
}

int lm_time_set(int64_t unix_ms, char *error, size_t error_bytes)
{
	if (!made_up())
		return not_here(error, error_bytes);
	clock_off_ms += unix_ms - lm_time_ms();
	printf("clock set: %lld, %lld s off the PC's\n", (long long)(unix_ms / 1000),
		(long long)((clock_off_ms + (clock_off_ms < 0 ? -500 : 500)) / 1000));
	return 0;
}

int lm_time_zone_get(lm_time_zone *zone)
{
	if (made_up()) {
		*zone = made_up_zone;
		zone->now = lm_zone_offset_at(zone, lm_time_ms() / 1000);
		return 0;
	}
	const time_t now = time(NULL);
	struct tm local;
	memset(zone, 0, sizeof *zone);
	localtime_r(&now, &local);
	/* The PC's rules aren't asked: what it comes to now. */
	zone->offset = zone->now = (int)(local.tm_gmtoff / 60);
	snprintf(zone->name, sizeof zone->name, "%s", local.tm_zone);
	return 0;
}

int lm_time_zone_set(const lm_time_zone *zone, char *error, size_t error_bytes)
{
	if (!made_up())
		return not_here(error, error_bytes);
	made_up_zone = *zone;
	printf("zone set: %s %d, %s +%d from %d/%d/%d/%d to %d/%d/%d/%d, %s\n", zone->name, zone->offset, zone->summer_name,
		zone->summer_shift, zone->summer_starts.month, zone->summer_starts.week, zone->summer_starts.day,
		zone->summer_starts.hour, zone->summer_ends.month, zone->summer_ends.week, zone->summer_ends.day,
		zone->summer_ends.hour, zone->summer_on ? "on" : "off");
	return 0;
}

const char *lm_language(void) { return made_up() ? "en" : NULL; }
const char *lm_region(void) { return made_up() ? "Europe" : NULL; }
const char *lm_tray(void) { return !made_up() ? NULL : tray_open ? "open" : "empty"; }

int lm_tray_move(int open, char *error, size_t error_bytes)
{
	if (!made_up())
		return not_here(error, error_bytes);
	tray_open = open;
	printf("tray: %s\n", open ? "open" : "closed");
	return 0;
}

int lm_power_off(char *error, size_t error_bytes)
{
	if (!made_up())
		return not_here(error, error_bytes);
	host_exited = 1;
	printf("turned off\n");
	return 0;
}

int lm_restart(char *error, size_t error_bytes)
{
	if (!made_up())
		return not_here(error, error_bytes);
	host_exited = 1;
	printf("restarted\n");
	return 0;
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

const char *host_cd_device;

const char *lm_disc_root(void)
{
	const char *root = getenv("LUMEN_DISC");
	if (root && root[0])
		return root;
	/* A drive with only music CDs to look for: no folder to look in. */
	return host_cd_device ? "" : NULL;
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

/* Music CDs: the drive's, in lumen_sdl, or an image's. $LUMEN_CD names a folder holding toc.txt, a line per track
 * ("<number> audio|data <first sector> <sectors>", the last's end the lead-out), and image.bin, the disc's sectors from the first, LM_CD_SECTOR bytes each. */
static int cd_path(char *path, size_t bytes, const char *name)
{
	const char *folder = getenv("LUMEN_CD");
	if (folder == NULL || folder[0] == '\0')
		return -1;
	return snprintf(path, bytes, "%s/%s", folder, name) < (int)bytes ? 0 : -1;
}

#ifdef __linux__
/* The drive itself, through Linux's CD-ROM requests; -1 when it can't be opened or has no disc. */
static int drive_open(void)
{
	if (host_cd_device == NULL)
		return -1;
	const int fd = open(host_cd_device, O_RDONLY | O_NONBLOCK);
	if (fd < 0)
		return -1;
	if (ioctl(fd, CDROM_DRIVE_STATUS, CDSL_CURRENT) != CDS_DISC_OK) {
		close(fd);
		return -1;
	}
	return fd;
}

static int drive_toc(lm_cd_toc *toc)
{
	const int fd = drive_open();
	if (fd < 0)
		return -1;
	struct cdrom_tochdr header;
	if (ioctl(fd, CDROMREADTOCHDR, &header) != 0) {
		close(fd);
		return -1;
	}
	memset(toc, 0, sizeof *toc);
	toc->first = header.cdth_trk0;
	toc->last = header.cdth_trk1;
	int ok = 1;
	for (int t = header.cdth_trk0; t <= header.cdth_trk1 + 1 && ok; t++) {
		struct cdrom_tocentry entry = { 0 };
		entry.cdte_track = t > header.cdth_trk1 ? CDROM_LEADOUT : (uint8_t)t;
		entry.cdte_format = CDROM_LBA;
		ok = ioctl(fd, CDROMREADTOCENTRY, &entry) == 0;
		if (!ok)
			break;
		if (t > header.cdth_trk1) {
			toc->leadout = (uint32_t)entry.cdte_addr.lba;
		} else if (toc->count < LM_CD_MAX_TRACKS) {
			toc->tracks[toc->count].number = (uint8_t)t;
			toc->tracks[toc->count].data = (entry.cdte_ctrl & CDROM_DATA_TRACK) != 0;
			toc->tracks[toc->count].start = (uint32_t)entry.cdte_addr.lba;
			toc->count++;
		}
	}
	close(fd);
	return ok ? 0 : -1;
}

static int drive_read(uint32_t sector, uint32_t count, void *out)
{
	const int fd = drive_open();
	if (fd < 0)
		return -1;
	int ok = 1;
	/* Linux reads up to 75 sectors at a time. */
	for (uint32_t done = 0; done < count && ok;) {
		const uint32_t n = count - done < 75 ? count - done : 75;
		struct cdrom_read_audio request = { 0 };
		request.addr.lba = (int)(sector + done);
		request.addr_format = CDROM_LBA;
		request.nframes = (int)n;
		request.buf = (uint8_t *)out + (size_t)done * LM_CD_SECTOR;
		ok = ioctl(fd, CDROMREADAUDIO, &request) == 0;
		done += n;
	}
	close(fd);
	return ok ? 0 : -1;
}
#else
static int drive_toc(lm_cd_toc *toc)
{
	(void)toc;
	return -1;
}

static int drive_read(uint32_t sector, uint32_t count, void *out)
{
	(void)sector;
	(void)count;
	(void)out;
	return -1;
}
#endif

int lm_cd_read_toc(lm_cd_toc *toc)
{
	char path[512];
	if (cd_path(path, sizeof path, "toc.txt") != 0)
		return drive_toc(toc);
	FILE *file = fopen(path, "r");
	if (file == NULL)
		return -1;
	memset(toc, 0, sizeof *toc);
	unsigned number, start, sectors;
	char kind[8];
	while (toc->count < LM_CD_MAX_TRACKS && fscanf(file, "%u %7s %u %u", &number, kind, &start, &sectors) == 4) {
		if (toc->count == 0)
			toc->first = (uint8_t)number;
		toc->last = (uint8_t)number;
		toc->tracks[toc->count].number = (uint8_t)number;
		toc->tracks[toc->count].data = strcmp(kind, "audio") != 0;
		toc->tracks[toc->count].start = start;
		toc->count++;
		if (start + sectors > toc->leadout)
			toc->leadout = start + sectors;
	}
	fclose(file);
	return toc->count > 0 ? 0 : -1;
}

int lm_cd_read(uint32_t sector, uint32_t count, void *out)
{
	char path[512];
	if (cd_path(path, sizeof path, "image.bin") != 0)
		return drive_read(sector, count, out);
	FILE *image = fopen(path, "rb");
	if (image == NULL)
		return -1;
	const int ok = fseeko(image, (off_t)sector * LM_CD_SECTOR, SEEK_SET) == 0 &&
		fread(out, LM_CD_SECTOR, count, image) == count;
	fclose(image);
	return ok ? 0 : -1;
}
