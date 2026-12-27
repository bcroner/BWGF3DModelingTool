cmake_minimum_required(VERSION 3.20)
project(BWGF3DModelingTool VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(bwgf_modeler INTERFACE)
target_include_directories(bwgf_modeler INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/modeler)

add_executable(bwgf_modeler_cli src/main.cpp)
target_link_libraries(bwgf_modeler_cli PRIVATE bwgf_modeler)
