# Lumen. With nxdk's toolchain (port/nxdk/toolchain.cmake) it builds the dashboard for the original Xbox, default.xbe, and
# dist/Lumen for it (docs/BUILDING.md). With xsdk's toolchain file it builds the dashboard for the console, lumen.xex, and dist/Lumen, the folder to
# copy to it; without one, the same on a PC: lumen_host (no window, for tests), lumen_sdl (a window, with SDL3) and the
# tests (docs/BUILDING.md):
#   cmake -S . -B build/xbox -G Ninja -DCMAKE_TOOLCHAIN_FILE=$HOME/xsdk/cmake/xsdk.cmake && cmake --build build/xbox
#   cmake -S . -B build/host -G Ninja && cmake --build build/host && ctest --test-dir build/host
cmake_minimum_required(VERSION 3.25)
project(lumen C CXX)

if(NXDK)
	# The original Xbox build: nxdk has no POSIX, so port/nxdk supplies the parts the core uses (threads, directories, stat,
	# file descriptors), and a printf that does floating point. LuaSocket, HTTP and the network features wait for lwIP.
	# lwIP is nxdk's network stack: the BSD socket names come from it (port/nxdk/include/sys/socket.h and the others), kept off
	# read, write and close (port/nxdk/posix.c has those, for files and sockets), with the limits nxdk's library is built with
	# (port/nxdk/build-nxdk.sh), which fd_set's size follows.
	file(STRINGS port/nxdk/lwip_defines.txt LWIP_DEFINES)
	string(REPLACE ";" " " LWIP_DEFINES_TEXT "${LWIP_DEFINES}")
	add_compile_options(${LWIP_DEFINES} -DLWIP_POSIX_SOCKETS_IO_NAMES=0 -DLWIP_TIMEVAL_PRIVATE=0)
	include_directories(BEFORE port/nxdk/include third_party/printf/src
		${NXDK_DIR}/lib/net/lwip/src/include ${NXDK_DIR}/lib/net/nforceif/include)
	# SHELL: keeps CMake from merging this -include with another into one option.
	add_compile_options("SHELL:-include ${CMAKE_SOURCE_DIR}/port/nxdk/include/lm_posix.h" -O2)
	# STBI_NO_SIMD: the console's CPU is a Pentium III, SSE but not SSE2, which stb_image's fast paths want.
	add_compile_definitions(LUMEN_OGXBOX STBI_NO_SIMD)
	set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fno-rtti")
endif()

set(LUA_DIR ${CMAKE_SOURCE_DIR}/third_party/lua/src)
set(LUASOCKET_DIR ${CMAKE_SOURCE_DIR}/third_party/luasocket/src)

