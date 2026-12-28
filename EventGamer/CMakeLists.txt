# EventGamer - telephone controls for Snake in MadMapper.
# Copyright (C) 2026 Stefan Schuermans
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program. If not, see <https://www.gnu.org/licenses/>.
#
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
project(EventGamer VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
include(cmake/OSCDependencies.cmake)

find_package(tomlplusplus 3.4 CONFIG QUIET)
if(NOT tomlplusplus_FOUND)
    include(FetchContent)
    FetchContent_Declare(tomlplusplus
        GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git
        GIT_TAG v3.4.0
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(tomlplusplus)
endif()

# Native Windows builds may supply the PJPROJECT SDK and its full library list.
set(PJPROJECT_INCLUDE_DIR "" CACHE PATH "PJPROJECT SDK include directory")
set(PJPROJECT_LIBRARIES "" CACHE STRING "PJPROJECT SDK libraries, including dependencies")
add_library(eventgamer_pjproject INTERFACE)
if(PJPROJECT_INCLUDE_DIR AND PJPROJECT_LIBRARIES)
    target_include_directories(eventgamer_pjproject INTERFACE "${PJPROJECT_INCLUDE_DIR}")
    target_link_libraries(eventgamer_pjproject INTERFACE ${PJPROJECT_LIBRARIES})
else()
    set(PJPROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.deps/pjproject/install"
        CACHE PATH "Local PJPROJECT installation prefix")
    # FindPkgConfig searches CMAKE_PREFIX_PATH as well as system installations.
    if(EXISTS "${PJPROJECT_ROOT}/lib/pkgconfig/libpjproject.pc")
        list(PREPEND CMAKE_PREFIX_PATH "${PJPROJECT_ROOT}")
        message(STATUS "Using local PJPROJECT prefix: ${PJPROJECT_ROOT}")
        # Rebuilding PJPROJECT can rename its libraries, which contain the OS version:
        # configure again when that happens.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${PJPROJECT_ROOT}/lib/pkgconfig/libpjproject.pc")
    endif()
    find_package(PkgConfig REQUIRED)
    # pkg_check_modules() otherwise keeps the library names of the first run forever.
    unset(__pkg_config_checked_PJPROJECT CACHE)
    pkg_check_modules(PJPROJECT REQUIRED libpjproject)
    target_include_directories(eventgamer_pjproject INTERFACE ${PJPROJECT_INCLUDE_DIRS})
    target_compile_options(eventgamer_pjproject INTERFACE ${PJPROJECT_CFLAGS_OTHER})
    # PJPROJECT commonly installs static libraries, so include private dependencies.
    target_link_directories(eventgamer_pjproject INTERFACE ${PJPROJECT_STATIC_LIBRARY_DIRS})
    target_link_libraries(eventgamer_pjproject INTERFACE ${PJPROJECT_STATIC_LIBRARIES})
    # Link options are de-duplicated, which would turn "-framework A -framework B"
    # (macOS) into "-framework A B"; SHELL: keeps each pair together.
    string(REPLACE "-framework;" "SHELL:-framework " pjproject_link_options
        "${PJPROJECT_STATIC_LDFLAGS_OTHER}")
    target_link_options(eventgamer_pjproject INTERFACE ${pjproject_link_options})
endif()

add_library(eventgamer_osc STATIC
    src/osc_transport.cpp src/osc_transport.h
    src/game_protocol.cpp src/game_protocol.h src/game_id.h
    src/game_message.cpp src/game_message.h
)
target_compile_features(eventgamer_osc PUBLIC cxx_std_17)
set_target_properties(eventgamer_osc PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(eventgamer_osc PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(eventgamer_osc PRIVATE eventgamer_asio eventgamer_oscpack)

add_custom_target(eventgamer_version
    COMMAND "${CMAKE_COMMAND}" -DVERSION=${PROJECT_VERSION}
        "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/generated/version.h"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/WriteVersion.cmake"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/generated/version.h"
    COMMENT "Checking version"
    VERBATIM
)

add_executable(EventGamer
    src/main.cpp src/config.cpp src/config.h
    src/sip.cpp src/sip.h src/shutdown.cpp src/shutdown.h
    src/registration_retry.cpp src/registration_retry.h
    src/call.cpp src/call.h src/call_queue.cpp src/call_queue.h
    src/call_log.cpp src/call_log.h src/call_record.cpp src/call_record.h
    src/app_log.cpp src/app_log.h src/log_file.cpp src/log_file.h
    src/mapper_watch.cpp src/mapper_watch.h
    src/client.h src/logic.cpp src/logic.h
    src/timeout_manager.cpp src/timeout_manager.h
    src/queue_logic.cpp src/queue_logic.h
    src/game_logic.cpp src/game_logic.h
    src/pong_match.cpp src/pong_match.h
    src/game_screen.cpp src/game_screen.h
    src/game_switch.cpp src/game_switch.h
    src/unavailable_logic.cpp src/unavailable_logic.h
)
target_compile_features(EventGamer PRIVATE cxx_std_17)
add_dependencies(EventGamer eventgamer_version)
target_include_directories(EventGamer PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
set_target_properties(EventGamer PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(EventGamer PRIVATE tomlplusplus::tomlplusplus eventgamer_pjproject
    eventgamer_osc)

include(CTest)
if(BUILD_TESTING)
    add_executable(timeout_manager_test tests/timeout_manager_test.cpp
        src/timeout_manager.cpp src/logic.cpp src/call_record.cpp)
    target_include_directories(timeout_manager_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(timeout_manager_test PRIVATE cxx_std_17)
    add_test(NAME timeout_manager COMMAND timeout_manager_test)
    add_executable(registration_retry_test tests/registration_retry_test.cpp
        src/registration_retry.cpp)
    target_include_directories(registration_retry_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(registration_retry_test PRIVATE cxx_std_17)
    add_test(NAME registration_retry COMMAND registration_retry_test)
    add_executable(osc_protocol_test tests/osc_protocol_test.cpp)
    target_link_libraries(osc_protocol_test PRIVATE eventgamer_osc eventgamer_asio eventgamer_oscpack)
    add_test(NAME osc_protocol_ipv4 COMMAND osc_protocol_test ipv4)
    add_test(NAME osc_protocol_ipv6 COMMAND osc_protocol_test ipv6)
    add_test(NAME osc_protocol_auto COMMAND osc_protocol_test auto)
    set_tests_properties(osc_protocol_ipv6 PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(osc_protocol_ipv4 osc_protocol_ipv6 osc_protocol_auto PROPERTIES TIMEOUT 10)
    add_executable(game_logic_test tests/game_logic_test.cpp
        src/game_logic.cpp src/game_screen.cpp src/call_queue.cpp src/timeout_manager.cpp
        src/logic.cpp src/call_record.cpp src/mapper_watch.cpp)
    target_link_libraries(game_logic_test PRIVATE eventgamer_osc eventgamer_asio eventgamer_oscpack)
    add_test(NAME game_logic COMMAND game_logic_test)
    set_tests_properties(game_logic PROPERTIES TIMEOUT 10)
    add_executable(pong_match_test tests/pong_match_test.cpp
        src/pong_match.cpp src/game_screen.cpp src/call_queue.cpp src/timeout_manager.cpp
        src/logic.cpp src/call_record.cpp src/mapper_watch.cpp)
    target_link_libraries(pong_match_test PRIVATE eventgamer_osc eventgamer_asio eventgamer_oscpack)
    add_test(NAME pong_match COMMAND pong_match_test)
    set_tests_properties(pong_match PROPERTIES TIMEOUT 10)
    add_executable(unavailable_logic_test tests/unavailable_logic_test.cpp
        src/unavailable_logic.cpp src/timeout_manager.cpp src/logic.cpp src/call_record.cpp)
    target_link_libraries(unavailable_logic_test PRIVATE
        eventgamer_osc eventgamer_asio eventgamer_oscpack)
    add_test(NAME unavailable_logic COMMAND unavailable_logic_test)
    add_executable(game_switch_test tests/game_switch_test.cpp src/game_switch.cpp)
    target_link_libraries(game_switch_test PRIVATE eventgamer_osc)
    add_test(NAME game_switch COMMAND game_switch_test)
    add_executable(config_test tests/config_test.cpp src/config.cpp)
    target_include_directories(config_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(config_test PRIVATE cxx_std_17)
    target_link_libraries(config_test PRIVATE tomlplusplus::tomlplusplus)
    add_test(NAME config COMMAND config_test)
    add_executable(queue_logic_test tests/queue_logic_test.cpp
        src/queue_logic.cpp src/timeout_manager.cpp src/logic.cpp src/call_record.cpp)
    target_include_directories(queue_logic_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(queue_logic_test PRIVATE cxx_std_17)
    add_test(NAME queue_logic COMMAND queue_logic_test)
    add_executable(call_queue_test tests/call_queue_test.cpp
        src/call_queue.cpp src/timeout_manager.cpp src/logic.cpp src/call_record.cpp)
    target_include_directories(call_queue_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(call_queue_test PRIVATE cxx_std_17)
    add_test(NAME call_queue COMMAND call_queue_test)
    add_executable(call_record_test tests/call_record_test.cpp src/call_record.cpp)
    target_include_directories(call_record_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(call_record_test PRIVATE cxx_std_17)
    add_test(NAME call_record COMMAND call_record_test)
    add_executable(call_log_test tests/call_log_test.cpp
        src/call_log.cpp src/call_record.cpp src/log_file.cpp)
    target_include_directories(call_log_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(call_log_test PRIVATE cxx_std_17)
    add_test(NAME call_log COMMAND call_log_test)
    add_executable(app_log_test tests/app_log_test.cpp src/app_log.cpp src/log_file.cpp)
    target_include_directories(app_log_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(app_log_test PRIVATE cxx_std_17)
    add_test(NAME app_log COMMAND app_log_test)
    add_executable(mapper_watch_test tests/mapper_watch_test.cpp src/mapper_watch.cpp)
    target_include_directories(mapper_watch_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(mapper_watch_test PRIVATE cxx_std_17)
    add_test(NAME mapper_watch COMMAND mapper_watch_test)
    # The report script needs Python only at run time, so its test is optional too.
    find_package(Python3 3.7 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME call_report COMMAND Python3::Interpreter
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/call_report_test.py")
    endif()
endif()
if(MSVC)
    target_compile_options(EventGamer PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(EventGamer PRIVATE -Wall -Wextra -Wpedantic)
endif()
