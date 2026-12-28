cmake_minimum_required(VERSION 3.20)
project(BWGF3DModelingTool VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

include(FetchContent)

FetchContent_Declare(glm GIT_REPOSITORY https://github.com GIT_TAG 1.0.1)
FetchContent_Declare(glfw GIT_REPOSITORY https://github.com GIT_TAG 3.4)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com GIT_TAG v1.91.5-docking)
FetchContent_Declare(imguizmo GIT_REPOSITORY https://github.com GIT_TAG master)

FetchContent_MakeAvailable(glm glfw imgui imguizmo)

find_package(OpenGL REQUIRED)

add_library(imgui_lib STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
    ${imguizmo_SOURCE_DIR}/ImGuizmo.cpp
)
target_include_directories(imgui_lib PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${imguizmo_SOURCE_DIR})
target_link_libraries(imgui_lib PUBLIC glfw OpenGL::GL)

add_library(bwgf_model_core INTERFACE)
target_include_directories(bwgf_model_core INTERFACE include)
target_link_libraries(bwgf_model_core INTERFACE glm::glm)

add_executable(bwgf_modeler src/main.cpp)
target_link_libraries(bwgf_modeler PRIVATE bwgf_model_core imgui_lib OpenGL::GL)

enable_testing()
add_executable(test_mesh tests/test_half_edge.cpp)
target_link_libraries(test_mesh PRIVATE bwgf_model_core)
add_test(NAME HalfEdgeManifoldTest COMMAND test_mesh)
