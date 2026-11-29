/* lm_platform.h on the console, and the controllers, for Lumen (main.cpp). */
#include <arpa/inet.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/net.h"
#include "xsdk/system.h"
#include "xsdk/xam.h"

#include "lm_app.h"
#include "xbox_platform.h"

enum {
	STICK_DEADZONE = 16000,
	CONTROLLERS = 4,
};

/* lm_platform.h */

const char lm_platform_name[] = "xbox360";
const char lm_sep = '\\';
const char *const lm_drives[] = { "hdd:\\", "usb0:\\", "usb1:\\", "usb2:\\", "dvd:\\" };
const size_t lm_drive_count = sizeof lm_drives / sizeof lm_drives[0];

void lm_log(const char *format, ...)
{
	char line[1024];
	va_list args;
	va_start(args, format);
	vsnprintf(line, sizeof line, format, args);
	va_end(args);
	xsdk_log_write("%s", line);
}

uint64_t lm_now_ms(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000;
}

int lm_launch(const char *path, char *error, size_t error_bytes)
{
	xsdk_launch(path, NULL, 0);
	/* Back here only when it couldn't start. */
	snprintf(error, error_bytes, "%s", strerror(errno));
	lm_log("launch: %s failed: %s", path, error);
	return -1;
}

int lm_address(char *text, size_t text_bytes)
{
	struct in_addr address;
	if (xsdk_net_address(&address) != 0 || address.s_addr == 0)
		return -1;
	return inet_ntop(AF_INET, &address, text, (socklen_t)text_bytes) ? 0 : -1;
}

void lm_exit(void)
{
	exit(0);
}

void lm_kernel_version(char *text, size_t text_bytes)
{
	snprintf(text, text_bytes, "%u.%u.%u.%u", (unsigned)XboxKrnlVersion->major, (unsigned)XboxKrnlVersion->minor,
		(unsigned)XboxKrnlVersion->build, (unsigned)XboxKrnlVersion->qfe);
}

/* The pages free for the title, of the console's physical memory, 4 KB each. */
int lm_memory(uint64_t *free_bytes, uint64_t *total_bytes)
{
	MM_QUERY_STATISTICS_RESULT mm = { 0 };
	mm.size = sizeof mm;
	if (!NT_SUCCESS(MmQueryStatistics(&mm)))
		return -1;
	*free_bytes = (uint64_t)mm.title.available_pages * 4096;
	*total_bytes = (uint64_t)mm.total_physical_pages * 4096;
	return 0;
}

/* The SMC has them, through HalSendSMCMessage, which xsdk doesn't import yet. */
int lm_temperatures(float celsius[4])
{
	(void)celsius;
	return -1;
}

/* Controllers: every one connected counts, the d-pad and the left stick both move. */

uint32_t xbox_read_buttons(void)
{
	static const struct {
		uint16_t pad;
		uint32_t bit;
	} map[] = {
		{ INPUT_GAMEPAD_DPAD_UP, LM_IN_UP },
		{ INPUT_GAMEPAD_DPAD_DOWN, LM_IN_DOWN },
		{ INPUT_GAMEPAD_DPAD_LEFT, LM_IN_LEFT },
		{ INPUT_GAMEPAD_DPAD_RIGHT, LM_IN_RIGHT },
		{ INPUT_GAMEPAD_A, LM_IN_A },
		{ INPUT_GAMEPAD_B, LM_IN_B },
		{ INPUT_GAMEPAD_X, LM_IN_X },
		{ INPUT_GAMEPAD_Y, LM_IN_Y },
		{ INPUT_GAMEPAD_START, LM_IN_START },
		{ INPUT_GAMEPAD_BACK, LM_IN_BACK },
		{ INPUT_GAMEPAD_LEFT_SHOULDER, LM_IN_LB },
		{ INPUT_GAMEPAD_RIGHT_SHOULDER, LM_IN_RB },
	};
	uint32_t buttons = 0;
	for (uint32_t user = 0; user < CONTROLLERS; user++) {
		INPUT_STATE input = { 0 };
		if (XamInputGetState(user, 0, &input) != ERROR_SUCCESS)
			continue;
		for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
			if (input.gamepad.buttons & map[i].pad)
				buttons |= map[i].bit;
		if (input.gamepad.thumb_ly > STICK_DEADZONE)
			buttons |= LM_IN_UP;
		if (input.gamepad.thumb_ly < -STICK_DEADZONE)
			buttons |= LM_IN_DOWN;
		if (input.gamepad.thumb_lx < -STICK_DEADZONE)
			buttons |= LM_IN_LEFT;
		if (input.gamepad.thumb_lx > STICK_DEADZONE)
			buttons |= LM_IN_RIGHT;
	}
	return buttons;
}
