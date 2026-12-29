#include "lm_theme.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "lm_app.h"
#include "lm_config.h"
#include "lm_platform.h"

/* The palette's variables, in shell.rcss's order, with what each colours, and Lumen's own values. */
static const struct {
	const char *variable;
	const char *label;
	uint32_t lumen;
} COLORS[LM_THEME_COLORS] = {
	{ "background", "Background", 0x0e1420ff },
	{ "background-end", "Background, bottom", 0x0e1420ff },
	{ "text", "Text", 0xdfe6eeff },
	{ "text-dim", "Dim text", 0x8a97a8ff },
	{ "text-soft", "Hints' text", 0xa9b6c6ff },
	{ "text-faint", "Faint text", 0x6f7d8fff },
	{ "accent", "Accent", 0x4fc3b0ff },
	{ "accent-soft", "Scrollbar", 0x4fc3b0a0 },
	{ "on-accent", "Text on the accent", 0x0e1420ff },
	{ "disc", "The disc in the drive", 0xe8a33cff },
	{ "disc-dim", "The disc, not selected", 0x7a5a24ff },
	{ "surface", "Behind covers", 0x172133ff },
	{ "border", "Covers' borders", 0x263347ff },
	{ "card-text", "Names on cards", 0xc4cfdcff },
	{ "toast", "Notifications", 0x1b2638f0 },
	{ "overlay", "Now Playing's rows", 0x0e1420b0 },
	{ "overlay-text", "Now Playing's text", 0xe6edf5ff },
	{ "track", "Scrollbar's track", 0xffffff12 },
	{ "button-a", "A button", 0x5cc35cff },
	{ "button-b", "B button", 0xe05555ff },
	{ "button-x", "X button", 0x4a90e2ff },
	{ "button-y", "Y button", 0xe8c03cff },
	{ "button-other", "Other buttons", 0xc4cfdcff },
};

enum {
	C_BACKGROUND, C_BACKGROUND_END, C_TEXT, C_TEXT_DIM, C_TEXT_SOFT, C_TEXT_FAINT, C_ACCENT, C_ACCENT_SOFT, C_ON_ACCENT, C_DISC, C_DISC_DIM,
	C_SURFACE, C_BORDER, C_CARD_TEXT, C_TOAST, C_OVERLAY, C_OVERLAY_TEXT, C_TRACK,
};

/* Whole palettes, from a background, text and an accent; the rest are worked out from those (derive). The first is
 * Lumen's own: the stylesheet's defaults. */
static const struct {
	const char *name;
	uint32_t background, text, accent;
} PRESETS[] = {
	{ "Lumen", 0, 0, 0 },
	{ "Midnight", 0x0b1020ff, 0xdde4f5ff, 0x7aa2f7ff },
	{ "Ember", 0x1a1210ff, 0xf3e6dcff, 0xff7a45ff },
	{ "Forest", 0x0f1a14ff, 0xe1eee5ff, 0x6fcf7fff },
	{ "Grape", 0x16101fff, 0xece4f5ff, 0xb18cffff },
	{ "Rose", 0x1b1216ff, 0xf5e4eaff, 0xff6f9cff },
	{ "Graphite", 0x18191bff, 0xe8e8e8ff, 0xd0d4d9ff },
	{ "Daylight", 0xeef1f5ff, 0x1d2430ff, 0x2a7de1ff },
	{ "Paper", 0xf4efe6ff, 0x2b2620ff, 0xc2562cff },
	{ "High contrast", 0x000000ff, 0xffffffff, 0xffd400ff },
};
enum { PRESET_COUNT = sizeof PRESETS / sizeof PRESETS[0] };

/* The colour picker's swatches. */
static const struct {
	const char *name;
	uint32_t color;
} SWATCHES[] = {
	{ "Teal", 0x4fc3b0ff }, { "Mint", 0x7fe0c4ff }, { "Green", 0x5cc35cff }, { "Lime", 0xa8d84aff },
	{ "Yellow", 0xe8c03cff }, { "Amber", 0xe8a33cff }, { "Orange", 0xff7a45ff }, { "Red", 0xe05555ff },
	{ "Pink", 0xff6f9cff }, { "Purple", 0xb18cffff }, { "Indigo", 0x6c6cf0ff }, { "Blue", 0x4a90e2ff },
	{ "Sky", 0x4fb6e8ff }, { "White", 0xffffffff }, { "Silver", 0xc4cfdcff }, { "Grey", 0x8a97a8ff },
	{ "Slate", 0x263347ff }, { "Navy", 0x0e1420ff }, { "Charcoal", 0x18191bff }, { "Black", 0x000000ff },
};
enum { SWATCH_COUNT = sizeof SWATCHES / sizeof SWATCHES[0] };

