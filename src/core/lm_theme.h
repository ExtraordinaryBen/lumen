#ifndef LM_THEME_H
#define LM_THEME_H

#include <stddef.h>
#include <stdint.h>

/* Settings > Theme and Settings > Color scheme.
 *
 * A theme is a layout: themes/<name>/theme.rcss in Lumen's folder, rules the shell puts over Lumen's own stylesheet.
 * The one chosen is kept in lumen.ini as "theme = <name>"; "theme =" for Lumen's own look.
 *
 * A color scheme is the palette, RCSS variables (--accent and the rest, docs/THEMES.md), over whichever theme is on:
 * each can be changed on screen, through a colour picker, and whole palettes chosen from the presets. The shell (src/ui/shell.cpp) sets the changed ones on the page's body as they change, so the screen shows
 * a colour as it's picked, and gives the stylesheet's own values as the defaults. Changes are kept in lumen.ini as
 * "color = <name> #rrggbbaa" lines, one per colour changed; "color =" alone for none. Before there were themes to
 * choose they were "theme = <name> #rrggbbaa" lines, which are still read. Colours are 0xRRGGBBAA. */

enum {
	LM_THEME_COLORS = 23,
	LM_THEME_NAME = 32,
	LM_THEME_MAX = 24,
};

typedef struct lm_theme {
	/* The theme's folder in themes/, "" for Lumen's own look; layout_version goes up when it changes. */
	char layout[LM_THEME_NAME];
	uint32_t layout_version;
	/* The folders in themes/, as the Theme page lists them. */
	char found[LM_THEME_MAX][LM_THEME_NAME];
	int found_count;
	/* lumen.ini has colours as theme lines, from before: the next save moves them. */
	int old_lines;
	/* The stylesheet's values (the shell reads them); until then, Lumen's own palette. */
	uint32_t defaults[LM_THEME_COLORS];
	/* A colour changed from its default, and to what. */
	uint32_t colors[LM_THEME_COLORS];
	unsigned char set[LM_THEME_COLORS];
	/* Goes up with each change, so the shell sets them again. */
	uint32_t version;
	/* The colour the picker is on, -1 when it's closed, as hue (0-360), saturation and lightness (0-100), so a grey
	 * keeps its hue; and whether it's changed since it opened, to save it when it closes. */
	int editing;
	int hue, saturation, lightness;
	int dirty;
} lm_theme;

struct lm_app;
struct lm_page;
struct lm_item;

void lm_theme_init(lm_theme *theme);
/* The variable a colour is, without its "--": "accent". */
const char *lm_theme_variable(int index);
/* A colour as it is now: changed, or its default. */
uint32_t lm_theme_color(const lm_theme *theme, int index);
/* A lumen.ini line's key and value: 1 when it's a theme or color line. */
int lm_theme_read(lm_theme *theme, const char *key, const char *value);
/* The theme's name as the pages show it: "Showcase" for themes/showcase, "Lumen" for Lumen's own look. */
void lm_theme_layout_label(const lm_theme *theme, char *out, size_t out_bytes);
/* "Lumen", another preset's name when the colours are one's, or "Custom". */
const char *lm_theme_preset_name(const lm_theme *theme);
/* An item of the theme's pages chosen: 1 when it was one of its. */
int lm_theme_activate(struct lm_app *app, struct lm_page *page, const struct lm_item *item);
/* The colour picker's buttons: left and right change the selected hue, saturation or lightness, LB and RB more. 1 when
 * they were the picker's. */
int lm_theme_press(struct lm_app *app, struct lm_page *page, uint32_t pressed);
/* B on the colour picker: saved and closed, the Color scheme page showing the change. 1 when it was the picker. */
int lm_theme_back(struct lm_app *app, struct lm_page *page);

#endif
