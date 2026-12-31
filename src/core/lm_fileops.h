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
	/* Only added up: how many files and folders there are, and their size. */
	LM_FILEOP_MEASURE,
} lm_fileop_kind;

/* What to do with a source whose name is taken in the destination. */
typedef enum lm_fileop_clash {
	/* The new one is named "name (2).ext" and so on. */
	LM_CLASH_KEEP_BOTH,
	/* The new one takes its place. A folder is merged into the one there, its files replacing those of the same name and
	 * the others staying. What can't be replaced so, as a folder by a file, is kept beside it as above. */
	LM_CLASH_REPLACE,
	/* It's left where it is. */
	LM_CLASH_SKIP,
} lm_fileop_clash;

typedef struct lm_fileop lm_fileop;

typedef struct lm_fileop_progress {
	/* Still adding up what there is to do. */
	int counting;
	int done;
	int cancelled;
	size_t files_done;
	size_t files_total;
	size_t folders_total;
	/* Sources left out, their names being taken (LM_CLASH_SKIP). */
	size_t skipped;
	uint64_t bytes_done;
	uint64_t bytes_total;
	/* The file being worked on, its name only. */
	char current[LM_NAME_BYTES];
	/* Why it stopped, when it didn't finish; empty otherwise. */
	char error[192];
} lm_fileop_progress;

/* How many of sources have a name that's taken in the folder destination, the first one's index in first. One that's in
 * that folder itself doesn't count: copied it's always kept beside itself, and moved it stays. */
size_t lm_fileop_clashes(const char (*sources)[LM_PATH_BYTES], size_t count, const char *destination, size_t *first);
/* Whether two paths are the same, as the platform's drives have it: FATX ignores case. */
int lm_fileop_same_path(const char *a, const char *b);
/* Starts copying or moving each of sources into the folder destination, clash saying what to do about names taken there;
 * or deleting or measuring them (destination NULL). NULL with why in error when it can't start. A file being replaced
 * stays as it was until the new one is whole. */
lm_fileop *lm_fileop_start(lm_fileop_kind kind, const char (*sources)[LM_PATH_BYTES], size_t count, const char *destination,
	lm_fileop_clash clash, char *error, size_t error_bytes);
void lm_fileop_progress_get(lm_fileop *op, lm_fileop_progress *progress);
/* Asks it to stop: at the end of the chunk it's on, a file copied in part removed. */
void lm_fileop_cancel(lm_fileop *op);
/* Waits for its thread, then frees it. */
void lm_fileop_free(lm_fileop *op);

#endif
