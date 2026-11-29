# Xbox 360 (xsdk)

Mbed TLS for the Xbox 360 through [xsdk](https://github.com/xenosworks/xsdk), a homebrew SDK that builds titles for
the console's retail kernel. This is an altered version of Mbed TLS 3.6.7; the changes are on the `xenon` branch.

## Building

Build xsdk first (`make` in its checkout builds `libxsdk.a`), then:

```bash
cmake -S. -Bbuild-xsdk -GNinja -DCMAKE_TOOLCHAIN_FILE=<xsdk>/cmake/xsdk.cmake -DCMAKE_BUILD_TYPE=Release \
    -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF
cmake --build build-xsdk
```

The libraries build static. A title links `mbedtls`, `mbedx509` and `mbedcrypto` and turns its ELF into a `.xex` with
xsdk's `xsdk_add_xex()`; `programs/xsdk` builds two such titles. For HTTP and HTTPS,
[curl-xenon](https://github.com/xenosworks/curl-xenon) builds libcurl on it, as its `docs/README-xsdk.md` says.

## Notes

-   TLS 1.2 only. `configs/config-xsdk.h`, which CMake appends to the default configuration when it builds for xsdk,
    takes TLS 1.3 out; pass your own `MBEDTLS_USER_CONFIG_FILE` to change that.
-   Sockets are xsdk's POSIX sockets on the console's own (`library/net_sockets.c` builds for `__XSDK__`), IPv4 only.
-   Random numbers come from xsdk's `getentropy`, which takes them from the kernel (`library/entropy_poll.c`). In
    Xenia that source returns the same bytes every time, so keys made there aren't secret.
-   Time comes from xsdk's `gettimeofday` and `clock_gettime` (`library/timing.c`, `library/platform_util.c`).
    Certificates are checked against the console's clock, which has to be right.
-   Root certificates are the title's to bring. `programs/xsdk/cacert.pem` is Mozilla's bundle as curl publishes it
    (https://curl.se/docs/caextract.html, MPL 2.0), data as of 2026-09-25; a title can read such a file beside its
    `.xex` with `mbedtls_x509_crt_parse_file`.
-   Build with an xsdk toolchain that keeps LR to 32-bit values (xsdk:tools/toolchain/gcc-xsdk.patch). The console
    keeps only LR's low word across an interrupt, and Mbed TLS's SHA-3 came out wrong now and then built with one
    that didn't.
-   `programs/xsdk/mbedtls_selftest` runs Mbed TLS's own self-tests on the console, and
    `programs/xsdk/mbedtls_https` shakes hands over TLS 1.2 with public hosts, checking their certificates against
    `cacert.pem` beside it, and refusing a wrong name, an expired certificate and a self-signed one.
