cmake_minimum_required(VERSION 3.20)

project(Wednesday VERSION 0.1.0 LANGUAGES CXX)

include(CTest)
include(FetchContent)

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d
)
FetchContent_MakeAvailable(nlohmann_json)

set(WEDNESDAY_DILIGENT_VENDOR "${CMAKE_CURRENT_SOURCE_DIR}/vendor/DiligentEngine")
set(WEDNESDAY_TINYGLTF_INCLUDE
    "${WEDNESDAY_DILIGENT_VENDOR}/DiligentTools/ThirdParty/tinygltf")
set(WEDNESDAY_STB_INCLUDE
    "${WEDNESDAY_DILIGENT_VENDOR}/DiligentTools/ThirdParty/stb")
set(WEDNESDAY_JSON_INCLUDE
    "${WEDNESDAY_DILIGENT_VENDOR}/DiligentTools/ThirdParty/json/single_include/nlohmann")

foreach(required_path IN ITEMS
    "${WEDNESDAY_TINYGLTF_INCLUDE}/tiny_gltf.h"
    "${WEDNESDAY_STB_INCLUDE}/stb_image.h"
    "${WEDNESDAY_JSON_INCLUDE}/json.hpp")
    if(NOT EXISTS "${required_path}")
        message(FATAL_ERROR
            "The pinned DiligentEngine checkout is missing ${required_path}. "
            "Initialize vendor submodules recursively before configuring Wednesday.")
    endif()
endforeach()

option(WEDNESDAY_BUILD_RENDERER "Build the DiligentCore-backed renderer" OFF)
option(
    WEDNESDAY_ENABLE_GRAPHICS_TESTS
    "Register opt-in graphics integration tests that require a display and GPU"
    OFF
)
if(WEDNESDAY_ENABLE_GRAPHICS_TESTS AND NOT WEDNESDAY_BUILD_RENDERER)
    message(FATAL_ERROR
        "WEDNESDAY_ENABLE_GRAPHICS_TESTS requires WEDNESDAY_BUILD_RENDERER=ON.")
endif()

if(WEDNESDAY_BUILD_RENDERER)
    if(NOT WIN32 AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR
            "The initial GLFW native-window adapter supports Windows and Linux.")
    endif()

    foreach(diligent_option IN ITEMS
        DILIGENT_BUILD_TOOLS
        DILIGENT_BUILD_FX
        DILIGENT_BUILD_SAMPLES
        DILIGENT_BUILD_DOCS
        DILIGENT_BUILD_TESTS
        DILIGENT_INSTALL_CORE)
        set(${diligent_option} OFF CACHE BOOL "Disabled for Wednesday" FORCE)
    endforeach()

    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "Disabled for Wednesday" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "Disabled for Wednesday" FORCE)
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "Disabled for Wednesday" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "Disabled for Wednesday" FORCE)

    add_subdirectory("${WEDNESDAY_DILIGENT_VENDOR}" "${CMAKE_CURRENT_BINARY_DIR}/DiligentEngine" EXCLUDE_FROM_ALL)
    add_subdirectory(
        "${WEDNESDAY_DILIGENT_VENDOR}/DiligentSamples/ThirdParty/glfw"
        "${CMAKE_CURRENT_BINARY_DIR}/glfw"
        EXCLUDE_FROM_ALL)

    add_library(wednesday_renderer src/rendering/Renderer.cpp)
    target_include_directories(wednesday_renderer
        PUBLIC include
        PRIVATE "${WEDNESDAY_DILIGENT_VENDOR}/DiligentCore")
    target_compile_features(wednesday_renderer PUBLIC cxx_std_20)
    target_compile_definitions(wednesday_renderer PRIVATE ENGINE_DLL=0)
    target_link_libraries(wednesday_renderer PRIVATE glfw)
    if(WIN32)
        target_link_libraries(wednesday_renderer PRIVATE
            Diligent-GraphicsEngineD3D12-static
            Diligent-GraphicsEngineVk-static)
    else()
        target_link_libraries(wednesday_renderer PRIVATE
            Diligent-GraphicsEngineVk-static)
    endif()
    set_target_properties(wednesday_renderer PROPERTIES CXX_EXTENSIONS OFF)
