# Patches for nxdk

Fixes sent to nxdk by others and still open on 2026-12-30, as their pull requests had them then. `../build-nxdk.sh` applies
each in the folder its line below names. The licences are those of the projects they're for (../NOTICES.txt).

| Patch | Applies in | From | By |
| --- | --- | --- | --- |
| `pdclib-fread.patch` | `lib/pdclib` | https://github.com/XboxDev/nxdk-pdclib/pull/64 | kooscode |
| `pdclib-fwrite.patch` | `lib/pdclib` | https://github.com/XboxDev/nxdk-pdclib/pull/65 | kooscode |
| `pdclib-memcpy.patch` | `lib/pdclib` | https://github.com/XboxDev/nxdk-pdclib/pull/66 | kooscode |
| `nxdk-audio.patch` | nxdk itself | https://github.com/XboxDev/nxdk/pull/806 | kooscode |
| `libcxx-steady-clock.patch` | `lib/libcxx` | https://github.com/XboxDev/nxdk-libcxx/pull/13 | ZacharyLeahan, from LLVM's own fix |

Lumen's own, not sent to nxdk yet:

| Patch | Applies in | What it fixes |
| --- | --- | --- |
| `nxdk-net-rx-buffers.patch` | nxdk itself | Two connections receiving at once could stop the console's whole network for minutes: lwIP held all 64 of the network driver's receive buffers, with segments waiting for a missing one that there was no buffer left to receive. Past half of them, packets are copied. `SENDERS=2 tools/ogxbox/test-share.sh` tries it. |
| `pdclib-errno-threads.patch` | `lib/pdclib` | `errno` was one for the whole program, so a connection failing on one thread made Game Share, on another, take a socket with nothing to read for a broken one and drop it. Each thread has its own now. |
| `nxdk-net-single-netif.patch` | nxdk itself | Lets `../lwip_defines.txt` turn off lwIP's single-interface mode, which has no route to 127.0.0.1 even with `LWIP_NETIF_LOOPBACK`. Plugins reach Game Share there. |
| `winapi-yield-sleeps.patch` | nxdk itself | The console could stop for good: `malloc`'s lock, SRW locks and the like wait by yielding, which two waiting threads do to each other for ever while a thread of a lower priority holds the lock. Every 16th yield sleeps for 1 ms now. `tools/ogxbox/test-locks.sh` tries it. |
