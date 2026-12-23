cmake_minimum_required(VERSION 3.28)
project(VulkanPathTracer
    VERSION 1.0.0
    DESCRIPTION "Advanced Vulkan-based GPU Path Tracer using Slang and Ray Query"
    LANGUAGES CXX
)

# ==============================================================================
# 1. GLOBAL OPTIONS
# ==============================================================================
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    message(STATUS "Setting build type to 'RelWithDebInfo' as none was specified.")
    set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING "Choose the type of build." FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Release" "MinSizeRel" "RelWithDebInfo")
endif()

option(ENABLE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

find_package(Vulkan 1.3 REQUIRED)

# ==============================================================================
# 2. THIRD-PARTY DEPENDENCIES
# ==============================================================================
find_program(GIT_EXECUTABLE git
    HINTS
        "C:/Program Files/Git/cmd"
        "C:/Program Files/Git/bin"
        "$ENV{LOCALAPPDATA}/Programs/Git/cmd"
)
include(FetchContent)

# --- GLFW ---
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG        3.4
    GIT_SHALLOW    TRUE
)

# --- GLM ---
FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        1.0.1
    GIT_SHALLOW    TRUE
)

# --- NVIDIA NRD & NRI ---
set(NRD_NRI ON CACHE BOOL "" FORCE)
set(NRD_EMBEDS_SPIRV_SHADERS ON CACHE BOOL "" FORCE)
set(NRD_EMBEDS_DXBC_SHADERS OFF CACHE BOOL "" FORCE)
set(NRD_EMBEDS_DXIL_SHADERS OFF CACHE BOOL "" FORCE)
set(NRD_STATIC_LIBRARY ON CACHE BOOL "" FORCE)
set(NRD_NORMAL_ENCODING "2" CACHE STRING "" FORCE)

FetchContent_Declare(
    NRD
    GIT_REPOSITORY https://github.com/NVIDIA-RTX/NRD.git
    GIT_TAG        master
    GIT_SHALLOW    TRUE
)


FetchContent_MakeAvailable(glfw glm NRD)

set(GENERATED_EXTERNAL_DIR "${CMAKE_BINARY_DIR}/generated_external")
file(MAKE_DIRECTORY "${GENERATED_EXTERNAL_DIR}")

if(NOT EXISTS "${GENERATED_EXTERNAL_DIR}/cgltf.h")
    file(DOWNLOAD
        "https://raw.githubusercontent.com/jkuhlmann/cgltf/refs/heads/master/cgltf.h"
        "${GENERATED_EXTERNAL_DIR}/cgltf.h"
        SHOW_PROGRESS
    )
endif()

if(NOT EXISTS "${GENERATED_EXTERNAL_DIR}/stb_image.h")
    file(DOWNLOAD
        "https://raw.githubusercontent.com/nothings/stb/refs/heads/master/stb_image.h"
        "${GENERATED_EXTERNAL_DIR}/stb_image.h"
        SHOW_PROGRESS
    )
endif()

file(WRITE "${GENERATED_EXTERNAL_DIR}/cgltf_impl.cpp"
    "#define CGLTF_IMPLEMENTATION\n#include <cgltf.h>\n"
)
file(WRITE "${GENERATED_EXTERNAL_DIR}/stb_image_impl.cpp"
    "#define STB_IMAGE_IMPLEMENTATION\n#include <stb_image.h>\n"
)

add_library(nrd_integration INTERFACE)
target_include_directories(nrd_integration INTERFACE
    "${nrd_SOURCE_DIR}/Include"
    "${nrd_SOURCE_DIR}/Integration"
    "${CMAKE_BINARY_DIR}/_deps/nri-src/Include"
)
target_link_libraries(nrd_integration INTERFACE NRD NRI)

# ==============================================================================
# 3. SHADER COMPILER (SLANG)
# ==============================================================================
find_program(SLANGC_EXECUTABLE slangc 
    HINTS "$ENV{VULKAN_SDK}/bin" "$ENV{VULKAN_SDK}/Bin"
    DOC "Path to the Slang shader compiler"
)
if(NOT SLANGC_EXECUTABLE)
    message(FATAL_ERROR "Could not find 'slangc' compiler. Please ensure Vulkan SDK environment is set up properly.")
endif()