endif()

add_library(wednesday_math INTERFACE)
target_include_directories(wednesday_math INTERFACE include)
target_compile_features(wednesday_math INTERFACE cxx_std_20)

add_library(wednesday_core
    src/core/EngineContext.cpp
    src/core/input/InputBus.cpp
    src/core/Logger.cpp
    src/core/Memory.cpp
    src/core/WorkerPool.cpp
    src/assets/AssetPipeline.cpp
    src/assets/GltfStaticSceneImporter.cpp
    src/rendering/RenderSceneData.cpp
    src/serialization/ProjectSerializer.cpp
    src/serialization/SceneSerializer.cpp
    src/scene/SceneHost.cpp
    src/scene/World.cpp
)
target_include_directories(wednesday_core PUBLIC include include/wednesday)
target_include_directories(wednesday_core PRIVATE
    "${WEDNESDAY_TINYGLTF_INCLUDE}"
    "${WEDNESDAY_STB_INCLUDE}"
    "${WEDNESDAY_JSON_INCLUDE}")
target_compile_features(wednesday_core PUBLIC cxx_std_20)
target_link_libraries(wednesday_core PRIVATE nlohmann_json::nlohmann_json)
set_target_properties(wednesday_core PROPERTIES CXX_EXTENSIONS OFF)
if(WEDNESDAY_BUILD_RENDERER)
    target_link_libraries(wednesday_renderer PRIVATE wednesday_core)
endif()

