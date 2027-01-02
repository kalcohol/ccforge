cmake_minimum_required(VERSION 3.20)
project(RelayClient LANGUAGES CXX)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(CCForgeInstallConsumer CONFIG REQUIRED)
foreach(kind IN ITEMS STATIC SHARED)
    add_executable(client_${kind} main.cpp)
    target_link_libraries(client_${kind} PRIVATE ccforge_install_consumer::relay_${kind})
endforeach()
