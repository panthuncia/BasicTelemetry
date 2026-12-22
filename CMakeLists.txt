cmake_minimum_required(VERSION 3.16)

project(BasicTelemetry VERSION 1.0.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# Tests and tools: by default only when this is the project being configured. A host that wants them sets these before adding it.
set(_basictelemetry_top_level OFF)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(_basictelemetry_top_level ON)
endif()
option(BASICTELEMETRY_BUILD_TESTS "Build BasicTelemetry tests" ${_basictelemetry_top_level})
option(BASICTELEMETRY_BUILD_TOOLS "Build the basic-telemetry command-line tool" ${_basictelemetry_top_level})
option(BASICTELEMETRY_ENABLE_TRACY "Build Tracy integration" ON)
option(BASICTELEMETRY_BUILD_ARTIFACTS "Build JSON/SQLite artifact storage" ON)

if(BASICTELEMETRY_ENABLE_TRACY)
    find_package(Tracy CONFIG REQUIRED)
endif()
if(BASICTELEMETRY_BUILD_ARTIFACTS)
    find_package(nlohmann_json CONFIG REQUIRED)
    find_package(unofficial-sqlite3 CONFIG REQUIRED)
endif()

add_library(BasicTelemetryCore STATIC
    src/ProcessMemory.cpp
    src/Sampling.cpp
    src/Tallies.cpp
    src/Telemetry.cpp
    src/UProfWindow.cpp
)
add_library(BasicTelemetry::Core ALIAS BasicTelemetryCore)
set_target_properties(BasicTelemetryCore PROPERTIES EXPORT_NAME Core)
execute_process(
    COMMAND git rev-parse --short=12 HEAD
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    OUTPUT_VARIABLE BASICTELEMETRY_GIT_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT BASICTELEMETRY_GIT_COMMIT)
    set(BASICTELEMETRY_GIT_COMMIT "unknown")
endif()
target_compile_definitions(BasicTelemetryCore
    PRIVATE BASICTELEMETRY_GIT_COMMIT="${BASICTELEMETRY_GIT_COMMIT}")
target_compile_features(BasicTelemetryCore PUBLIC cxx_std_23)
target_include_directories(BasicTelemetryCore
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

if(BASICTELEMETRY_ENABLE_TRACY)
    add_library(BasicTelemetryTracy INTERFACE)
    add_library(BasicTelemetry::Tracy ALIAS BasicTelemetryTracy)
    set_target_properties(BasicTelemetryTracy PROPERTIES EXPORT_NAME Tracy)
    target_link_libraries(BasicTelemetryTracy INTERFACE BasicTelemetryCore Tracy::TracyClient)
    target_include_directories(BasicTelemetryTracy INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
endif()

if(BASICTELEMETRY_BUILD_ARTIFACTS)
add_library(BasicTelemetryArtifacts STATIC src/Artifacts.cpp)
add_library(BasicTelemetry::Artifacts ALIAS BasicTelemetryArtifacts)
set_target_properties(BasicTelemetryArtifacts PROPERTIES EXPORT_NAME Artifacts)
target_compile_features(BasicTelemetryArtifacts PUBLIC cxx_std_23)
target_link_libraries(BasicTelemetryArtifacts
    PUBLIC
        BasicTelemetryCore
    PRIVATE
        nlohmann_json::nlohmann_json
        unofficial::sqlite3::sqlite3
)
target_include_directories(BasicTelemetryArtifacts
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
endif()

if(BASICTELEMETRY_BUILD_TOOLS AND BASICTELEMETRY_BUILD_ARTIFACTS)
    add_executable(basic-telemetry tools/basic-telemetry.cpp)
    target_compile_features(basic-telemetry PRIVATE cxx_std_23)
    target_link_libraries(basic-telemetry
        PRIVATE
            BasicTelemetryArtifacts
            nlohmann_json::nlohmann_json
            unofficial::sqlite3::sqlite3
    )
endif()

if(BASICTELEMETRY_BUILD_TESTS AND BASICTELEMETRY_BUILD_ARTIFACTS)
    enable_testing()
    add_executable(BasicTelemetryTests tests/TelemetryTests.cpp)
    target_compile_features(BasicTelemetryTests PRIVATE cxx_std_23)
    target_link_libraries(BasicTelemetryTests PRIVATE BasicTelemetryArtifacts)
    add_test(NAME BasicTelemetryTests COMMAND BasicTelemetryTests)
    add_executable(BasicTelemetryBenchmark tests/TelemetryBenchmark.cpp)
    target_compile_features(BasicTelemetryBenchmark PRIVATE cxx_std_23)
    target_link_libraries(BasicTelemetryBenchmark PRIVATE BasicTelemetryCore)
endif()

# Scope tallies and thread budgets need only the core library.
if(BASICTELEMETRY_BUILD_TESTS)
    enable_testing()
    find_package(Threads REQUIRED)
    add_executable(BasicTelemetryTallyTests tests/TallyTests.cpp)
    target_compile_features(BasicTelemetryTallyTests PRIVATE cxx_std_23)
    target_link_libraries(BasicTelemetryTallyTests PRIVATE BasicTelemetryCore Threads::Threads)
    add_test(NAME BasicTelemetryTallyTests COMMAND BasicTelemetryTallyTests)
endif()

set(_basictelemetry_install_targets BasicTelemetryCore)
if(TARGET BasicTelemetryTracy)
    list(APPEND _basictelemetry_install_targets BasicTelemetryTracy)
endif()
if(TARGET BasicTelemetryArtifacts)
    list(APPEND _basictelemetry_install_targets BasicTelemetryArtifacts)
endif()
install(TARGETS
    ${_basictelemetry_install_targets}
    EXPORT BasicTelemetryTargets
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
if(TARGET basic-telemetry)
    install(TARGETS basic-telemetry RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT BasicTelemetryTargets
    FILE BasicTelemetryTargets.cmake
    NAMESPACE BasicTelemetry::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/BasicTelemetry
)

configure_package_config_file(
    cmake/BasicTelemetryConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/BasicTelemetryConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/BasicTelemetry
)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/BasicTelemetryConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/BasicTelemetryConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/BasicTelemetryConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/BasicTelemetry
)
