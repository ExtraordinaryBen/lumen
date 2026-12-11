#ifndef LM_FTP_H
#define LM_FTP_H

#include <stddef.h>
#include <stdint.h>

#include "lm_library.h"

/* Lumen's FTP server (docs/FTP.md): the console's drives to an FTP client on the LAN, for copying games, covers and
 * music over, while Lumen runs and only then, as a game starting ends it. It runs on threads of its own: one to accept
 * connections and one for each client (up to LM_FTP_MAX_CLIENTS), so Lumen's frames never wait on a transfer. On the
 * console the root of what it shows is the list of drives (/hdd, /usb0, /usb1, /usb2, /dvd); on a PC, the folder in
 * the config. Passive and active modes, the usual commands (LIST, MLSD, RETR, STOR, APPE, REST, SIZE, MDTM, DELE, MKD,
 * RMD, RNFR and RNTO, SITE CHMOD taken and ignored), one login. Off until the ftp setting turns it on: its login is a
 * plain user and password for a home network you trust. */

enum {
	LM_FTP_PORT = 21,
	LM_FTP_MAX_CLIENTS = 3,
	LM_FTP_CREDENTIAL_BYTES = 33,
};

/* lumen.ini's ftp_* lines. The on/off setting is the "ftp" one (lm_settings.h). */
typedef struct lm_ftp_config {
	uint16_t port;
	char user[LM_FTP_CREDENTIAL_BYTES];
	char password[LM_FTP_CREDENTIAL_BYTES];
	/* A PC's FTP root, a folder; empty on the console, which shows its drives. */
	char root[LM_PATH_BYTES];
} lm_ftp_config;

typedef struct lm_ftp lm_ftp;

void lm_ftp_config_init(lm_ftp_config *config);
/* A lumen.ini line: 1 when key is one of the FTP server's (ftp_port, ftp_user, ftp_password). */
int lm_ftp_read(lm_ftp_config *config, const char *key, const char *value);

/* Starts the server's thread: it waits for the console's network, then listens. NULL when it couldn't start. */
lm_ftp *lm_ftp_start(const lm_ftp_config *config);
/* Closes the connections, ending any transfer, stops the threads and waits for them. */
void lm_ftp_stop(lm_ftp *ftp);

typedef struct lm_ftp_status {
	/* 1 once it listens; until then state says why not. */
	int running;
	char state[64];
	/* "ftp://192.168.1.184:21" once it listens. */
	char address[64];
	unsigned clients;
	/* Transfers running now. */
	unsigned transfers;
} lm_ftp_status;

void lm_ftp_status_get(lm_ftp *ftp, lm_ftp_status *status);
/* 1 while a transfer runs: starting a game then asks first, as it does for a download. */
int lm_ftp_busy(lm_ftp *ftp);
/* How many logins there have been, and the last one's address as text, for a notification. */
uint32_t lm_ftp_logins(lm_ftp *ftp, char *peer, size_t peer_bytes);

#endif
