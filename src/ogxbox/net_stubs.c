/* What the original Xbox build doesn't have yet: CD audio and the dev server report "not available" and do nothing, so
 * the rest of the core runs as it does with them switched off. src/core/lm_dev.c is the real one, built for the 360 and
 * the PC. FTP, Game Share, the resolver and HTTP (curl on Mbed TLS) are real here, on lwIP. */
#include <string.h>

#include "lm_app.h"
#include "lm_cd.h"
#include "lm_dev.h"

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
