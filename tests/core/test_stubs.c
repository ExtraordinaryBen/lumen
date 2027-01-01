#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "lm_app.h"
#include "lm_db.h"

void lm_log(const char *format, ...) { (void)format; }
int lm_config_write(const char *base, const char *key, const char *const *values, size_t count, const char *comment) {
	(void)base; (void)key; (void)values; (void)count; (void)comment; return 0; }
size_t lm_app_notify(lm_app *app, const char *text) { (void)app; (void)text; return 0; }
void lm_app_gameshare_restart(lm_app *app) { (void)app; }
void lm_app_gameshare_apply(lm_app *app) { (void)app; }
void lm_app_ftp_apply(lm_app *app) { (void)app; }
void lm_app_ftp_restart(lm_app *app) { (void)app; }
void lm_games_start(lm_app *app) { (void)app; }
void lm_ftp_status_get(lm_ftp *ftp, lm_ftp_status *status) { (void)ftp; memset(status, 0, sizeof *status); }
uint32_t lm_ftp_logins(lm_ftp *ftp, char *peer, size_t peer_bytes) { (void)ftp; if (peer_bytes) peer[0] = 0; return 0; }
void lm_app_ask_text(lm_app *app, const char *title, const char *initial, size_t max_bytes,
	lm_text_done on_done, int arg, const char *path) {
	(void)app; (void)title; (void)initial; (void)max_bytes; (void)on_done; (void)arg; (void)path; }
lm_page *lm_app_push_page(lm_app *app, const char *title, int lua) { (void)app; (void)title; (void)lua; return NULL; }
void lm_app_close_page(lm_app *app, int id) { (void)app; (void)id; }
const char *lm_gameshare_console(void) { return "Xbox 360"; }
void lm_gameshare_destination(lm_gameshare *share, int package, char *path, size_t path_bytes) { (void)share; (void)package; if (path_bytes) path[0] = 0; }
void lm_gameshare_status_get(lm_gameshare *share, lm_gameshare_status *status) { (void)share; memset(status, 0, sizeof *status); }
lm_item *lm_page_add(lm_page *page, const char *label, const char *detail, lm_action action, int arg) { (void)page; (void)label; (void)detail; (void)action; (void)arg; return NULL; }
void lm_page_clear(lm_page *page) { (void)page; }
void lm_page_clamp(lm_page *page) { (void)page; }
void lm_page_changed(lm_page *page) { (void)page; }
void lm_theme_layout_label(const lm_theme *theme, char *out, size_t out_bytes) { (void)theme; if (out_bytes) out[0] = 0; }
const char *lm_theme_preset_name(const lm_theme *theme) { (void)theme; return ""; }
