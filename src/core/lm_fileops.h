#ifndef LM_FILEOPS_H
#define LM_FILEOPS_H

#include <stddef.h>
#include <stdint.h>

#include "lm_library.h"

/* Copying, moving and deleting files and folders on a thread of its own, as copying a few GB on the console takes
 * minutes: the caller looks at its progress each frame and can cancel it. A move within a drive is a rename. */

typedef enum lm_fileop_kind {
	LM_FILEOP_COPY,
	LM_FILEOP_MOVE,
	LM_FILEOP_DELETE,
} lm_fileop_kind;

typedef struct lm_fileop lm_fileop;

typedef struct lm_fileop_progress {
	/* Still adding up what there is to do. */
	int counting;
	int done;
	int cancelled;
	size_t files_done;
	size_t files_total;
	uint64_t bytes_done;
	uint64_t bytes_total;
	/* The file being worked on, its name only. */
	char current[LM_NAME_BYTES];
	/* Why it stopped, when it didn't finish; empty otherwise. */
	char error[192];
} lm_fileop_progress;

/* Starts copying or moving each of sources into the folder destination (a name taken there gets " (2)" and so on),
 * or deleting them (destination NULL). NULL with why in error when it can't start. */
lm_fileop *lm_fileop_start(lm_fileop_kind kind, const char (*sources)[LM_PATH_BYTES], size_t count, const char *destination,
	char *error, size_t error_bytes);
void lm_fileop_progress_get(lm_fileop *op, lm_fileop_progress *progress);
/* Asks it to stop: at the end of the chunk it's on, a file copied in part removed. */
void lm_fileop_cancel(lm_fileop *op);
/* Waits for its thread, then frees it. */
void lm_fileop_free(lm_fileop *op);

#endif
