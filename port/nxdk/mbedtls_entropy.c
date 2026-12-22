/* Mbed TLS's entropy source on the original Xbox (MBEDTLS_ENTROPY_HARDWARE_ALT): nxdk's rand_s, which hashes the console's
 * EEPROM (its serial and keys, different on each console) with the performance counter on every call. It isn't a hardware
 * generator, as nxdk's own comment says, but it is what the kernel gives; Mbed TLS mixes it with its other sources. */
#include <mbedtls/entropy.h>
#include <stdlib.h>

/* nxdk declares it for Windows builds only (stdlib.h, _CRT_RAND_S). */
int rand_s(unsigned int *value);

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
	(void)data;
	size_t written = 0;
	while (written < len) {
		unsigned int value;
		if (rand_s(&value) != 0)
			return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
		for (size_t i = 0; i < 4 && written < len; i++, value >>= 8)
			output[written++] = (unsigned char)value;
	}
	*olen = written;
	return 0;
}

/* The clock Mbed TLS asks for (MBEDTLS_PLATFORM_MS_TIME_ALT), milliseconds since the console started, as its timeouts
 * and session expiry want a monotonic one. */
#include <mbedtls/platform_time.h>
#include <time.h>

mbedtls_ms_time_t mbedtls_ms_time(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (mbedtls_ms_time_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}