/* The picker's rows before its swatches. */
enum { ROW_HUE, ROW_SATURATION, ROW_LIGHTNESS, ROW_TYPE, ROW_DEFAULT, ROW_SWATCHES };

static const char LAYOUTS_TITLE[] = "Theme";
static const char SCHEME_TITLE[] = "Color scheme";
static const char PRESETS_TITLE[] = "Color presets";
static const char LAYOUT_COMMENT[] = "The theme: a folder's name in themes, or nothing for Lumen's own look (Settings > Theme).";
static const char COMMENT[] =
	"The color scheme: a colour changed from the theme's, as \"color = <variable> #rrggbbaa\" (Settings > Color scheme).";

void lm_theme_init(lm_theme *theme)
{
	memset(theme, 0, sizeof *theme);
	for (int i = 0; i < LM_THEME_COLORS; i++)
		theme->defaults[i] = COLORS[i].lumen;
	theme->editing = -1;
}

const char *lm_theme_variable(int index)
{
	return index >= 0 && index < LM_THEME_COLORS ? COLORS[index].variable : "";
}

uint32_t lm_theme_color(const lm_theme *theme, int index)
{
	return theme->set[index] ? theme->colors[index] : theme->defaults[index];
}

/* Colours */

static unsigned channel(uint32_t color, int shift)
{
	return (color >> shift) & 0xff;
}

static uint32_t with_alpha(uint32_t color, unsigned alpha)
{
	return (color & 0xffffff00u) | (alpha & 0xff);
}

/* a, t of the way to b; opaque. */
static uint32_t mix(uint32_t a, uint32_t b, float t)
{
	uint32_t out = 0xff;
	for (int shift = 8; shift <= 24; shift += 8) {
		const float value = (float)channel(a, shift) * (1.0f - t) + (float)channel(b, shift) * t;
		out |= (uint32_t)(value + 0.5f) << shift;
	}
	return out;
}

static float brightness(uint32_t color)
{
	return (0.299f * (float)channel(color, 24) + 0.587f * (float)channel(color, 16) + 0.114f * (float)channel(color, 8)) / 255.0f;
}

/* "#4fc3b0", with the alpha only when it isn't opaque: "#4fc3b0a0". */
static void format_color(uint32_t color, char *out, size_t bytes)
{
	if ((color & 0xff) == 0xff)
		snprintf(out, bytes, "#%06x", (unsigned)(color >> 8));
	else
		snprintf(out, bytes, "#%08x", (unsigned)color);
}

/* "#rgb", "#rrggbb" or "#rrggbbaa", the '#' optional. 0 on success; has_alpha says whether the text gave one. */
static int parse_color(const char *text, uint32_t *color, int *has_alpha)
{
	while (isspace((unsigned char)*text))
		text++;
	if (*text == '#')
		text++;
	size_t length = 0;
	while (isxdigit((unsigned char)text[length]))
		length++;
	for (const char *rest = text + length; *rest; rest++)
		if (!isspace((unsigned char)*rest))
			return -1;
	char digits[9] = "";
	if (length == 3) {
		for (int i = 0; i < 3; i++)
			digits[i * 2] = digits[i * 2 + 1] = text[i];
		length = 6;
	} else if (length == 6 || length == 8) {
		memcpy(digits, text, length);
	} else {
		return -1;
	}
	const unsigned long value = strtoul(digits, NULL, 16);
	*has_alpha = length == 8;
	*color = length == 8 ? (uint32_t)value : ((uint32_t)value << 8) | 0xff;
	return 0;
}

