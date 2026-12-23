# SPDX-FileCopyrightText: © 2020 Alias Developers
# SPDX-FileCopyrightText: © 2019 SpectreCoin Developers
# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.13)
project(ALIAS
        VERSION 4.3
        LANGUAGES
        CXX
        C
        )

message(STATUS "")
message(STATUS "=== Setting defaults =======================================================")
# The version number.
set(CLIENT_VERSION_MAJOR 5)
set(CLIENT_VERSION_MINOR 1)
set(CLIENT_VERSION_REVISION 0)
set(CLIENT_VERSION_BUILD 0)
set(CLIENT_VERSION_GIT_SHA1 "---")
set(VERSION_STRING "${CLIENT_VERSION_MAJOR}.${CLIENT_VERSION_MINOR}.${CLIENT_VERSION_REVISION}.${CLIENT_VERSION_BUILD}")
#set(CMAKE_VERBOSE_MAKEFILE ON)
set(CMAKE_VERBOSE_MAKEFILE OFF)

#set(ANDROID 1)
set(ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/android")

# Tor for Windows and macOS comes from the official Tor Project expert bundle
# rather than the prebuilt aliascash/resources zips, which were frozen at
# Tor 0.4.5.8 (Windows, 2021) and Tor 0.4.1.5 (macOS, 2019).
# Hashes are from https://dist.torproject.org/torbrowser/<ver>/sha256sums-unsigned-build.txt
set(TOR_BUNDLE_VERSION "15.0.23")
set(TOR_BUNDLE_WIN64_HASH "231dad6b9cb401a54c260db7046965ef04e4f72ff071b140d423fb5da281ab1e")
set(TOR_BUNDLE_WIN32_HASH "1e4de9a4f1d99b8f40b5e0c75f3dcc3ea51b0aeab040d48fd23881e9fa94979a")
set(TOR_BUNDLE_MAC_X86_64_HASH "be1be1cb13cd093713f02a0beade0d2471b61119011bfeb0efc08353eadf2e4e")
set(TOR_BUNDLE_MAC_AARCH64_HASH "e8ea3f667c83309abad34280f0f9e1cfae52843da6b8db111ca15d6221051db5")
set(TOR_BUNDLE_LINUX_X86_64_HASH "08d49de27f542b8f73e2014e064d8320562b5d20019c03d4725c5a5249d97985")
# dist.torproject.org serves only current releases and deletes superseded ones,
# which breaks a pinned version as soon as Tor Browser updates. The archive
# keeps every release, so pin against that instead.
set(TOR_BUNDLE_BASE_URL "https://archive.torproject.org/tor-package-archive/torbrowser")
set(VCRUNTIME_ARCHIVE_WIN64_HASH "85cffbf41e957dcc9c5dd528af84c03474e76b8c")
set(VCRUNTIME_ARCHIVE_WIN32_HASH "9af511350e0772bf1f543abd375304af2e616273")

# Compiler flags
set(CMAKE_CXX_STANDARD 17)
if (WIN32)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /bigobj")

    # For compile issues with vcpkg
    add_compile_definitions(NOMINMAX)
endif ()

if (ANDROID)
    # https://www.jetbrains.com/help/clion/cmake-profile.html
    # adding two custom build types to the cached value
    # variable CMAKE_CONFIGURATION_TYPES should be defined before other definitions:
    set(CMAKE_CONFIGURATION_TYPES "${CMAKE_CONFIGURATION_TYPES};DebugAndroid;ReleaseAndroid" CACHE STRING "" FORCE)

    if(DEFINED ENV{BOOST_ROOT})
        message(STATUS "Getting settings from environment")
        set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY NEVER)
        set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE NEVER)
        set(BOOST_ROOT "$ENV{BOOST_ROOT}")
        set(BOOST_INCLUDEDIR "$ENV{BOOST_INCLUDEDIR}")
        set(Boost_INCLUDE_DIR "$ENV{BOOST_INCLUDEDIR}")
        set(BOOST_LIBRARYDIR "$ENV{BOOST_LIBRARYDIR}")
        set(Boost_LIBRARY_DIR "$ENV{BOOST_LIBRARYDIR}")
        set(BerkeleyDB_ROOT_DIR "$ENV{BerkeleyDB_ROOT_DIR}")
        set(BERKELEYDB_INCLUDE_DIR "$ENV{BERKELEYDB_INCLUDE_DIR}")
        set(leveldb_DIR "$ENV{leveldb_DIR}")
        set(OPENSSL_ROOT_DIR "$ENV{OPENSSL_ROOT_DIR}")
        set(ENABLE_GUI ON)
    endif()
    message(STATUS "Configuring for Android")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=c++14 -Wno-deprecated-declarations -Wno-dangling-else")
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -fuse-ld=gold")

    # https://github.com/arsenm/sanitizers-cmake/issues/13#issuecomment-315532253
    # Use "-fPIC" / "-fPIE" for all targets by default, including static libs
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    # CMake doesn't add "-pie" by default for executables (CMake issue #14983)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -pie")

elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(STATUS "Configuring on/for Linux")
#    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fexceptions -g -Wall")
elseif (CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    message(STATUS "Configuring on/for macOS")

    # Handle build type
    if("${CMAKE_BUILD_TYPE}" STREQUAL "Debug")
        set(DEPLOY_QT_BINARY_TYPE_OPTION "-use-debug-libs")
    else()
        set(DEPLOY_QT_BINARY_TYPE_OPTION "")
    endif()

    # Handle direct access linker warnings with Boost
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -frtti -fvisibility-inlines-hidden -fvisibility=hidden -Wno-deprecated-declarations")

elseif (CMAKE_SYSTEM_NAME STREQUAL "Windows")
    message(STATUS "Configuring on/for Windows")
    #    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /EHc-")
    add_definitions(-DBOOST_ALL_DYN_LINK)
    add_definitions("/wd4244")
    add_definitions("/wd4267")
    add_definitions(-DWIN32_LEAN_AND_MEAN)

    # Handle build type
    if("${CMAKE_BUILD_TYPE}" STREQUAL "Debug")
        set(DEPLOY_QT_BINARY_TYPE_OPTION "--debug")
        set(WINDEPLOYQT_TARGET_FOLDER "Debug")
        set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/delivery/${WINDEPLOYQT_TARGET_FOLDER}")
    else()
        set(DEPLOY_QT_BINARY_TYPE_OPTION "--release")
        set(WINDEPLOYQT_TARGET_FOLDER "Release")
        set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/delivery/${WINDEPLOYQT_TARGET_FOLDER}")
    endif()

    # Only the GUI deploy step (src/CMakeLists.txt) runs unzip
    find_program(UNZIP unzip)
    if (ENABLE_GUI AND ${UNZIP} STREQUAL "UNZIP-NOTFOUND")
        message(FATAL_ERROR "You need to install 'unzip'!")
    endif ()
elseif (CMAKE_SYSTEM_NAME STREQUAL "AIX")
    message(STATUS "Configuring on/for IBM AIX")
else ()
    message(STATUS "Configuring on/for ${CMAKE_SYSTEM_NAME}")
endif ()

if (POLICY CMP0074)
    cmake_policy(SET CMP0074 NEW)
endif ()

message(STATUS "CMAKE_CXX_FLAGS: ${CMAKE_CXX_FLAGS}")

# ============================================================================================
message(STATUS "")
message(STATUS "=== Helper functions =======================================================")
# Include own cmake modules
set(CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake" ${CMAKE_MODULE_PATH})

# Determine current Git hash
include(GetGitRevisionDescription)
get_git_head_revision(GIT_REFSPEC CLIENT_VERSION_GIT_SHA1)

# Must use GNUInstallDirs to install libraries into correct
# locations on all platforms.
include(GNUInstallDirs)

message(STATUS "Building in '${CMAKE_BUILD_TYPE}' mode")

# ============================================================================================
# Env var BOOST_ROOT should point to local Boost installation
message(STATUS "")
message(STATUS "=== Boost ==================================================================")
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND ENABLE_GUI)
    message(STATUS "Using dynamic Boost libs on Mac")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    # Daemon-only build: link Boost statically so the binary the desktop app
    # ships does not depend on the Homebrew prefix of the build machine.
    message(STATUS "Using static Boost libs for the Mac daemon")
    set(Boost_USE_STATIC_LIBS ON)
else()
    set(Boost_USE_STATIC_LIBS ON)
    set(Boost_USE_STATIC_RUNTIME ON)
endif()
if("${CMAKE_BUILD_TYPE}" STREQUAL "Debug")
    set(Boost_USE_DEBUG_LIBS ON)    # only find debug libs and
    set(Boost_USE_RELEASE_LIBS OFF) # ignore release libs
else()
    set(Boost_USE_DEBUG_LIBS OFF)   # ignore debug libs and
    set(Boost_USE_RELEASE_LIBS ON)  # only find release libs
endif()
set(Boost_USE_MULTITHREADED ON)
set(Boost_NO_SYSTEM_PATHS ON)
#set(Boost_DEBUG ON)

set(Boost_ARCHITECTURE -x64)
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    execute_process(COMMAND uname -m OUTPUT_VARIABLE USED_ARCH)
#    message(STATUS "Used arch: ${USED_ARCH}")
    if (USED_ARCH MATCHES "aarch64")
        # We're compiling for ARMv8 like Raspberry Pi
        message(STATUS "Found aarch64, setting Boost architecture to -a64")
        set(Boost_ARCHITECTURE -a64)
    endif()
endif()

find_package(Boost 1.72.0 REQUIRED COMPONENTS
        atomic
        chrono
        date_time
        filesystem
        iostreams
        program_options
        regex
        thread
        OPTIONAL_COMPONENTS
        system
        )
# Boost 1.89+ made Boost.System header-only and no longer ships a compiled
# libboost_system, so the component may be absent. Provide the header-only
# target so existing Boost::system link references keep working.
if(NOT TARGET Boost::system)
    add_library(Boost::system INTERFACE IMPORTED)
    target_link_libraries(Boost::system INTERFACE Boost::boost)
endif()
message(STATUS "Boost_VERSION:      ${Boost_VERSION}")
message(STATUS "Boost_INCLUDE_DIRS: ${Boost_INCLUDE_DIRS}")
message(STATUS "Boost_LIBRARY_DIRS: ${Boost_LIBRARY_DIRS}")
message(STATUS "Boost_LIBRARIES:    ${Boost_LIBRARIES}")

add_compile_definitions(BOOST_SPIRIT_THREADSAFE)

# ============================================================================================
message(STATUS "")
message(STATUS "=== Qt =====================================================================")
if (ENABLE_GUI)
    if ("${QT_CMAKE_MODULE_PATH}" STREQUAL "")
        message(STATUS "QT_CMAKE_MODULE_PATH not given, using Qt from system")
    else()
        set(Qt5Core_DIR "${QT_CMAKE_MODULE_PATH}/Qt5Core")
        set(Qt5Widgets_DIR "${QT_CMAKE_MODULE_PATH}/Qt5Widgets")
        set(Qt5WebView_DIR "${QT_CMAKE_MODULE_PATH}/Qt5WebView")
        set(Qt5WebChannel_DIR "${QT_CMAKE_MODULE_PATH}/Qt5WebChannel")
        set(Qt5WebSockets_DIR "${QT_CMAKE_MODULE_PATH}/Qt5WebSockets")
        set(Qt5QuickWidgets_DIR "${QT_CMAKE_MODULE_PATH}/Qt5QuickWidgets")
        set(Qt5Quick_DIR "${QT_CMAKE_MODULE_PATH}/Qt5Quick")
        set(Qt5Svg_DIR "${QT_CMAKE_MODULE_PATH}/Qt5Svg")
        set(Qt5Concurrent_DIR "${QT_CMAKE_MODULE_PATH}/Qt5Concurrent")

        # Additional entries:
        set(Qt5_DIR "${QT_CMAKE_MODULE_PATH}/Qt5")
        set(Qt5Gui_DIR "${QT_CMAKE_MODULE_PATH}/Qt5Gui")
        set(Qt5Qml_DIR "${QT_CMAKE_MODULE_PATH}/Qt5Qml")
        set(Qt5Network_DIR "${QT_CMAKE_MODULE_PATH}/Qt5Network")
        set(Qt5QmlModels_DIR "${QT_CMAKE_MODULE_PATH}/Qt5QmlModels")
        set(Qt5LinguistTools_DIR "${QT_CMAKE_MODULE_PATH}/Qt5LinguistTools")
    endif()

    # Find includes in corresponding build directories
    set(CMAKE_INCLUDE_CURRENT_DIR ON)
    # Instruct CMake to run moc automatically when needed
    set(CMAKE_AUTOMOC ON)
    # Create code from a list of Qt designer ui files
    set(CMAKE_AUTOUIC ON)
    set(CMAKE_AUTOUIC_SEARCH_PATHS qt/forms)
    # Handle .qrc files added as target sources at build time and invoke rcc accordingly
    set(CMAKE_AUTORCC ON)

    find_package(Qt5Core)
    message(STATUS "Qt5Core version: ${Qt5Core_VERSION}")
    get_target_property(QtCore_location Qt5::Core LOCATION)

    find_package(Qt5Gui)
    message(STATUS "Qt5Gui version: ${Qt5Gui_VERSION}")
    get_target_property(QtGui_location Qt5::Gui LOCATION)

    find_package(Qt5Widgets)
    message(STATUS "Qt5Widgets version: ${Qt5Widgets_VERSION}")
    get_target_property(QtWidgets_location Qt5::Widgets LOCATION)

    find_package(Qt5WebView)
    message(STATUS "Qt5WebView version: ${Qt5WebView_VERSION}")
    get_target_property(QtWebView_location Qt5::WebView LOCATION)

    find_package(Qt5WebChannel)
    message(STATUS "Qt5WebChannel version: ${Qt5WebChannel_VERSION}")
    get_target_property(Qt5WebChannel_location Qt5::WebChannel LOCATION)

    find_package(Qt5WebSockets)
    message(STATUS "Qt5WebSockets version: ${Qt5WebSockets_VERSION}")
    get_target_property(Qt5WebSockets_location Qt5::WebSockets LOCATION)

    find_package(Qt5QuickWidgets)
    message(STATUS "Qt5QuickWidgets version: ${Qt5QuickWidgets_VERSION}")
    get_target_property(QtQuickWidgets_location Qt5::QuickWidgets LOCATION)

    find_package(Qt5Quick)
    message(STATUS "Qt5Quick version: ${Qt5Quick_VERSION}")
    get_target_property(QtQuick_location Qt5::Quick LOCATION)

    find_package(Qt5Svg)
    message(STATUS "Qt5Svg version: ${Qt5Svg_VERSION}")
    get_target_property(QtSvg_location Qt5::Svg LOCATION)

    find_package(Qt5Concurrent)
    message(STATUS "Qt5Concurrent version: ${Qt5Concurrent_VERSION}")
    get_target_property(QtConcurrent_location Qt5::Concurrent LOCATION)

    find_package(Qt5LinguistTools)
    message(STATUS "Qt5LinguistTools version: ${Qt5LinguistTools_VERSION}")

    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        # Retrieve the absolute path to qmake and then use that path
        # to find the macdeployqt binary
        get_target_property(_qmake_executable Qt5::qmake IMPORTED_LOCATION)
        get_filename_component(_qt_bin_dir "${_qmake_executable}" DIRECTORY)
        find_program(MACDEPLOYQT_EXECUTABLE macdeployqt HINTS "${_qt_bin_dir}")

        # Put delivery result into dedicated directory
        set (CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
        set(HAVE_SNAPPY 0)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
        # Retrieve the absolute path to qmake and then use that path
        # to find the windeployqt binary
        get_target_property(_qmake_executable Qt5::qmake IMPORTED_LOCATION)
        get_filename_component(_qt_bin_dir "${_qmake_executable}" DIRECTORY)
        find_program(WINDEPLOYQT_EXECUTABLE windeployqt HINTS "${_qt_bin_dir}")

        # Put delivery result into dedicated directory
        set (CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/delivery)
endif()

else()
    message(STATUS "Building without UI, skipping Qt detection")
endif ()

message(STATUS "")
# Whether this build bundles its own Tor next to the daemon. ARM Linux
# (Raspberry Pi) has no Tor expert bundle, so it is turned OFF there and the
# daemon uses a system tor instead.
set(ALIAS_STAGE_TOR ON)
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    message(STATUS "=== Tor binary archive =====================================================")
    if (CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
        set(TOR_BUNDLE_ARCH "aarch64")
        set(TOR_BUNDLE_HASH "${TOR_BUNDLE_MAC_AARCH64_HASH}")
    else()
        set(TOR_BUNDLE_ARCH "x86_64")
        set(TOR_BUNDLE_HASH "${TOR_BUNDLE_MAC_X86_64_HASH}")
    endif()
    set(TOR_BUNDLE_NAME "tor-expert-bundle-macos-${TOR_BUNDLE_ARCH}-${TOR_BUNDLE_VERSION}.tar.gz")
    if (NOT TOR_ARCHIVE)
        message(STATUS "Downloading Tor expert bundle ${TOR_BUNDLE_VERSION} (${TOR_BUNDLE_ARCH})")
        include(DownloadFile)
        set(TOR_ARCHIVE "${CMAKE_BINARY_DIR}/${TOR_BUNDLE_NAME}")
        download_file(${TOR_BUNDLE_BASE_URL}/${TOR_BUNDLE_VERSION}/${TOR_BUNDLE_NAME} ${TOR_ARCHIVE} SHA256 ${TOR_BUNDLE_HASH})
    endif ()

    # The daemon starts Tor as ./tor.real from the Tor/ folder next to the binary
    # (src/net/net.cpp), so stage the bundle into that layout.
    set(TOR_STAGE_DIR "${CMAKE_BINARY_DIR}/tor-stage")
    if (NOT EXISTS "${TOR_STAGE_DIR}/Tor/tor.real")
        file(REMOVE_RECURSE "${TOR_STAGE_DIR}")
        file(MAKE_DIRECTORY "${TOR_STAGE_DIR}/unpack")
        execute_process(
                COMMAND ${CMAKE_COMMAND} -E tar xzf ${TOR_ARCHIVE}
                WORKING_DIRECTORY "${TOR_STAGE_DIR}/unpack"
                RESULT_VARIABLE torUnpackResult)
        if (NOT torUnpackResult EQUAL 0)
            message(FATAL_ERROR "Failed to unpack Tor expert bundle ${TOR_ARCHIVE}")
        endif ()
        file(MAKE_DIRECTORY "${TOR_STAGE_DIR}/Tor")
        file(COPY "${TOR_STAGE_DIR}/unpack/tor/" DESTINATION "${TOR_STAGE_DIR}/Tor"
                USE_SOURCE_PERMISSIONS)
        file(COPY "${TOR_STAGE_DIR}/unpack/data/geoip" "${TOR_STAGE_DIR}/unpack/data/geoip6"
                DESTINATION "${TOR_STAGE_DIR}/Tor")
        file(RENAME "${TOR_STAGE_DIR}/Tor/tor" "${TOR_STAGE_DIR}/Tor/tor.real")
        # torrc-defaults references PluggableTransports/lyrebird
        file(RENAME "${TOR_STAGE_DIR}/Tor/pluggable_transports" "${TOR_STAGE_DIR}/Tor/PluggableTransports")
        # Ship ALIAS' torrc-defaults, not the Tor Browser one from the bundle
        file(COPY "${CMAKE_SOURCE_DIR}/src/osx/torrc-defaults" DESTINATION "${TOR_STAGE_DIR}/Tor")
        file(REMOVE_RECURSE "${TOR_STAGE_DIR}/unpack")
    endif ()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if (CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|armv7|arm")
        # The Tor Project publishes no desktop Linux ARM expert bundle, so there
        # is nothing to download or stage here. The daemon falls back to a
        # system tor on PATH (run_tor() -> execvp("tor", ...)); the Raspberry Pi
        # package depends on the distro tor package.
        message(STATUS "=== Tor: ARM Linux uses system tor, nothing bundled =======================")
        set(ALIAS_STAGE_TOR OFF)
    else()
    message(STATUS "=== Tor binary archive =====================================================")
    set(TOR_BUNDLE_NAME "tor-expert-bundle-linux-x86_64-${TOR_BUNDLE_VERSION}.tar.gz")
    if (NOT TOR_ARCHIVE)
        message(STATUS "Downloading Tor expert bundle ${TOR_BUNDLE_VERSION} (x86_64)")
        include(DownloadFile)
        set(TOR_ARCHIVE "${CMAKE_BINARY_DIR}/${TOR_BUNDLE_NAME}")
        download_file(${TOR_BUNDLE_BASE_URL}/${TOR_BUNDLE_VERSION}/${TOR_BUNDLE_NAME} ${TOR_ARCHIVE} SHA256 ${TOR_BUNDLE_LINUX_X86_64_HASH})
    endif ()

    # Same Tor/tor.real layout as macOS, so run_tor() has one path to look for.
    # Linux writes its own torrc-defaults into the data dir at runtime, so the
    # one from the bundle is not shipped.
    set(TOR_STAGE_DIR "${CMAKE_BINARY_DIR}/tor-stage")
    if (NOT EXISTS "${TOR_STAGE_DIR}/Tor/tor.real")
        file(REMOVE_RECURSE "${TOR_STAGE_DIR}")
        file(MAKE_DIRECTORY "${TOR_STAGE_DIR}/unpack")
        execute_process(
                COMMAND ${CMAKE_COMMAND} -E tar xzf ${TOR_ARCHIVE}
                WORKING_DIRECTORY "${TOR_STAGE_DIR}/unpack"
                RESULT_VARIABLE torUnpackResult)
        if (NOT torUnpackResult EQUAL 0)
            message(FATAL_ERROR "Failed to unpack Tor expert bundle ${TOR_ARCHIVE}")
        endif ()
        file(MAKE_DIRECTORY "${TOR_STAGE_DIR}/Tor")
        # tor ships its own libssl/libcrypto/libevent beside the binary; keep the
        # executable bits so they stay loadable.
        file(COPY "${TOR_STAGE_DIR}/unpack/tor/" DESTINATION "${TOR_STAGE_DIR}/Tor"
                USE_SOURCE_PERMISSIONS)
        file(COPY "${TOR_STAGE_DIR}/unpack/data/geoip" "${TOR_STAGE_DIR}/unpack/data/geoip6"
                DESTINATION "${TOR_STAGE_DIR}/Tor")
        file(RENAME "${TOR_STAGE_DIR}/Tor/tor" "${TOR_STAGE_DIR}/Tor/tor.real")
        file(REMOVE_RECURSE "${TOR_STAGE_DIR}/unpack")
    endif ()
    endif ()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    message(STATUS "=== Tor and VCRuntime binary archives ======================================")
    if (CMAKE_CL_64)
        message(STATUS "Using x64 archives")
        set(WINDOWS_ARCH_SUFFIX "Win64")
        set(TOR_BUNDLE_ARCH "x86_64")
        set(TOR_BUNDLE_HASH "${TOR_BUNDLE_WIN64_HASH}")
        set(WINDOWS_VCRUNTIME_ARCHIVE_HASH "${VCRUNTIME_ARCHIVE_WIN64_HASH}")
    else()
        message(STATUS "Using x86 archives")
        set(WINDOWS_ARCH_SUFFIX "Win32")
        set(TOR_BUNDLE_ARCH "i686")
        set(TOR_BUNDLE_HASH "${TOR_BUNDLE_WIN32_HASH}")
        set(WINDOWS_VCRUNTIME_ARCHIVE_HASH "${VCRUNTIME_ARCHIVE_WIN32_HASH}")
    endif()
    set(TOR_BUNDLE_NAME "tor-expert-bundle-windows-${TOR_BUNDLE_ARCH}-${TOR_BUNDLE_VERSION}.tar.gz")
    if (NOT TOR_ARCHIVE)
        message(STATUS "Downloading Tor expert bundle ${TOR_BUNDLE_VERSION} (${TOR_BUNDLE_ARCH})")
        include(DownloadFile)
        set(TOR_ARCHIVE "${CMAKE_BINARY_DIR}/${TOR_BUNDLE_NAME}")
        download_file(${TOR_BUNDLE_BASE_URL}/${TOR_BUNDLE_VERSION}/${TOR_BUNDLE_NAME} ${TOR_ARCHIVE} SHA256 ${TOR_BUNDLE_HASH})
    else()
        message(STATUS "Using Tor archive from given path")
    endif()

    # The expert bundle lays out tor/ and data/, but the daemon launches Tor via
    # CreateProcessA("Tor/tor.exe", ...), so stage it into the Tor/ layout it expects.
    set(TOR_STAGE_DIR "${CMAKE_BINARY_DIR}/tor-stage")
    if (NOT EXISTS "${TOR_STAGE_DIR}/Tor/tor.exe")
        file(REMOVE_RECURSE "${TOR_STAGE_DIR}")
        file(MAKE_DIRECTORY "${TOR_STAGE_DIR}/unpack")
        execute_process(
                COMMAND ${CMAKE_COMMAND} -E tar xzf ${TOR_ARCHIVE}
                WORKING_DIRECTORY "${TOR_STAGE_DIR}/unpack"
                RESULT_VARIABLE torUnpackResult)
        if (NOT torUnpackResult EQUAL 0)
            message(FATAL_ERROR "Failed to unpack Tor expert bundle ${TOR_ARCHIVE}")
        endif ()
        file(MAKE_DIRECTORY "${TOR_STAGE_DIR}/Tor")
        file(COPY "${TOR_STAGE_DIR}/unpack/tor/" DESTINATION "${TOR_STAGE_DIR}/Tor")
        file(COPY "${TOR_STAGE_DIR}/unpack/data/geoip" "${TOR_STAGE_DIR}/unpack/data/geoip6"
                DESTINATION "${TOR_STAGE_DIR}/Tor")
        # torrc-defaults references PluggableTransports\lyrebird.exe
        file(RENAME "${TOR_STAGE_DIR}/Tor/pluggable_transports" "${TOR_STAGE_DIR}/Tor/PluggableTransports")
        # Ship ALIAS' torrc-defaults, not the Tor Browser one from the bundle
        file(COPY "${CMAKE_SOURCE_DIR}/src/win/torrc-defaults" DESTINATION "${TOR_STAGE_DIR}/Tor")
        file(REMOVE_RECURSE "${TOR_STAGE_DIR}/unpack")
    endif ()
    if (NOT VCRUNTIME_ARCHIVE)
        message(STATUS "Downloading VCRuntime archive")
        include(DownloadFile)
        set(VCRUNTIME_ARCHIVE "${CMAKE_BINARY_DIR}/VCRuntime.libraries.${WINDOWS_ARCH_SUFFIX}.zip")
        download_file(https://github.com/aliascash/resources/raw/main/resources/VCRuntime.libraries.${WINDOWS_ARCH_SUFFIX}.zip ${VCRUNTIME_ARCHIVE} SHA1 ${WINDOWS_VCRUNTIME_ARCHIVE_HASH})
    else()
        message(STATUS "Using VCRuntime archive from given path")
    endif()
endif()

# ============================================================================================
# Requires lib and include dir at once, separated by ";":
#     -DOPENSSL_ROOT_DIR=${BUILD_DIR}/usr/local/lib;${BUILD_DIR}/usr/local/include
message(STATUS "")
message(STATUS "=== OpenSSL ================================================================")
set(OPENSSL_USE_STATIC_LIBS TRUE)
find_package(OpenSSL)

message(STATUS "OPENSSL_FOUND: ${OPENSSL_FOUND}")
message(STATUS "OPENSSL_INCLUDE_DIR: ${OPENSSL_INCLUDE_DIR}")
message(STATUS "OPENSSL_CRYPTO_LIBRARY: ${OPENSSL_CRYPTO_LIBRARY}")
message(STATUS "OPENSSL_SSL_LIBRARY: ${OPENSSL_SSL_LIBRARY}")
message(STATUS "OPENSSL_LIBRARIES: ${OPENSSL_LIBRARIES}")
message(STATUS "OPENSSL_VERSION: ${OPENSSL_VERSION}")

# ============================================================================================
# Requires:
#     -DBerkeleyDB_ROOT_DIR=${BUILD_DIR}/libdb/libdb-install
#     -DBERKELEYDB_INCLUDE_DIR=${BUILD_DIR}/libdb/libdb-install/include
message(STATUS "")
message(STATUS "=== Berkeley DB ============================================================")
find_package(BerkeleyDB 4)

# ============================================================================================
# Requires:
#     -Dleveldb_DIR=${BUILD_DIR}/usr/local/lib/cmake/leveldb
message(STATUS "")
message(STATUS "=== LevelDB ================================================================")
find_package(leveldb)
message(STATUS "LevelDB directory: ${leveldb_DIR}")
message(STATUS "LevelDB version: ${leveldb_VERSION}")

# leveldb 1.22 adds `-Werror -Wthread-safety` as PUBLIC compile options, which
# propagate through leveldb::leveldb to every consumer. Modern clang's
# thread-safety analysis then errors inside Boost's thread headers. Strip the
# propagated options from the imported target; they are warning flags only and
# are not needed to consume leveldb. No-op where leveldb didn't set them (GCC/MSVC).
if(TARGET leveldb::leveldb)
    set_target_properties(leveldb::leveldb PROPERTIES INTERFACE_COMPILE_OPTIONS "")
endif()

# ============================================================================================
message(STATUS "")
message(STATUS "=== Dive into subdirs... ===================================================")
add_subdirectory(src)

# ============================================================================================
#message(STATUS "=== List of all variables ==================================================")
#get_cmake_property(_variableNames VARIABLES)
#list (SORT _variableNames)
#foreach (_variableName ${_variableNames})
#    message(STATUS "${_variableName}=${${_variableName}}")
#endforeach ()
