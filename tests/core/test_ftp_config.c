#include <stdio.h>
#include <string.h>

#include "lm_ftp.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* The server's own, which the config doesn't need. */
int lm_address(char *text, size_t text_bytes) { (void)text; (void)text_bytes; return -1; }

int main(void)
{
	lm_ftp_config cfg;
	lm_ftp_config_init(&cfg);
	CHECK(cfg.port == LM_FTP_PORT);
	CHECK(strcmp(cfg.user, "xbox") == 0);
	CHECK(strcmp(cfg.password, "xbox") == 0);

	CHECK(lm_ftp_read(&cfg, "ftp_port", "2121") == 1);
	CHECK(cfg.port == 2121);
	/* One that isn't a port leaves the default. */
	lm_ftp_config_init(&cfg);
	CHECK(lm_ftp_read(&cfg, "ftp_port", "0") == 1);
	CHECK(cfg.port == LM_FTP_PORT);
	CHECK(lm_ftp_read(&cfg, "ftp_port", "99999") == 1);
	CHECK(cfg.port == LM_FTP_PORT);
	CHECK(lm_ftp_read(&cfg, "ftp_user", "alice") == 1);
	CHECK(strcmp(cfg.user, "alice") == 0);
	CHECK(lm_ftp_read(&cfg, "ftp_password", "secret") == 1);
	CHECK(strcmp(cfg.password, "secret") == 0);
	CHECK(lm_ftp_read(&cfg, "ftp_user", "") == 1);
	CHECK(strcmp(cfg.user, "alice") == 0);
	CHECK(lm_ftp_read(&cfg, "not_ftp", "x") == 0);

	printf(failures ? "%d FAILED\n" : "all ftp config tests passed\n", failures);
	return failures != 0;
}
