#ifndef LM_APP_H
#define LM_APP_H

#include <stddef.h>
#include <stdint.h>

#include "lm_cd.h"
#include "lm_dialog.h"
#include "lm_ftp.h"
#include "lm_gameshare.h"
#include "lm_library.h"
#include "lm_music.h"
#include "lm_photos.h"
#include "lm_settings.h"
#include "lm_theme.h"

/* Lumen's core: a stack of pages, each a list, which the controller moves through, the games at its bottom (the main
 * screen: favorites or all games, as covers or a list, by category); the built-in pages (Settings, which Start opens,
 * and those it leads to); and the Lua plugins (lm_lua.c), whose pages sit on the same stack. The platform calls lm_app_frame
 * once a frame with that frame's buttons; the UI (src/ui/shell.cpp) shows the stack's top page as it is then. */

#define LM_VERSION "0.5.5"

enum {
	LM_LABEL_BYTES = 128,
	LM_TITLE_BYTES = 64,
	/* A page's text for when it has no items: a sentence or two, wrapped on screen. */
	LM_EMPTY_BYTES = 256,
	LM_MAX_PAGES = 32,
	LM_MAX_PLUGINS = 64,
	LM_MAX_TOASTS = 4,
	LM_TOAST_MS = 4000,
	/* How far LB and RB move, and left and right in a list. */
	LM_PAGE_STEP = 8,
	/* The lists this long or longer show the triggers' hint. */
	LM_FAST_MIN_ITEMS = 20,
	/* The games' categories besides the kinds of game: the games on the network (Game Share), after the kinds; and the
	 * favorites, before every game. */
	LM_CATEGORY_NETWORK = 100,
	LM_CATEGORY_FAVORITES = 101,
};

typedef enum lm_input {
	LM_IN_UP = 1 << 0,
	LM_IN_DOWN = 1 << 1,
	LM_IN_LEFT = 1 << 2,
	LM_IN_RIGHT = 1 << 3,
	LM_IN_A = 1 << 4,
	LM_IN_B = 1 << 5,
	LM_IN_X = 1 << 6,
	LM_IN_Y = 1 << 7,
	LM_IN_START = 1 << 8,
	LM_IN_BACK = 1 << 9,
	LM_IN_LB = 1 << 10,
	LM_IN_RB = 1 << 11,
} lm_input;

