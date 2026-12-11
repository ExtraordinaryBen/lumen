#ifndef LM_XBOX_PLATFORM_H
#define LM_XBOX_PLATFORM_H

#include <stdint.h>

#include "lm_platform.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Every connected controller's buttons as lm_input bits; the d-pad and the left stick both move. */
uint32_t xbox_read_buttons(void);
/* How far down the triggers are, each 0 to 255, the most of any controller's. */
void xbox_read_triggers(int *left, int *right);

#ifdef __cplusplus
}
#endif

#endif
