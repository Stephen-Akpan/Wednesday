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

add_library(wednesday_math INTERFACE)
target_include_directories(wednesday_math INTERFACE include)
target_compile_features(wednesday_math INTERFACE cxx_std_20)

add_library(wednesday_core
    src/core/EngineContext.cpp
    src/core/Logger.cpp
    src/core/Memory.cpp
    src/core/WorkerPool.cpp
    src/assets/AssetPipeline.cpp
    src/serialization/ProjectSerializer.cpp
    src/serialization/SceneSerializer.cpp
    src/scene/SceneHost.cpp
    src/scene/World.cpp
)
target_include_directories(wednesday_core PUBLIC include include/wednesday)
target_compile_features(wednesday_core PUBLIC cxx_std_20)
target_link_libraries(wednesday_core PRIVATE nlohmann_json::nlohmann_json)
set_target_properties(wednesday_core PROPERTIES CXX_EXTENSIONS OFF)

add_executable(wednesday
    tools/cli/main.cpp
    tests/CoreTests.cpp
    tests/AssetPipelineTests.cpp
    tests/MathTests.cpp
    tests/MemoryTests.cpp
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
set_target_properties(wednesday PROPERTIES CXX_EXTENSIONS OFF)

if(MSVC)
    target_compile_options(wednesday_core PRIVATE /W4 /permissive-)
    target_compile_options(wednesday PRIVATE /W4 /permissive-)
else()
    target_compile_options(wednesday_core PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(wednesday PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
    add_test(NAME wednesday-cli-tests COMMAND wednesday test)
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
endif()