typedef enum lm_action {
	LM_ACT_NONE,
	/* A Lua page's item: lm_lua_select with the page's id and the item's index. */
	LM_ACT_LUA,
	/* A plugin's menu entry, on the Settings page, arg its index in the Lua menu. */
	LM_ACT_MENU,
	/* The games scanned again. */
	LM_ACT_SCAN,
	LM_ACT_LAUNCH,
	LM_ACT_PLUGINS,
	/* A plugin on the Plugins page: its details; and reloading them all (lm_plugins.c). */
	LM_ACT_PLUGIN,
	LM_ACT_PLUGINS_RELOAD,
	/* A plugin's settings (lumen.settings), arg its index in the app's plugins. */
	LM_ACT_PLUGIN_SETTINGS,
	LM_ACT_SYSTEM,
	LM_ACT_EXIT,
	/* The scan folders (lm_folders.c): their page; one of them, arg its index, asked whether to remove it; the browser; a folder in the browser, arg its index; adding the browser's folder, or its marked ones. */
	LM_ACT_FOLDERS,
	LM_ACT_FOLDER,
	LM_ACT_FOLDER_ADD,
	LM_ACT_BROWSE_ENTER,
	/* The Menu (lm_settings.c), which Start opens; a setting, arg its lm_setting_id, moved on to its next value; one of
	 * the Menu's areas' pages, arg which. */
	LM_ACT_SETTINGS,
	LM_ACT_SETTING,
	LM_ACT_AREA,
	/* The file manager (lm_files.c): its page; an entry, arg its index. */
	LM_ACT_FILES,
	LM_ACT_FILE,
	/* The text editor (lm_editor.c): a line, arg its index. */
	LM_ACT_EDIT_LINE,
	/* Music (lm_music.c): its page; an album's, arg its index; playing the open album from a track, arg its index;
	 * shuffled; Now Playing. */
	LM_ACT_MUSIC,
	LM_ACT_MUSIC_ALBUM,
	LM_ACT_MUSIC_PLAY,
	LM_ACT_MUSIC_SHUFFLE,
	LM_ACT_MUSIC_NOW,
	/* The music CD in the drive, as an album. */
	LM_ACT_MUSIC_CD,
	/* The Music folders page (lm_folders.c), from the Music page. */
	LM_ACT_MUSIC_FOLDERS,
	/* The Photos page (lm_photos.c), from the Menu; a picture on it, arg its index in the list, opened in the viewer. */
	LM_ACT_PHOTOS,
	LM_ACT_PHOTO,
	/* The Theme page (lm_theme.c), and a theme on it, arg its index among those found, -1 for Lumen's own look. */
	LM_ACT_LAYOUTS,
	LM_ACT_LAYOUT,
	/* The Color scheme page (lm_theme.c); the presets' page; a preset applied, arg its index; a colour's picker,
	 * arg its index; the picker's hue, saturation or lightness (left and right change it); typing a colour's code;
	 * the colour's default; a swatch, arg its index. */
	LM_ACT_THEME,
	LM_ACT_THEME_PRESETS,
	LM_ACT_THEME_PRESET,
	LM_ACT_THEME_COLOR,
	LM_ACT_THEME_HSL,
	LM_ACT_THEME_TYPE,
	LM_ACT_THEME_DEFAULT,
	LM_ACT_THEME_SWATCH,
	/* Game Share's download in progress (lm_netgames.c): its row on the games, which opens the Download page; stopping it;
	 * a download waiting, arg its index in the app's queue, taken out of the queue. */
	LM_ACT_DOWNLOAD,
	LM_ACT_DOWNLOAD_STOP,
	LM_ACT_DOWNLOAD_UNQUEUE,
	/* Game Share's settings (lm_settings.c): its name, typed; the page of where downloads go; one of its folders, arg
	 * the library's root's index, or -1 for the first game folder that's there. */
	LM_ACT_GAMESHARE_NAME,
	LM_ACT_GAMESHARE_FOLDERS,
	LM_ACT_GAMESHARE_FOLDER,
	/* The FTP server's login on the Settings page (lm_settings.c): its user and its password, each typed. */
	LM_ACT_FTP_USER,
	LM_ACT_FTP_PASSWORD,
	/* A game on the network, arg its index in the app's net, which opens its page; downloading it. */
	LM_ACT_NETGAME,
	LM_ACT_NETGAME_GET,
	/* A game's page (lm_games.c): a favorite or not; its folder in Files; a plugin's action, arg its index among
	 * lumen.game_action's. */
	LM_ACT_GAME_FAVORITE,
	LM_ACT_GAME_FOLDER,
	LM_ACT_GAME_ACTION,
} lm_action;

/* A small picture before an item's label, saying what it is (ui/images/icons, docs/HIG.md). */
typedef enum lm_icon {
	LM_ICON_NONE,
	LM_ICON_DRIVE,
	LM_ICON_FOLDER,
	LM_ICON_FILE,
	LM_ICON_TEXT,
	LM_ICON_PICTURE,
	LM_ICON_MUSIC,
	LM_ICON_PROGRAM,
	LM_ICON_ARCHIVE,
	/* A marked entry's, in place of its own. */
	LM_ICON_MARK,
} lm_icon;

typedef struct lm_item {
	char label[LM_LABEL_BYTES];
	char detail[LM_LABEL_BYTES];
	lm_action action;
	int arg;
	/* A colour shown before the label (the theme editor's), 0xRRGGBBAA, when has_swatch is set. */
	uint32_t swatch;
	int has_swatch;
	lm_icon icon;
	/* A picture shown beside the list while it's selected (a plugin's item's image): 1 + its index in the page's
	 * images, 0 for none. */
	int image;
} lm_item;

typedef enum lm_page_kind {
	LM_PAGE_LIST,
	/* The main screen, the games: each item's arg is its game's index, and it can show as covers. */
	LM_PAGE_GAMES,
	/* The folder browser: X marks a folder, B goes up. */
	LM_PAGE_BROWSE,
	/* The file manager: X marks, Y offers an entry's actions and Start the folder's, B goes up. */
	LM_PAGE_FILES,
	/* The text editor: A edits a line, Y offers a line's actions, X saves, B closes. */
	LM_PAGE_EDITOR,
	/* Now Playing: A pauses, LB and RB change track, left and right move within it, X shuffles, Y stops. */
	LM_PAGE_PLAYER,
	/* The theme editor's colour picker: left and right, LB and RB, change the hue, saturation or lightness. */
	LM_PAGE_COLOR,
	/* The photo viewer (lm_photos.c): one picture full screen, drawn by the shell. Left and right, LB and RB change
	 * picture, A shows or puts away its caption. */
	LM_PAGE_PHOTO,
} lm_page_kind;

