cmake_minimum_required(VERSION 3.10)

project(ssp4sim_prj)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
include(GNUInstallDirs)

# OPTIONS
option(SSP4SIM_BUILD_TEST "Build test executable" ON)
option(SSP4SIM_BUILD_PYTHON_API "Build Python API" ON)
option(SSP4SIM_LOG_HOT_PATH "Include logging in hot path" OFF)
option(SSP4SIM_HOT_PATH_CHECKS "Perform validation checks in get_derivative hot path" ON)

if (NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

# add 3rdparty subdirectories first to override any flags set during the inclusion
add_subdirectory(3rdParty)

# Link static
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static-libstdc++")
set(CMAKE_SHARED_LINKER_FLAGS " -static-libstdc++")

# Debug builds keep symbols, low optimizations
set(CMAKE_CXX_FLAGS_DEBUG "-O1 -fno-lto -g" CACHE STRING "" FORCE)
set(CMAKE_C_FLAGS_DEBUG   "-O1 -fno-lto -g" CACHE STRING "" FORCE)

# TODO: stay with the compatibility if possible. Update dependencies if possible, 
# Max compatibility
# -march=x86-64 -mtune=generic 
# Max performance ( not a huge difference...) 
# -march=native

set(CMAKE_CXX_FLAGS_RELEASE
    " -flto=auto -O3 -march=x86-64 -mtune=generic -fno-omit-frame-pointer -DNDEBUG"
    CACHE STRING "" FORCE)
set(CMAKE_C_FLAGS_RELEASE
    " -flto=auto -O3 -march=x86-64 -mtune=generic -fno-omit-frame-pointer -DNDEBUG"
    CACHE STRING "" FORCE)

if(SSP4SIM_LOG_HOT_PATH)
  add_compile_definitions(_LOG_)
endif()

if(SSP4SIM_HOT_PATH_CHECKS)
  add_compile_definitions(SSP4SIM_HOT_PATH_CHECKS)
endif()

# Status

message("CMAKE_BUILD_TYPE: ${CMAKE_BUILD_TYPE}\n")
message("CMAKE_CXX_FLAGS_DEBUG: ${CMAKE_CXX_FLAGS_DEBUG}\n")
message("CMAKE_C_FLAGS_DEBUG: ${CMAKE_C_FLAGS_DEBUG}\n")

message("CMAKE_CXX_FLAGS_RELEASE: ${CMAKE_CXX_FLAGS_RELEASE}\n")
message("CMAKE_C_FLAGS_RELEASE: ${CMAKE_C_FLAGS_RELEASE}\n")

message("CMAKE_C_COMPILER: ${CMAKE_C_COMPILER}\n")
message("CMAKE_C_FLAGS: ${CMAKE_C_FLAGS}\n")

message("CMAKE_CXX_COMPILER_ID: ${CMAKE_CXX_COMPILER_ID}\n")
message("CMAKE_CXX_COMPILER: ${CMAKE_CXX_COMPILER}\n")
message("CMAKE_CXX_FLAGS: ${CMAKE_CXX_FLAGS}\n")

# Subdirectories

add_subdirectory(src/lib)

# Public artifacts
add_subdirectory(src/public/ssp4sim_app)
# ssp4simd is always built so the GUI can drive a simulation out of the box.
# It is POSIX-only (AF_UNIX), matching the Linux release target.
add_subdirectory(src/public/ssp4sim_server)
if(SSP4SIM_BUILD_PYTHON_API)
  add_subdirectory(src/public/python_api)
endif()

# Tests
if(SSP4SIM_BUILD_TEST)
  message("Building tests\n")
  # CTest is enabled here so `ctest --test-dir build` is the canonical driver
  # for the whole suite (including the per-test unit binaries under tests/lib).
  enable_testing()
  add_subdirectory(tests/lib)
endif()

install(
  FILES
    ${CMAKE_SOURCE_DIR}/README.md
    ${CMAKE_SOURCE_DIR}/LICENSE
  DESTINATION .
)
