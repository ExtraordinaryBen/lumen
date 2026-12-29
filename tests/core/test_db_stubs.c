#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "lm_library.h"

const char lm_platform_name[] = "host";
const char lm_sep = '/';
const char *const lm_drives[] = { "/" };
const size_t lm_drive_count = 1;

void lm_log(const char *format, ...) { (void)format; }
uint64_t lm_now_ms(void) { return 0; }
void lm_thread_background(void) {}

const char *lm_game_kind_name(lm_game_kind kind)
{
	switch (kind) {
	case LM_GAME_XEX: return "xex";
	case LM_GAME_GOD: return "god";
	case LM_GAME_ARCADE: return "arcade";
	case LM_GAME_XBOX: return "xbox";
	case LM_GAME_DISC: return "disc";
	case LM_GAME_XBE: return "xbe";
	}
	return "xex";
}

lm_game_kind lm_game_kind_from_name(const char *name)
{
	if (!name) return LM_GAME_XEX;
	if (strcmp(name, "god") == 0) return LM_GAME_GOD;
	if (strcmp(name, "arcade") == 0) return LM_GAME_ARCADE;
	if (strcmp(name, "xbox") == 0) return LM_GAME_XBOX;
	if (strcmp(name, "disc") == 0) return LM_GAME_DISC;
	if (strcmp(name, "xbe") == 0) return LM_GAME_XBE;
	return LM_GAME_XEX;
}
