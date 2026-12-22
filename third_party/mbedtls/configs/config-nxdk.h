/**
 * \file config-nxdk.h
 *
 * \brief What the original Xbox port through nxdk changes from the default configuration: TLS 1.2 only, as on the 360
 *        (config-xsdk.h); entropy from the console's rand_s (port/nxdk/mbedtls_entropy.c) rather than a platform source;
 *        and no mbedtls_net_* (curl brings its own sockets). CMake appends it to the default configuration as
 *        MBEDTLS_USER_CONFIG_FILE when building for nxdk.
 */
/*
 *  Copyright The Mbed TLS Contributors
 *  SPDX-License-Identifier: Apache-2.0 OR GPL-2.0-or-later
 */
#undef MBEDTLS_SSL_PROTO_TLS1_3
#undef MBEDTLS_SSL_TLS1_3_COMPATIBILITY_MODE
#undef MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_ENABLED
#undef MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL_ENABLED
#undef MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_EPHEMERAL_ENABLED

#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT
#undef MBEDTLS_NET_C
#undef MBEDTLS_TIMING_C
#undef MBEDTLS_HAVE_ASM

/* No VIA PadLock, no x86 AES-NI: the console's CPU is a Pentium III. */
#undef MBEDTLS_PADLOCK_C
#undef MBEDTLS_AESNI_C

#define MBEDTLS_PLATFORM_MS_TIME_ALT
