cmake_minimum_required(VERSION 3.20)
project(BWGF3DModelingTool VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com
    GIT_TAG 1.0.1
)
FetchContent_MakeAvailable(glm)

add_library(bwgf_model_core INTERFACE)
target_include_directories(bwgf_model_core INTERFACE include)
target_link_libraries(bwgf_model_core INTERFACE glm::glm)

add_executable(bwgf_modeler src/main.cpp)
target_link_libraries(bwgf_modeler PRIVATE bwgf_model_core)

enable_testing()
add_executable(test_mesh tests/test_half_edge.cpp)
target_link_libraries(test_mesh PRIVATE bwgf_model_core)
add_test(NAME HalfEdgeManifoldTest COMMAND test_mesh)
