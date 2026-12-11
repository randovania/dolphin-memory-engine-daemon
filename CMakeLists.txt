cmake_minimum_required(VERSION 3.23)
project(dolphin_memory_engine_daemon)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Boost REQUIRED CONFIG)
find_library(LIBCAP_LIBRARY cap REQUIRED)

add_executable(dolphin_memory_engine_daemon
        src/daemon/main.cpp
        src/daemon/Daemon.cpp
        src/daemon/Daemon.h
        src/daemon/Log.h
        src/daemon/LogFormat.cpp
        src/daemon/LogFormat.h
        src/daemon/Session.cpp
        src/daemon/Session.h
)

target_link_libraries(dolphin_memory_engine_daemon PRIVATE Boost::headers)
target_compile_options(dolphin_memory_engine_daemon PRIVATE -Wall -Wextra)

add_subdirectory(external/dolphin-memory-engine/Source)

target_link_libraries(dolphin_memory_engine_daemon PRIVATE dolphin-memory-engine ${LIBCAP_LIBRARY})

include(GNUInstallDirs)

set(PACKAGE_VERSION "0.0.0" CACHE STRING "Package version")

install(TARGETS dolphin_memory_engine_daemon RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES dist/dolphin-memory-engine-daemon.service DESTINATION lib/systemd/system)

set(CPACK_PACKAGE_NAME "dolphin-memory-engine-daemon")
set(CPACK_PACKAGE_VERSION ${PACKAGE_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Dolphin Memory Engine Daemon")
set(CPACK_PACKAGE_DESCRIPTION "A daemon for running dolphin in randovania as a nintendont connection")
set(CPACK_PACKAGE_CONTACT "ndbrandes@gmail.com")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_STRIP_FILES TRUE)

set(CPACK_DEBIAN_PACKAGE_DEPENDS "libcap2")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA "${CMAKE_CURRENT_SOURCE_DIR}/dist/deb/postinst")

set(CPACK_RPM_PACKAGE_REQUIRES "libcap")
set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_RPM_POST_INSTALL_SCRIPT_FILE "${CMAKE_CURRENT_SOURCE_DIR}/dist/rpm/postinst.sh")

include(CPack)