/* Hue 0-359, saturation and lightness 0-100. */
static void to_hsl(uint32_t color, int *hue, int *saturation, int *lightness)
{
	const float r = (float)channel(color, 24) / 255.0f, g = (float)channel(color, 16) / 255.0f,
		b = (float)channel(color, 8) / 255.0f;
	const float max = r > g ? (r > b ? r : b) : (g > b ? g : b);
	const float min = r < g ? (r < b ? r : b) : (g < b ? g : b);
	const float l = (max + min) / 2.0f, d = max - min;
	float h = 0.0f, s = 0.0f;
	if (d > 0.0f) {
		s = l > 0.5f ? d / (2.0f - max - min) : d / (max + min);
		if (max == r)
			h = (g - b) / d + (g < b ? 6.0f : 0.0f);
		else if (max == g)
			h = (b - r) / d + 2.0f;
		else
			h = (r - g) / d + 4.0f;
		h *= 60.0f;
	}
	*hue = (int)(h + 0.5f) % 360;
	*saturation = (int)(s * 100.0f + 0.5f);
	*lightness = (int)(l * 100.0f + 0.5f);
}

static float hue_part(float p, float q, float t)
{
	if (t < 0.0f)
		t += 1.0f;
	if (t > 1.0f)
		t -= 1.0f;
	if (t < 1.0f / 6.0f)
		return p + (q - p) * 6.0f * t;
	if (t < 0.5f)
		return q;
	if (t < 2.0f / 3.0f)
		return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
	return p;
}

/* Opaque. */
static uint32_t from_hsl(int hue, int saturation, int lightness)
{
	const float h = (float)hue / 360.0f, s = (float)saturation / 100.0f, l = (float)lightness / 100.0f;
	float r = l, g = l, b = l;
	if (s > 0.0f) {
		const float q = l < 0.5f ? l * (1.0f + s) : l + s - l * s, p = 2.0f * l - q;
		r = hue_part(p, q, h + 1.0f / 3.0f);
		g = hue_part(p, q, h);
		b = hue_part(p, q, h - 1.0f / 3.0f);
	}
	return ((uint32_t)(r * 255.0f + 0.5f) << 24) | ((uint32_t)(g * 255.0f + 0.5f) << 16) |
		((uint32_t)(b * 255.0f + 0.5f) << 8) | 0xff;
}

/* A preset's whole palette. */
static void derive(const lm_theme *theme, int preset, uint32_t out[LM_THEME_COLORS])
{
	memcpy(out, theme->defaults, sizeof theme->defaults);
	if (preset <= 0 || preset >= PRESET_COUNT)
		return;
	const uint32_t bg = PRESETS[preset].background, text = PRESETS[preset].text, accent = PRESETS[preset].accent;
	out[C_BACKGROUND] = bg;
	/* A preset's background is one colour; Background, bottom fades it into another. */
	out[C_BACKGROUND_END] = bg;
	out[C_TEXT] = text;
	out[C_TEXT_DIM] = mix(text, bg, 0.42f);
	out[C_TEXT_SOFT] = mix(text, bg, 0.25f);
	out[C_TEXT_FAINT] = mix(text, bg, 0.55f);
	out[C_ACCENT] = accent;
	out[C_ACCENT_SOFT] = with_alpha(accent, 0xa0);
	/* Text on the accent: the darker of the background and the text on a light accent, the lighter on a dark one. */
	const uint32_t darker = brightness(bg) < brightness(text) ? bg : text;
	out[C_ON_ACCENT] = brightness(accent) > 0.55f ? darker : (darker == bg ? text : bg);
	out[C_DISC_DIM] = mix(theme->defaults[C_DISC], bg, 0.5f);
	out[C_SURFACE] = mix(bg, text, 0.06f);
	out[C_BORDER] = mix(bg, text, 0.13f);
	out[C_CARD_TEXT] = mix(text, bg, 0.12f);
	out[C_TOAST] = with_alpha(mix(bg, text, 0.07f), 0xf0);
	out[C_OVERLAY] = with_alpha(bg, 0xb0);
	out[C_OVERLAY_TEXT] = text;
	out[C_TRACK] = with_alpha(text, 0x12);
}

static int preset_in_use(const lm_theme *theme, int preset)
{
	uint32_t colors[LM_THEME_COLORS];
	derive(theme, preset, colors);
	for (int i = 0; i < LM_THEME_COLORS; i++)
		if (lm_theme_color(theme, i) != colors[i])
			return 0;
	return 1;
}

const char *lm_theme_preset_name(const lm_theme *theme)
{
	for (int p = 0; p < PRESET_COUNT; p++)
		if (preset_in_use(theme, p))
			return PRESETS[p].name;
	return "Custom";
}

