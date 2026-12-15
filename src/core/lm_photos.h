#ifndef LM_PHOTOS_H
#define LM_PHOTOS_H

#include <stddef.h>
#include <stdint.h>

struct lm_app;
struct lm_page;
struct lm_item;

/* Photos (docs/PHOTOS.md): pictures in the photo folders, or in any folder Files opens, looked at one at a time, full
 * screen. This is the core's half: which pictures there are, which one is open, and the buttons. The shell decodes and
 * draws the open one (src/ui/ui_photos.h), asking here which. Menu > Photos lists the pictures in the photo folders;
 * A on a picture in Files opens the viewer on the pictures beside it. */

enum { LM_MAX_PHOTO_ROOTS = 8 };

/* A lumen.ini "photos = <folder>" line; "photos =" alone for none. */
void lm_photos_add_root(struct lm_app *app, const char *folder);
/* The photo folders when lumen.ini has no photos lines. */
void lm_photos_default_roots(struct lm_app *app);
/* 1 when name ends in what Lumen shows: .jpg, .jpeg, .png, .gif, .webp, .bmp or .tga, any case. */
int lm_photos_is_image(const char *name);
/* The Photos page: the pictures in the photo folders, found now. */
void lm_photos_open(struct lm_app *app);
/* The viewer on the picture at path, among the pictures in its folder. */
void lm_photos_view_file(struct lm_app *app, const char *path);
/* An item of the Photos page chosen: 1 when it was one of its. */
int lm_photos_activate(struct lm_app *app, struct lm_page *page, const struct lm_item *item);
/* A button in the viewer (lm_input bits): left and LB the picture before, right and RB the next, A the caption shown or
 * put away, Y the slideshow started or stopped, X its interval changed (3, 5, 10 or 30 seconds a picture), B stopping the
 * slideshow when one is on. 1 when it took it. */
int lm_photos_press(struct lm_app *app, struct lm_page *page, unsigned pressed);
/* lumen.ini's photo_interval: the slideshow's seconds a picture, 3, 5, 10 or 30. */
void lm_photos_set_interval(struct lm_app *app, const char *value);
/* The slideshow goes on to the next picture, round at the end, with the caption away. For the shell, when the interval is
 * up and that picture is made. */
void lm_photos_advance(struct lm_app *app);
void lm_photos_free(struct lm_app *app);
/* A picture's size as text, "812 KB" or "4.2 MB": lm_size_text counts in whole megabytes, too coarse for most pictures. */
void lm_photos_size_text(uint64_t bytes, char *out, size_t out_bytes);

/* What the viewer shows now, for the shell: the picture open (its file), where it is among the pictures, its folder's
 * name, whether its caption shows (for a few seconds after a change, unless put away), and a number that goes up whenever
 * any of it changes. 0 when no picture is open. */
typedef struct lm_photos_view {
	const char *path;
	const char *folder;
	size_t index;
	size_t count;
	int caption;
	/* The slideshow is on, and its interval in ms. */
	int slideshow;
	uint32_t interval_ms;
	uint32_t version;
} lm_photos_view;
int lm_photos_view_get(struct lm_app *app, lm_photos_view *view);
/* The path of the picture at index, wrapping round; NULL when none is open. For prefetching the ones next to this. */
const char *lm_photos_path(struct lm_app *app, long index);

#endif