typedef struct lm_page {
	int id;
	lm_page_kind kind;
	/* Made by a plugin, whose Lua side holds its actions. */
	int lua;
	char title[LM_TITLE_BYTES];
	char empty[LM_EMPTY_BYTES];
	/* A few words on the page as a whole, at the footer's right: "12 items · 4.1 GB free". Empty for none. */
	char status[LM_TITLE_BYTES];
	/* Files and the folder browser at the drives, above which there's nothing. */
	int at_drives;
	lm_item *items;
	size_t count;
	size_t capacity;
	size_t selected;
	/* Goes up whenever the title, the empty text, the status or the items change, so the UI knows to remake the page. */
	uint32_t version;
	/* The pictures its items show (lm_page_add_image), and the one shown beside the list when the selected item has
	 * none, "" for none: image files, by full path. */
	char (*images)[LM_PATH_BYTES];
	size_t image_count;
	char picture[LM_PATH_BYTES];
} lm_page;

typedef struct lm_plugin {
	char name[64];
	char dir[LM_PATH_BYTES];
	int ok;
	char message[LM_LABEL_BYTES];
	/* What lumen.about said of it, for the Plugins page; empty when it didn't. */
	char description[LM_LABEL_BYTES];
	char version[32];
	char author[64];
} lm_plugin;

typedef struct lm_toast {
	char text[LM_LABEL_BYTES];
	uint64_t until_ms;
} lm_toast;

/* A game on the network, as the games show it: gone_ms is when its console stopped sharing it, 0 while one does; it's
 * shown greyed for a minute after. */
typedef struct lm_app_netgame {
	lm_netgame game;
	uint64_t gone_ms;
} lm_app_netgame;

/* Where a plugin's menu entry goes (lumen.menu's area): a page of the Menu's. */
typedef enum lm_area {
	LM_AREA_PLUGINS,
	LM_AREA_GAMES,
	LM_AREA_MUSIC,
	LM_AREA_GAMESHARE,
	LM_AREA_SYSTEM,
} lm_area;

typedef struct lm_menu_entry {
	char label[LM_LABEL_BYTES];
	lm_area area;
} lm_menu_entry;

struct lm_lua;
struct lm_db;
struct lm_browse;
struct lm_files;
struct lm_editor;
struct lm_disc;
struct lm_app;

/* What to do with text asked for (lm_app_ask_text): text is NULL when it was cancelled; arg and path as given. */
typedef void (*lm_text_done)(struct lm_app *app, const char *text, int arg, const char *path);

