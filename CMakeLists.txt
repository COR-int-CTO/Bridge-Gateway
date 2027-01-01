cmake_minimum_required(VERSION 3.20)

project(chzdr_bridge
    VERSION 0.2.1
    DESCRIPTION "CHZDR-BRIDGE — сетевой шлюз для OpenWrt"
    LANGUAGES CXX
)

add_executable(chzdr-bridge
    src/main.cpp
    src/device_identity.cpp
    src/cor_link_protocol.cpp
)

target_compile_features(chzdr-bridge PRIVATE cxx_std_17)

set_target_properties(chzdr-bridge PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_compile_options(chzdr-bridge PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

option(CHZDR_BUILD_UI "Собирать DOS-подобный интерфейс настройки" ON)
if(CHZDR_BUILD_UI)
    # Для корректного вывода UTF-8 используем именно wide-character ncurses.
    find_path(NCURSESW_INCLUDE_DIR ncursesw/curses.h)
    find_library(NCURSESW_LIBRARY NAMES ncursesw)
    if(NCURSESW_INCLUDE_DIR AND NCURSESW_LIBRARY)
        add_executable(chzdr-bridge-ui
            src/ui_main.cpp
            src/terminal_ui.cpp
            src/system_info.cpp
            src/device_identity.cpp
        )
        target_include_directories(chzdr-bridge-ui PRIVATE ${NCURSESW_INCLUDE_DIR} src)
        target_compile_features(chzdr-bridge-ui PRIVATE cxx_std_17)
        set_target_properties(chzdr-bridge-ui PROPERTIES
            CXX_STANDARD 17
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
        )
        target_compile_options(chzdr-bridge-ui PRIVATE
            -Wall
            -Wextra
            -Wpedantic
        )
        target_link_libraries(chzdr-bridge-ui PRIVATE ${NCURSESW_LIBRARY})
        install(TARGETS chzdr-bridge-ui RUNTIME DESTINATION bin)
    else()
        message(WARNING "Библиотека ncursesw не найдена: chzdr-bridge-ui не будет собран. Установите пакет разработки ncurses или задайте -DCHZDR_BUILD_UI=OFF.")
    endif()
endif()

option(CHZDR_BUILD_TESTS "Собирать модульные тесты" OFF)
if(CHZDR_BUILD_TESTS)
    enable_testing()
    add_executable(device-identity-test
        tests/device_identity_test.cpp
        src/device_identity.cpp
    )
    target_include_directories(device-identity-test PRIVATE src)
    target_compile_features(device-identity-test PRIVATE cxx_std_17)
    set_target_properties(device-identity-test PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_options(device-identity-test PRIVATE
        -Wall
        -Wextra
        -Wpedantic
    )
    add_test(NAME device-identity COMMAND device-identity-test)

    add_executable(system-info-test
        tests/system_info_test.cpp
        src/system_info.cpp
    )
    target_include_directories(system-info-test PRIVATE src)
    target_compile_features(system-info-test PRIVATE cxx_std_17)
    set_target_properties(system-info-test PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_options(system-info-test PRIVATE
        -Wall
        -Wextra
        -Wpedantic
    )
    add_test(NAME system-info COMMAND system-info-test)

    add_executable(cor-link-protocol-test
        tests/cor_link_protocol_test.cpp
        src/cor_link_protocol.cpp
    )
    target_include_directories(cor-link-protocol-test PRIVATE src)
    target_compile_features(cor-link-protocol-test PRIVATE cxx_std_17)
    set_target_properties(cor-link-protocol-test PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_options(cor-link-protocol-test PRIVATE
        -Wall
        -Wextra
        -Wpedantic
    )
    add_test(NAME cor-link-protocol COMMAND cor-link-protocol-test)
endif()

install(TARGETS chzdr-bridge
    RUNTIME DESTINATION bin
)
