cmake_minimum_required(VERSION 3.18)
set(AURORA_APP_ID "ru.kotdath.bloodcounter" CACHE STRING "Application ID and executable name")
set(AURORA_ENTRY "blood_aurora_counter" CACHE STRING "Exported Blood entry taking two floats and returning u8")
if(NOT AURORA_ENTRY MATCHES "^[A-Za-z_][A-Za-z0-9_]*$" OR NOT AURORA_APP_ID MATCHES "^[a-zA-Z0-9_.-]+$")
    message(FATAL_ERROR "Invalid Aurora entry or application ID")
endif()
project(${AURORA_APP_ID} LANGUAGES C)
if(NOT EXISTS "${CORE_ARCHIVE}")
    message(FATAL_ERROR "Pass -DCORE_ARCHIVE=/path/to/counter-...a from core.cmake")
endif()
find_program(SCANNER wayland-scanner REQUIRED)
find_file(TEXT_PROTOCOL text-input-unstable-v2.xml
    PATHS /usr/share/qt6/wayland/protocols/text-input/v2 /usr/share/qt5/wayland/protocols REQUIRED)
option(AURORA_RPM "Build private static text dependencies for the regular profile" OFF)
if(AURORA_RPM)
    enable_language(CXX)
    include(FetchContent)
    set(FONT_SOURCES "https://codeload.github.com" CACHE STRING "Base URL or directory with pinned archives")
    if(IS_DIRECTORY "${FONT_SOURCES}")
        set(xkb_url "${FONT_SOURCES}/xkb.tar.gz")
        set(ft_url "${FONT_SOURCES}/freetype.tar.gz")
        set(hb_url "${FONT_SOURCES}/harfbuzz.tar.gz")
    else()
        set(xkb_url "${FONT_SOURCES}/xkbcommon/libxkbcommon/tar.gz/refs/tags/xkbcommon-1.11.0")
        set(ft_url "${FONT_SOURCES}/freetype/freetype/tar.gz/refs/tags/VER-2-14-1")
        set(hb_url "${FONT_SOURCES}/harfbuzz/harfbuzz/tar.gz/refs/tags/12.3.2")
    endif()
    FetchContent_Declare(ft URL "${ft_url}"
        URL_HASH SHA256=44bd69d1f0750603410cfd4f26f1c5523c5a3a087a2dfa8639b757dc7c6677be)
    FetchContent_Declare(hb URL "${hb_url}"
        URL_HASH SHA256=3ca6621821e19266710ec1a0cb6146fdc832a75828f7c55fea5502c2a810c3c8)
    set(BUILD_SHARED_LIBS OFF)
    foreach(dep HARFBUZZ BZIP2 PNG BROTLI ZLIB)
        set(FT_DISABLE_${dep} ON CACHE BOOL "" FORCE)
    endforeach()
    set(HB_HAVE_FREETYPE ON CACHE BOOL "" FORCE)
    set(HB_BUILD_SUBSET OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(ft hb)
    FetchContent_Declare(xkb URL "${xkb_url}"
        URL_HASH SHA256=78a6b14f16e9a55025978c252e53ce9e16a02bfdb929550b9a0db5af87db7e02)
    FetchContent_MakeAvailable(xkb)
    find_program(MESON meson REQUIRED)
    find_program(NINJA ninja REQUIRED)
    set(cross_args "")
    if(CMAKE_CROSSCOMPILING)
        file(WRITE "${CMAKE_BINARY_DIR}/xkb-cross.ini"
            "[binaries]\nc = '${CMAKE_C_COMPILER}'\nar = '${CMAKE_AR}'\nstrip = '${CMAKE_STRIP}'\n"
            "[host_machine]\nsystem = 'linux'\ncpu_family = '${CMAKE_SYSTEM_PROCESSOR}'\n"
            "cpu = '${CMAKE_SYSTEM_PROCESSOR}'\nendian = 'little'\n")
        set(cross_args --cross-file "${CMAKE_BINARY_DIR}/xkb-cross.ini")
    endif()
    set(XKB_INCLUDE "${xkb_SOURCE_DIR}/include")
    set(xkb_lib "${xkb_BINARY_DIR}/libxkbcommon.a")
    add_custom_command(OUTPUT "${xkb_lib}"
        COMMAND "${MESON}" setup "${xkb_BINARY_DIR}" "${xkb_SOURCE_DIR}" ${cross_args}
            --default-library=static --buildtype=release -Denable-tools=false
            -Denable-x11=false -Denable-docs=false -Denable-wayland=false
            -Denable-xkbregistry=false -Denable-bash-completion=false
        COMMAND "${NINJA}" -C "${xkb_BINARY_DIR}" libxkbcommon.a
        DEPENDS "${xkb_SOURCE_DIR}/meson.build" VERBATIM)
    add_custom_target(aurora-xkb DEPENDS "${xkb_lib}")
    configure_file("${xkb_SOURCE_DIR}/LICENSE" xkbcommon.txt COPYONLY)
    set(HB_INCLUDE "${hb_SOURCE_DIR}/src")
    set(font_libs harfbuzz freetype)
    configure_file("${ft_SOURCE_DIR}/docs/FTL.TXT" FTL.TXT COPYONLY)
    configure_file("${hb_SOURCE_DIR}/COPYING" HarfBuzz.txt COPYONLY)
else()
    find_path(XKB_INCLUDE xkbcommon/xkbcommon.h REQUIRED)
    set(xkb_lib -l:libxkbcommon.so.0)
    find_path(HB_INCLUDE hb-ft.h PATH_SUFFIXES harfbuzz REQUIRED)
    find_package(Freetype REQUIRED)
    set(font_libs -l:libharfbuzz.so.0 Freetype::Freetype)
endif()
find_package(Fontconfig REQUIRED)
add_executable(${PROJECT_NAME} smoke.c gles.c input.c keyboard.c clipboard.c ime.c text.c)
function(add_protocol name xml)
    set(proto "${CMAKE_CURRENT_BINARY_DIR}/${name}")
    add_custom_command(OUTPUT "${proto}.h" "${proto}.c"
        COMMAND "${SCANNER}" client-header "${xml}" "${proto}.h"
        COMMAND "${SCANNER}" private-code "${xml}" "${proto}.c"
        DEPENDS "${xml}" VERBATIM)
    target_sources(${PROJECT_NAME} PRIVATE "${proto}.c" "${proto}.h")
endfunction()
add_protocol(text-input-v2 "${TEXT_PROTOCOL}")
add_protocol(surface "${CMAKE_CURRENT_SOURCE_DIR}/surface.xml")
set_target_properties(${PROJECT_NAME} PROPERTIES BUILD_WITH_INSTALL_RPATH YES
    INSTALL_RPATH "/usr/share/${PROJECT_NAME}/lib")
target_link_options(${PROJECT_NAME} PRIVATE -Wl,--disable-new-dtags)
target_compile_definitions(${PROJECT_NAME} PRIVATE AURORA_COUNTER AURORA_ENTRY=${AURORA_ENTRY}
    AURORA_APP_ID="${PROJECT_NAME}")
target_include_directories(${PROJECT_NAME} PRIVATE "${HB_INCLUDE}" "${XKB_INCLUDE}" "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra -Werror)
target_link_libraries(${PROJECT_NAME} PRIVATE "${CORE_ARCHIVE}" EGL GLESv2
    wayland-egl wayland-client ${xkb_lib} ${font_libs} Fontconfig::Fontconfig m pthread)
install(TARGETS ${PROJECT_NAME} DESTINATION bin)
enable_testing()
add_executable(aurora-render-test smoke.c gles.c)
target_compile_options(aurora-render-test PRIVATE -Wall -Wextra -Werror)
target_link_libraries(aurora-render-test PRIVATE EGL GLESv2 wayland-egl wayland-client)
add_test(NAME renderer COMMAND aurora-render-test)
set_tests_properties(renderer PROPERTIES ENVIRONMENT "EGL_PLATFORM=surfaceless" TIMEOUT 20)
if(AURORA_ENTRY STREQUAL "blood_aurora_counter")
    add_test(NAME counter COMMAND ${PROJECT_NAME} --test)
    set_tests_properties(counter PROPERTIES ENVIRONMENT "EGL_PLATFORM=surfaceless" TIMEOUT 20)
endif()
if(AURORA_RPM)
    add_dependencies(${PROJECT_NAME} aurora-xkb)
    configure_file("../../../LICENSE" LICENSE COPYONLY)
    configure_file("rpm/${PROJECT_NAME}.desktop" "${PROJECT_NAME}.desktop" COPYONLY)
    add_custom_target(rpm
        COMMAND rpmbuild -bb --target "${CMAKE_SYSTEM_PROCESSOR}" --define "_topdir ${CMAKE_BINARY_DIR}/rpm"
            --define "_sourcedir ${CMAKE_BINARY_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}/rpm/${PROJECT_NAME}.spec"
        DEPENDS ${PROJECT_NAME} VERBATIM)
endif()