/* Themes */

/* A folder's name themes/ can have: letters, digits, '-' and '_', so it's safe in a path and an RCSS file's. */
static int layout_ok(const char *name)
{
	const size_t length = strlen(name);
	if (length == 0 || length >= LM_THEME_NAME)
		return 0;
	for (const char *p = name; *p; p++)
		if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_')
			return 0;
	return 1;
}

/* "night-shelf" as "Night shelf". */
static void layout_label(const char *name, char *out, size_t out_bytes)
{
	snprintf(out, out_bytes, "%s", *name ? name : "Lumen");
	for (char *p = out; *p; p++)
		if (*p == '-' || *p == '_')
			*p = ' ';
	out[0] = (char)toupper((unsigned char)out[0]);
}

void lm_theme_layout_label(const lm_theme *theme, char *out, size_t out_bytes)
{
	layout_label(theme->layout, out, out_bytes);
}

static int by_name(const void *a, const void *b)
{
	return strcmp(a, b);
}

/* The folders in themes/ with a theme.rcss, by name. */
static void find_layouts(lm_app *app)
{
	lm_theme *theme = &app->theme;
	theme->found_count = 0;
	char root[LM_PATH_BYTES];
	if (lm_path_join(root, sizeof root, app->base, "themes") != 0)
		return;
	DIR *dir = opendir(root);
	if (dir == NULL)
		return;
	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL && theme->found_count < LM_THEME_MAX) {
		char folder[LM_PATH_BYTES], file[LM_PATH_BYTES];
		struct stat info;
		if (!layout_ok(entry->d_name) || lm_path_join(folder, sizeof folder, root, entry->d_name) != 0 ||
			lm_path_join(file, sizeof file, folder, "theme.rcss") != 0 || stat(file, &info) != 0 || !S_ISREG(info.st_mode))
			continue;
		snprintf(theme->found[theme->found_count++], LM_THEME_NAME, "%s", entry->d_name);
	}
	closedir(dir);
	qsort(theme->found, (size_t)theme->found_count, sizeof theme->found[0], by_name);
}

/* lumen.ini */

int lm_theme_read(lm_theme *theme, const char *key, const char *value)
{
	const int is_theme = strcmp(key, "theme") == 0;
	if (!is_theme && strcmp(key, "color") != 0)
		return 0;
	if (*value == '\0')
		return 1;
	char name[32];
	size_t length = strcspn(value, " \t");
	if (is_theme && value[length] == '\0') {
		if (!layout_ok(value)) {
			lm_log("config: theme = %s isn't a theme's name; using Lumen's", value);
			return 1;
		}
		snprintf(theme->layout, sizeof theme->layout, "%s", value);
		theme->layout_version++;
		return 1;
	}
	if (is_theme)
		theme->old_lines = 1;
	if (length >= sizeof name) {
		lm_log("config: %s = %s isn't a colour of the theme's", key, value);
		return 1;
	}
	memcpy(name, value, length);
	name[length] = '\0';
	for (int i = 0; i < LM_THEME_COLORS; i++) {
		if (strcmp(name, COLORS[i].variable) != 0)
			continue;
		uint32_t color;
		int has_alpha;
		if (parse_color(value + length, &color, &has_alpha) != 0) {
			lm_log("config: %s = %s: not a colour; using the theme's", key, value);
			return 1;
		}
		theme->colors[i] = color;
		theme->set[i] = 1;
		theme->version++;
		return 1;
	}
	lm_log("config: %s = %s isn't a colour of the theme's", key, value);
	return 1;
}

static int save_layout(lm_app *app)
{
	const char *value = app->theme.layout;
	return lm_config_write(app->base, "theme", &value, *value ? 1 : 0, LAYOUT_COMMENT);
}

/* Every changed colour written as color lines, and those that were theme lines taken out. */
static void save(lm_app *app)
{
	lm_theme *theme = &app->theme;
	char lines[LM_THEME_COLORS][48];
	const char *values[LM_THEME_COLORS];
	size_t count = 0;
	for (int i = 0; i < LM_THEME_COLORS; i++) {
		if (!theme->set[i])
			continue;
		snprintf(lines[count], sizeof lines[count], "%s #%08x", COLORS[i].variable, (unsigned)theme->colors[i]);
		values[count] = lines[count];
		count++;
	}
	int saved = lm_config_write(app->base, "color", values, count, COMMENT) == 0;
	if (saved && theme->old_lines) {
		saved = save_layout(app) == 0;
		theme->old_lines = !saved;
	}
	if (saved)
		lm_log("config: color: %u colour%s changed (%s)", (unsigned)count, count == 1 ? "" : "s", lm_theme_preset_name(theme));
	else
		lm_app_notify(app, "Couldn't save lumen.ini");
}

