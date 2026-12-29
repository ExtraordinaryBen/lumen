#ifndef LM_PACKAGE_H
#define LM_PACKAGE_H

#include <stddef.h>
#include <stdint.h>

/* What installing something downloaded takes, for plugins (lumen.verify, lumen.sha256, lumen.unzip): a signature or a
 * checksum checked, and a zip or a 7z unpacked, each on a thread of its own so no frame waits for it. */

typedef struct lm_package_job lm_package_job;

typedef struct lm_package_file {
	/* Its name under the folder, folders in it separated by '/'. */
	const char *path;
	/* Its name in the zip, exactly as that has it; NULL when it's path. */
	const char *from;
	uint64_t size;
	/* 64 hex digits. */
	const char *sha256;
} lm_package_file;

/* Each copies what it's given; NULL when there's no memory or thread, or the arguments won't do, with why in error. */

/* Whether signature (DER, ECDSA over SHA-256) is data's under the public key, a PEM. */
lm_package_job *lm_package_verify(const void *data, size_t bytes, const void *signature, size_t signature_bytes,
	const char *key_pem, char *error, size_t error_bytes);
/* A file's SHA-256. */
lm_package_job *lm_package_sha256(const char *path, char *error, size_t error_bytes);
/* The files listed, out of the zip or 7z (whichever it's found to be) into folder, and no others. Each is written as <name>.part and must have its size and
 * SHA-256; only once all do is any put in place, so a bad or cancelled one changes nothing that was there. A 7z
 * takes memory for its biggest block of files, up to 200 MB. */
lm_package_job *lm_package_unzip(const char *zip, const char *folder, const lm_package_file *files, size_t count,
	char *error, size_t error_bytes);

/* 0 while it runs, 1 when it did it, -1 when it didn't, with why in error (as long as the job). */
int lm_package_poll(lm_package_job *job, const char **error);
/* A finished lm_package_sha256's checksum, 64 hex digits. */
const char *lm_package_digest(const lm_package_job *job);
/* Bytes done, and to do (0 when not known). */
void lm_package_progress(lm_package_job *job, uint64_t *done, uint64_t *total);
/* Asks it to stop; it's still to be polled, as it may have finished first. */
void lm_package_cancel(lm_package_job *job);
/* Stops it, waiting for its thread, and frees it. */
void lm_package_free(lm_package_job *job);

/* Whether path stays in the folder it's under and its names suit a FATX disk (with room for ".part"). */
int lm_package_path_ok(const char *path);

#endif
