/* The network features on the original Xbox, until lwIP is wired in: FTP, Game Share, Game Share's games page, the
 * resolver, the dev server and HTTP all report "not available" and do nothing, so the rest of the core runs as it does
 * with them switched off. src/core/lm_ftp.c, lm_gameshare.c, lm_netgames.c, lm_resolve.c, lm_dev.c and lm_http.c are the
 * real ones, built for the 360 and the PC. */
#include <string.h>

#include "lm_app.h"
#include "lm_cd.h"
#include "lm_dev.h"
#include "lm_ftp.h"
#include "lm_gameshare.h"
#include "lm_http.h"
#include "lm_netgames.h"
#include "lm_resolve.h"

#define WHY "not on the original Xbox yet"

/* ---- CD audio: no drive access yet (platform.c), and its disc ID is Mbed TLS's SHA-1 ---- */

int lm_cd_music(const lm_cd_toc *toc, lm_cd_track *tracks, int max)
{
	(void)toc; (void)tracks; (void)max;
	return 0;
}
int lm_cd_tracks(lm_cd_track *tracks, int max)
{
	(void)tracks; (void)max;
	return 0;
}
int lm_cd_disc_id(const lm_cd_toc *toc, char id[LM_CD_ID_BYTES], char *toc_text, size_t toc_bytes)
{
	(void)toc;
	id[0] = 0;
	if (toc_bytes)
		toc_text[0] = 0;
	return -1;
}

/* ---- FTP ---- */

void lm_ftp_config_init(lm_ftp_config *config)
{
	memset(config, 0, sizeof *config);
	config->port = LM_FTP_PORT;
}
int lm_ftp_read(lm_ftp_config *config, const char *key, const char *value)
{
	(void)config; (void)key; (void)value;
	return 0;
}
lm_ftp *lm_ftp_start(const lm_ftp_config *config) { (void)config; return NULL; }
void lm_ftp_stop(lm_ftp *ftp) { (void)ftp; }
void lm_ftp_status_get(lm_ftp *ftp, lm_ftp_status *status)
{
	(void)ftp;
	memset(status, 0, sizeof *status);
	strcpy(status->state, WHY);
}
int lm_ftp_busy(lm_ftp *ftp) { (void)ftp; return 0; }
uint32_t lm_ftp_logins(lm_ftp *ftp, char *peer, size_t peer_bytes)
{
	(void)ftp;
	if (peer_bytes)
		peer[0] = 0;
	return 0;
}

/* ---- Game Share ---- */

void lm_gameshare_config_init(lm_gameshare_config *config)
{
	memset(config, 0, sizeof *config);
	config->port = LM_GAMESHARE_PORT;
}
int lm_gameshare_read(lm_gameshare_config *config, const char *key, const char *value)
{
	(void)config; (void)key; (void)value;
	return 0;
}
lm_gameshare *lm_gameshare_start(const lm_gameshare_config *config, const lm_library *library, const char *base,
	const lm_shared_id *known, size_t known_count, const lm_download *queue, size_t queue_count)
{
	(void)config; (void)library; (void)base; (void)known; (void)known_count; (void)queue; (void)queue_count;
	return NULL;
}
int lm_gameshare_take_ids(lm_gameshare *share, lm_shared_id **ids, size_t *count)
{
	(void)share;
	*ids = NULL;
	*count = 0;
	return 0;
}
int lm_gameshare_take_downloads(lm_gameshare *share, lm_download **downloads, size_t *count)
{
	(void)share;
	*downloads = NULL;
	*count = 0;
	return 0;
}
void lm_gameshare_set_names(lm_gameshare *share, const lm_library *library) { (void)share; (void)library; }
int lm_gameshare_stop(lm_gameshare *share, lm_download **downloads, size_t *count)
{
	(void)share;
	*downloads = NULL;
	*count = 0;
	return 0;
}
int lm_gameshare_busy(lm_gameshare *share) { (void)share; return 0; }
void lm_gameshare_status_get(lm_gameshare *share, lm_gameshare_status *status)
{
	(void)share;
	memset(status, 0, sizeof *status);
	strcpy(status->state, WHY);
}
void lm_gameshare_download_get(lm_gameshare *share, lm_gameshare_download *download)
{
	(void)share;
	memset(download, 0, sizeof *download);
	strcpy(download->state, "idle");
}
uint32_t lm_gameshare_finished(lm_gameshare *share, lm_gameshare_download *download)
{
	(void)share; (void)download;
	return 0;
}
void lm_gameshare_cancel(lm_gameshare *share) { (void)share; }
void lm_gameshare_request(lm_gameshare *share, const uint8_t id[16]) { (void)share; (void)id; }
void lm_gameshare_unqueue(lm_gameshare *share, const uint8_t id[16]) { (void)share; (void)id; }
uint32_t lm_gameshare_queue_version(lm_gameshare *share) { (void)share; return 0; }
void lm_gameshare_queue_get(lm_gameshare *share, lm_download **waiting, size_t *count)
{
	(void)share;
	*waiting = NULL;
	*count = 0;
}
uint32_t lm_gameshare_covers(lm_gameshare *share) { (void)share; return 0; }
uint32_t lm_gameshare_network_version(lm_gameshare *share) { (void)share; return 0; }
void lm_gameshare_network_get(lm_gameshare *share, lm_netgame **games, size_t *count)
{
	(void)share;
	*games = NULL;
	*count = 0;
}
void lm_gameshare_destination(lm_gameshare *share, int package, char *path, size_t path_bytes)
{
	(void)share; (void)package;
	if (path_bytes)
		path[0] = 0;
}

