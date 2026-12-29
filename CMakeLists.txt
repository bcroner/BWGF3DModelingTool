cmake_minimum_required(VERSION 3.20)
project(BWGF3DModelingTool VERSION 0.3.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

include(FetchContent)

set(_GH_HOST "github.com")
string(JOIN "/" _GLM_URL      "https:/" "${_GH_HOST}" "g-truc" "glm")
string(JOIN "/" _GLFW_URL     "https:/" "${_GH_HOST}" "glfw" "glfw")
string(JOIN "/" _IMGUI_URL    "https:/" "${_GH_HOST}" "ocornut" "imgui")
string(JOIN "/" _IMGUIZMO_URL "https:/" "${_GH_HOST}" "CedricGuillemet" "ImGuizmo")

if(NOT TARGET glm::glm)
    FetchContent_Declare(glm GIT_REPOSITORY "${_GLM_URL}" GIT_TAG 1.0.1)
    FetchContent_MakeAvailable(glm)
endif()

if(NOT TARGET glfw)
    FetchContent_Declare(glfw GIT_REPOSITORY "${_GLFW_URL}" GIT_TAG 3.4)
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(glfw)
endif()

find_package(OpenGL REQUIRED)

if(NOT TARGET bwgf_imgui_lib)
    FetchContent_Declare(imgui GIT_REPOSITORY "${_IMGUI_URL}" GIT_TAG v1.91.5-docking)
    FetchContent_Declare(imguizmo GIT_REPOSITORY "${_IMGUIZMO_URL}" GIT_TAG master)
    FetchContent_MakeAvailable(imgui imguizmo)
    if(TARGET imguizmo)
        target_include_directories(imguizmo PUBLIC "${imgui_SOURCE_DIR}")
    endif()
    file(GLOB IMGUIZMO_CPP "${imguizmo_SOURCE_DIR}/ImGuizmo.cpp" "${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp")

    add_library(bwgf_imgui_lib STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
        ${IMGUIZMO_CPP}
    )
    target_include_directories(bwgf_imgui_lib PUBLIC
        ${imgui_SOURCE_DIR}
        ${imgui_SOURCE_DIR}/backends
        ${imguizmo_SOURCE_DIR}
        ${imguizmo_SOURCE_DIR}/src
    )
    target_link_libraries(bwgf_imgui_lib PUBLIC glfw OpenGL::GL)
    if(APPLE)
        target_compile_definitions(bwgf_imgui_lib PUBLIC GL_SILENCE_DEPRECATION)
    endif()
endif()

if(NOT TARGET bwgf_model_core)
    add_library(bwgf_model_core INTERFACE)
    target_include_directories(bwgf_model_core INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(bwgf_model_core INTERFACE glm::glm)
endif()

if(NOT TARGET bwgf_modeler)
    add_executable(bwgf_modeler ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
    target_link_libraries(bwgf_modeler PRIVATE bwgf_model_core bwgf_imgui_lib OpenGL::GL)
endif()

if(CMAKE_PROJECT_NAME STREQUAL PROJECT_NAME)
    enable_testing()
    add_executable(test_mesh tests/test_half_edge.cpp)
    target_link_libraries(test_mesh PRIVATE bwgf_model_core)
    add_test(NAME HalfEdgeManifoldTest COMMAND test_mesh)
endif()

target_include_directories(bwgf_modeler PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/modeler")
