cmake_minimum_required(VERSION 3.20)

project(cor_bridge_gateway
    VERSION 0.1.0
    DESCRIPTION "COR-Bridge Gateway for OpenWrt"
    LANGUAGES CXX
)

add_executable(cor-bridge-gateway
    src/main.cpp
)

target_compile_features(cor-bridge-gateway PRIVATE cxx_std_17)

set_target_properties(cor-bridge-gateway PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_compile_options(cor-bridge-gateway PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

install(TARGETS cor-bridge-gateway
    RUNTIME DESTINATION bin
)
