#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

const char lm_platform_name[] = "host";
const char lm_sep = '/';
const char *const lm_drives[] = { "/" };
const size_t lm_drive_count = 1;

int lm_path_join(char *out, size_t out_bytes, const char *dir, const char *name)
{
	size_t i = 0;
	while (dir && dir[i] && i + 1 < out_bytes) out[i++] = dir[i];
	if (i && out[i - 1] != '/' && i + 1 < out_bytes) out[i++] = '/';
	while (name && *name && i + 1 < out_bytes) out[i++] = *name++;
	if (i < out_bytes) out[i] = '\0';
	return 0;
}

void lm_log(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	vfprintf(stderr, format, args);
	fputc('\n', stderr);
	va_end(args);
}

uint64_t lm_now_ms(void) { return 0; }
void lm_thread_background(void) {}
