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

set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "Disabled for Wednesday" FORCE)
set(JPH_BUILD_SHARED_LIBS OFF CACHE BOOL "Build Jolt as a static library" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "Disabled for Wednesday" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "Use Wednesday warning settings" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "Disabled for Wednesday" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "Disabled for Wednesday" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "Physics does not use GPU compute" FORCE)
set(JPH_USE_VK OFF CACHE BOOL "Physics does not use GPU compute" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "Physics does not use GPU compute" FORCE)
if(MSVC)
    set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL
        "Use the same MSVC runtime as Wednesday" FORCE)
endif()

FetchContent_Declare(
    JoltPhysics
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG cf16769bb0ede9c45d57d06068ff0689e9702f5c
    GIT_SHALLOW FALSE
    SOURCE_SUBDIR Build
)
FetchContent_MakeAvailable(JoltPhysics)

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

    add_library(wednesday_renderer
        src/platform/GlfwDisplayManager.cpp
        src/platform/GlfwInputAdapter.cpp
        src/platform/GlfwWindow.cpp
        src/rendering/GraphicsDevice.cpp
        src/rendering/FrameCoordinator.cpp
        src/rendering/GpuTimestampProfiler.cpp
        src/rendering/RenderCapture.cpp
        src/rendering/RenderingApplicationSession.cpp
        src/rendering/RenderingManager.cpp
        src/rendering/SceneResourcePool.cpp
        src/rendering/ScenePipeline.cpp
        src/rendering/SceneRenderer.cpp)
    target_include_directories(wednesday_renderer
        PUBLIC include
        PRIVATE
            src
            "${WEDNESDAY_DILIGENT_VENDOR}/DiligentCore"
            "${WEDNESDAY_STB_INCLUDE}")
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

add_library(wednesday_physics
    src/physics/PhysicsWorld.cpp
)
target_include_directories(wednesday_physics PUBLIC include)
target_compile_features(wednesday_physics PUBLIC cxx_std_20)
target_link_libraries(wednesday_physics
    PUBLIC wednesday_math
    PRIVATE Jolt)
set_target_properties(wednesday_physics PROPERTIES CXX_EXTENSIONS OFF)

add_library(wednesday_core
    src/application/ApplicationHost.cpp
    src/application/Project.cpp
    src/core/EngineContext.cpp
    src/core/input/InputBus.cpp
    src/core/Logger.cpp
    src/core/Memory.cpp
    src/core/WorkerPool.cpp
    src/assets/AssetPipeline.cpp
    src/assets/GltfStaticSceneImporter.cpp
    src/rendering/Camera.cpp
    src/rendering/RenderFrameAdapter.cpp
    src/rendering/RenderSceneData.cpp
    src/rendering/RenderWorld.cpp
    src/serialization/ProjectSerializer.cpp
    src/serialization/SceneSerializer.cpp
    src/scene/RenderNodes.cpp
    src/scene/PhysicsNodes.cpp
    src/scene/SceneHost.cpp
    src/scene/World.cpp
)
target_include_directories(wednesday_core PUBLIC include include/wednesday)
target_include_directories(wednesday_core PRIVATE
    "${WEDNESDAY_TINYGLTF_INCLUDE}"
    "${WEDNESDAY_STB_INCLUDE}"
    "${WEDNESDAY_JSON_INCLUDE}")
target_compile_features(wednesday_core PUBLIC cxx_std_20)
target_link_libraries(wednesday_core
    PUBLIC wednesday_physics
    PRIVATE nlohmann_json::nlohmann_json)
set_target_properties(wednesday_core PROPERTIES CXX_EXTENSIONS OFF)
if(WEDNESDAY_BUILD_RENDERER)
    target_link_libraries(wednesday_renderer PRIVATE wednesday_core)
endif()

add_executable(wednesday
    tools/cli/main.cpp
    tests/CoreTests.cpp
    tests/AssetPipelineTests.cpp
    tests/ApplicationHostTests.cpp
    tests/CameraTests.cpp
    tests/GltfImporterTests.cpp
    tests/InputTests.cpp
    tests/MathTests.cpp
    tests/MemoryTests.cpp
    tests/PerformanceMetricsTests.cpp
    tests/PhysicsTests.cpp
    tests/RenderSceneDataTests.cpp
    tests/RenderWorldTests.cpp
    tests/SceneHostTests.cpp
    tests/SerializationTests.cpp
    tests/TestRunner.cpp
    tests/WorkerPoolTests.cpp
    tests/WorldTests.cpp
    tests/PongSimulationTests.cpp
    clients/Pong/PongSimulation.cpp
)
if(WEDNESDAY_BUILD_RENDERER)
    target_sources(wednesday PRIVATE tools/cli/RendererTestRunner.cpp)
