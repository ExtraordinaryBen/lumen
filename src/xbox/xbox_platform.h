#ifndef LM_XBOX_PLATFORM_H
#define LM_XBOX_PLATFORM_H

#include <stdint.h>

#include "lm_platform.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Every connected controller's buttons as lm_input bits; the d-pad and the left stick both move. */
uint32_t xbox_read_buttons(void);

#ifdef __cplusplus
}
#endif

#endif