# Lua 5.4, as released, without its stand-alone interpreter and compiler.
file(GLOB LUA_SOURCES ${LUA_DIR}/*.c)
list(REMOVE_ITEM LUA_SOURCES ${LUA_DIR}/lua.c ${LUA_DIR}/luac.c)
add_library(lua STATIC ${LUA_SOURCES})
target_include_directories(lua PUBLIC ${LUA_DIR})
set_target_properties(lua PROPERTIES C_STANDARD 99)
target_compile_options(lua PRIVATE -w)
if(XSDK)
	target_compile_options(lua PRIVATE -include ${CMAKE_SOURCE_DIR}/port/lua/lua_xsdk.h)
endif()
if(NXDK)
	# nxdk's compiler says it is Windows, which would have Lua use _popen and DLLs; plain C is what its libc has. Not
	# LUA_USE_C89: that makes Lua's integers 32-bit in the library while Lumen's own files (which see _WIN32, so the 64-bit
	# default) use 64, and luaL_checkversion then refuses the mismatch (the sizes of game files need 64 bits anyway).
	# -U_WIN32 also makes LUA_DIRSEP "/", which nxdk's file functions refuse ("lib\socket/url.lua"): its paths want backslashes.
	target_compile_options(lua PRIVATE -U_WIN32 "-DLUA_DIRSEP=\"\\\\\""
		"SHELL:-include ${CMAKE_SOURCE_DIR}/port/lua/lua_nxdk.h")
endif()

# LuaSocket's C core (socket.core, mime.core); its Lua modules go into lib/.
add_library(luasocket STATIC
	${LUASOCKET_DIR}/auxiliar.c ${LUASOCKET_DIR}/buffer.c ${LUASOCKET_DIR}/compat.c ${LUASOCKET_DIR}/except.c
	${LUASOCKET_DIR}/inet.c ${LUASOCKET_DIR}/io.c ${LUASOCKET_DIR}/luasocket.c ${LUASOCKET_DIR}/options.c
	${LUASOCKET_DIR}/select.c ${LUASOCKET_DIR}/tcp.c ${LUASOCKET_DIR}/timeout.c ${LUASOCKET_DIR}/udp.c
	${LUASOCKET_DIR}/usocket.c ${LUASOCKET_DIR}/mime.c)
target_link_libraries(luasocket PUBLIC lua)
target_compile_definitions(luasocket PRIVATE LUASOCKET_API= MIME_API=)
target_compile_options(luasocket PRIVATE -w)
if(XSDK)
	# What xsdk's IPv4 sockets lack, as LuaSocket's POSIX build expects it (port/luasocket/xsdk_compat.h).
	target_sources(luasocket PRIVATE port/luasocket/xsdk_compat.c)
	target_include_directories(luasocket PRIVATE port/luasocket/include port/luasocket)
	target_compile_options(luasocket PRIVATE -include ${CMAKE_SOURCE_DIR}/port/luasocket/xsdk_compat.h)
	set_target_properties(luasocket PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
endif()
if(NXDK)
	# nxdk says it is Windows, which would have LuaSocket use Winsock (wsocket.c); its POSIX files (usocket.c) are listed above,
	# on lwIP's BSD sockets. Not the IPv6 and multicast names lwIP leaves out (port/luasocket/nxdk_compat.h).
	target_sources(luasocket PRIVATE port/luasocket/nxdk_compat.c)
	target_include_directories(luasocket PRIVATE port/luasocket)
	target_compile_options(luasocket PRIVATE -U_WIN32 "SHELL:-include ${CMAKE_SOURCE_DIR}/port/luasocket/nxdk_compat.h")
	set_target_properties(luasocket PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
	# buffer.c calls no socket function, but has a member named send, which lwIP's send() macro would take.
	set_source_files_properties(${LUASOCKET_DIR}/buffer.c PROPERTIES COMPILE_DEFINITIONS LWIP_COMPAT_SOCKETS=0)
endif()

# SQLite as released, for lumen.db (src/core/lm_db.c), with its OS layer left out: src/core/lm_vfs.c is its file
# layer on both platforms, on POSIX files without locks, as Lumen is the database's one user.
# libwebp's decoder and demuxer (third_party/webp, BSD): WebP pictures, animated too, for the photo viewer, the covers and plugins' pictures. The
# SSE2 and SSE4.1 files hold nothing unless the compiler builds for them, so the console takes the plain C.
file(GLOB WEBP_SOURCES third_party/webp/src/dec/*.c third_party/webp/src/demux/*.c third_party/webp/src/dsp/*.c third_party/webp/src/utils/*.c)
if(NXDK)
	# The console's CPU has SSE but not SSE2: the plain C versions only.
	list(FILTER WEBP_SOURCES EXCLUDE REGEX "_sse(2|41)\\.c$")
endif()
add_library(webpdec STATIC ${WEBP_SOURCES})
if(NXDK)
	# libwebp takes the compiler's _M_IX86 (it says it's MSVC) to mean SSE2; the console's CPU has none.
	target_compile_options(webpdec PRIVATE -U_M_IX86)
endif()
target_include_directories(webpdec PUBLIC third_party/webp)
target_compile_options(webpdec PRIVATE -w)
set_target_properties(webpdec PROPERTIES C_STANDARD 99)

add_library(sqlite STATIC third_party/sqlite/sqlite3.c)
target_include_directories(sqlite SYSTEM PUBLIC third_party/sqlite)
target_compile_definitions(sqlite PRIVATE SQLITE_OS_OTHER=1 SQLITE_THREADSAFE=0 SQLITE_TEMP_STORE=3 SQLITE_OMIT_WAL
	SQLITE_OMIT_LOAD_EXTENSION SQLITE_OMIT_SHARED_CACHE SQLITE_OMIT_DEPRECATED SQLITE_DQS=0 SQLITE_DEFAULT_MEMSTATUS=0
	SQLITE_LIKE_DOESNT_MATCH_BLOBS SQLITE_MAX_EXPR_DEPTH=0)
if(NXDK)
	# nxdk's compiler claims to be Windows, where SQLite asks the C library for an allocation's size (_msize): not here.
	target_compile_definitions(sqlite PRIVATE SQLITE_WITHOUT_MSIZE)
endif()
target_compile_options(sqlite PRIVATE -w)

# Mbed TLS 3.6 and curl 8.23 as xenosworks ports them (mbedtls-xenon, curl-xenon), for lumen.http
# (src/core/lm_http.c): a static libcurl for HTTP and HTTPS only, on TLS 1.2. Both platforms build them, so the tests
# run the console's curl. On the console curl's CMake/xsdk.cmake sets its options; on a PC the same are set here. curl
# takes Mbed TLS's own targets, which carry the configuration it's built with.
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
# Python is only for a configuration check whose script isn't copied here.
set(CMAKE_DISABLE_FIND_PACKAGE_Python3 ON)
if(NXDK)
	# nxdk's toolchain sets WIN32, which would have Mbed TLS take Winsock and the Windows entropy source.
	set(NXDK_WIN32 ${WIN32})
	unset(WIN32)
endif()
add_subdirectory(third_party/mbedtls EXCLUDE_FROM_ALL)
if(NXDK)
	set(WIN32 ${NXDK_WIN32})
endif()
unset(CMAKE_DISABLE_FIND_PACKAGE_Python3)
set(MBEDTLS_INCLUDE_DIR ${CMAKE_SOURCE_DIR}/third_party/mbedtls/include CACHE PATH "" FORCE)
set(MBEDTLS_LIBRARY mbedtls CACHE STRING "" FORCE)
set(MBEDX509_LIBRARY mbedx509 CACHE STRING "" FORCE)
set(MBEDCRYPTO_LIBRARY mbedcrypto CACHE STRING "" FORCE)
set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
# curl builds its manual when it finds Perl; the manual isn't copied here.
set(CMAKE_DISABLE_FIND_PACKAGE_Perl ON)
if(NOT XSDK)
	foreach(option BUILD_CURL_EXE BUILD_SHARED_LIBS BUILD_TESTING BUILD_EXAMPLES BUILD_LIBCURL_DOCS BUILD_MISC_DOCS
			ENABLE_CURL_MANUAL CURL_USE_OPENSSL CURL_USE_LIBPSL CURL_USE_LIBSSH2 CURL_USE_GSSAPI USE_NGHTTP2 USE_LIBIDN2
			ENABLE_IPV6 ENABLE_UNIX_SOCKETS CURL_USE_PKGCONFIG)
		set(${option} OFF CACHE BOOL "" FORCE)
	endforeach()
	foreach(option CURL_ZLIB CURL_BROTLI CURL_ZSTD)
		set(${option} OFF CACHE STRING "" FORCE)
	endforeach()
	set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
	set(CURL_USE_MBEDTLS ON CACHE BOOL "" FORCE)
	set(CURL_CA_BUNDLE "none" CACHE STRING "" FORCE)
	set(CURL_CA_PATH "none" CACHE STRING "" FORCE)
	foreach(feature DICT FILE FTP GOPHER IMAP IPFS LDAP LDAPS MQTT POP3 RTSP SMTP TELNET TFTP WEBSOCKETS PROXY COOKIES
			NETRC ALTSVC HSTS)
		set(CURL_DISABLE_${feature} ON CACHE BOOL "" FORCE)
	endforeach()
	if(NXDK)
		# The socket pair binds 127.0.0.1, which lwIP here doesn't serve; curl's own pipe for waking a poll is not needed.
		set(CURL_DISABLE_SOCKETPAIR ON CACHE BOOL "" FORCE)
	endif()
endif()
if(NXDK)
	# curl's own CMake can't configure for nxdk (its checks don't see nxdk's headers), so libcurl is built from its source lists
	# with a hand-made config (port/curl/curl_config.h).
	set(CURL_LIB ${CMAKE_SOURCE_DIR}/third_party/curl/lib)
	file(READ ${CURL_LIB}/Makefile.inc CURL_INC)
	string(REGEX REPLACE "\\\\\n" " " CURL_INC "${CURL_INC}")
	set(CURL_SOURCES)
	foreach(list LIB_CURLX_CFILES LIB_VAUTH_CFILES LIB_VDNS_CFILES LIB_VTLS_CFILES LIB_VQUIC_CFILES LIB_VSSH_CFILES LIB_CFILES)
		string(REGEX MATCH "${list} *= *([^\n]*)" _m "${CURL_INC}")
		separate_arguments(files UNIX_COMMAND "${CMAKE_MATCH_1}")
		foreach(f ${files})
			list(APPEND CURL_SOURCES ${CURL_LIB}/${f})
		endforeach()
	endforeach()
	add_library(curl_nxdk STATIC ${CURL_SOURCES})
	target_include_directories(curl_nxdk PUBLIC ${CMAKE_SOURCE_DIR}/third_party/curl/include
		PRIVATE ${CURL_LIB} ${CMAKE_SOURCE_DIR}/port/curl ${CMAKE_SOURCE_DIR}/third_party/mbedtls/include)
	target_compile_definitions(curl_nxdk PUBLIC CURL_STATICLIB PRIVATE BUILDING_LIBCURL HAVE_CONFIG_H)
	target_compile_options(curl_nxdk PRIVATE -w -U_MSC_VER -U_WIN32)
	target_link_libraries(curl_nxdk PUBLIC mbedtls mbedx509 mbedcrypto)
	add_library(CURL::libcurl ALIAS curl_nxdk)
else()
	add_subdirectory(third_party/curl EXCLUDE_FROM_ALL)
endif()

# RmlUi 6.3 as released, its core only: no FreeType, as src/ui/ui_font.cpp is its font engine, and no samples.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(RMLUI_FONT_ENGINE none CACHE STRING "" FORCE)
set(RMLUI_PRECOMPILED_HEADERS OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/rmlui EXCLUDE_FROM_ALL)
if(NXDK)
	# Its default log would show a message box on Windows; WINAPI_FAMILY says this isn't a desktop.
	target_compile_definitions(rmlui_core PRIVATE WINAPI_FAMILY=2 WINAPI_FAMILY_DESKTOP_APP=100)
endif()

# Lumen's UI on RmlUi (docs/UI.md), for every platform: the shell, the cover cache, the font engine, files and log.
add_library(lumen_ui STATIC src/ui/shell.cpp src/ui/ui_covers.cpp src/ui/ui_font.cpp src/ui/ui_model.cpp
	src/ui/ui_photos.cpp src/ui/ui_system.cpp)
target_include_directories(lumen_ui PUBLIC src/ui src/core include)
target_include_directories(lumen_ui SYSTEM PUBLIC third_party/stb)
# The cover cache's thread (src/ui/ui_covers.cpp); xsdk's pthreads on the console.
if(NXDK)
	# Threads are port/nxdk/include/pthread.h, over nxdk's C11 threads.
	target_link_libraries(lumen_ui PUBLIC rmlui_core sqlite webpdec)
else()
	find_package(Threads REQUIRED)
	target_link_libraries(lumen_ui PUBLIC rmlui_core sqlite webpdec Threads::Threads)
endif()
set_target_properties(lumen_ui PROPERTIES CXX_STANDARD 20 CXX_EXTENSIONS OFF)
if(NXDK)
	# nxdk's compiler reports more in the third-party headers than the others do.
	target_compile_options(lumen_ui PRIVATE -Wall -Wextra)
else()
	target_compile_options(lumen_ui PRIVATE -Wall -Wextra -Werror)
endif()

# Game Share's node (docs/GAMESHARE.md), which src/core/lm_gameshare.c runs on a thread while Lumen runs.
file(GLOB GAMESHARE_SOURCES ${CMAKE_SOURCE_DIR}/src/gameshare/*.c)
add_library(gameshare STATIC ${GAMESHARE_SOURCES})
target_include_directories(gameshare PUBLIC src/gameshare)
set_target_properties(gameshare PROPERTIES C_STANDARD 11)
if(NXDK)
	target_compile_options(gameshare PRIVATE -Wall -Wextra)
else()
	target_compile_options(gameshare PRIVATE -Wall -Wextra -Werror)
endif()

set(CORE_SOURCES src/core/lm_app.c src/core/lm_config.c src/core/lm_db.c src/core/lm_disc.c src/core/lm_editor.c
	src/core/lm_cd.c src/core/lm_clock.c src/core/lm_decoder.c src/core/lm_dialog.c src/core/lm_package.c src/core/lm_exif.c src/core/lm_ftp.c src/core/lm_photos.c src/core/lm_tags.c src/core/lm_dev.c src/core/lm_gameshare.c src/core/lm_music.c
	src/core/lm_native.c src/core/lm_player.c src/core/lm_visual.c src/core/lm_fileops.c src/core/lm_files.c
	src/core/lm_folders.c src/core/lm_games.c src/core/lm_http.c src/core/lm_library.c src/core/lm_lua.c
	src/core/lm_netgames.c src/core/lm_plugins.c src/core/lm_resolve.c src/core/lm_settings.c src/core/lm_stfs.c
	src/core/lm_system.c src/core/lm_theme.c
	src/core/lm_vfs.c src/core/lm_xex.c)
list(APPEND CORE_SOURCES src/core/lm_xbe.c)
if(NXDK)
	# FTP, Game Share and the resolver are the real ones, on lwIP. Not yet: HTTP (curl), the dev server, and CD audio (its disc
	# ID is Mbed TLS's SHA-1); src/ogxbox/net_stubs.c stands in for those.
	list(REMOVE_ITEM CORE_SOURCES src/core/lm_dev.c src/core/lm_cd.c)
	list(APPEND CORE_SOURCES port/nxdk/mbedtls_entropy.c)
	# The files that include curl's or Mbed TLS's headers see them as the libraries do, as POSIX (not Winsock and sal.h).
	set_source_files_properties(src/core/lm_http.c src/core/lm_package.c port/nxdk/mbedtls_entropy.c PROPERTIES COMPILE_OPTIONS "-U_MSC_VER;-U_WIN32")
endif()
# Downloads' checksums, signatures, zips and 7z's (src/core/lm_package.c): Mbed TLS, miniz for reading zips alone, and the
# LZMA SDK's 7z reader.
add_library(miniz STATIC third_party/miniz/miniz.c)
target_include_directories(miniz SYSTEM PUBLIC third_party/miniz)
target_compile_definitions(miniz PUBLIC MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ARCHIVE_WRITING_APIS
	MINIZ_NO_DEFLATE_APIS MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
target_compile_options(miniz PRIVATE -w)
file(GLOB LZMA_SOURCES third_party/lzma/*.c)
add_library(lzma STATIC ${LZMA_SOURCES})
target_include_directories(lzma SYSTEM PUBLIC third_party/lzma)
# It reads numbers wherever they are on x86, on purpose, which the sanitizers would report.
target_compile_options(lzma PRIVATE -w -fno-sanitize=alignment)
if(NXDK)
	target_compile_options(lzma PRIVATE -U_MSC_VER -U_WIN32)
endif()
set_property(SOURCE src/core/lm_package.c APPEND PROPERTY INCLUDE_DIRECTORIES
	"${CMAKE_SOURCE_DIR}/third_party/mbedtls/include")
# The CD's disc ID (src/core/lm_cd.c) is SHA-1 through Mbed TLS.
if(NOT NXDK)
set_source_files_properties(src/core/lm_cd.c PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/third_party/mbedtls/include")
endif()
# The music decoders, dr_mp3, dr_flac and dr_wav (third_party/dr_libs) and stb_vorbis, are compiled into
# lm_decoder.c alone, without warnings.
set_source_files_properties(src/core/lm_decoder.c PROPERTIES COMPILE_OPTIONS "-w"
	INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/third_party/dr_libs;${CMAKE_SOURCE_DIR}/third_party/stb")
# Truncating to fit is how labels and names are cut throughout, so that warning is off.
if(NXDK)
	set(WARNINGS -Wall -Wextra -Wno-format-truncation)
else()
	set(WARNINGS -Wall -Wextra -Werror -Wno-format-truncation)
endif()

if(XSDK)
	add_executable(lumen ${CORE_SOURCES} src/xbox/main.cpp src/xbox/render_xsdk.cpp src/xbox/platform.c src/xbox/syscalls.c)
	target_include_directories(lumen PRIVATE src/core src/xbox)
	target_link_libraries(lumen PRIVATE lumen_ui gameshare luasocket lua sqlite CURL::libcurl miniz lzma mbedcrypto)
	set_target_properties(lumen PROPERTIES C_STANDARD 17 C_EXTENSIONS ON CXX_STANDARD 20 CXX_EXTENSIONS OFF)
	target_compile_options(lumen PRIVATE ${WARNINGS})
	set_source_files_properties(src/core/lm_lua.c PROPERTIES OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/src/core/prelude.lua)
	# Writes lumen_shaders.h, with rml_vert and rml_frag, which render_xsdk.cpp includes.
	xsdk_add_shaders(lumen src/xbox/rml.vert src/xbox/rml.frag src/xbox/rml_gradient.frag)
	xsdk_add_xex(lumen TITLE_ID 0x4C4D0001 NAME "Lumen" VERSION 0.5.4.0)
	set(DIST ${CMAKE_BINARY_DIR}/dist/Lumen)
	set(MAIN_BINARY $<TARGET_FILE_DIR:lumen>/lumen.xex)
	set(MAIN_TARGET lumen)
elseif(NXDK)
	# The shaders: Cg to nxdk's vertex and fragment program include files, as its Makefile does.
	set(NXDK_CGC ${NXDK_DIR}/tools/cg/linux/cgc)
	foreach(source vs.vs case.vs gloss.vs ps.ps)
		string(REGEX REPLACE "\\..*" "" shader ${source})
		if(source MATCHES "vs$")
			set(profile vp20)
			set(compiler ${NXDK_DIR}/tools/vp20compiler/vp20compiler)
		else()
			set(profile fp20)
			set(compiler ${NXDK_DIR}/tools/fp20compiler/fp20compiler)
		endif()
		add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/shaders/${shader}.inl
			COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/shaders
			COMMAND ${NXDK_CGC} -profile ${profile} -o ${CMAKE_BINARY_DIR}/shaders/${shader}.tmp
				${CMAKE_SOURCE_DIR}/src/ogxbox/${source}.cg
			COMMAND ${compiler} ${CMAKE_BINARY_DIR}/shaders/${shader}.tmp > ${CMAKE_BINARY_DIR}/shaders/${shader}.inl
			DEPENDS ${CMAKE_SOURCE_DIR}/src/ogxbox/${source}.cg VERBATIM)
	endforeach()
	set_source_files_properties(src/ogxbox/render_pbkit.cpp PROPERTIES OBJECT_DEPENDS
		"${CMAKE_BINARY_DIR}/shaders/vs.inl;${CMAKE_BINARY_DIR}/shaders/case.inl;${CMAKE_BINARY_DIR}/shaders/gloss.inl;${CMAKE_BINARY_DIR}/shaders/ps.inl")

	add_library(printf STATIC third_party/printf/src/printf/printf.c)
	target_compile_definitions(printf PRIVATE PRINTF_MAX_INTEGRAL_DIGITS_FOR_DECIMAL=15)
	add_executable(lumen ${CORE_SOURCES} src/ogxbox/main.cpp src/ogxbox/osk.cpp src/ogxbox/render_pbkit.cpp src/ogxbox/platform.c src/ogxbox/audio.c
		src/ogxbox/net_stubs.c port/nxdk/posix.c port/nxdk/printf_shims.c port/nxdk/libc_shims.cpp)
	target_include_directories(lumen PRIVATE src/core src/ogxbox ${CMAKE_BINARY_DIR}/shaders ${NXDK_DIR}/lib/sdl/SDL2/include)
	target_link_libraries(lumen PRIVATE lumen_ui gameshare luasocket lua sqlite CURL::libcurl miniz lzma mbedcrypto printf
		${NXDK_DIR}/lib/nxdk_net.lib ${NXDK_DIR}/lib/SDL2.lib ${NXDK_DIR}/lib/pbkit.lib ${NXDK_DIR}/lib/nxdk_automount_d.lib ${NXDK_DIR}/lib/nxdk_usb.lib)
	# The first definition wins: port/nxdk's printf, strtod and sscanf over pdclib's unfinished ones.
	# -include:_automount_d_drive pulls in nxdk's D: automount, which nxdk's Makefile adds the same way: D: is the folder the XBE runs from.
	target_link_options(lumen PRIVATE -force:multiple -include:_automount_d_drive -map:${CMAKE_BINARY_DIR}/lumen.map)
	set_target_properties(lumen PROPERTIES C_STANDARD 17 C_EXTENSIONS ON CXX_STANDARD 20 CXX_EXTENSIONS OFF)
	target_compile_options(lumen PRIVATE ${WARNINGS})
	# -DLUMEN_OGXBOX_AUTOTEST=ON: the app presses a few buttons itself and saves its framebuffer as D:\shot_*.bmp.
	option(LUMEN_OGXBOX_AUTOTEST "Original Xbox: press buttons and save screenshots, for the emulator test" OFF)
	# -DLUMEN_OGXBOX_OSKTEST=ON: asks for a line at frame 60 and types the answer with scripted buttons (on-screen keyboard).
	option(LUMEN_OGXBOX_OSKTEST "Original Xbox: type on the on-screen keyboard by script, for the emulator test" OFF)
	# -DLUMEN_OGXBOX_MUSICTEST=ON: opens the first album in Music and plays it (tools/ogxbox/test-music.sh).
	option(LUMEN_OGXBOX_MUSICTEST "Original Xbox: play the first album by script, for the emulator test" OFF)
	if(LUMEN_OGXBOX_MUSICTEST)
		target_compile_definitions(lumen PRIVATE LUMEN_OGXBOX_MUSICTEST)
	endif()
	# -DLUMEN_OGXBOX_NAVTEST=ON: goes along the games and back, held down (tools/ogxbox/test-nav.sh).
	option(LUMEN_OGXBOX_NAVTEST "Original Xbox: scroll through the games by script, to time it in the emulator" OFF)
	if(LUMEN_OGXBOX_NAVTEST)
		target_compile_definitions(lumen PRIVATE LUMEN_OGXBOX_NAVTEST)
	endif()
	if(LUMEN_OGXBOX_OSKTEST)
		target_compile_definitions(lumen PRIVATE LUMEN_OGXBOX_OSKTEST)
	endif()
	if(LUMEN_OGXBOX_AUTOTEST)
		target_compile_definitions(lumen PRIVATE LUMEN_OGXBOX_AUTOTEST)
	endif()
	set_source_files_properties(src/core/lm_lua.c PROPERTIES OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/src/core/prelude.lua)
	# default.xbe from the linked image, as nxdk's Makefile does.
	add_custom_command(TARGET lumen POST_BUILD
		COMMAND ${NXDK_DIR}/tools/cxbe/cxbe -OUT:${CMAKE_BINARY_DIR}/default.xbe -TITLE:Lumen $<TARGET_FILE:lumen>
		VERBATIM)
	set(DIST ${CMAKE_BINARY_DIR}/dist/Lumen)
	set(MAIN_BINARY ${CMAKE_BINARY_DIR}/default.xbe)
	set(MAIN_TARGET lumen)
else()
	add_executable(lumen_host ${CORE_SOURCES} src/host/platform.c src/host/main.cpp src/host/render_soft.cpp)
	# The software renderer works out every sample of every pixel; unoptimised, a frame took 2 s under the sanitizers,
	# and the tests draw hundreds.
	set_source_files_properties(src/host/render_soft.cpp PROPERTIES COMPILE_OPTIONS -O2)
	target_include_directories(lumen_host PRIVATE src/core src/host)
	target_link_libraries(lumen_host PRIVATE lumen_ui gameshare luasocket lua sqlite CURL::libcurl miniz lzma mbedcrypto m ${CMAKE_DL_LIBS})
	set_target_properties(lumen_host PROPERTIES C_STANDARD 17 C_EXTENSIONS ON CXX_STANDARD 20 CXX_EXTENSIONS OFF)
	target_compile_options(lumen_host PRIVATE ${WARNINGS} $<$<COMPILE_LANGUAGE:C>:-Wno-c23-extensions>)
	set_source_files_properties(src/core/lm_lua.c PROPERTIES OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/src/core/prelude.lua)
	set(DIST ${CMAKE_BINARY_DIR}/dist/Lumen)
	set(MAIN_BINARY "")
	set(MAIN_TARGET lumen_host)

	# Lumen in a window, played live, when SDL3 is installed.
	find_package(SDL3 CONFIG QUIET)
	if(SDL3_FOUND)
		add_executable(lumen_sdl ${CORE_SOURCES} src/host/platform.c src/host/sdl_main.cpp src/host/render_sdl.cpp)
		target_include_directories(lumen_sdl PRIVATE src/core src/host)
		target_link_libraries(lumen_sdl PRIVATE lumen_ui gameshare luasocket lua sqlite CURL::libcurl miniz lzma mbedcrypto SDL3::SDL3 m ${CMAKE_DL_LIBS})
		set_target_properties(lumen_sdl PROPERTIES C_STANDARD 17 C_EXTENSIONS ON CXX_STANDARD 20 CXX_EXTENSIONS OFF)
		target_compile_options(lumen_sdl PRIVATE ${WARNINGS} $<$<COMPILE_LANGUAGE:C>:-Wno-c23-extensions>)
	else()
		message(STATUS "SDL3 not found: lumen_sdl, Lumen in a window, isn't built")
	endif()
endif()

# dist/Lumen: the folder as it goes on the console: ui/ (the page, its fonts and images), lib/ with LuaSocket's Lua
# modules and Lumen's own (lib/), the bundled plugins, and cacert.pem, the roots HTTPS is checked against.
# A target of its own, run at every build, so a change to a plugin or the page reaches dist without a relink.
add_custom_target(dist ALL
	COMMAND ${CMAKE_COMMAND} -E make_directory ${DIST}/lib/socket
	COMMAND ${CMAKE_COMMAND} -E copy ${LUASOCKET_DIR}/socket.lua ${LUASOCKET_DIR}/ltn12.lua ${LUASOCKET_DIR}/mime.lua
		${DIST}/lib/
	COMMAND ${CMAKE_COMMAND} -E copy ${LUASOCKET_DIR}/http.lua ${LUASOCKET_DIR}/url.lua ${LUASOCKET_DIR}/tp.lua
		${LUASOCKET_DIR}/ftp.lua ${LUASOCKET_DIR}/smtp.lua ${LUASOCKET_DIR}/headers.lua ${DIST}/lib/socket/
	COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/lib ${DIST}/lib
	COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/plugins ${DIST}/plugins
	COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/ui ${DIST}/ui
	COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/themes ${DIST}/themes
	COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/lumen.ini.example ${CMAKE_SOURCE_DIR}/LICENSE
		${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md ${CMAKE_SOURCE_DIR}/third_party/cacert/cacert.pem ${DIST}/
	VERBATIM)
add_dependencies(dist ${MAIN_TARGET})
if(XSDK)
	# The notices of what xsdk links into lumen.xex: its own, and newlib's (from newlib 4.6.0.20260123).
	add_custom_command(TARGET dist POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E make_directory ${DIST}/licenses
		COMMAND ${CMAKE_COMMAND} -E copy ${XSDK_ROOT}/LICENSE ${DIST}/licenses/XSDK_LICENSE
		COMMAND ${CMAKE_COMMAND} -E copy ${XSDK_ROOT}/THIRD_PARTY_NOTICES.md ${DIST}/licenses/XSDK_THIRD_PARTY_NOTICES.md
		COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/port/xsdk/COPYING.NEWLIB ${DIST}/licenses/
		VERBATIM)
endif()
if(NXDK)
	# The notices of what nxdk links into default.xbe.
	add_custom_command(TARGET dist POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E make_directory ${DIST}/licenses
		COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/port/nxdk/NOTICES.txt ${NXDK_DIR}/LICENSES/MIT.txt
			${NXDK_DIR}/LICENSES/Apache-2.0.txt ${NXDK_DIR}/LICENSES/CC0-1.0.txt ${NXDK_DIR}/LICENSES/NCSA.txt ${DIST}/licenses/
		COMMAND ${CMAKE_COMMAND} -E copy ${NXDK_DIR}/lib/net/lwip/COPYING ${DIST}/licenses/lwIP.txt
		COMMAND ${CMAKE_COMMAND} -E copy ${NXDK_DIR}/lib/sdl/SDL2/COPYING.txt ${DIST}/licenses/SDL2.txt
		COMMAND ${CMAKE_COMMAND} -E copy ${NXDK_DIR}/lib/libcxx/LICENSE.TXT ${DIST}/licenses/libcxx.txt
		COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/third_party/printf/LICENSE ${DIST}/licenses/printf.txt
		VERBATIM)
endif()
if(MAIN_BINARY)
	add_custom_command(TARGET dist POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy ${MAIN_BINARY} ${DIST}/
		VERBATIM)
endif()
if(NOT XSDK AND NOT NXDK)
	# Native plugins for the tests: the example, and one built for another version of lumen_native.h.
	add_library(native_example SHARED tests/native/example.c)
	target_include_directories(native_example PRIVATE include)
	set_target_properties(native_example PROPERTIES PREFIX "" OUTPUT_NAME example LIBRARY_OUTPUT_DIRECTORY
		${CMAKE_BINARY_DIR}/native)
	add_library(native_old SHARED tests/native/example.c)
	target_include_directories(native_old PRIVATE include)
	target_compile_definitions(native_old PRIVATE LUMEN_NATIVE_VERSION=0)
	set_target_properties(native_old PROPERTIES PREFIX "" OUTPUT_NAME old LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/native)
	# Game Share on a PC: lgsd, a node from the command line, the other console in the tests; and the node's own
	# tests (wire format, manifests, transfers, the control API's bodies).
	# lgsd names content packages and original Xbox games by their headers through Lumen's readers.
	add_executable(lgsd tests/gameshare/lgsd.c src/core/lm_stfs.c src/core/lm_xbe.c)
	target_include_directories(lgsd PRIVATE src/core)
	add_executable(gameshare_core tests/gameshare/test_core.c)
	foreach(target lgsd gameshare_core)
		target_link_libraries(${target} PRIVATE gameshare)
		target_compile_definitions(${target} PRIVATE _GNU_SOURCE)
		set_target_properties(${target} PROPERTIES C_STANDARD 11 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/gameshare)
	endforeach()
	enable_testing()
	# The original Xbox's .xbe reader (src/core/lm_xbe.c), against generated XBEs (tests/xbe/make_xbe.py).
	add_executable(xbe_test tests/xbe/test_xbe.c src/core/lm_xbe.c)
	target_include_directories(xbe_test PRIVATE src/core)
	add_test(NAME xbe COMMAND bash ${CMAKE_SOURCE_DIR}/tests/xbe/run.sh $<TARGET_FILE:xbe_test>)
	# The original Xbox's on-screen keyboard's logic (src/ogxbox/osk_model.h), which a PC can run.
	add_executable(osk_test tests/osk/test_osk.cpp)
	target_include_directories(osk_test PRIVATE src/ogxbox)
	add_test(NAME osk COMMAND osk_test)
	# Lumen's changes to RmlUi (third_party/rmlui.patch): laying out only what changed, and an animation's own properties.
	add_executable(rmlui_test tests/ui/test_rmlui.cpp)
	target_link_libraries(rmlui_test PRIVATE rmlui_core)
	set_target_properties(rmlui_test PROPERTIES CXX_STANDARD 20 CXX_EXTENSIONS OFF)
	add_test(NAME rmlui COMMAND rmlui_test)
	add_executable(core_config_test tests/core/test_config.c src/core/lm_config.c tests/core/test_support.c)
	target_include_directories(core_config_test PRIVATE src/core)
	add_test(NAME core_config COMMAND core_config_test)
	add_executable(core_settings_test tests/core/test_settings.c src/core/lm_settings.c tests/core/test_stubs.c)
	target_include_directories(core_settings_test PRIVATE src/core)
	add_test(NAME core_settings COMMAND core_settings_test)
	add_executable(core_exif_test tests/core/test_exif.c src/core/lm_exif.c tests/core/test_support.c)
	target_include_directories(core_exif_test PRIVATE src/core)
	add_test(NAME core_exif COMMAND core_exif_test)
	add_executable(core_db_test tests/core/test_db.c src/core/lm_db.c src/core/lm_vfs.c tests/core/test_db_stubs.c)
	target_include_directories(core_db_test PRIVATE src/core)
	target_link_libraries(core_db_test PRIVATE sqlite)
	add_test(NAME core_db COMMAND core_db_test)
	add_executable(core_ftp_config_test tests/core/test_ftp_config.c src/core/lm_ftp.c src/core/lm_vfs.c tests/core/test_support.c)
	target_include_directories(core_ftp_config_test PRIVATE src/core)
	target_link_libraries(core_ftp_config_test PRIVATE sqlite Threads::Threads)
	add_test(NAME core_ftp_config COMMAND core_ftp_config_test)
	add_test(NAME gameshare COMMAND gameshare_core)
	add_test(NAME gameshare_discovery COMMAND bash ${CMAKE_SOURCE_DIR}/tests/gameshare/discovery.sh $<TARGET_FILE:lgsd>)
	add_test(NAME gameshare_api COMMAND bash ${CMAKE_SOURCE_DIR}/tests/gameshare/api.sh $<TARGET_FILE:lgsd>)
	set_tests_properties(gameshare_api PROPERTIES SKIP_RETURN_CODE 77)
	add_test(NAME gameshare_netdisc COMMAND bash ${CMAKE_SOURCE_DIR}/tests/gameshare/netdisc.sh $<TARGET_FILE:lgsd>)
	add_test(NAME gameshare_packages COMMAND bash ${CMAKE_SOURCE_DIR}/tests/gameshare/packages.sh $<TARGET_FILE:lgsd>)
	add_test(NAME gameshare_systems COMMAND bash ${CMAKE_SOURCE_DIR}/tests/gameshare/systems.sh $<TARGET_FILE:lgsd>)
	add_test(NAME gameshare_covers COMMAND bash ${CMAKE_SOURCE_DIR}/tests/gameshare/covers.sh $<TARGET_FILE:lgsd>)
	add_test(NAME gameshare_slow COMMAND bash ${CMAKE_SOURCE_DIR}/tests/gameshare/slow.sh $<TARGET_FILE:lgsd>)
	add_test(NAME gameshare_turns COMMAND bash ${CMAKE_SOURCE_DIR}/tests/gameshare/turns.sh $<TARGET_FILE:lgsd>)
	add_test(NAME gameshare_rescan COMMAND bash ${CMAKE_SOURCE_DIR}/tests/gameshare/rescan.sh $<TARGET_FILE:lgsd>)
	add_test(NAME gameshare_queue COMMAND bash ${CMAKE_SOURCE_DIR}/tests/gameshare/queue.sh $<TARGET_FILE:lgsd>)
	set_tests_properties(gameshare_queue PROPERTIES SKIP_RETURN_CODE 77)
	# Dialogs, packages and the homebrew plugin, against a catalogue made and signed there.
	add_test(NAME homebrew COMMAND bash ${CMAKE_SOURCE_DIR}/tests/homebrew/run.sh $<TARGET_FILE:lumen_host> ${DIST})
	set_tests_properties(homebrew PROPERTIES SKIP_RETURN_CODE 77)
	# In parts that run side by side (ctest -j), those waiting on real time apart from the rest.
	foreach(part main files pages discs network music ftp clock)
		add_test(NAME host_${part} COMMAND bash ${CMAKE_SOURCE_DIR}/tests/run_host.sh $<TARGET_FILE:lumen_host> ${DIST}
			${CMAKE_BINARY_DIR}/native $<TARGET_FILE:lgsd>)
		set_tests_properties(host_${part} PROPERTIES ENVIRONMENT LUMEN_HOST_PART=${part})
	endforeach()
endif()