/* ---- Game Share's page of the network's games ---- */

void lm_netgames_add_download(struct lm_app *app, struct lm_page *page) { (void)app; (void)page; }
void lm_netgames_fill(struct lm_app *app, struct lm_page *page) { (void)app; (void)page; }
void lm_netgames_poll(struct lm_app *app) { (void)app; }
void lm_netgames_keep_downloads(struct lm_app *app, const struct lm_download *downloads, size_t count)
{
	(void)app; (void)downloads; (void)count;
}
int lm_netgames_activate(struct lm_app *app, struct lm_page *page, const struct lm_item *item)
{
	(void)app; (void)page; (void)item;
	return 0;
}

/* ---- the resolver, the dev server, HTTP ---- */

lm_resolver *lm_resolver_open(void) { return NULL; }
void lm_resolver_close(lm_resolver *resolver) { (void)resolver; }
int lm_resolve_start(lm_resolver *resolver, const char *name, char *error, size_t error_bytes)
{
	(void)resolver; (void)name;
	if (error_bytes)
		strncpy(error, WHY, error_bytes - 1), error[error_bytes - 1] = 0;
	return -1;
}
int lm_resolve_poll(lm_resolver *resolver, int id, char *address, size_t address_bytes, char *error, size_t error_bytes)
{
	(void)resolver; (void)id;
	if (address_bytes)
		address[0] = 0;
	if (error_bytes)
		strncpy(error, WHY, error_bytes - 1), error[error_bytes - 1] = 0;
	return -1;
}
void lm_resolve_forget(lm_resolver *resolver, int id) { (void)resolver; (void)id; }

lm_dev *lm_dev_start(const char *base) { (void)base; return NULL; }
int lm_dev_restart_wanted(lm_dev *dev) { (void)dev; return 0; }
int lm_dev_reload_wanted(lm_dev *dev) { (void)dev; return 0; }
void lm_dev_stop(lm_dev *dev) { (void)dev; }

lm_http *lm_http_open(const char *cainfo, const char *user_agent, char *error, size_t error_bytes)
{
	(void)cainfo; (void)user_agent;
	if (error_bytes)
		strncpy(error, "HTTP is " WHY, error_bytes - 1), error[error_bytes - 1] = 0;
	return NULL;
}
void lm_http_close(lm_http *http) { (void)http; }
int lm_http_start(lm_http *http, const char *url, const lm_http_options *options, char *error, size_t error_bytes)
{
	(void)http; (void)url; (void)options;
	if (error_bytes)
		strncpy(error, "HTTP is " WHY, error_bytes - 1), error[error_bytes - 1] = 0;
	return -1;
}
int lm_http_poll(lm_http *http, int id, lm_http_result *result)
{
	(void)http; (void)id;
	memset(result, 0, sizeof *result);
	result->error = "HTTP is " WHY;
	return 1;
}
void lm_http_forget(lm_http *http, int id) { (void)http; (void)id; }
