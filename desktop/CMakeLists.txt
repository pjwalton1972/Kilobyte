# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Kilobyte for desktop computers: macOS, Windows, Linux and Haiku (haiku/package.sh); and iPad and iPhone;
# and the Nintendo Switch and PlayStation Vita (homebrew, with devkitPro's tools and vitasdk).
#   cmake -S desktop -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
#   cmake -S desktop -B build-ios -G Xcode -DCMAKE_SYSTEM_NAME=iOS   (then xcodebuild)
#   $DEVKITPRO/portlibs/switch/bin/aarch64-none-elf-cmake -S desktop -B build-switch -DCMAKE_BUILD_TYPE=Release
#   cmake -S desktop -B build-vita -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
# -DKILOBYTE_DEV_ROMS=ON also bundles app/src/personal/assets/roms (developer
# builds only).
cmake_minimum_required(VERSION 3.22)
project(Kilobyte C CXX)
if(APPLE)
    enable_language(OBJC OBJCXX)    # the Mac's menu bar (src/macmenu.mm)
endif()
if(WIN32)
    enable_language(RC)             # the icon and manifest (windows/kilobyte.rc)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
option(KILOBYTE_DEV_ROMS "Bundle the developer build's extra ROMs" OFF)
# Which app: kilobyte (every computer) or retrobeeb (Acorn's 8-bit computers, in
# BBC colours, with its own name, icons and identifiers).
set(KILOBYTE_PRODUCT "kilobyte" CACHE STRING "The app to build: kilobyte or retrobeeb")
if(KILOBYTE_PRODUCT STREQUAL "retrobeeb")
    set(RETROBEEB ON)
    set(PRODUCT_NAME RetroBeeb)
    set(PRODUCT_LOWER retrobeeb)
    set(PRODUCT_DIR products/retrobeeb)
    set(PRODUCT_MAC_ICON ${PRODUCT_DIR}/RetroBeeb.icns)
    set(PRODUCT_IOS_ICONS ${PRODUCT_DIR}/Assets.xcassets)
    set(PRODUCT_DESKTOP_ID uk.retrobeeb.desktop)
    set(KILOBYTE_IOS_BUNDLE_ID "uk.retrobeeb.ios" CACHE STRING "The iPad and iPhone app's bundle identifier")
    add_compile_definitions(KB_RETROBEEB)
else()
    set(PRODUCT_NAME Kilobyte)
    set(PRODUCT_LOWER kilobyte)
    set(PRODUCT_MAC_ICON macos/Kilobyte.icns)
    set(PRODUCT_IOS_ICONS ios/Assets.xcassets)
    set(PRODUCT_DESKTOP_ID uk.kilobyteduo.desktop)
endif()
set(KILOBYTE_IOS_BUNDLE_ID "uk.kilobyte.ios" CACHE STRING "The iPad and iPhone app's bundle identifier")
set(KILOBYTE_IOS_TEAM "" CACHE STRING "The Apple developer team that signs the iPad and iPhone app")
set(KILOBYTE_BUILD_NUMBER "" CACHE STRING "The iPad and iPhone build number (CFBundleVersion); the version if empty")
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(KILOBYTE_IOS ON)
    # an archive holds only the app (libraries left in make it a "generic" archive, which can't be uploaded)
    set(CMAKE_XCODE_ATTRIBUTE_SKIP_INSTALL YES)
    set(SDL_CAMERA OFF CACHE BOOL "" FORCE)      # no camera code (Apple asks why an app has it)
endif()

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
if(RETROBEEB)
    file(STRINGS ${ROOT}/app/build.gradle.kts VERSION_LINE REGEX "val retrobeebVersion = ")
else()
    file(STRINGS ${ROOT}/app/build.gradle.kts VERSION_LINE REGEX "versionName = ")
endif()
string(REGEX MATCH "\"([^\"]+)\"" _ "${VERSION_LINE}")
set(KILOBYTE_VERSION ${CMAKE_MATCH_1})
message(STATUS "${PRODUCT_NAME} ${KILOBYTE_VERSION}")

include(FetchContent)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
if(NINTENDO_SWITCH)
    # devkitPro's SDL 3.4 for the Switch, with what it gets wrong put right:
    # touches, the screen's size in and out of the dock, the system keyboard
    FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/devkitPro/SDL.git GIT_TAG c329016c0e338ab4397ad930f83330c9fe058348
        PATCH_COMMAND git checkout -q -- . COMMAND git apply ${CMAKE_CURRENT_SOURCE_DIR}/switch/sdl-switch.patch)
else()
    FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.4.22 GIT_SHALLOW TRUE)