/* A colour changed, or back to its default when it's the default's. The scrollbar follows the accent while it's the
 * accent's colour. */
static void set_color(lm_theme *theme, int index, uint32_t color)
{
	const uint32_t soft = lm_theme_color(theme, C_ACCENT_SOFT);
	if (index == C_ACCENT && (soft & 0xffffff00u) == (lm_theme_color(theme, C_ACCENT) & 0xffffff00u)) {
		theme->colors[C_ACCENT_SOFT] = with_alpha(color, channel(soft, 0));
		theme->set[C_ACCENT_SOFT] = theme->colors[C_ACCENT_SOFT] != theme->defaults[C_ACCENT_SOFT];
	}
	theme->colors[index] = color;
	theme->set[index] = color != theme->defaults[index];
	theme->version++;
}

/* Pages */

static lm_item *add_color(lm_page *page, const char *label, const char *detail, lm_action action, int arg, uint32_t color)
{
	lm_item *item = lm_page_add(page, label, detail, action, arg);
	if (item) {
		item->swatch = color;
		item->has_swatch = 1;
	}
	return item;
}

static lm_page *find_page(lm_app *app, const char *title)
{
	for (size_t i = 0; i < app->depth; i++)
		if (!app->stack[i]->lua && app->stack[i]->kind == LM_PAGE_LIST && strcmp(app->stack[i]->title, title) == 0)
			return app->stack[i];
	return NULL;
}

static void fill_layouts(lm_app *app, lm_page *page)
{
	const lm_theme *theme = &app->theme;
	lm_page_clear(page);
	lm_page_add(page, "Lumen", theme->layout[0] ? "" : "In use", LM_ACT_LAYOUT, -1);
	for (int i = 0; i < theme->found_count; i++) {
		char label[LM_THEME_NAME];
		layout_label(theme->found[i], label, sizeof label);
		lm_page_add(page, label, strcmp(theme->found[i], theme->layout) == 0 ? "In use" : "", LM_ACT_LAYOUT, i);
	}
	if (page->selected >= page->count)
		page->selected = 0;
}

static void fill_theme(lm_app *app, lm_page *page)
{
	const lm_theme *theme = &app->theme;
	lm_page_clear(page);
	lm_page_add(page, "Presets", lm_theme_preset_name(theme), LM_ACT_THEME_PRESETS, 0);
	char hex[16];
	for (int i = 0; i < LM_THEME_COLORS; i++) {
		const uint32_t color = lm_theme_color(theme, i);
		format_color(color, hex, sizeof hex);
		add_color(page, COLORS[i].label, hex, LM_ACT_THEME_COLOR, i, color);
	}
	if (page->selected >= page->count)
		page->selected = 0;
}

static void fill_presets(lm_app *app, lm_page *page)
{
	lm_page_clear(page);
	for (int p = 0; p < PRESET_COUNT; p++) {
		uint32_t colors[LM_THEME_COLORS];
		derive(&app->theme, p, colors);
		add_color(page, PRESETS[p].name, preset_in_use(&app->theme, p) ? "In use" : "", LM_ACT_THEME_PRESET, p,
			colors[C_ACCENT]);
	}
	if (page->selected >= page->count)
		page->selected = 0;
}

