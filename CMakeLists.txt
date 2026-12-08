cmake_minimum_required(VERSION 3.20)
project(Kinect2Linux LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT DEFINED CMAKE_RUNTIME_OUTPUT_DIRECTORY)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/bin")
endif()

option(KINECT2_ENABLE_HARDWARE "Build opt-in hardware broker" OFF)
set(KINECT2_ENGINE "legacy" CACHE STRING "Hardware engine: legacy or k2core")
set_property(CACHE KINECT2_ENGINE PROPERTY STRINGS legacy k2core)
set(KINECT2_K2CORE_PREFIX "" CACHE PATH "Explicit installed K2Core 0.3.0 prefix (lib/cmake/freenect2)")
if(NOT KINECT2_ENGINE MATCHES "^(legacy|k2core)$")
  message(FATAL_ERROR "KINECT2_ENGINE must be legacy or k2core")
endif()
if(EXISTS "${PROJECT_SOURCE_DIR}/third_party/libfreenect2-omp/include/libfreenect2/libfreenect2.hpp")
  set(KINECT2_LIBFREENECT2_DEFAULT "${PROJECT_SOURCE_DIR}/third_party/libfreenect2-omp")
else()
  set(KINECT2_LIBFREENECT2_DEFAULT "${PROJECT_SOURCE_DIR}/../libfreenect2-omp")
endif()
set(LIBFREENECT2_DIR "${KINECT2_LIBFREENECT2_DEFAULT}" CACHE PATH
    "Pinned local libfreenect2-omp source or legacy adjacent checkout")

add_compile_options(-Wall -Wextra -Wpedantic -Werror)
find_package(Threads REQUIRED)

# Separate compiled targets: Ninja rebuilds only affected dependencies.
add_library(kinect2_discovery STATIC core/sensor_backend.cpp)
add_library(kinect2_session STATIC core/device_session.cpp)
add_library(kinect2_hardware_stub STATIC core/libfreenect2_hardware.cpp)
add_library(kinect2_worker_supervisor STATIC core/worker_process.cpp)
add_library(kinect2_frame_hub STATIC core/frame_hub.cpp)
add_library(kinect2_v4l2_rgb STATIC core/v4l2_rgb_output.cpp)
add_library(kinect2_auto_capture STATIC core/auto_capture.cpp)
foreach(target kinect2_discovery kinect2_session kinect2_hardware_stub
               kinect2_worker_supervisor kinect2_frame_hub kinect2_v4l2_rgb kinect2_auto_capture)
  target_include_directories(${target} PUBLIC "${PROJECT_SOURCE_DIR}")
endforeach()

add_executable(kinect2-worker workers/kinect2_worker.cpp)
target_link_libraries(kinect2-worker PRIVATE Threads::Threads)

add_executable(kinect2-broker src/kinect_broker.cpp)
target_link_libraries(kinect2-broker PRIVATE kinect2_discovery kinect2_session
  kinect2_hardware_stub kinect2_worker_supervisor kinect2_frame_hub
  kinect2_auto_capture kinect2_v4l2_rgb Threads::Threads)