endif()
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.93.1 GIT_SHALLOW TRUE)
# stb_image: the JPEG and PNG covers in the games library
FetchContent_Declare(stb GIT_REPOSITORY https://github.com/nothings/stb.git GIT_TAG master GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(SDL3 imgui)
FetchContent_GetProperties(stb)
if(NOT stb_POPULATED)
    FetchContent_Populate(stb)
endif()
find_package(Threads REQUIRED)
if(WIN32)
    # no system zlib to find on Windows: build it in
    set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(zlib GIT_REPOSITORY https://github.com/madler/zlib.git GIT_TAG v1.3.1 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(zlib)
    target_include_directories(zlibstatic PUBLIC ${zlib_SOURCE_DIR} ${zlib_BINARY_DIR})
    add_library(ZLIB::ZLIB ALIAS zlibstatic)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
elseif(KILOBYTE_IOS)
    # the SDK's libz, by name, so the simulator build doesn't take the device's
    add_library(ZLIB::ZLIB INTERFACE IMPORTED)
    set_target_properties(ZLIB::ZLIB PROPERTIES INTERFACE_LINK_LIBRARIES z)
else()
    find_package(ZLIB REQUIRED)
endif()

# The emulated machines, the same sources as the Android app.
include(${ROOT}/app/src/main/cpp/sources.cmake)
add_library(kilobyte_core STATIC ${KILOBYTE_CORE_SOURCES})
target_include_directories(kilobyte_core PUBLIC ${ROOT}/app/src/main/cpp)
target_link_libraries(kilobyte_core PUBLIC ZLIB::ZLIB)
target_compile_options(kilobyte_core PRIVATE -O2 -w)
if(HAIKU)
    target_compile_definitions(kilobyte_core PUBLIC _DEFAULT_SOURCE)      # cfmakeraw and other things from BSD
    target_link_libraries(kilobyte_core PUBLIC network bsd)
endif()
if(WIN32)
    target_link_libraries(kilobyte_core PUBLIC ws2_32)
    # localtime_r for the emulated clocks (core/hosttime.h), in every file
    target_compile_options(kilobyte_core PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-include ${ROOT}/app/src/main/cpp/core/hosttime.h>)
endif()

set(IMGUI_SOURCES
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp)

# Files that go with the app: the ROMs that may be given away, and the notices.
set(ROM_DIRS ${ROOT}/app/src/main/assets/roms)
if(KILOBYTE_DEV_ROMS AND EXISTS ${ROOT}/app/src/personal/assets/roms)
    list(APPEND ROM_DIRS ${ROOT}/app/src/personal/assets/roms)
endif()
set(RESOURCES)
foreach(d ${ROM_DIRS})
    file(GLOB f ${d}/*)
    list(APPEND ROM_FILES ${f})
endforeach()
if(KILOBYTE_IOS)
    # The App Store's terms don't sit with the GPL and LGPL, so the iPad and
    # iPhone app leaves out the free ROMs under those licences (EmuTOS,
    # Minerva, Open ROMs, SeaBIOS, the VGA BIOS, OpenBIOS, FreeDOS); people fetch them
    # into the app from the public repository instead.
    list(FILTER ROM_FILES EXCLUDE REGEX "/(emutos-[^/]*|ql-minerva\\.rom|openroms-[^/]*|seabios\\.bin|openbios-[^/]*|imac-video\\.ndrv|vgabios-[^/]*|pc-freedos\\.img)$")
endif()
# Disks the app makes new ones from (the Oric's Sedoric system disk).
file(GLOB DISK_FILES ${ROOT}/app/src/main/assets/disks/*)
if(KILOBYTE_DEV_ROMS)
    file(GLOB f ${ROOT}/app/src/personal/assets/disks/*)
    list(APPEND DISK_FILES ${f})
endif()
if(KILOBYTE_IOS)
    list(FILTER DISK_FILES EXCLUDE REGEX "/cpm22-")      # not in the App Store edition yet
endif()
file(GLOB LICENCE_FILES ${ROOT}/app/src/main/assets/licenses/*)
if(KILOBYTE_IOS)
    list(FILTER LICENCE_FILES EXCLUDE REGEX "/(emutos\\.txt|minerva-[^/]*|open-roms-[^/]*|seabios[^/]*)$")
endif()
set(FONT_FILES ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/DejaVuSans.ttf ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/DejaVu-LICENSE.txt)
list(APPEND LICENCE_FILES ${ROOT}/LICENSE)

if(RETROBEEB)
    # the BBC's, Electron's, Atom's and Systems' ROMs (and its network and second processor ROMs) only,
    # without the other computers' free ROMs' notices or template disks
    list(FILTER ROM_FILES INCLUDE REGEX "/(bbc[^/]*|amcom-[^/]*|electron-[^/]*|atom-[^/]*|acornsys-[^/]*)$")
    list(FILTER LICENCE_FILES EXCLUDE REGEX "/(emutos\\.txt|minerva-[^/]*|open-roms-[^/]*|seabios[^/]*|opencoherent\\.txt)$")
    list(FILTER DISK_FILES INCLUDE REGEX "/cpm22-bbc")
    # the discs that come with RetroBeeb, put in its games folder on first run
    file(GLOB INCLUDED_DISCS ${ROOT}/app/src/retrobeeb/assets/discs/*)
endif()
if(KILOBYTE_IOS)
    set(APP_ICON ${PRODUCT_IOS_ICONS})
else()
    set(APP_ICON ${PRODUCT_MAC_ICON})
endif()
add_executable(Kilobyte MACOSX_BUNDLE
    src/main.cpp src/detect.cpp src/harddisk.cpp src/keymap.cpp src/modem.cpp src/zipread.cpp src/ttxservices.cpp src/platform.cpp src/platform_switch.cpp src/platform_vita.cpp src/consolenet.cpp src/filebrowser.cpp src/boxart.cpp src/library.cpp
    ${IMGUI_SOURCES} ${ROM_FILES} ${DISK_FILES} ${INCLUDED_DISCS} ${LICENCE_FILES} ${FONT_FILES} ${APP_ICON})
target_include_directories(Kilobyte PRIVATE src ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${stb_SOURCE_DIR})
target_link_libraries(Kilobyte PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(Kilobyte PRIVATE urlmon)
endif()
if(APPLE)
    # downloads with the system's URL session, on the Mac and on iOS
    target_sources(Kilobyte PRIVATE src/applenet.mm)
    set_source_files_properties(src/applenet.mm PROPERTIES COMPILE_FLAGS -fobjc-arc)
    target_link_libraries(Kilobyte PRIVATE "-framework Foundation")
endif()
target_compile_definitions(Kilobyte PRIVATE KILOBYTE_VERSION="${KILOBYTE_VERSION}")
set_target_properties(Kilobyte PROPERTIES OUTPUT_NAME ${PRODUCT_NAME})
target_link_libraries(Kilobyte PRIVATE kilobyte_core SDL3::SDL3-static)

if(WIN32)
    # a window, not a console; the icon and the manifest (UTF-8 file names, DPI); one .exe with no runtime DLLs
    set_target_properties(Kilobyte PROPERTIES WIN32_EXECUTABLE TRUE)
    if(RETROBEEB)
        target_sources(Kilobyte PRIVATE ${PRODUCT_DIR}/retrobeeb.rc)
    else()
        target_sources(Kilobyte PRIVATE windows/kilobyte.rc)
    endif()
    if(MINGW)
        target_link_options(Kilobyte PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
endif()

if(KILOBYTE_IOS)
    target_sources(Kilobyte PRIVATE src/iosplatform.mm)
    set_source_files_properties(src/iosplatform.mm PROPERTIES COMPILE_FLAGS -fobjc-arc)
    target_link_libraries(Kilobyte PRIVATE "-framework UIKit" "-framework UniformTypeIdentifiers")
    # resources sit at the top of an iOS app bundle
    set_source_files_properties(${ROM_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION roms)
    set_source_files_properties(${LICENCE_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION licenses)
    set_source_files_properties(${FONT_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION fonts)
    if(DISK_FILES)
        set_source_files_properties(${DISK_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION disks)
    endif()
    if(INCLUDED_DISCS)
        set_source_files_properties(${INCLUDED_DISCS} PROPERTIES MACOSX_PACKAGE_LOCATION discs)
    endif()
    # Apple's privacy manifest, at the top of the bundle
    target_sources(Kilobyte PRIVATE ios/PrivacyInfo.xcprivacy)
    set_property(TARGET Kilobyte APPEND PROPERTY RESOURCE ios/PrivacyInfo.xcprivacy)
    set_source_files_properties(${PRODUCT_IOS_ICONS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    if(KILOBYTE_BUILD_NUMBER)
        set(IOS_BUILD ${KILOBYTE_BUILD_NUMBER})
    else()
        set(IOS_BUILD ${KILOBYTE_VERSION})
    endif()
    set_target_properties(Kilobyte PROPERTIES
        MACOSX_BUNDLE_GUI_IDENTIFIER ${KILOBYTE_IOS_BUNDLE_ID}
        MACOSX_BUNDLE_BUNDLE_VERSION ${IOS_BUILD}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${KILOBYTE_VERSION}
        MACOSX_BUNDLE_COPYRIGHT "(c) 2026 Pete Walton. GNU GPL v3 or later."
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/ios/Info.plist.in
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${KILOBYTE_IOS_BUNDLE_ID}
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
        XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET 15.0
        XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
        XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${KILOBYTE_IOS_TEAM}"
        XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic
        XCODE_ATTRIBUTE_ENABLE_BITCODE NO
        XCODE_ATTRIBUTE_SKIP_INSTALL NO
        XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT dwarf-with-dsym   # crash reports in App Store Connect
        XCODE_ATTRIBUTE_INSTALL_PATH "$(LOCAL_APPS_DIR)")
elseif(APPLE)
    target_sources(Kilobyte PRIVATE src/macmenu.mm)
    set_source_files_properties(src/macmenu.mm PROPERTIES COMPILE_FLAGS -fobjc-arc)
    target_link_libraries(Kilobyte PRIVATE "-framework Cocoa")
    set_source_files_properties(${ROM_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/roms)
    set_source_files_properties(${LICENCE_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/licenses)
    set_source_files_properties(${FONT_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/fonts)
    set_source_files_properties(${PRODUCT_MAC_ICON} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    if(DISK_FILES)
        set_source_files_properties(${DISK_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/disks)
    endif()
    if(INCLUDED_DISCS)
        set_source_files_properties(${INCLUDED_DISCS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/discs)
    endif()
    set_target_properties(Kilobyte PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME ${PRODUCT_NAME}
        MACOSX_BUNDLE_ICON_FILE ${PRODUCT_NAME}.icns
        MACOSX_BUNDLE_GUI_IDENTIFIER ${PRODUCT_DESKTOP_ID}
        MACOSX_BUNDLE_BUNDLE_VERSION ${KILOBYTE_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${KILOBYTE_VERSION}
        MACOSX_BUNDLE_COPYRIGHT "(c) 2026 Pete Walton. GNU GPL v3 or later."
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/macos/Info.plist.in)
else()
    # beside the program: roms/ and licenses/ (on the Switch, in the .nro's own file system)
    set(DATA_DIR $<TARGET_FILE_DIR:Kilobyte>)
    if(VITA)
        set(DATA_DIR ${CMAKE_BINARY_DIR}/vpk)       # (what goes in the .vpk)
        file(MAKE_DIRECTORY ${DATA_DIR}/roms ${DATA_DIR}/licenses ${DATA_DIR}/fonts ${DATA_DIR}/discs)
        list(APPEND LICENCE_FILES ${CMAKE_CURRENT_SOURCE_DIR}/vita/vita-libraries.txt)
    endif()
    if(NINTENDO_SWITCH)
        set(DATA_DIR ${CMAKE_BINARY_DIR}/romfs)
        file(MAKE_DIRECTORY ${DATA_DIR})
        list(APPEND LICENCE_FILES ${CMAKE_CURRENT_SOURCE_DIR}/switch/switch-libraries.txt)
    endif()
    add_custom_command(TARGET Kilobyte POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory ${DATA_DIR}/roms ${DATA_DIR}/licenses ${DATA_DIR}/fonts
        COMMAND ${CMAKE_COMMAND} -E copy ${FONT_FILES} ${DATA_DIR}/fonts)
    # (either list can be empty: RetroBeeb without the BBC's ROMs, say)
    if(ROM_FILES)
        add_custom_command(TARGET Kilobyte POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy ${ROM_FILES} ${DATA_DIR}/roms)
    endif()
    if(LICENCE_FILES)
        add_custom_command(TARGET Kilobyte POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy ${LICENCE_FILES} ${DATA_DIR}/licenses)
    endif()
    if(DISK_FILES)
        add_custom_command(TARGET Kilobyte POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory ${DATA_DIR}/disks
            COMMAND ${CMAKE_COMMAND} -E copy ${DISK_FILES} ${DATA_DIR}/disks)
    endif()
    if(INCLUDED_DISCS)
        add_custom_command(TARGET Kilobyte POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory ${DATA_DIR}/discs
            COMMAND ${CMAKE_COMMAND} -E copy ${INCLUDED_DISCS} ${DATA_DIR}/discs)
    endif()
    if(HAIKU)
        # its name, icon and the rest go in the program as resources
        target_link_libraries(Kilobyte PRIVATE network)
        string(REGEX MATCHALL "[0-9]+" V "${KILOBYTE_VERSION}")
        list(GET V 0 HV1)
        list(GET V 1 HV2)
        list(GET V 2 HV3)
        if(RETROBEEB)
            set(HAIKU_SIGNATURE uk.retrobeeb)
        else()
            set(HAIKU_SIGNATURE uk.kilobyte)
        endif()
        file(READ ${CMAKE_CURRENT_SOURCE_DIR}/haiku/${PRODUCT_LOWER}.icon.txt HAIKU_ICON)
        configure_file(haiku/app.rdef.in ${CMAKE_BINARY_DIR}/app.rdef @ONLY)
        add_custom_command(TARGET Kilobyte POST_BUILD
            COMMAND rc -o ${CMAKE_BINARY_DIR}/app.rsrc ${CMAKE_BINARY_DIR}/app.rdef
            COMMAND xres -o $<TARGET_FILE:Kilobyte> ${CMAKE_BINARY_DIR}/app.rsrc
            COMMAND mimeset -f $<TARGET_FILE:Kilobyte>)
    endif()
    if(NINTENDO_SWITCH)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(NXCURL REQUIRED libcurl)
        target_compile_definitions(Kilobyte PRIVATE IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS)     # (no programs to start)
        target_include_directories(Kilobyte PRIVATE ${NXCURL_INCLUDE_DIRS})
        target_link_libraries(Kilobyte PRIVATE ${NXCURL_LINK_LIBRARIES} ZLIB::ZLIB)
        string(TIMESTAMP BUILT "%s" UTC)          # (a clock behind this is wrong)
        target_compile_definitions(Kilobyte PRIVATE KB_BUILT=${BUILT})
        nx_generate_nacp(OUTPUT ${PRODUCT_NAME}.nacp NAME "${PRODUCT_NAME}" AUTHOR "Pete Walton" VERSION "${KILOBYTE_VERSION}")
        nx_create_nro(Kilobyte OUTPUT ${PRODUCT_NAME}.nro ICON ${CMAKE_CURRENT_SOURCE_DIR}/switch/${PRODUCT_LOWER}.jpg
            NACP ${PRODUCT_NAME}.nacp ROMFS ${DATA_DIR})
    endif()
    if(VITA)
        include(${VITASDK}/share/vita.cmake REQUIRED)
        # websites' certificates are checked against this list (Mozilla's, as Linux has it)
        set(CA_BUNDLE /etc/ssl/certs/ca-certificates.crt CACHE FILEPATH "The certificate authorities' list to include")
        string(TIMESTAMP BUILT "%s" UTC)          # (a clock behind this is wrong)
        target_compile_definitions(Kilobyte PRIVATE KB_BUILT=${BUILT} IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS)
        # (the whole of pthread: std::thread only refers to it weakly)
        target_link_libraries(Kilobyte PRIVATE curl mbedtls mbedx509 mbedcrypto zstd ZLIB::ZLIB -Wl,--whole-archive pthread -Wl,--no-whole-archive
            SceNet_stub SceNetCtl_stub SceSysmodule_stub ScePower_stub SceAppUtil_stub SceCommonDialog_stub SceRtc_stub SceLibKernel_stub)
        string(REGEX MATCHALL "[0-9]+" V "${KILOBYTE_VERSION}")           # 0.4.47 is 04.47 to a Vita
        list(GET V 1 V1)
        list(GET V 2 V2)
        if(V1 LESS 10)
            set(V1 "0${V1}")
        endif()
        if(V2 LESS 10)
            set(V2 "0${V2}")
        endif()
        set_target_properties(Kilobyte PROPERTIES OUTPUT_NAME Kilobyte)     # (vita_create_self goes by the target's name)
        # vita-elf-create puts a table after the program's code, and fails if that
        # ends just short of a 64K boundary: then build it with this padding.
        set(VITA_PAD 16 CACHE STRING "Bytes of padding in the program")
        set_source_files_properties(src/platform_vita.cpp PROPERTIES COMPILE_DEFINITIONS VITA_PAD=${VITA_PAD})
        vita_create_self(eboot.bin Kilobyte)
        vita_create_vpk(${PRODUCT_NAME}.vpk RBEB00001 eboot.bin VERSION ${V1}.${V2} NAME ${PRODUCT_NAME}
            FILE ${DATA_DIR}/roms roms ${DATA_DIR}/licenses licenses ${DATA_DIR}/fonts fonts ${DATA_DIR}/discs discs
                 ${CA_BUNDLE} cacert.pem ${CMAKE_CURRENT_SOURCE_DIR}/vita/sce_sys sce_sys)
    endif()
endif()
