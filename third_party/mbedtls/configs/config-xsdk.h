/**
 * \file config-xsdk.h
 *
 * \brief What the Xbox 360 port through xsdk changes from the default
 *        configuration (docs/README-xsdk.md): TLS 1.2 only, which is what the
 *        port is set up and checked for. CMake appends it to the default
 *        configuration as MBEDTLS_USER_CONFIG_FILE when building for xsdk.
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
