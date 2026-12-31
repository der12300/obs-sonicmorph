cmake_minimum_required(VERSION 3.28...3.31)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version} LANGUAGES C CXX)

option(BUILD_OBS_PLUGIN "Build full OBS Studio 33+ plugin target" ON)
option(BUILD_TESTS "Build C++17 core unit tests" ON)
option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" ON)
option(ENABLE_QT "Use Qt functionality" ON)

if(BUILD_OBS_PLUGIN)
  include(compilerconfig)
endif()

# ---------------------------------------------------------------------------
# Pure C++17 Core Library (zero OBS or Qt dependencies)
# ---------------------------------------------------------------------------
add_library(
  sonicmorph_core
  STATIC
    src/core/spsc_ring_buffer.hpp
    src/core/settings_model.hpp
    src/core/settings_model.cpp
    src/core/dsp_engine.hpp
    src/core/dsp_engine.cpp
    src/core/morph_director.hpp
    src/core/morph_director.cpp
)

target_include_directories(sonicmorph_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(sonicmorph_core PUBLIC cxx_std_17)
target_compile_definitions(sonicmorph_core PUBLIC $<$<PLATFORM_ID:Windows>:NOMINMAX>)

set_target_properties(
  sonicmorph_core
  PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

if(NOT OS_WINDOWS)
  set_property(TARGET sonicmorph_core PROPERTY POSITION_INDEPENDENT_CODE ON)
endif()

target_compile_options(
  sonicmorph_core
  PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W3 /utf-8 /permissive->
    $<$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>,$<CXX_COMPILER_ID:AppleClang>>:-Wall -Wextra -Wpedantic>
    $<$<AND:$<BOOL:${CMAKE_COMPILE_WARNING_AS_ERROR}>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>,$<CXX_COMPILER_ID:AppleClang>>>:-Werror>
)

# ---------------------------------------------------------------------------
# C++17 Core Unit Tests
# ---------------------------------------------------------------------------
if(BUILD_TESTS)
  enable_testing()
  find_package(Threads REQUIRED)

  add_executable(sonicmorph_tests tests/test_core.cpp)
  target_link_libraries(sonicmorph_tests PRIVATE sonicmorph_core Threads::Threads)

  set_target_properties(
    sonicmorph_tests
    PROPERTIES
      CXX_STANDARD 17
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF
  )

  target_compile_options(
    sonicmorph_tests
    PRIVATE
      $<$<CXX_COMPILER_ID:MSVC>:/W3 /utf-8 /permissive->
      $<$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>,$<CXX_COMPILER_ID:AppleClang>>:-Wall -Wextra -Wpedantic>
      $<$<AND:$<BOOL:${CMAKE_COMPILE_WARNING_AS_ERROR}>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>,$<CXX_COMPILER_ID:AppleClang>>>:-Werror>
  )

  add_test(NAME sonicmorph_core_tests COMMAND sonicmorph_tests)
endif()

# ---------------------------------------------------------------------------
# OBS Studio 33+ Native Plugin Target
# ---------------------------------------------------------------------------
if(BUILD_OBS_PLUGIN)
  if(NOT ENABLE_FRONTEND_API)
    message(FATAL_ERROR "SonicMorph requires ENABLE_FRONTEND_API=ON when BUILD_OBS_PLUGIN=ON.")
  endif()
  if(NOT ENABLE_QT)
    message(FATAL_ERROR "SonicMorph requires ENABLE_QT=ON when BUILD_OBS_PLUGIN=ON.")
  endif()

  include(defaults)
  include(helpers)

  add_library(${CMAKE_PROJECT_NAME} MODULE)

  set(CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release RelWithDebInfo "")

  find_package(libobs REQUIRED)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::libobs sonicmorph_core)

  find_package(obs-frontend-api REQUIRED)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::obs-frontend-api)

  find_package(Qt6 REQUIRED COMPONENTS Widgets Core)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Qt6::Core Qt6::Widgets)
  target_compile_options(
    ${CMAKE_PROJECT_NAME}
    PRIVATE
      $<$<OR:$<C_COMPILER_ID:Clang,AppleClang>,$<CXX_COMPILER_ID:Clang,AppleClang>>:-Wno-quoted-include-in-framework-header -Wno-comma>
  )
  set_target_properties(
    ${CMAKE_PROJECT_NAME}
    PROPERTIES
      AUTOMOC ON
      AUTOUIC ON
      AUTORCC ON
  )

  target_sources(
    ${CMAKE_PROJECT_NAME}
    PRIVATE
      src/plugin-main.cpp
      src/obs/audio_capture.hpp
      src/obs/audio_capture.cpp
      src/obs/logo_loader.hpp
      src/obs/logo_loader.cpp
      src/obs/sonicmorph_source.hpp
      src/obs/sonicmorph_source.cpp
      src/ui/sonicmorph_dock.hpp
      src/ui/sonicmorph_dock_widget.hpp
      src/ui/sonicmorph_dock.cpp
      src/ws/obs-websocket-api.h
      src/ws/ws_vendor.hpp
      src/ws/ws_vendor.cpp
  )

  string(JSON _display_name GET ${buildspec} displayName)
  set(
    _description
    "Ever-changing GPU sound-reactive visual screen for OBS Studio 33+ with live customization, PNG/shape overlays, and Streamer.bot control."
  )

  configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/resources/manifest.json.in"
    "${CMAKE_CURRENT_BINARY_DIR}/manifest.json"
    @ONLY
  )
  target_add_resource(${CMAKE_PROJECT_NAME} "${CMAKE_CURRENT_BINARY_DIR}/manifest.json")

  set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})

  if(OS_WINDOWS)
    set(PLUGIN_DISPLAY_NAME "${_display_name}")
    file(TO_NATIVE_PATH "${CMAKE_CURRENT_SOURCE_DIR}" INNO_SOURCE_ROOT)
    file(TO_NATIVE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/release/staging" INNO_STAGING_DIR)
    file(TO_NATIVE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/release/packages" INNO_OUTPUT_DIR)

    configure_file(
      "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/installer.iss.in"
      "${CMAKE_CURRENT_BINARY_DIR}/installer-Windows.generated.iss"
      @ONLY
    )
  endif()
endif()
