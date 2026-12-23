cmake_minimum_required(VERSION 3.28)

option(SPLINE_TRACY "Build with Tracy profiling. Not allowed in release builds." OFF)
option(SPLINE_FUZZERS "Build the libFuzzer targets (Clang or MSVC)." OFF)
set(SPLINE_SANITIZER "" CACHE STRING "address or thread")
if(SPLINE_TRACY)
    list(APPEND VCPKG_MANIFEST_FEATURES tracy)
endif()
include(cmake/Vcpkg.cmake)

project(SplineEditor VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "$<1:${PROJECT_BINARY_DIR}/bin>")
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "SplineEditor supports 64-bit builds only.")
endif()

add_library(spline_options INTERFACE)
target_include_directories(spline_options INTERFACE src "${PROJECT_BINARY_DIR}/generated")
if(MSVC)
    target_compile_options(spline_options INTERFACE /W4 /WX /permissive- /utf-8 /Zc:__cplusplus /MP)
    target_compile_definitions(spline_options INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(spline_options INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Werror)
    if(WIN32)
        target_compile_definitions(spline_options INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
    endif()
endif()

if(SPLINE_SANITIZER)
    if(MSVC)
        if(NOT SPLINE_SANITIZER STREQUAL "address")
            message(FATAL_ERROR "MSVC supports only the address sanitizer.")
        endif()
        target_compile_options(spline_options INTERFACE /fsanitize=address /Zi)
        # vcpkg libraries are built without ASan container annotations.
        target_compile_definitions(spline_options INTERFACE _DISABLE_VECTOR_ANNOTATION _DISABLE_STRING_ANNOTATION)
        target_link_options(spline_options INTERFACE /INCREMENTAL:NO)
        # The programs need this library, and it is not on the PATH outside a developer prompt.
        cmake_path(GET CMAKE_CXX_COMPILER PARENT_PATH compiler_folder)
        file(COPY "${compiler_folder}/clang_rt.asan_dynamic-x86_64.dll" DESTINATION "${PROJECT_BINARY_DIR}/bin")
    else()
        set(flags -fsanitize=${SPLINE_SANITIZER} -fno-omit-frame-pointer -g)
        if(SPLINE_SANITIZER STREQUAL "address")
            list(APPEND flags -fsanitize=undefined -fno-sanitize-recover=undefined)
        endif()
        target_compile_options(spline_options INTERFACE ${flags})
        target_link_options(spline_options INTERFACE ${flags})
    endif()
endif()

if(SPLINE_TRACY)
    find_package(Tracy CONFIG REQUIRED)
    target_link_libraries(spline_options INTERFACE Tracy::TracyClient)
    target_compile_definitions(spline_options INTERFACE $<$<NOT:$<CONFIG:Release>>:SPLINE_TRACY=1>)
endif()

add_custom_target(spline_version
    COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DVERSION=${PROJECT_VERSION}
        -DOUTPUT=${PROJECT_BINARY_DIR}/generated/spline_version.h -P ${PROJECT_SOURCE_DIR}/cmake/Version.cmake
    BYPRODUCTS ${PROJECT_BINARY_DIR}/generated/spline_version.h
    COMMENT "Checking version header" VERBATIM)

find_package(Threads REQUIRED)
find_package(libdeflate CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(benchmark CONFIG REQUIRED)
find_package(Catch2 CONFIG REQUIRED)

enable_testing()
add_subdirectory(src)
add_subdirectory(bench)
add_subdirectory(tests)
if(SPLINE_FUZZERS)
    add_subdirectory(fuzz)
endif()
