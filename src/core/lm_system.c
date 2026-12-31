#include "lm_system.h"

#include <stdio.h>
#include <string.h>
#include <sys/statvfs.h>

#include "lm_app.h"
#include "lm_db.h"
#include "lm_disc.h"
#include "lm_platform.h"

/* "<free> free of <total>" for a drive, or -1 when it isn't there. */
static int drive_text(const char *path, char *out, size_t out_bytes)
{
	struct statvfs info;
	if (statvfs(path, &info) != 0 || info.f_blocks == 0)
		return -1;
	const uint64_t unit = info.f_frsize ? info.f_frsize : info.f_bsize;
	char free_text[32], total_text[32];
	lm_size_text((uint64_t)info.f_bavail * unit, free_text, sizeof free_text);
	lm_size_text((uint64_t)info.f_blocks * unit, total_text, sizeof total_text);
	snprintf(out, out_bytes, "%s free of %s", free_text, total_text);
	return 0;
}

void lm_system_open(lm_app *app)
{
	lm_page *page = lm_app_push_page(app, "System", 0);
	if (page == NULL)
		return;
	char text[LM_LABEL_BYTES];
	lm_page_add(page, "Lumen", LM_VERSION, LM_ACT_NONE, 0);
	lm_page_add(page, "Running on", strcmp(lm_platform_name, "xbox360") == 0 ? "Xbox 360" :
		strcmp(lm_platform_name, "xbox") == 0 ? "original Xbox" : "a PC", LM_ACT_NONE, 0);
	lm_kernel_version(text, sizeof text);
	lm_page_add(page, "Kernel", text, LM_ACT_NONE, 0);
	uint64_t free_bytes = 0, total_bytes = 0;
	if (lm_memory(&free_bytes, &total_bytes) == 0) {
		char free_text[32], total_text[32];
		lm_size_text(free_bytes, free_text, sizeof free_text);
		lm_size_text(total_bytes, total_text, sizeof total_text);
		snprintf(text, sizeof text, "%s free of %s", free_text, total_text);
	} else {
		snprintf(text, sizeof text, "unknown");
	}
	lm_page_add(page, "Memory", text, LM_ACT_NONE, 0);
	float celsius[4];
	static const char *const sensors[4] = { "CPU", "GPU", "memory", "board" };
	snprintf(text, sizeof text, "not available");
	if (lm_temperatures(celsius) == 0) {
		size_t n = 0;
		for (int i = 0; i < 4; i++) {
			if (celsius[i] > 0 && n < sizeof text)
				n += (size_t)snprintf(text + n, sizeof text - n, "%s%s %.0f \xC2\xB0" "C", n ? " \xC2\xB7 " : "", sensors[i],
					(double)celsius[i]);
		}
	}
	lm_page_add(page, "Temperatures", text, LM_ACT_NONE, 0);
	if (lm_address(text, sizeof text) != 0)
		snprintf(text, sizeof text, "no network");
	lm_page_add(page, "IP address", text, LM_ACT_NONE, 0);
	lm_disc_info disc = { 0 };
	if (app->disc)
		lm_disc_current(app->disc, &disc);
	if (app->disc == NULL)
		snprintf(text, sizeof text, "none");
	else if (disc.kind == LM_DISC_NONE)
		snprintf(text, sizeof text, "no disc");
	else if (disc.kind == LM_DISC_OTHER)
		snprintf(text, sizeof text, "a disc that isn't a game");
	else if (disc.kind == LM_DISC_AUDIO)
		snprintf(text, sizeof text, "a music CD \xC2\xB7 %d track%s", disc.track_count, disc.track_count == 1 ? "" : "s");
	else
		snprintf(text, sizeof text, "%s game \xC2\xB7 %08X", disc.kind == LM_DISC_360 ? "an Xbox 360" : "an original Xbox",
			(unsigned)disc.title_id);
	lm_page_add(page, "Disc drive", text, LM_ACT_NONE, 0);
	/* Each drive plugged in, and on a PC the one Lumen's folder is on. */
	for (size_t i = 0; i <= lm_drive_count; i++) {
		const char *drive = i < lm_drive_count ? lm_drives[i] : app->base;
		if (i == lm_drive_count && strcmp(lm_platform_name, "xbox360") == 0)
			break;
		if (drive_text(drive, text, sizeof text) != 0)
			continue;
		char label[LM_LABEL_BYTES];
		snprintf(label, sizeof label, "Drive %s", drive);
		lm_page_add(page, label, text, LM_ACT_NONE, 0);
	}
	lm_page_add(page, "Lumen's folder", app->base, LM_ACT_NONE, 0);
	const long titles = app->db ? lm_db_title_count(app->db) : 0;
	if (app->db)
		snprintf(text, sizeof text, "lumen.db \xC2\xB7 %ld game%s known", titles, titles == 1 ? "" : "s");
	else
		snprintf(text, sizeof text, "not open \xC2\xB7 games are scanned at each start");
	lm_page_add(page, "Database", text, LM_ACT_NONE, 0);
	/* The plugins' entries for it: the netcheck plugin's Network check. */
	lm_settings_add_entries(app, page, LM_AREA_SYSTEM);
}

void lm_system_refresh(lm_app *app)
{
	for (size_t i = 0; i < app->depth; i++) {
		lm_page *page = app->stack[i];
		if (page->lua)
			continue;
		for (size_t j = 0; j < page->count; j++) {
			if (page->items[j].action != LM_ACT_FOLDERS)
				continue;
			snprintf(page->items[j].detail, sizeof page->items[j].detail, "%u folder%s",
				(unsigned)app->library.root_count, app->library.root_count == 1 ? "" : "s");
			lm_page_changed(page);
		}
	}
}

int lm_system_activate(lm_app *app, lm_page *page, const lm_item *item)
{
	(void)page;
	if (item->action != LM_ACT_SYSTEM)
		return 0;
	lm_system_open(app);
	return 1;
}
