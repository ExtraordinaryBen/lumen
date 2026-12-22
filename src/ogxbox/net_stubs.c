/* What the original Xbox build doesn't have yet: CD audio, the dev server and HTTP (curl and Mbed TLS) report "not
 * available" and do nothing, so the rest of the core runs as it does with them switched off. src/core/lm_dev.c and
 * lm_http.c are the real ones, built for the 360 and the PC. FTP, Game Share and the resolver are real here, on lwIP. */
#include <string.h>

#include "lm_app.h"
#include "lm_cd.h"
#include "lm_dev.h"
#include "lm_http.h"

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

/* ---- the dev server and HTTP ---- */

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