typedef struct lm_app {
	/* Where Lumen's own files are: lib\, plugins\ and lumen.ini. */
	char base[LM_PATH_BYTES];
	lm_library library;
	/* lumen.db (lm_db.h); NULL when it couldn't be opened, and then the library is scanned at each start. */
	struct lm_db *db;
	lm_page *stack[LM_MAX_PAGES];
	size_t depth;
	int next_page_id;
	struct lm_lua *lua;
	lm_plugin plugins[LM_MAX_PLUGINS];
	size_t plugin_count;
	lm_menu_entry *menu;
	size_t menu_count;
	int menu_dirty;
	lm_toast toasts[LM_MAX_TOASTS];
	uint64_t now_ms;
	uint32_t held;
	uint64_t repeat_at_ms;
	/* The games show as covers rather than a list (the Games show as setting). */
	int covers;
	/* What the main screen shows (LB and RB go through those there are): the favorites (LM_CATEGORY_FAVORITES), every
	 * game (-1), the games of one kind (an lm_game_kind), or the games on the network (LM_CATEGORY_NETWORK). */
	int category;
	/* A game's page, which Y on a game opens (lm_games.c): its game, by path, as the library may change under it. */
	char game_page_path[LM_PATH_BYTES];
	int game_page_id;
	/* lumen.ini has scan lines, even an empty one: then its folders are used, not the defaults. */
	int scan_set;
	/* Each setting's value, an index into its choices (lm_settings.c). */
	int settings[LM_SETTING_COUNT];
	/* The theme chosen and the color scheme (lm_theme.c). */
	lm_theme theme;
	/* The folder browser's state while it's open (lm_folders.c). */
	struct lm_browse *browse;
	/* The file manager's (lm_files.c) and the text editor's (lm_editor.c). */
	struct lm_files *files;
	struct lm_editor *editor;
	/* The disc drive, watched (lm_disc.c); NULL on a PC without one. What was in it last, an lm_disc_kind. */
	struct lm_disc *disc;
	int disc_kind;
	/* The music CD in the drive's details, as far as they're known (its disc_id empty without one). */
	lm_cd_info cd;
	/* Goes up when covers may have changed (a plugin fetched some, a CD's details came, or X scanned again), so the UI
	 * looks again. */
	uint32_t art_version;
	/* Goes up when the clock or time zone is set, so the page shows the new time at once. */
	uint32_t clock_version;
	/* The Guide or a dialog of XAM's is showing (lm_system_ui_open): a launch or an exit waits for it to close. */
	int system_ui;
	char pending_launch[LM_PATH_BYTES];
	/* The path launched last, from lumen.db: the main screen starts on its game when it shows it. */
	char last_launched[LM_PATH_BYTES];
	int pending_exit;
	/* Photos (lm_photos.c): the photo folders, lumen.ini's photos lines or the defaults, and the pictures' list and
	 * the viewer's state. */
	char photo_roots[LM_MAX_PHOTO_ROOTS][LM_PATH_BYTES];
	size_t photo_root_count;
	int photos_set;
	/* The slideshow's seconds a picture, 3, 5, 10 or 30 (lumen.ini's photo_interval); 0 until set, which is 5. */
	int photo_interval;
	struct lm_photos *photos;
	/* Music (lm_music.c): the music folders, lumen.ini's music lines or the defaults, and the albums and player. */
	char music_roots[LM_MAX_MUSIC_ROOTS][LM_PATH_BYTES];
	size_t music_root_count;
	int music_set;
	struct lm_music *music;
	/* The FTP server while it runs (the FTP server setting), and lumen.ini's ftp_* lines; what Settings last showed of
	 * it, to show it again when it changes, and how many logins it had. */
	struct lm_ftp *ftp;
	lm_ftp_config ftp_config;
	char ftp_shown[128];
	uint32_t ftp_logins;
	/* Game Share's node while it runs (the Game Share setting), and lumen.ini's gameshare_* lines. */
	struct lm_gameshare *gameshare;
	lm_gameshare_config gameshare_config;
	/* Game Share's download, as its node had it at the last look (every DOWNLOAD_POLL_MS), and how it's shown: its
	 * percentage (-1 while there's none to show), its progress ("42% · 3.0 GB of 7.0 GB"), what its card says ("42%")
	 * and the header's line ("Modern Warfare 2 · 42%"). download_version goes up when what's shown changes. A download
	 * that's active has a row on the games, after the disc. */
	lm_gameshare_download download;
	int download_percent;
	char download_progress[LM_LABEL_BYTES];
	char download_card[32];
	char download_header[LM_LABEL_BYTES];
	uint32_t download_version;
	uint64_t download_poll_ms;
	/* Game Share's start: when its scan of the game folders began (0 when it isn't scanning), and the slot of the
	 * toast saying it's starting up while one shows (gameshare_toast set). */
	uint64_t gameshare_scan_ms;
	int gameshare_toast;
	size_t gameshare_toast_slot;
	/* How many games Game Share's last scan found to share; and its ids as lumen.db has them, read when it starts,
	 * so a scan's are written only when they differ, without reading them back. */
	size_t gameshare_games;
	lm_shared_id *shared_ids;
	size_t shared_id_count;
	/* The downloads waiting their turn behind the one running, as Game Share had them at the last look, and its
	 * version of them; and how many downloads had ended, done or failed, at the last look. */
	lm_download *queue;
	size_t queue_count;
	uint32_t queue_version;
	uint32_t downloads_ended;
	/* The games on the network, by title, those gone in the last minute among them; Game Share's version of them when
	 * last taken; and the one whose page is open. */
	lm_app_netgame *net;
	size_t net_count;
	uint32_t net_version;
	/* A scan of the game folders on a thread of its own, while the games show from lumen.db (lm_library.h), and when
	 * it started; NULL when none runs. */
	struct lm_library_scan_job *scan_job;
	uint64_t scan_started_ms;
	/* The development server, with dev.txt beside lumen.xex (lm_dev.h); NULL without. */
	struct lm_dev *dev;
	/* Covers Game Share has had from other consoles, when last looked. */
	uint32_t covers_received;
	uint8_t net_open_id[16];
	int net_page_id;
	/* A game asked for during a download, which stops it: started if it's asked for again before then. */
	char confirm_launch[LM_PATH_BYTES];
	uint64_t confirm_until_ms;
	/* The triggers' depths (lm_app_set_triggers), and their scrolling: which way (-1 up, 1 down, 0 none), when it began
	 * and was last stepped, and the fraction of an item owed, in thousandths. */
	int trigger[2];
	int scroll_dir;
	uint64_t scroll_since_ms;
	uint64_t scroll_last_ms;
	uint32_t scroll_owed;
	/* The dialog over the page (lm_dialog.h), which has the buttons while it's open. */
	lm_dialog dialog;
	/* Text being asked for: until it's given, the buttons do nothing. */
	struct {
		int active;
		lm_text_done done;
		int arg;
		char path[LM_PATH_BYTES];
	} ask;
} lm_app;