if(KINECT2_ENABLE_HARDWARE)
  add_library(kinect2_hardware_native STATIC core/libfreenect2_hardware.cpp)
  target_include_directories(kinect2_hardware_native PRIVATE "${PROJECT_SOURCE_DIR}")
  target_compile_definitions(kinect2_hardware_native PRIVATE KINECT2_WITH_LIBFREENECT2)
  if(KINECT2_ENGINE STREQUAL "k2core")
    if(NOT IS_ABSOLUTE "${KINECT2_K2CORE_PREFIX}" OR
       NOT EXISTS "${KINECT2_K2CORE_PREFIX}/lib/cmake/freenect2/freenect2Config.cmake")
      message(FATAL_ERROR "Provide an explicit K2Core prefix installed with CMAKE_INSTALL_LIBDIR=lib")
    endif()
    # Do not silently use a stale cached/system package with a different ABI.
    set(freenect2_DIR "${KINECT2_K2CORE_PREFIX}/lib/cmake/freenect2")
    find_package(freenect2 0.3.0 EXACT CONFIG REQUIRED
      PATHS "${freenect2_DIR}" NO_DEFAULT_PATH)
    if(NOT TARGET freenect2::freenect2)
      message(FATAL_ERROR "Missing exported K2Core target")
    endif()
    target_link_libraries(kinect2_hardware_native PRIVATE freenect2::freenect2)
    target_compile_definitions(kinect2_hardware_native PRIVATE KINECT2_WITH_K2CORE)
    set(KINECT2_ENGINE_TARGET freenect2::freenect2)
    set(KINECT2_SO_DIR "${KINECT2_K2CORE_PREFIX}/lib")
  else()
    set(KINECT2_SO_DIR "${LIBFREENECT2_DIR}/build-omp/lib")
    if(NOT EXISTS "${LIBFREENECT2_DIR}/include/libfreenect2/libfreenect2.hpp"
       OR NOT EXISTS "${KINECT2_SO_DIR}/libfreenect2.so")
      message(FATAL_ERROR "Missing patched libfreenect2: ${LIBFREENECT2_DIR}")
    endif()
    target_include_directories(kinect2_hardware_native PRIVATE
      "${LIBFREENECT2_DIR}/include" "${LIBFREENECT2_DIR}/build-omp")
    add_library(kinect2_local_freenect2 SHARED IMPORTED)
    set_target_properties(kinect2_local_freenect2 PROPERTIES
      IMPORTED_LOCATION "${KINECT2_SO_DIR}/libfreenect2.so")
    set(KINECT2_ENGINE_TARGET kinect2_local_freenect2)
  endif()
  add_executable(kinect2-broker-hw src/kinect_broker.cpp)
  if(KINECT2_ENGINE STREQUAL "k2core")
    target_compile_definitions(kinect2-broker-hw PRIVATE KINECT2_WITH_K2CORE)
  endif()
  target_link_libraries(kinect2-broker-hw PRIVATE kinect2_discovery
    kinect2_session kinect2_hardware_native kinect2_worker_supervisor
    kinect2_frame_hub kinect2_auto_capture kinect2_v4l2_rgb
    ${KINECT2_ENGINE_TARGET} Threads::Threads)
  set_target_properties(kinect2-broker-hw PROPERTIES
    BUILD_RPATH "${KINECT2_SO_DIR}")
  message(STATUS "Kinect2Linux hardware engine: ${KINECT2_ENGINE}")
endif()

enable_testing()
add_executable(test_sensor_backend tests/native/test_sensor_backend.cpp)
target_link_libraries(test_sensor_backend PRIVATE kinect2_discovery)
add_test(NAME sensor_backend COMMAND test_sensor_backend)

add_executable(test_device_session tests/native/test_device_session.cpp)
target_link_libraries(test_device_session PRIVATE kinect2_session)
add_test(NAME device_session COMMAND test_device_session)

add_executable(test_sequence_gap_tracker tests/native/test_sequence_gap_tracker.cpp)
target_include_directories(test_sequence_gap_tracker PRIVATE "${PROJECT_SOURCE_DIR}")
add_test(NAME sequence_gap_tracker COMMAND test_sequence_gap_tracker)

add_executable(test_frame_hub tests/native/test_frame_hub.cpp)
target_link_libraries(test_frame_hub PRIVATE kinect2_frame_hub Threads::Threads)
add_test(NAME frame_hub COMMAND test_frame_hub)

add_executable(test_v4l2_rgb tests/native/test_v4l2_rgb.cpp)
target_link_libraries(test_v4l2_rgb PRIVATE kinect2_v4l2_rgb Threads::Threads)
add_test(NAME v4l2_rgb COMMAND test_v4l2_rgb)

add_executable(test_auto_capture tests/native/test_auto_capture.cpp)
target_link_libraries(test_auto_capture PRIVATE kinect2_auto_capture kinect2_session
  kinect2_frame_hub Threads::Threads)
add_test(NAME auto_capture COMMAND test_auto_capture)

add_executable(test_usb_disconnect_guard tests/native/test_usb_disconnect_guard.cpp)
target_include_directories(test_usb_disconnect_guard PRIVATE "${PROJECT_SOURCE_DIR}")
add_test(NAME usb_disconnect_guard COMMAND test_usb_disconnect_guard)

add_executable(test_worker_process tests/native/test_worker_process.cpp)
target_link_libraries(test_worker_process PRIVATE kinect2_worker_supervisor)
add_test(NAME worker_process COMMAND test_worker_process "$<TARGET_FILE:kinect2-worker>")

# Existing native tests use assert() with meaningful side effects. CMake
# Release defines NDEBUG, so explicitly keep assertions enabled in test code.
foreach(test_target test_sensor_backend test_device_session test_sequence_gap_tracker test_frame_hub test_v4l2_rgb test_auto_capture test_usb_disconnect_guard test_worker_process)
  target_compile_options(${test_target} PRIVATE -UNDEBUG)
endforeach()
