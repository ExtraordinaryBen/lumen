/* lm_platform.h on a PC, for the headless runner (main.c): the clock is simulated, so tests are repeatable, and
 * launching only records what would have started. */
#include "platform_host.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char lm_platform_name[] = "host";
const char lm_sep = '/';

uint64_t host_now_ms = 1000;
char host_launched[512];
int host_exited;

void lm_log(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	fputs("log: ", stderr);
	vfprintf(stderr, format, args);
	fputc('\n', stderr);
	va_end(args);
}

uint64_t lm_now_ms(void)
{
	return host_now_ms;
}

int lm_launch(const char *path, char *error, size_t error_bytes)
{
	FILE *file = fopen(path, "rb");
	if (file == NULL) {
		snprintf(error, error_bytes, "no such file");
		return -1;
	}
	fclose(file);
	snprintf(host_launched, sizeof host_launched, "%s", path);
	printf("launched: %s\n", path);
	return 0;
}

int lm_address(char *text, size_t text_bytes)
{
	struct ifaddrs *list;
	if (getifaddrs(&list) != 0)
		return -1;
	int found = -1;
	for (struct ifaddrs *entry = list; entry; entry = entry->ifa_next) {
		if (entry->ifa_addr == NULL || entry->ifa_addr->sa_family != AF_INET)
			continue;
		const struct in_addr *address = &((const struct sockaddr_in *)entry->ifa_addr)->sin_addr;
		if (ntohl(address->s_addr) >> 24 == 127)
			continue;
		if (inet_ntop(AF_INET, address, text, (socklen_t)text_bytes))
			found = 0;
		break;
	}
	freeifaddrs(list);
	return found;
}

void lm_exit(void)
{
	host_exited = 1;
	printf("exited\n");
}