/* Reads lumen.ini under base, scans the library, starts Lua and loads the plugins. 0 on success; the app runs even
 * when Lua or a plugin fails, showing why. */
int lm_app_init(lm_app *app, const char *base);
/* One frame: buttons is the lm_input bits held now; the app works out presses and repeats itself. */
void lm_app_frame(lm_app *app, uint64_t now_ms, uint32_t buttons);
/* How far down the triggers are, each 0 to 255, for the frame to come: they scroll the page, a light touch one item and
 * the further down, the faster (lm_app.c, "The triggers"). Called before lm_app_frame; not calling it leaves them up. */
void lm_app_set_triggers(lm_app *app, int left, int right);
void lm_app_free(lm_app *app);

/* For lm_lua.c and tests. */
/* What's told of a setting that couldn't be kept: it's in effect all the same. */
#define LM_NOT_SAVED "Can't write lumen.ini, so this lasts only until Lumen closes"

/* Returns the toast's slot, for one kept showing (as Game Share's start is) by moving its until_ms on. */
size_t lm_app_notify(lm_app *app, const char *text);
lm_page *lm_app_push_page(lm_app *app, const char *title, int lua);
lm_page *lm_app_find_page(lm_app *app, int id);
/* Takes the page off the stack wherever it is, and frees it. */
void lm_app_close_page(lm_app *app, int id);
lm_item *lm_page_add(lm_page *page, const char *label, const char *detail, lm_action action, int arg);
void lm_page_clear(lm_page *page);
/* An image file for an item to show (its image), by full path: 1 + its index, or 0 when there's no memory. */
int lm_page_add_image(lm_page *page, const char *path);
/* The picture shown beside the list: the selected item's image, else the page's picture; NULL for none. */
const char *lm_page_picture(const lm_page *page);
/* For a change made to the page's title or empty text directly. */
void lm_page_changed(lm_page *page);
/* The selection kept within the page's items. */
void lm_page_clamp(lm_page *page);
/* A size as people read it: "812 MB", "12.3 GB". */
void lm_size_text(uint64_t bytes, char *out, size_t out_bytes);
lm_page *lm_app_top(lm_app *app);
/* Names a title, as a plugin does: stored in the database, and the library renamed and sorted again. 0 on success. */
int lm_app_set_title(lm_app *app, uint32_t title_id, const char *name);
/* Asks for a line of text through the platform (the on-screen keyboard on the console), then calls done with it, or
 * with NULL when it's cancelled or can't be asked; arg and path are passed through. */
void lm_app_ask_text(lm_app *app, const char *title, const char *initial, size_t max_bytes, lm_text_done done, int arg,
	const char *path);
/* Starts the .xex or package at path, ending Lumen: at once, or once the Guide closes when it's showing, as ending
 * under it hangs the console. 0 when started or waiting; -1 with why in error. */
int lm_app_launch(lm_app *app, const char *path, char *error, size_t error_bytes);
/* Ends Lumen, back to the dashboard: at once, or once the Guide closes. */
void lm_app_exit(lm_app *app);
/* Turns the console off, or starts it again when restart is 1; back only if it can't, with why in error. */
int lm_app_power(lm_app *app, int restart, char *error, size_t error_bytes);
/* A music CD's details, from a plugin: kept in lumen.db, and shown at once when it's the CD in the drive. */
void lm_app_set_cd_info(lm_app *app, const lm_cd_info *info);
/* Game Share's node started or stopped, as its setting says. */
void lm_app_gameshare_apply(lm_app *app);
/* The FTP server started or stopped, as its setting says; or started again, after its login changed. */
void lm_app_ftp_apply(lm_app *app);
void lm_app_ftp_restart(lm_app *app);
/* The FTP server stopped, when it runs: as a game starts, or Lumen ends. */
void lm_app_ftp_stop(lm_app *app);
/* Game Share's node started again, when it runs, to share the game folders and its settings as they are now. A
 * download running stops and carries on, from where it got to, once it's started. */
void lm_app_gameshare_restart(lm_app *app);
/* Game Share's node stopped, when it runs, the downloads it had still to do kept in lumen.db. */
void lm_app_gameshare_stop(lm_app *app);
/* The library scanned again, with a notification of how many games were found. */
void lm_app_rescan(lm_app *app);
/* As if the buttons were pressed this frame, for tests. */
void lm_app_press(lm_app *app, uint32_t buttons);

#endif
