#ifndef LUMEN_NXDK_SYS_TYPES_H
#define LUMEN_NXDK_SYS_TYPES_H
#include <stddef.h>
#include <stdint.h>
typedef int64_t off_t;
typedef intptr_t ssize_t;
/* As nxdk's own stat.h has it; an identical typedef twice is fine. */
typedef uint32_t mode_t;
#endif