static void fill_picker(lm_app *app, lm_page *page)
{
	const lm_theme *theme = &app->theme;
	const int index = theme->editing;
	const uint32_t color = lm_theme_color(theme, index);
	char text[32];
	lm_page_clear(page);
	snprintf(text, sizeof text, "\xE2\x80\xB9 %d\xC2\xB0 \xE2\x80\xBA", theme->hue);
	add_color(page, "Hue", text, LM_ACT_THEME_HSL, ROW_HUE, color);
	snprintf(text, sizeof text, "\xE2\x80\xB9 %d%% \xE2\x80\xBA", theme->saturation);
	add_color(page, "Saturation", text, LM_ACT_THEME_HSL, ROW_SATURATION, color);
	snprintf(text, sizeof text, "\xE2\x80\xB9 %d%% \xE2\x80\xBA", theme->lightness);
	add_color(page, "Lightness", text, LM_ACT_THEME_HSL, ROW_LIGHTNESS, color);
	format_color(color, text, sizeof text);
	lm_page_add(page, "Type a color code", text, LM_ACT_THEME_TYPE, 0);
	format_color(theme->defaults[index], text, sizeof text);
	add_color(page, theme->set[index] ? "Back to the default" : "The default", text, LM_ACT_THEME_DEFAULT, 0,
		theme->defaults[index]);
	for (int s = 0; s < SWATCH_COUNT; s++) {
		const uint32_t swatch = with_alpha(SWATCHES[s].color, channel(color, 0));
		format_color(swatch, text, sizeof text);
		add_color(page, SWATCHES[s].name, text, LM_ACT_THEME_SWATCH, s, swatch);
	}
}

/* After a change: the picker's rows and the pages under it showing it. */
static void refresh(lm_app *app)
{
	lm_page *page = find_page(app, LAYOUTS_TITLE);
	if (page)
		fill_layouts(app, page);
	if ((page = find_page(app, SCHEME_TITLE)) != NULL)
		fill_theme(app, page);
	if ((page = find_page(app, PRESETS_TITLE)) != NULL)
		fill_presets(app, page);
	lm_settings_refresh(app);
	lm_page *top = lm_app_top(app);
	if (top && top->kind == LM_PAGE_COLOR && app->theme.editing >= 0)
		fill_picker(app, top);
}

/* The colour being edited set from the picker's hue, saturation and lightness, keeping its alpha. */
static void apply_hsl(lm_app *app)
{
	lm_theme *theme = &app->theme;
	const int index = theme->editing;
	const uint32_t color = from_hsl(theme->hue, theme->saturation, theme->lightness);
	set_color(theme, index, with_alpha(color, channel(lm_theme_color(theme, index), 0)));
	theme->dirty = 1;
	refresh(app);
}

/* The colour being edited set as it is, its hue, saturation and lightness worked out again. */
static void apply_color(lm_app *app, uint32_t color)
{
	lm_theme *theme = &app->theme;
	set_color(theme, theme->editing, color);
	to_hsl(color, &theme->hue, &theme->saturation, &theme->lightness);
	theme->dirty = 1;
	refresh(app);
}

static void open_picker(lm_app *app, int index)
{
	if (index < 0 || index >= LM_THEME_COLORS)
		return;
	lm_page *page = lm_app_push_page(app, COLORS[index].label, 0);
	if (page == NULL)
		return;
	page->kind = LM_PAGE_COLOR;
	lm_theme *theme = &app->theme;
	theme->editing = index;
	theme->dirty = 0;
	to_hsl(lm_theme_color(theme, index), &theme->hue, &theme->saturation, &theme->lightness);
	fill_picker(app, page);
}

static void typed(lm_app *app, const char *text, int arg, const char *path)
{
	(void)path;
	lm_theme *theme = &app->theme;
	if (text == NULL || theme->editing != arg)
		return;
	uint32_t color;
	int has_alpha;
	if (parse_color(text, &color, &has_alpha) != 0) {
		char message[LM_LABEL_BYTES];
		snprintf(message, sizeof message, "Not a color code: %s", text);
		lm_app_notify(app, message);
		return;
	}
	if (!has_alpha)
		color = with_alpha(color, channel(lm_theme_color(theme, arg), 0));
	apply_color(app, color);
}

static void apply_preset(lm_app *app, int preset)
{
	if (preset < 0 || preset >= PRESET_COUNT)
		return;
	lm_theme *theme = &app->theme;
	uint32_t colors[LM_THEME_COLORS];
	derive(theme, preset, colors);
	for (int i = 0; i < LM_THEME_COLORS; i++)
		set_color(theme, i, colors[i]);
	save(app);
	refresh(app);
	char message[LM_LABEL_BYTES];
	snprintf(message, sizeof message, "Color scheme: %s", PRESETS[preset].name);
	lm_app_notify(app, message);
}

