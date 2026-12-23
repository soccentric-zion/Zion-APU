# Zion-APU - Linux (Cortex-A53) daemon for the Zion APU <-> RPU link.
# SPDX-License-Identifier: AGPL-3.0-only
cmake_minimum_required(VERSION 3.16)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" ZION_APU_VERSION_STRING LIMIT_COUNT 1)
project(zion-apu VERSION ${ZION_APU_VERSION_STRING} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ZION_APU_BUILD_TESTS "Build unit and integration tests" ON)
option(ZION_APU_WARNINGS_AS_ERRORS "Treat warnings as errors" ON)
option(ZION_APU_SANITIZE "Build with ASan+UBSan" OFF)
option(ZION_APU_COVERAGE "Build with gcov instrumentation" OFF)
option(ZION_APU_FETCH_DEPS "Download flatbuffers/googletest when not installed" ON)
set(ZION_APU_BUILD_ID "dev" CACHE STRING "Short build id reported in Hello and --version")

include(GNUInstallDirs)
include(cmake/CompilerWarnings.cmake)
include(cmake/Flatbuffers.cmake)

zion_apu_generate_schema(${CMAKE_CURRENT_SOURCE_DIR}/schema/zion_link.fbs)

add_subdirectory(lib)
add_subdirectory(app)

if(ZION_APU_BUILD_TESTS AND NOT CMAKE_CROSSCOMPILING)
  enable_testing()
  add_subdirectory(test)
endif()

# Configuration, systemd unit and tmpfiles go to absolute system paths. Yocto installs them itself
# (see meta-zion) and builds with -DZION_APU_INSTALL_DATA=OFF.
option(ZION_APU_INSTALL_DATA "Install the config file, systemd unit and tmpfiles snippet" ON)
set(ZION_APU_SYSCONFDIR "/etc" CACHE PATH "Where zion/zion-apud.conf is installed")
set(ZION_APU_SYSTEMD_UNITDIR "/usr/lib/systemd/system" CACHE PATH "systemd system unit directory")
set(ZION_APU_TMPFILESDIR "/usr/lib/tmpfiles.d" CACHE PATH "tmpfiles.d directory")
if(ZION_APU_INSTALL_DATA)
  install(FILES etc/zion-apud.conf DESTINATION ${ZION_APU_SYSCONFDIR}/zion)
  install(FILES systemd/zion-apud.service DESTINATION ${ZION_APU_SYSTEMD_UNITDIR})
  install(FILES systemd/zion-apud.tmpfiles.conf DESTINATION ${ZION_APU_TMPFILESDIR} RENAME zion-apud.conf)
endif()

# ---- packaging (cpack -G DEB) ---------------------------------------------------------------
set(CPACK_PACKAGE_NAME "zion-apu")
set(CPACK_PACKAGE_VENDOR "Soccentric LLC")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Zion APU <-> RPU link daemon (RPMsg + FlatBuffers heartbeat)")
set(CPACK_PACKAGE_CONTACT "Soccentric LLC")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Soccentric LLC")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/soccentric-zion/Zion-APU")
set(CPACK_DEBIAN_PACKAGE_SECTION "misc")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_SET_DESTDIR ON)
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "")
include(CPack)
