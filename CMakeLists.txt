cmake_minimum_required(VERSION 3.16)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" KEYPOD_FILE_VERSION LIMIT_COUNT 1)
string(STRIP "${KEYPOD_FILE_VERSION}" KEYPOD_FILE_VERSION)
if(NOT KEYPOD_FILE_VERSION)
  set(KEYPOD_FILE_VERSION "1.0.14")
endif()
set(KEYPOD_APP_VERSION "${KEYPOD_FILE_VERSION}" CACHE STRING "KeyPod application version")
project(KeyPod VERSION ${KEYPOD_FILE_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(keypod_core SHARED
  core/src/engine.cpp
  core/src/config.cpp
  core/src/c_api.cpp
)
target_include_directories(keypod_core PUBLIC core/include)
if(WIN32)
  target_compile_definitions(keypod_core PRIVATE KEYPOD_BUILD_DLL)
endif()

add_library(keypod_core_static STATIC
  core/src/engine.cpp
  core/src/config.cpp
  core/src/c_api.cpp
)
target_include_directories(keypod_core_static PUBLIC core/include)

add_executable(test_engine tests/test_engine.cpp)
target_link_libraries(test_engine PRIVATE keypod_core_static)

enable_testing()
add_test(NAME KeyPodEngineTests COMMAND test_engine)

if(WIN32)
  add_executable(KeyPod WIN32
    platform/windows/main.cpp
    platform/windows/keypod.rc
  )
  target_compile_definitions(KeyPod PRIVATE KEYPOD_VERSION_STR="${KEYPOD_APP_VERSION}")
  target_link_libraries(KeyPod PRIVATE keypod_core_static user32 gdi32 shell32 advapi32 comctl32 winhttp)
  if(MSVC)
    target_sources(KeyPod PRIVATE platform/windows/keypod.manifest)
    target_compile_options(KeyPod PRIVATE /utf-8)
    target_compile_options(keypod_core_static PRIVATE /utf-8)
    set_property(TARGET KeyPod PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set_property(TARGET keypod_core_static PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set_property(TARGET test_engine PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
endif()