/* The theme chosen: its index in found, -1 for Lumen's own look. The shell shows it from the next frame. */
static void apply_layout(lm_app *app, int index)
{
	lm_theme *theme = &app->theme;
	if (index >= theme->found_count)
		return;
	/* A theme line is the theme's from here on, so colours kept as those are moved first. */
	if (theme->old_lines)
		save(app);
	snprintf(theme->layout, sizeof theme->layout, "%s", index < 0 ? "" : theme->found[index]);
	theme->layout_version++;
	char label[LM_THEME_NAME], message[LM_LABEL_BYTES];
	lm_theme_layout_label(theme, label, sizeof label);
	snprintf(message, sizeof message, "Theme: %s", label);
	if (save_layout(app) == 0)
		lm_log("config: theme = %s", theme->layout);
	else
		snprintf(message, sizeof message, "Couldn't save lumen.ini");
	refresh(app);
	lm_app_notify(app, message);
}

int lm_theme_activate(lm_app *app, lm_page *page, const lm_item *item)
{
	(void)page;
	lm_theme *theme = &app->theme;
	switch (item->action) {
	case LM_ACT_LAYOUTS: {
		lm_page *opened = lm_app_push_page(app, LAYOUTS_TITLE, 0);
		if (opened) {
			find_layouts(app);
			fill_layouts(app, opened);
		}
		return 1;
	}
	case LM_ACT_LAYOUT:
		apply_layout(app, item->arg);
		return 1;
	case LM_ACT_THEME: {
		lm_page *opened = lm_app_push_page(app, SCHEME_TITLE, 0);
		if (opened)
			fill_theme(app, opened);
		return 1;
	}
	case LM_ACT_THEME_PRESETS: {
		lm_page *opened = lm_app_push_page(app, PRESETS_TITLE, 0);
		if (opened)
			fill_presets(app, opened);
		return 1;
	}
	case LM_ACT_THEME_PRESET:
		apply_preset(app, item->arg);
		return 1;
	case LM_ACT_THEME_COLOR:
		open_picker(app, item->arg);
		return 1;
	case LM_ACT_THEME_HSL:
		return 1;
	case LM_ACT_THEME_TYPE: {
		char hex[16];
		format_color(lm_theme_color(theme, theme->editing), hex, sizeof hex);
		lm_app_ask_text(app, "Color code, as #rrggbb", hex, 10, typed, theme->editing, NULL);
		return 1;
	}
	case LM_ACT_THEME_DEFAULT:
		apply_color(app, theme->defaults[theme->editing]);
		return 1;
	case LM_ACT_THEME_SWATCH:
		if (item->arg >= 0 && item->arg < SWATCH_COUNT)
			apply_color(app, with_alpha(SWATCHES[item->arg].color, channel(lm_theme_color(theme, theme->editing), 0)));
		return 1;
	default:
		return 0;
	}
}

int lm_theme_press(lm_app *app, lm_page *page, uint32_t pressed)
{
	lm_theme *theme = &app->theme;
	if (page->kind != LM_PAGE_COLOR || theme->editing < 0 || page->selected >= page->count)
		return 0;
	const lm_item *item = &page->items[page->selected];
	const uint32_t sideways = pressed & (LM_IN_LEFT | LM_IN_RIGHT | LM_IN_LB | LM_IN_RB);
	if (item->action != LM_ACT_THEME_HSL || sideways == 0)
		return 0;
	const int sign = (sideways & (LM_IN_LEFT | LM_IN_LB)) ? -1 : 1;
	const int big = (sideways & (LM_IN_LB | LM_IN_RB)) != 0;
	if (item->arg == ROW_HUE) {
		theme->hue = ((theme->hue + sign * (big ? 30 : 5)) % 360 + 360) % 360;
	} else {
		int *value = item->arg == ROW_SATURATION ? &theme->saturation : &theme->lightness;
		*value += sign * (big ? 10 : 2);
		*value = *value < 0 ? 0 : *value > 100 ? 100 : *value;
	}
	apply_hsl(app);
	return 1;
}

int lm_theme_back(lm_app *app, lm_page *page)
{
	lm_theme *theme = &app->theme;
	if (page->kind != LM_PAGE_COLOR)
		return 0;
	if (theme->dirty)
		save(app);
	theme->editing = -1;
	theme->dirty = 0;
	lm_app_close_page(app, page->id);
	refresh(app);
	return 1;
}
