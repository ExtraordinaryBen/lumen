#ifndef LM_MUSIC_H
#define LM_MUSIC_H

#include <stddef.h>

struct lm_app;
struct lm_page;
struct lm_item;

/* Music (docs/MUSIC.md): albums from the music folders, each a folder of MP3, FLAC, OGG or WAV files, played by the
 * music player (lm_player.h) while Lumen runs. Settings > Music lists them; an album's page plays it; Now Playing
 * shows the track over the visualizer and takes the controls: A pauses, LB and RB change track, left and right move
 * within it, up and down change the visualizer's preset, X shuffles, Y stops. */

enum { LM_MAX_MUSIC_ROOTS = 8 };

/* A lumen.ini "music = <folder>" line; "music =" alone for none. */
void lm_music_add_root(struct lm_app *app, const char *folder);
/* The music folders when lumen.ini has no music lines. */
void lm_music_default_roots(struct lm_app *app);
/* The Music page, its albums scanned. */
void lm_music_open(struct lm_app *app);
/* The music folders changed: the albums looked for again, and the Music page filled again when it's open. */
void lm_music_rescan(struct lm_app *app);
/* How many albums there are in folder (as last looked for), or under it. */
size_t lm_music_albums_in(struct lm_app *app, const char *folder);
/* An item of the music pages chosen: 1 when it was one of theirs. */
int lm_music_activate(struct lm_app *app, struct lm_page *page, const struct lm_item *item);
/* A button on Now Playing (lm_input bits): 1 when it took it. */
int lm_music_press(struct lm_app *app, struct lm_page *page, unsigned pressed);
/* The visualizer's next frame (lm_visual.h), opaque RGBA, while Now Playing is the top page; NULL otherwise. The UI
 * calls it once a frame it draws. */
const unsigned char *lm_music_visual(struct lm_app *app);
/* Once a frame: the pages showing the player brought up to date. */
void lm_music_frame(struct lm_app *app);
/* The music CD in the drive, as an album's page, as A on it in the games opens. */
void lm_music_open_cd(struct lm_app *app);
/* What's in the disc drive changed: the Music page shows the music CD, or doesn't. */
void lm_music_disc_changed(struct lm_app *app);
/* The music stopped, as a game starts. */
void lm_music_stop(struct lm_app *app);
void lm_music_free(struct lm_app *app);

#endif