endif()
target_link_libraries(wednesday PRIVATE wednesday_core wednesday_math)
target_include_directories(wednesday PRIVATE tests clients/Pong)
target_compile_features(wednesday PRIVATE cxx_std_20)
target_compile_definitions(wednesday PRIVATE WEDNESDAY_VERSION="${PROJECT_VERSION}")
target_compile_definitions(wednesday PRIVATE
    WEDNESDAY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(WEDNESDAY_BUILD_RENDERER)
    target_link_libraries(wednesday PRIVATE wednesday_renderer)
    target_include_directories(wednesday PRIVATE
        "${WEDNESDAY_DILIGENT_VENDOR}/DiligentCore")
    if(WIN32)
        target_compile_definitions(wednesday PRIVATE PLATFORM_WIN32=1)
    endif()
    target_compile_definitions(wednesday PRIVATE WEDNESDAY_WITH_RENDERER=1)
    target_sources(wednesday PRIVATE tests/FrameCoordinatorTests.cpp)
endif()
set_target_properties(wednesday PROPERTIES CXX_EXTENSIONS OFF)

if(WEDNESDAY_BUILD_RENDERER)
    add_executable(wednesday_renderer_sandbox clients/renderer_sandbox/main.cpp)
    target_link_libraries(wednesday_renderer_sandbox PRIVATE
        wednesday_core
        wednesday_math
        wednesday_renderer)
    target_compile_features(wednesday_renderer_sandbox PRIVATE cxx_std_20)
    set_target_properties(wednesday_renderer_sandbox PROPERTIES CXX_EXTENSIONS OFF)

    add_executable(TestApp clients/TestApp/main.cpp)
    target_link_libraries(TestApp PRIVATE
        wednesday_core
        wednesday_math
        wednesday_renderer)
    target_compile_features(TestApp PRIVATE cxx_std_20)
    target_compile_definitions(TestApp PRIVATE
        WEDNESDAY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    set_target_properties(TestApp PROPERTIES CXX_EXTENSIONS OFF)

    add_executable(Pong
        clients/Pong/main.cpp
        clients/Pong/PongSimulation.cpp)
    target_include_directories(Pong PRIVATE clients/Pong)
    target_link_libraries(Pong PRIVATE
        wednesday_core
        wednesday_math
        wednesday_renderer)
    target_compile_features(Pong PRIVATE cxx_std_20)
    set_target_properties(Pong PROPERTIES CXX_EXTENSIONS OFF)

    add_executable(
        Wednesday_Runtime
        runtime/main.cpp
        clients/TestApp/RuntimeProject.cpp)
    target_include_directories(Wednesday_Runtime PRIVATE clients/TestApp)
    target_link_libraries(Wednesday_Runtime PRIVATE
        wednesday_core
        wednesday_math
        wednesday_renderer)
    target_compile_features(Wednesday_Runtime PRIVATE cxx_std_20)
    set_target_properties(Wednesday_Runtime PROPERTIES
        CXX_EXTENSIONS OFF
        OUTPUT_NAME "Wednesday Runtime")
endif()

if(MSVC)
    target_compile_options(wednesday_core PRIVATE /W4 /permissive-)
    target_compile_options(wednesday_physics PRIVATE /W4 /permissive-)
    target_compile_options(wednesday PRIVATE /W4 /permissive-)
    if(WEDNESDAY_BUILD_RENDERER)
        target_compile_options(wednesday_renderer PRIVATE /W4 /permissive-)
        target_compile_options(wednesday_renderer_sandbox PRIVATE /W4 /permissive-)
        target_compile_options(TestApp PRIVATE /W4 /permissive-)
        target_compile_options(Wednesday_Runtime PRIVATE /W4 /permissive-)
    endif()
else()
    target_compile_options(wednesday_core PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(wednesday_physics PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(wednesday PRIVATE -Wall -Wextra -Wpedantic)
    if(WEDNESDAY_BUILD_RENDERER)
        target_compile_options(wednesday_renderer PRIVATE -Wall -Wextra -Wpedantic)
        target_compile_options(wednesday_renderer_sandbox PRIVATE -Wall -Wextra -Wpedantic)
        target_compile_options(TestApp PRIVATE -Wall -Wextra -Wpedantic)
        target_compile_options(Wednesday_Runtime PRIVATE -Wall -Wextra -Wpedantic)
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
        set(
            WEDNESDAY_RENDER_TEST_SCENE
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/sponza.glb")
        set(
            WEDNESDAY_RENDER_TEST_ENVIRONMENT
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/studio_small_09_2k.hdr")
        set(
            WEDNESDAY_NORMAL_MAP_TEST_SCENE
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/cube_-_normal_map_test.glb")
        if(EXISTS "${WEDNESDAY_RENDER_TEST_SCENE}")
            set(WEDNESDAY_HAS_SPONZA_TEST_SCENE TRUE)
        else()
            set(WEDNESDAY_HAS_SPONZA_TEST_SCENE FALSE)
            message(STATUS
                "Sponza asset not present; Sponza-based graphics tests will not be registered.")
        endif()

        set(wednesday_graphics_backends vulkan)
        if(WIN32)
            list(PREPEND wednesday_graphics_backends d3d12)
        endif()
        foreach(backend IN LISTS wednesday_graphics_backends)
            if(WEDNESDAY_HAS_SPONZA_TEST_SCENE)
                add_test(
                    NAME wednesday-render-${backend}-integration
                    COMMAND wednesday render
                        "${WEDNESDAY_RENDER_TEST_SCENE}"
                        --backend ${backend}
                        --frames 5
                        --workers 1
                        --resize-after 2
                        --resize-to 900x600)
                set_tests_properties(
                    wednesday-render-${backend}-integration
                    PROPERTIES
                        LABELS "graphics;integration;${backend}"
                        PASS_REGULAR_EXPRESSION "Indexed draws: 125"
                        SKIP_RETURN_CODE 77
                        TIMEOUT 90)
                add_test(
                    NAME wednesday-benchmark-${backend}-integration
                    COMMAND wednesday render
                        "${WEDNESDAY_RENDER_TEST_SCENE}"
                        --backend ${backend}
                        --frames 20
                        --workers 1
                        --benchmark
                        --warmup-frames 5)
                set_tests_properties(
                    wednesday-benchmark-${backend}-integration
                    PROPERTIES
                        LABELS "graphics;integration;benchmark;${backend}"
                        PASS_REGULAR_EXPRESSION
                            "Benchmark frames: 15[\r\n]+Benchmark batches: 25[\r\n]+Benchmark indexed draws: 375[\r\n]+Benchmark shadow indexed draws: 0[\r\n]+Benchmark instances submitted: 375[\r\n]+Scene preparation: [0-9]+ us[\r\n]+CPU submission: [0-9]+ us total, [0-9]+\\.[0-9]+ us/frame average \\(excludes Present\\)[\r\n]+Geometry upload payload: 9307076 bytes[\r\n]+Texture upload payload: 285212744 bytes[\r\n]+Instance upload payload: 61500 bytes[\r\n]+CPU render work .*[\r\n]+Benchmark directional lights: [0-9]+[\r\n]+Benchmark shadow-casting lights: [0-9]+[\r\n]+CPU Frame graph: [0-9]+\\.[0-9]+ us average.*[\r\n]+CPU Opaque: .*[\r\n]+GPU timing status: (available|unsupported|query creation failed)"
                        SKIP_RETURN_CODE 77
                        TIMEOUT 90)
                add_test(
                    NAME wednesday-sandbox-${backend}-integration
                    COMMAND wednesday_renderer_sandbox
                        "${WEDNESDAY_RENDER_TEST_SCENE}"
                        --backend ${backend}
                        --workers 1
                        --frames 5)
                set_tests_properties(
                    wednesday-sandbox-${backend}-integration
                    PROPERTIES
                        LABELS "graphics;integration;client;${backend}"
                        PASS_REGULAR_EXPRESSION "Indexed draws: 125"
                        SKIP_RETURN_CODE 77
                        TIMEOUT 90)
                add_test(
                    NAME wednesday-test-app-${backend}-integration
                    COMMAND TestApp
                        --scene "${WEDNESDAY_RENDER_TEST_SCENE}"
                        --backend ${backend}
                        --frames 5)
                set_tests_properties(
                    wednesday-test-app-${backend}-integration
                    PROPERTIES
                        LABELS "graphics;integration;client;${backend}"
                        PASS_REGULAR_EXPRESSION "Shadow indexed draws: 375"
                        SKIP_RETURN_CODE 77
                        TIMEOUT 90)
            endif()
            add_test(
                NAME wednesday-runtime-${backend}-integration
                COMMAND Wednesday_Runtime
                    --project
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/runtime-${backend}.wproj.json"
                    --frames 3)
            set_tests_properties(
                wednesday-runtime-${backend}-integration
                PROPERTIES
                    LABELS "graphics;integration;runtime;${backend}"
                    PASS_REGULAR_EXPRESSION "Frames rendered: 3; Draws: 1"
                    SKIP_RETURN_CODE 77
                    TIMEOUT 90)
            add_test(
                NAME wednesday-test-app-alpha-blend-${backend}-integration
                COMMAND TestApp
                    --scene "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/alpha_blend.gltf"
                    --backend ${backend}
                    --frames 2
                    --capture-shadow "${CMAKE_CURRENT_BINARY_DIR}/alpha-blend-${backend}"
                    --verify-alpha-output)
            set_tests_properties(
                wednesday-test-app-alpha-blend-${backend}-integration
                PROPERTIES
                    LABELS "graphics;integration;client;alpha-blend;${backend}"
                    PASS_REGULAR_EXPRESSION "Alpha blend output checks passed"
                    SKIP_RETURN_CODE 77
                    TIMEOUT 90)
            if(EXISTS "${WEDNESDAY_NORMAL_MAP_TEST_SCENE}")
                add_test(
                    NAME wednesday-test-app-normal-map-${backend}-integration
                    COMMAND TestApp
                        --scene "${WEDNESDAY_NORMAL_MAP_TEST_SCENE}"
                        --backend ${backend}
                        --frames 2
                        --capture-shadow "${CMAKE_CURRENT_BINARY_DIR}/normal-map-${backend}"
                        --verify-normal-output)
                set_tests_properties(
                    wednesday-test-app-normal-map-${backend}-integration
                    PROPERTIES
                        LABELS "graphics;integration;client;normal-map;${backend}"
                        PASS_REGULAR_EXPRESSION "Normal-map output checks passed"
                        SKIP_RETURN_CODE 77
                        TIMEOUT 90)
            endif()
            if(WEDNESDAY_HAS_SPONZA_TEST_SCENE)
                add_test(
                    NAME wednesday-test-app-sponza-${backend}-integration
                    COMMAND TestApp
                        --scene "${WEDNESDAY_RENDER_TEST_SCENE}"
                        --backend ${backend}
                        --frames 2
                        --capture-shadow "${CMAKE_CURRENT_BINARY_DIR}/sponza-${backend}"
                        --verify-sponza-output)
                set_tests_properties(
                    wednesday-test-app-sponza-${backend}-integration
                    PROPERTIES
                        LABELS "graphics;integration;client;sponza;${backend}"
                        PASS_REGULAR_EXPRESSION "Sponza output checks passed"
                        SKIP_RETURN_CODE 77
                        TIMEOUT 90)
            endif()
            add_test(
                NAME wednesday-test-app-shadow-fixture-${backend}-integration
                COMMAND TestApp
                    --shadow-test
                    --backend ${backend}
                    --frames 5
                    --capture-shadow
                    "${CMAKE_CURRENT_BINARY_DIR}/shadow-fixture-${backend}"
                    --verify-shadow-output)
            set_tests_properties(
                wednesday-test-app-shadow-fixture-${backend}-integration
                PROPERTIES
                    LABELS "graphics;integration;client;${backend}"
                    PASS_REGULAR_EXPRESSION "Shadow output checks passed"
                    SKIP_RETURN_CODE 77
                    TIMEOUT 90)
            if(EXISTS "${WEDNESDAY_RENDER_TEST_ENVIRONMENT}")
                add_test(
                    NAME wednesday-test-app-environment-${backend}-integration
                    COMMAND TestApp
                        --shadow-test
                        --environment-map "${WEDNESDAY_RENDER_TEST_ENVIRONMENT}"
                        --backend ${backend}
                        --frames 5)
                set_tests_properties(
                    wednesday-test-app-environment-${backend}-integration
                    PROPERTIES
                        LABELS "graphics;integration;client;environment;${backend}"
                        PASS_REGULAR_EXPRESSION "Environment map loaded"
                        SKIP_RETURN_CODE 77
                        TIMEOUT 90)
            endif()
        endforeach()
    endif()
endif()
