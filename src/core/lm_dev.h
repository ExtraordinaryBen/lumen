#ifndef LM_DEV_H
#define LM_DEV_H

/* The development server: new builds sent to the console over the network by tools/deploy.py, rather than on a USB
 * drive. Off unless dev.txt is beside lumen.xex, holding a token every request must carry and, after it, a port (7372
 * unless given). On a thread of its own, it takes HTTP:
 *
 *   GET  /?token=T              "Lumen <version>", to see it's there
 *   PUT  /<path>?token=T        the body written to <path> in Lumen's folder, as <path>.part first and then moved;
 *                               lumen.xex, which is running, as lumen-update.xex
 *   POST /restart?token=T       Lumen starts again: lumen-update.xex when there is one, which copies itself over
 *                               lumen.xex and starts that (src/xbox/main.cpp), else lumen.xex
 *
 * Paths are relative, of letters, digits and ". _ - /" only, without "..": nothing outside Lumen's folder is written.
 * Its log lines go to the log, which xsdk's net_log.txt sends over the network too (docs/CONSOLE.md). */

typedef struct lm_dev lm_dev;

/* Starts the server when base has a dev.txt; NULL when it hasn't, or the server can't start (logged). */
lm_dev *lm_dev_start(const char *base);
/* 1, once, after POST /restart. */
int lm_dev_restart_wanted(lm_dev *dev);
/* Whether a reload of the plugins was asked for since the last call (POST /reload: tools/deploy.py --reload). */
int lm_dev_reload_wanted(lm_dev *dev);
/* Stops the server and waits for its thread. */
void lm_dev_stop(lm_dev *dev);

#endif
