# Lumen. With xsdk's toolchain file it builds the dashboard for the console, lumen.xex, the RmlUi trial,
# lumen_trial.xex, and dist/Lumen, the folder to copy to it; without one, lumen_host and lumen_trial_host, the same on a
# PC, and their tests (docs/BUILDING.md):
#   cmake -S . -B build/xbox -G Ninja -DCMAKE_TOOLCHAIN_FILE=$HOME/xsdk/cmake/xsdk.cmake && cmake --build build/xbox
#   cmake -S . -B build/host -G Ninja && cmake --build build/host && ctest --test-dir build/host
cmake_minimum_required(VERSION 3.25)
project(lumen C CXX)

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

# RmlUi 6.3 as released, its core only: no FreeType, as src/ui/ui_font.cpp is its font engine, and no samples.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(RMLUI_FONT_ENGINE none CACHE STRING "" FORCE)
set(RMLUI_PRECOMPILED_HEADERS OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/rmlui EXCLUDE_FROM_ALL)

# What both platforms' RmlUi builds share: the font engine, files and log, and the trial page (docs/RMLUI_TRIAL.md).
add_library(lumen_ui STATIC src/ui/ui_font.cpp src/ui/ui_system.cpp src/trial/trial.cpp)
target_include_directories(lumen_ui PUBLIC src/ui src/trial src/core)
target_include_directories(lumen_ui SYSTEM PUBLIC third_party/stb)
target_link_libraries(lumen_ui PUBLIC rmlui_core)
set_target_properties(lumen_ui PROPERTIES CXX_STANDARD 20 CXX_EXTENSIONS OFF)
target_compile_options(lumen_ui PRIVATE -Wall -Wextra -Werror)

set(CORE_SOURCES src/core/lm_app.c src/core/lm_library.c src/core/lm_lua.c)
# Truncating to fit is how labels and names are cut throughout, so that warning is off.
set(WARNINGS -Wall -Wextra -Werror -Wno-format-truncation)