# ==============================================================================
# 4. EXECUTABLE & SOURCES
# ==============================================================================
set(SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
set(ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets")
set(SHADERS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")

set(PROJECT_SOURCES
    "${SRC_DIR}/main.cpp"
    "${SRC_DIR}/path_tracer.cpp"
    "${SRC_DIR}/vulkan_context_init.cpp"
    "${SRC_DIR}/vulkan_context_loop.cpp"
    "${SRC_DIR}/vulkan_context_models_upload.cpp"
    "${SRC_DIR}/vulkan_context_model_import.cpp"
    "${SRC_DIR}/scene/scene.cpp"
    "${SRC_DIR}/asset_manager.cpp"
    "${SRC_DIR}/nrd_denoiser.cpp"
    "${GENERATED_EXTERNAL_DIR}/cgltf_impl.cpp"
    "${GENERATED_EXTERNAL_DIR}/stb_image_impl.cpp"
)

add_executable(path_tracer ${PROJECT_SOURCES})

target_include_directories(path_tracer PRIVATE 
    "${SRC_DIR}"
    "${GENERATED_EXTERNAL_DIR}"
)

target_link_libraries(path_tracer PRIVATE 
    Vulkan::Vulkan 
    glfw 
    glm::glm
    nrd_integration
)

if(CMAKE_CONFIGURATION_TYPES)
    target_compile_definitions(path_tracer PRIVATE 
        ASSETS_PATH="${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/assets/"
        SHADERS_PATH="${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/"
        VULKAN_HPP_HANDLE_ERROR_OUT_OF_DATE_AS_SUCCESS=1
    )
else()
    target_compile_definitions(path_tracer PRIVATE 
        ASSETS_PATH="${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets/"
        SHADERS_PATH="${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/"
        VULKAN_HPP_HANDLE_ERROR_OUT_OF_DATE_AS_SUCCESS=1
    )
endif()

if(MSVC)
    target_compile_options(path_tracer PRIVATE /W4 /permissive-)
    if(ENABLE_WARNINGS_AS_ERRORS)
        target_compile_options(path_tracer PRIVATE /WX)
    endif()
else()
    target_compile_options(path_tracer PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
    if(ENABLE_WARNINGS_AS_ERRORS)
        target_compile_options(path_tracer PRIVATE -Werror)
    endif()
endif()

# ==============================================================================
# 5. SHADERS & ASSETS SYNC
# ==============================================================================
file(GLOB SHADERS_SRC CONFIGURE_DEPENDS "${SHADERS_DIR}/*.slang")

function(add_shader_compilation_command SHADER_NAME)
    set(SHADER_SRC_WITH_EXT "${SHADER_NAME}.slang")
    set(SHADER_BYTECODE_WITH_EXT "${SHADER_NAME}.spv")

    if(CMAKE_CONFIGURATION_TYPES)
        set(SHADER_OUT_PATH "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/${SHADER_BYTECODE_WITH_EXT}")
    else()
        set(SHADER_OUT_PATH "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SHADER_BYTECODE_WITH_EXT}")
    endif()

    add_custom_command(
        OUTPUT "${SHADER_OUT_PATH}"
        COMMAND ${SLANGC_EXECUTABLE} "${SHADERS_DIR}/${SHADER_SRC_WITH_EXT}"
                -I "${nrd_SOURCE_DIR}/Include"
                -target spirv -profile spirv_1_4 -emit-spirv-directly
                -o "${SHADER_OUT_PATH}"
        DEPENDS "${SHADERS_DIR}/${SHADER_SRC_WITH_EXT}"
        COMMENT "Compiling shader Slang: ${SHADER_NAME}"
    )

    add_custom_target(compile_shader_${SHADER_NAME} ALL DEPENDS "${SHADER_OUT_PATH}")
    add_dependencies(path_tracer compile_shader_${SHADER_NAME})
endfunction()

foreach(SHADER_PATH ${SHADERS_SRC})
    get_filename_component(NAME_ONLY ${SHADER_PATH} NAME_WE)
    add_shader_compilation_command(${NAME_ONLY})
endforeach()

if(EXISTS "${ASSETS_DIR}")
    if(CMAKE_CONFIGURATION_TYPES)
        set(ASSETS_DEST "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/assets")
    else()
        set(ASSETS_DEST "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets")
    endif()

    add_custom_command(
        TARGET path_tracer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${ASSETS_DEST}"
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${ASSETS_DIR}" "${ASSETS_DEST}"
        COMMENT "Assets-Sync: Copying modified textures and models to build directory..."
    )
endif()
