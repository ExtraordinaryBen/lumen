/* Sound for the music player (lm_platform.h's lm_audio_*) through nxdk's driver for the console's AC97 controller, which
 * plays 16-bit stereo at 48 kHz from a ring of 32 descriptors, on the analog and digital outputs together.
 *
 * nxdk's callback counts the buffers played, and loses count when they run out, so how many are left is read from the
 * controller itself: the descriptor it's at, and whether it has stopped at the last. Given another after that, it goes
 * on by itself, so a pause is only the player not writing. */
#include <stdint.h>
#include <string.h>

#include <hal/audio.h>
#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>

#include "lm_platform.h"

enum {
	DESCRIPTORS = 32,
	/* 21 ms each. One of them stays free, as the digital output may be a little behind the analog one. */
	BUFFER_FRAMES = 1024,
	BUFFERS = 9,
	QUEUED_MOST = BUFFERS - 1,
	/* Before the first is heard. */
	QUEUED_FIRST = 3,
	BUFFER_BYTES = BUFFER_FRAMES * 2 * (int)sizeof(int16_t),
	WAIT_MS = 1000,
	/* A gap in the writes longer than this was a pause, not the decoding falling behind. */
	PAUSE_MS = 1000,
	REPORT_MS = 5000,
	/* The analog output's registers: the descriptor it's at, and its status, whose lowest bit says it's stopped. */
	REG_CURRENT = 0x114,
	REG_STATUS = 0x116,
	STATUS_STOPPED = 1,
};

static volatile uint8_t *const ac97 = (volatile uint8_t *)0xFEC00000;

static int16_t *buffers[BUFFERS];
static int ready;
static int playing;
/* The buffers handed over since the driver started, how far the next is filled, and how many wait before the start. */
static uint32_t handed;
static int filled;
static int waiting;
/* For the log: when the last buffer went, the times the sound ran dry since the last line about it, and that line's. */
static uint64_t last_ms;
static unsigned dry;
static uint64_t report_ms;

static int queued(void)
{
	if (!playing)
		return waiting;
	if (*(volatile uint16_t *)(ac97 + REG_STATUS) & STATUS_STOPPED)
		return 0;
	return (int)((handed - 1 - ac97[REG_CURRENT]) % DESCRIPTORS) + 1;
}

int lm_audio_open(void)
{
	if (!ready) {
		for (int i = 0; i < BUFFERS; i++) {
			if (buffers[i] == NULL)
				buffers[i] = MmAllocateContiguousMemoryEx(BUFFER_BYTES, 0, 0xFFFFFFFF, 0, PAGE_READWRITE | PAGE_WRITECOMBINE);
			if (buffers[i] == NULL) {
				lm_log("audio: no memory for the sound's buffers");
				return -1;
			}
		}
		XAudioInit(16, 2, NULL, NULL);
		ready = 1;
		lm_log("audio: ready");
	}
	/* The caller is the player's thread: ahead of the drawing, or a slow frame would be heard. It mostly waits. */
	KeSetBasePriorityThread(KeGetCurrentThread(), 1);
	return 0;
}

static void hand_over(void)
{
	const uint64_t now = lm_now_ms();
	if (playing && queued() == 0 && now - last_ms < PAUSE_MS)
		dry++;
	if (dry && now - report_ms >= REPORT_MS) {
		lm_log("audio: ran dry %u time%s", dry, dry == 1 ? "" : "s");
		dry = 0;
		report_ms = now;
	}
	last_ms = now;
	XAudioProvideSamples((unsigned char *)buffers[handed % BUFFERS], BUFFER_BYTES, FALSE);
	handed++;
	filled = 0;
	if (!playing && ++waiting == QUEUED_FIRST) {
		playing = 1;
		waiting = 0;
		XAudioPlay();
	}
}

static int16_t sample(float value)
{
	const float scaled = value * 32767.0f;
	return (int16_t)(scaled > 32767.0f ? 32767.0f : scaled < -32767.0f ? -32767.0f : scaled);
}

void lm_audio_write(const float *frames, size_t count)
{
	if (!ready)
		return;
	while (count > 0) {
		if (filled == 0) {
			const uint64_t start = lm_now_ms();
			while (queued() >= QUEUED_MOST) {
				if (lm_now_ms() - start > WAIT_MS) {
					lm_log("audio: the sound stands still");
					return;
				}
				Sleep(4);
			}
		}
		int16_t *out = buffers[handed % BUFFERS] + 2 * filled;
		size_t n = (size_t)(BUFFER_FRAMES - filled);
		if (n > count)
			n = count;
		for (size_t i = 0; i < 2 * n; i++)
			out[i] = sample(frames[i]);
		frames += 2 * n;
		count -= n;
		filled += (int)n;
		if (filled == BUFFER_FRAMES)
			hand_over();
	}
}

/* The driver and its buffers stay for the next lm_audio_open: nxdk has no way to let go of the interrupt. After it, what's
 * queued is left out and the sound starts as if new. */
void lm_audio_close(void)
{
	if (!ready)
		return;
	XAudioPause();
	ready = 0;
	playing = 0;
	waiting = 0;
	handed = 0;
	filled = 0;
}