if(XSDK)
	add_executable(lumen ${CORE_SOURCES} src/xbox/main.c src/xbox/platform.c src/xbox/syscalls.c)
	target_include_directories(lumen PRIVATE src/core)
	target_link_libraries(lumen PRIVATE luasocket lua)
	set_target_properties(lumen PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
	target_compile_options(lumen PRIVATE ${WARNINGS})
	set_source_files_properties(src/core/lm_lua.c PROPERTIES OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/src/core/prelude.lua)
	xsdk_add_xex(lumen TITLE_ID 0x4C4D0001 NAME "Lumen" VERSION 0.1.0.0)
	set(DIST ${CMAKE_BINARY_DIR}/dist/Lumen)
	set(MAIN_BINARY $<TARGET_FILE_DIR:lumen>/lumen.xex)
	set(MAIN_TARGET lumen)

	add_executable(lumen_trial src/xbox/trial_main.cpp src/xbox/render_xsdk.cpp src/xbox/platform.c src/xbox/syscalls.c
		src/core/lm_library.c)
	target_include_directories(lumen_trial PRIVATE src/core src/xbox)
	target_link_libraries(lumen_trial PRIVATE lumen_ui)
	set_target_properties(lumen_trial PROPERTIES C_STANDARD 17 C_EXTENSIONS ON CXX_STANDARD 20 CXX_EXTENSIONS OFF)
	target_compile_options(lumen_trial PRIVATE ${WARNINGS})
	# Writes lumen_trial_shaders.h, with rml_vert and rml_frag; which render_xsdk.cpp includes.
	xsdk_add_shaders(lumen_trial src/xbox/rml.vert src/xbox/rml.frag)
	xsdk_add_xex(lumen_trial TITLE_ID 0x4C4D0002 NAME "Lumen RmlUi trial" VERSION 0.1.0.0)
	set(TRIAL_TARGET lumen_trial)
	set(TRIAL_BINARY $<TARGET_FILE_DIR:lumen_trial>/lumen_trial.xex)
else()
	add_executable(lumen_host ${CORE_SOURCES} src/host/platform.c src/host/main.c)
	target_include_directories(lumen_host PRIVATE src/core src/host)
	target_link_libraries(lumen_host PRIVATE luasocket lua m)
	set_target_properties(lumen_host PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
	target_compile_options(lumen_host PRIVATE ${WARNINGS} -Wno-c23-extensions)
	set_source_files_properties(src/core/lm_lua.c PROPERTIES OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/src/core/prelude.lua)
	set(DIST ${CMAKE_BINARY_DIR}/dist/Lumen)
	set(MAIN_BINARY "")
	set(MAIN_TARGET lumen_host)

	add_executable(lumen_trial_host src/host/trial_main.cpp src/host/render_soft.cpp src/host/platform.c src/core/lm_library.c)
	target_include_directories(lumen_trial_host PRIVATE src/core src/host)
	target_link_libraries(lumen_trial_host PRIVATE lumen_ui m)
	set_target_properties(lumen_trial_host PROPERTIES C_STANDARD 17 C_EXTENSIONS ON CXX_STANDARD 20 CXX_EXTENSIONS OFF)
	target_compile_options(lumen_trial_host PRIVATE ${WARNINGS})
	set(TRIAL_TARGET lumen_trial_host)
	set(TRIAL_BINARY "")

	# The trial in a window, played live, when SDL3 is installed.
	find_package(SDL3 CONFIG QUIET)
	if(SDL3_FOUND)
		add_executable(lumen_trial_sdl src/host/trial_sdl.cpp src/host/render_sdl.cpp src/host/platform.c src/core/lm_library.c)
		target_include_directories(lumen_trial_sdl PRIVATE src/core src/host)
		target_link_libraries(lumen_trial_sdl PRIVATE lumen_ui SDL3::SDL3 m)
		set_target_properties(lumen_trial_sdl PROPERTIES C_STANDARD 17 C_EXTENSIONS ON CXX_STANDARD 20 CXX_EXTENSIONS OFF)
		target_compile_options(lumen_trial_sdl PRIVATE ${WARNINGS})
	else()
		message(STATUS "SDL3 not found: lumen_trial_sdl, the trial in a window, isn't built")
	endif()
endif()

# dist/Lumen: the folder as it goes on the console, lib/ with LuaSocket's Lua modules, and the bundled plugins.
add_custom_command(TARGET ${MAIN_TARGET} POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E make_directory ${DIST}/lib/socket
	COMMAND ${CMAKE_COMMAND} -E copy ${LUASOCKET_DIR}/socket.lua ${LUASOCKET_DIR}/ltn12.lua ${LUASOCKET_DIR}/mime.lua
		${DIST}/lib/
	COMMAND ${CMAKE_COMMAND} -E copy ${LUASOCKET_DIR}/http.lua ${LUASOCKET_DIR}/url.lua ${LUASOCKET_DIR}/tp.lua
		${LUASOCKET_DIR}/ftp.lua ${LUASOCKET_DIR}/smtp.lua ${LUASOCKET_DIR}/headers.lua ${DIST}/lib/socket/
	COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/plugins ${DIST}/plugins
	COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/lumen.ini.example ${CMAKE_SOURCE_DIR}/LICENSE
		${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md ${DIST}/
	VERBATIM)
if(MAIN_BINARY)
	add_custom_command(TARGET ${MAIN_TARGET} POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy ${MAIN_BINARY} ${DIST}/
		VERBATIM)
endif()
# The trial's page, fonts and image, and on the console its .xex.
add_custom_command(TARGET ${TRIAL_TARGET} POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/trial ${DIST}/trial
	VERBATIM)
if(TRIAL_BINARY)
	add_custom_command(TARGET ${TRIAL_TARGET} POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy ${TRIAL_BINARY} ${DIST}/
		VERBATIM)
endif()

if(NOT XSDK)
	enable_testing()
	add_test(NAME host COMMAND bash ${CMAKE_SOURCE_DIR}/tests/run_host.sh $<TARGET_FILE:lumen_host> ${DIST})
	add_test(NAME trial COMMAND bash ${CMAKE_SOURCE_DIR}/tests/run_trial.sh $<TARGET_FILE:lumen_trial_host> ${DIST})
endif()
