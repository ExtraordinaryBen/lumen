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
