cmake_minimum_required(VERSION 3.20)
project(chzdr_bridge VERSION 0.2.1 DESCRIPTION "CHZDR-BRIDGE — сетевой шлюз для OpenWrt" LANGUAGES CXX)

# Номер сборки — количество коммитов текущей ветки; дата фиксируется при конфигурации.
find_package(Git QUIET)
set(CHZDR_BUILD_NUMBER "0")
if(GIT_FOUND)
    execute_process(
        COMMAND ${GIT_EXECUTABLE} rev-list --count HEAD
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE CHZDR_BUILD_NUMBER
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
    if(NOT CHZDR_BUILD_NUMBER MATCHES "^[0-9]+$")
        set(CHZDR_BUILD_NUMBER "0")
    endif()
endif()
set(CHZDR_BUILD_VERSION "${PROJECT_VERSION}.${CHZDR_BUILD_NUMBER}")
string(TIMESTAMP CHZDR_BUILD_DATE "%Y-%m-%dT%H:%M:%SZ" UTC)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBWEBSOCKETS REQUIRED IMPORTED_TARGET libwebsockets)

add_executable(chzdr-bridge
    src/main.cpp src/device_identity.cpp src/cor_link_protocol.cpp src/cor_link_message_dispatcher.cpp
    src/cor_link_wss.cpp src/cor_link_token_store.cpp src/cor_link_account_store.cpp
    src/cor_link_session.cpp src/control_ipc.cpp src/event_log.cpp)
target_compile_features(chzdr-bridge PRIVATE cxx_std_17)
target_compile_definitions(chzdr-bridge PRIVATE
    CHZDR_BUILD_VERSION="${CHZDR_BUILD_VERSION}"
    CHZDR_BUILD_DATE="${CHZDR_BUILD_DATE}")
target_include_directories(chzdr-bridge PRIVATE src)
target_link_libraries(chzdr-bridge PRIVATE PkgConfig::LIBWEBSOCKETS)
set_target_properties(chzdr-bridge PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_compile_options(chzdr-bridge PRIVATE -Wall -Wextra -Wpedantic)

option(CHZDR_BUILD_UI "Собирать DOS-подобный интерфейс настройки" ON)
if(CHZDR_BUILD_UI)
    find_path(NCURSESW_INCLUDE_DIR ncursesw/curses.h)
    find_library(NCURSESW_LIBRARY NAMES ncursesw)
    if(NCURSESW_INCLUDE_DIR AND NCURSESW_LIBRARY)
        add_executable(chzdr-bridge-ui src/ui_main.cpp src/terminal_ui.cpp src/system_info.cpp src/device_identity.cpp src/control_ipc.cpp)
        target_include_directories(chzdr-bridge-ui PRIVATE ${NCURSESW_INCLUDE_DIR} src)
        target_compile_features(chzdr-bridge-ui PRIVATE cxx_std_17)
        set_target_properties(chzdr-bridge-ui PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
        target_compile_options(chzdr-bridge-ui PRIVATE -Wall -Wextra -Wpedantic)
        target_link_libraries(chzdr-bridge-ui PRIVATE ${NCURSESW_LIBRARY})
        install(TARGETS chzdr-bridge-ui RUNTIME DESTINATION bin)
    else()
        message(WARNING "Библиотека ncursesw не найдена: chzdr-bridge-ui не будет собран. Установите пакет разработки ncurses или задайте -DCHZDR_BUILD_UI=OFF.")
    endif()
endif()

option(CHZDR_BUILD_TESTS "Собирать модульные тесты" OFF)
if(CHZDR_BUILD_TESTS)
    enable_testing()
    add_executable(event-log-test tests/event_log_test.cpp src/event_log.cpp)
    target_include_directories(event-log-test PRIVATE src)
    target_compile_features(event-log-test PRIVATE cxx_std_17)
    target_compile_options(event-log-test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME event-log COMMAND event-log-test)

    add_executable(device-identity-test tests/device_identity_test.cpp src/device_identity.cpp)
    target_include_directories(device-identity-test PRIVATE src)
    target_compile_features(device-identity-test PRIVATE cxx_std_17)
    set_target_properties(device-identity-test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_compile_options(device-identity-test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME device-identity COMMAND device-identity-test)

    add_executable(system-info-test tests/system_info_test.cpp src/system_info.cpp)
    target_include_directories(system-info-test PRIVATE src)
    target_compile_features(system-info-test PRIVATE cxx_std_17)
    set_target_properties(system-info-test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_compile_options(system-info-test PRIVATE -Wall -Wextra -Wpedantic)

    add_executable(cor-link-protocol-test tests/cor_link_protocol_test.cpp src/cor_link_protocol.cpp src/cor_link_message_dispatcher.cpp)
    target_include_directories(cor-link-protocol-test PRIVATE src)
    target_compile_features(cor-link-protocol-test PRIVATE cxx_std_17)
    set_target_properties(cor-link-protocol-test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_compile_options(cor-link-protocol-test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME cor-link-protocol COMMAND cor-link-protocol-test)


    add_executable(cor-link-message-dispatcher-test
        tests/cor_link_message_dispatcher_test.cpp
        src/cor_link_message_dispatcher.cpp)
    target_include_directories(cor-link-message-dispatcher-test PRIVATE src)
    target_compile_features(cor-link-message-dispatcher-test PRIVATE cxx_std_17)
    set_target_properties(cor-link-message-dispatcher-test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_compile_options(cor-link-message-dispatcher-test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME cor-link-message-dispatcher COMMAND cor-link-message-dispatcher-test)

    add_executable(cor-link-wss-test tests/cor_link_wss_test.cpp src/cor_link_wss.cpp)
    target_include_directories(cor-link-wss-test PRIVATE src)
    target_compile_features(cor-link-wss-test PRIVATE cxx_std_17)
    target_link_libraries(cor-link-wss-test PRIVATE PkgConfig::LIBWEBSOCKETS)
    target_compile_options(cor-link-wss-test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME cor-link-wss COMMAND cor-link-wss-test)

    add_executable(cor-link-account-store-test tests/cor_link_account_store_test.cpp src/cor_link_account_store.cpp)
    target_include_directories(cor-link-account-store-test PRIVATE src)
    target_compile_features(cor-link-account-store-test PRIVATE cxx_std_17)
    target_compile_options(cor-link-account-store-test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME cor-link-account-store COMMAND cor-link-account-store-test)

    add_executable(cor-link-token-store-test tests/cor_link_token_store_test.cpp src/cor_link_token_store.cpp)
    target_include_directories(cor-link-token-store-test PRIVATE src)
    target_compile_features(cor-link-token-store-test PRIVATE cxx_std_17)
    set_target_properties(cor-link-token-store-test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_compile_options(cor-link-token-store-test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME cor-link-token-store COMMAND cor-link-token-store-test)

    add_executable(control-ipc-test tests/control_ipc_test.cpp src/control_ipc.cpp)
    target_include_directories(control-ipc-test PRIVATE src)
    target_compile_features(control-ipc-test PRIVATE cxx_std_17)
    target_compile_options(control-ipc-test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME control-ipc COMMAND control-ipc-test)
endif()

install(TARGETS chzdr-bridge RUNTIME DESTINATION bin)