add_executable(wednesday
    tools/cli/main.cpp
    tests/CoreTests.cpp
    tests/AssetPipelineTests.cpp
    tests/GltfImporterTests.cpp
    tests/InputTests.cpp
    tests/MathTests.cpp
    tests/MemoryTests.cpp
    tests/RenderSceneDataTests.cpp
    tests/SceneHostTests.cpp
    tests/SerializationTests.cpp
    tests/TestRunner.cpp
    tests/WorkerPoolTests.cpp
    tests/WorldTests.cpp
)
target_link_libraries(wednesday PRIVATE wednesday_core wednesday_math)
target_include_directories(wednesday PRIVATE tests)
target_compile_features(wednesday PRIVATE cxx_std_20)
target_compile_definitions(wednesday PRIVATE WEDNESDAY_VERSION="${PROJECT_VERSION}")
target_compile_definitions(wednesday PRIVATE
    WEDNESDAY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(WEDNESDAY_BUILD_RENDERER)
    target_link_libraries(wednesday PRIVATE wednesday_renderer)
    target_compile_definitions(wednesday PRIVATE WEDNESDAY_WITH_RENDERER=1)
endif()
set_target_properties(wednesday PROPERTIES CXX_EXTENSIONS OFF)

if(WEDNESDAY_BUILD_RENDERER)
    add_executable(wednesday_renderer_sandbox clients/renderer_sandbox/main.cpp)
    target_link_libraries(wednesday_renderer_sandbox PRIVATE
        wednesday_core
        wednesday_math
        wednesday_renderer)
    target_compile_features(wednesday_renderer_sandbox PRIVATE cxx_std_20)
    target_compile_definitions(wednesday_renderer_sandbox PRIVATE
        WEDNESDAY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    set_target_properties(wednesday_renderer_sandbox PROPERTIES CXX_EXTENSIONS OFF)

    add_executable(wednesday_renderer_validation tests/RendererValidationTests.cpp)
    target_link_libraries(wednesday_renderer_validation PRIVATE
        wednesday_core
        wednesday_math
        wednesday_renderer)
    target_compile_features(wednesday_renderer_validation PRIVATE cxx_std_20)
    target_compile_definitions(wednesday_renderer_validation PRIVATE
        WEDNESDAY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    set_target_properties(wednesday_renderer_validation PROPERTIES CXX_EXTENSIONS OFF)
endif()

if(BUILD_TESTING AND WEDNESDAY_BUILD_RENDERER)
    add_test(
        NAME wednesday-invalid-directional-light-count
        COMMAND wednesday render
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/static_two_primitives.gltf"
            --backend d3d12
            --directional-lights 5)
    set_tests_properties(wednesday-invalid-directional-light-count PROPERTIES WILL_FAIL TRUE)
endif()

if(MSVC)
    target_compile_options(wednesday_core PRIVATE /W4 /permissive-)
    target_compile_options(wednesday PRIVATE /W4 /permissive-)
    if(WEDNESDAY_BUILD_RENDERER)
        target_compile_options(wednesday_renderer PRIVATE /W4 /permissive-)
        target_compile_options(wednesday_renderer_sandbox PRIVATE /W4 /permissive-)
        target_compile_options(wednesday_renderer_validation PRIVATE /W4 /permissive-)
    endif()
else()
    target_compile_options(wednesday_core PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(wednesday PRIVATE -Wall -Wextra -Wpedantic)
    if(WEDNESDAY_BUILD_RENDERER)
        target_compile_options(wednesday_renderer PRIVATE -Wall -Wextra -Wpedantic)
        target_compile_options(wednesday_renderer_sandbox PRIVATE -Wall -Wextra -Wpedantic)
        target_compile_options(wednesday_renderer_validation PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

if(BUILD_TESTING)
    add_test(NAME wednesday-cli-tests COMMAND wednesday test)
    add_test(
        NAME wednesday-import-static-gltf
        COMMAND wednesday import
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/static_triangle.gltf"
            --workers 1)
    add_test(
        NAME wednesday-import-static-glb
        COMMAND wednesday import
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/static_triangle.glb"
            --workers 1)
    add_test(
        NAME wednesday-import-two-primitives
        COMMAND wednesday import
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/static_two_primitives.gltf"
            --workers 1)
    add_test(
        NAME wednesday-import-bird
        COMMAND wednesday import
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bird.glb"
            --workers 1)
    set_tests_properties(
        wednesday-import-bird
        PROPERTIES
            LABELS "assets;integration"
            PASS_REGULAR_EXPRESSION "Vertices: 24968")
    add_test(
        NAME wednesday-import-katana
        COMMAND wednesday import
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/damascus_steel_katana.glb"
            --workers 1)
    set_tests_properties(
        wednesday-import-katana
        PROPERTIES
            LABELS "assets;integration"
            PASS_REGULAR_EXPRESSION "Meshes: 7")
    add_test(NAME wednesday-world-tests COMMAND wednesday test --suite world --workers 1)
    add_test(
        NAME wednesday-validate-fixture
        COMMAND wednesday validate
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/minimal.wproj.json")
    add_test(
        NAME wednesday-inspect-fixture
        COMMAND wednesday inspect
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/minimal.wscene.json")
    add_test(NAME wednesday-help COMMAND wednesday --help)
    add_test(NAME wednesday-version COMMAND wednesday --version)
    add_test(NAME wednesday-empty-suite COMMAND wednesday test --suite missing --workers 1)
    set_tests_properties(wednesday-empty-suite PROPERTIES WILL_FAIL TRUE)
    add_test(NAME wednesday-invalid-worker-count COMMAND wednesday test --workers 0)
    set_tests_properties(wednesday-invalid-worker-count PROPERTIES WILL_FAIL TRUE)

    if(WEDNESDAY_ENABLE_GRAPHICS_TESTS)
        set(wednesday_graphics_backends vulkan)
        if(WIN32)
            list(PREPEND wednesday_graphics_backends d3d12)
        endif()
        foreach(backend IN LISTS wednesday_graphics_backends)
            add_test(
                NAME wednesday-render-${backend}-integration
                COMMAND wednesday render
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bird.glb"
                    --backend ${backend}
                    --frames 30
                    --workers 1
                    --resize-after 2
                    --resize-to 900x600)
            set_tests_properties(
                wednesday-render-${backend}-integration
                PROPERTIES
                    LABELS "graphics;integration;${backend}"
                    PASS_REGULAR_EXPRESSION "Shadow draws: 30"
                    SKIP_RETURN_CODE 77
                    TIMEOUT 90)
            add_test(
                NAME wednesday-benchmark-${backend}-integration
                COMMAND wednesday render
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bird.glb"
                    --backend ${backend}
                    --frames 40
                    --workers 1
                    --benchmark
                    --warmup-frames 10)
            set_tests_properties(
                wednesday-benchmark-${backend}-integration
                PROPERTIES
                    LABELS "graphics;integration;benchmark;${backend}"
                    PASS_REGULAR_EXPRESSION "Benchmark shadow draws: 30"
                    SKIP_RETURN_CODE 77
                    TIMEOUT 90)
            add_test(
                NAME wednesday-light-benchmark-${backend}-integration
                COMMAND wednesday render
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/static_two_primitives.gltf"
                    --backend ${backend}
                    --frames 6
                    --workers 1
                    --benchmark
                    --warmup-frames 2
                    --directional-lights 4)
            set_tests_properties(
                wednesday-light-benchmark-${backend}-integration
                PROPERTIES
                    LABELS "graphics;integration;benchmark;lighting;${backend}"
                    PASS_REGULAR_EXPRESSION "Directional lights: 4"
                    SKIP_RETURN_CODE 77
                    TIMEOUT 90)
            add_test(
                NAME wednesday-katana-render-${backend}-integration
                COMMAND wednesday render
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/damascus_steel_katana.glb"
                    --backend ${backend}
                    --frames 10
                    --workers 1
                    --resize-after 2
                    --resize-to 900x600)
            set_tests_properties(
                wednesday-katana-render-${backend}-integration
                PROPERTIES
                    LABELS "graphics;integration;${backend}"
                    PASS_REGULAR_EXPRESSION "Shadow draws: 70"
                    SKIP_RETURN_CODE 77
                    TIMEOUT 90)
            add_test(
                NAME wednesday-katana-benchmark-${backend}-integration
                COMMAND wednesday render
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/damascus_steel_katana.glb"
                    --backend ${backend}
                    --frames 20
                    --workers 1
                    --benchmark
                    --warmup-frames 5)
            set_tests_properties(
                wednesday-katana-benchmark-${backend}-integration
                PROPERTIES
                    LABELS "graphics;integration;benchmark;${backend}"
                    PASS_REGULAR_EXPRESSION "Benchmark shadow draws: 105"
                    SKIP_RETURN_CODE 77
                    TIMEOUT 90)
            add_test(
                NAME wednesday-sandbox-${backend}-integration
                COMMAND wednesday_renderer_sandbox
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/static_two_primitives.gltf"
                    --backend ${backend}
                    --workers 1
                    --frames 30)
            set_tests_properties(
                wednesday-sandbox-${backend}-integration
                PROPERTIES
                    LABELS "graphics;integration;client;${backend}"
                    PASS_REGULAR_EXPRESSION "Indexed draws: 30"
                    SKIP_RETURN_CODE 77
                    TIMEOUT 90)
            add_test(
                NAME wednesday-showcase-${backend}-integration
                COMMAND wednesday_renderer_sandbox
                    --showcase
                    --backend ${backend}
                    --workers 1
                    --frames 6)
            set_tests_properties(
                wednesday-showcase-${backend}-integration
                PROPERTIES
                    LABELS "graphics;integration;client;showcase;${backend}"
                    PASS_REGULAR_EXPRESSION "Showcase draw summary: indexed=54, shadow=54"
                    SKIP_RETURN_CODE 77
                    TIMEOUT 120)
            add_test(
                NAME wednesday-readback-${backend}-integration
                COMMAND wednesday render
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/static_two_primitives.gltf"
                    --backend ${backend}
                    --frames 1
                    --workers 1
                    --readback)
            set_tests_properties(
                wednesday-readback-${backend}-integration
                PROPERTIES
                    LABELS "graphics;integration;readback;${backend}"
                    PASS_REGULAR_EXPRESSION "pixels differing from top-left: [1-9][0-9]*"
                    SKIP_RETURN_CODE 77
                    TIMEOUT 90)
            add_test(
                NAME wednesday-pixel-validation-${backend}-integration
                COMMAND wednesday_renderer_validation ${backend})
            set_tests_properties(
                wednesday-pixel-validation-${backend}-integration
                PROPERTIES
                    LABELS "graphics;integration;readback;lighting;materials;${backend}"
                    PASS_REGULAR_EXPRESSION "Renderer pixel validation passed"
                    SKIP_RETURN_CODE 77
                    TIMEOUT 180)
        endforeach()
    endif()
endif()
