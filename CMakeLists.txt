cmake_minimum_required(VERSION 3.20)
project(BWGF3DModelingTool VERSION 0.6.0 LANGUAGES C CXX)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(BWGF_TOP_LEVEL ON)
    if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
        set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    endif()
else()
    set(BWGF_TOP_LEVEL OFF)
endif()
option(BWGF_BUILD_GUI "Build the interactive modeler window" ON)
option(BWGF_BUILD_TESTS "Build the tests" ${BWGF_TOP_LEVEL})

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC AND BWGF_TOP_LEVEL)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")  # programs run without extra installs
endif()
include(FetchContent)

if(NOT TARGET glm::glm)
    FetchContent_Declare(glm GIT_REPOSITORY https://github.com/g-truc/glm.git GIT_TAG 1.0.1 GIT_SHALLOW ON)
    FetchContent_MakeAvailable(glm)
endif()

# Header-only modeling core. Sibling projects can add_subdirectory() this repo and link it.
if(NOT TARGET bwgf_model_core)
    add_library(bwgf_model_core INTERFACE)
    target_include_directories(bwgf_model_core INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/modeler)
    target_link_libraries(bwgf_model_core INTERFACE glm::glm)
    target_compile_features(bwgf_model_core INTERFACE cxx_std_20)
endif()

# Image files, for repainting textures. Only needed by code that includes bwgf/image_codec.hpp.
if(NOT TARGET bwgf_model_images)
    FetchContent_Declare(stb GIT_REPOSITORY https://github.com/nothings/stb.git
        GIT_TAG 21866938dc8288aec83f31bb02e655a0d3847cd7 SOURCE_SUBDIR no-cmake)
    FetchContent_MakeAvailable(stb)
    add_library(bwgf_model_images STATIC src/image_codec.cpp)
    target_include_directories(bwgf_model_images SYSTEM PRIVATE ${stb_SOURCE_DIR})
    find_package(Threads REQUIRED)
    target_link_libraries(bwgf_model_images PUBLIC bwgf_model_core Threads::Threads)
    if(MSVC)
        target_compile_definitions(bwgf_model_images PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()
endif()

function(bwgf_program target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W3 /utf-8 /bigobj)
        target_compile_definitions(${target} PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
        # File names in any language work in both programs.
        target_sources(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/windows_utf8.manifest)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endfunction()

add_executable(bwgf_modeler_cli src/cli.cpp)
target_link_libraries(bwgf_modeler_cli PRIVATE bwgf_model_images)
bwgf_program(bwgf_modeler_cli)

if(BWGF_BUILD_GUI)
    find_package(OpenGL REQUIRED)
    if(NOT TARGET glfw)
        set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
        set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
        set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
        set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "Native Wayland backend (X11 works through XWayland)")
        FetchContent_Declare(glfw GIT_REPOSITORY https://github.com/glfw/glfw.git GIT_TAG 3.4 GIT_SHALLOW ON)
        FetchContent_MakeAvailable(glfw)
    endif()
    if(NOT TARGET bwgf_imgui_lib)
        # Sources only: neither project's own build files are used (SOURCE_SUBDIR points at nothing).
        FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.5-docking
            GIT_SHALLOW ON SOURCE_SUBDIR no-cmake)
        FetchContent_Declare(imguizmo GIT_REPOSITORY https://github.com/CedricGuillemet/ImGuizmo.git
            GIT_TAG 5b473bc30438dc128520b90b688745bca85c4a91 SOURCE_SUBDIR no-cmake)
        FetchContent_MakeAvailable(imgui imguizmo)
        file(GLOB IMGUIZMO_CPP ${imguizmo_SOURCE_DIR}/ImGuizmo.cpp ${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp)
        add_library(bwgf_imgui_lib STATIC
            ${imgui_SOURCE_DIR}/imgui.cpp
            ${imgui_SOURCE_DIR}/imgui_draw.cpp
            ${imgui_SOURCE_DIR}/imgui_tables.cpp
            ${imgui_SOURCE_DIR}/imgui_widgets.cpp
            ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
            ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
            ${IMGUIZMO_CPP})
        target_include_directories(bwgf_imgui_lib SYSTEM PUBLIC
            ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${imguizmo_SOURCE_DIR} ${imguizmo_SOURCE_DIR}/src)
        target_link_libraries(bwgf_imgui_lib PUBLIC glfw OpenGL::GL ${CMAKE_DL_LIBS})
        target_compile_definitions(bwgf_imgui_lib PUBLIC $<$<PLATFORM_ID:Darwin>:GL_SILENCE_DEPRECATION>)
    endif()
    add_executable(bwgf_modeler src/modeler.cpp)
    target_link_libraries(bwgf_modeler PRIVATE bwgf_model_images bwgf_imgui_lib Threads::Threads)
    bwgf_program(bwgf_modeler)
    if(MSVC)  # no console window behind the modeler
        target_link_options(bwgf_modeler PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
    endif()
endif()

if(BWGF_BUILD_TESTS)
    enable_testing()
    add_executable(test_mesh tests/test_mesh.cpp)
    target_link_libraries(test_mesh PRIVATE bwgf_model_images)
    bwgf_program(test_mesh)
    add_test(NAME mesh_core COMMAND test_mesh)
    add_test(NAME cli_self_test COMMAND bwgf_modeler_cli --self-test)
endif()
