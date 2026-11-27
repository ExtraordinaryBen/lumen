/* System calls newlib and LuaSocket expect that xsdk leaves out. */
#include <stdio.h>
#include <string.h>
#include <sys/times.h>
#include <time.h>
#include <unistd.h>

#include "lm_platform.h"

/* clock(), and so Lua's os.clock: the time Lumen has run, in CLOCKS_PER_SEC ticks (1000), all of it put down as
 * user time, as the kernel keeps no time per process. */
clock_t times(struct tms *buffer)
{
	static uint64_t start_ms;
	const uint64_t now_ms = lm_now_ms();
	if (start_ms == 0)
		start_ms = now_ms;
	const clock_t ticks = (clock_t)(now_ms - start_ms);
	if (buffer)
		*buffer = (struct tms){ ticks, 0, 0, 0 };
	return ticks;
}

/* LuaSocket's socket.dns.gethostname: the console has no host name of its own on the network, so it's "xbox360". */
int gethostname(char *name, size_t length)
{
	const int written = snprintf(name, length, "xbox360");
	return written >= 0 && (size_t)written < length ? 0 : -1;
}
