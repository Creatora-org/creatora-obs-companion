cmake_minimum_required(VERSION 3.28)
# CI injects the version from the pushed vYY.MM.V tag.
# Branch and PR builds use the non-release version 0.0.0.
set(CREATORA_BUILD_VERSION "0.0.0" CACHE STRING "Tag-derived Creatora plugin version")
if(NOT CREATORA_BUILD_VERSION STREQUAL "0.0.0" AND NOT CREATORA_BUILD_VERSION MATCHES "^[0-9][0-9]\\.(0[1-9]|1[0-2])\\.[1-9][0-9]*$")
  message(FATAL_ERROR "CREATORA_BUILD_VERSION must be YY.MM.V (or 0.0.0 for development builds)")
endif()
project(creatora-obs-companion VERSION ${CREATORA_BUILD_VERSION} LANGUAGES CXX)
set(CREATORA_GITHUB_REPOSITORY "Creatora-org/creatora-obs-companion" CACHE STRING "owner/repo hosting public GitHub Releases")
set(CREATORA_RELEASE_CHANNEL "stable" CACHE STRING "Update channel: stable or test")
set_property(CACHE CREATORA_RELEASE_CHANNEL PROPERTY STRINGS stable test)
if(NOT CREATORA_RELEASE_CHANNEL MATCHES "^(stable|test)$")
  message(FATAL_ERROR "CREATORA_RELEASE_CHANNEL must be stable or test")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# Use an actual OBS *development* installation, not the OBS runtime directory.
# OBS_SDK_ROOT may be a prefix containing lib/cmake/libobs, or a parent
# directory containing OBS build/install exports.
set(CREATORA_OBS_MAJOR "33" CACHE STRING "Target OBS Studio major release (32 or 33)")
set_property(CACHE CREATORA_OBS_MAJOR PROPERTY STRINGS 32 33)
if(NOT CREATORA_OBS_MAJOR MATCHES "^(32|33)$")
  message(FATAL_ERROR "CREATORA_OBS_MAJOR must be 32 or 33")
endif()
set(OBS_SDK_ROOT "" CACHE PATH "OBS SDK installation/build root (containing libobsConfig.cmake)")
if(OBS_SDK_ROOT)
  file(GLOB_RECURSE _obs_configs LIST_DIRECTORIES FALSE
       "${OBS_SDK_ROOT}/*libobsConfig.cmake"
       "${OBS_SDK_ROOT}/*libobs-config.cmake")
  if(_obs_configs)
    list(GET _obs_configs 0 _obs_config)
    get_filename_component(_obs_config_dir "${_obs_config}" DIRECTORY)
    if(NOT libobs_DIR)
      set(libobs_DIR "${_obs_config_dir}" CACHE PATH "libobs CMake package directory" FORCE)
    endif()
  endif()
  file(GLOB_RECURSE _frontend_configs LIST_DIRECTORIES FALSE
       "${OBS_SDK_ROOT}/*obs-frontend-apiConfig.cmake"
       "${OBS_SDK_ROOT}/*obs-frontend-api-config.cmake")
  if(_frontend_configs)
    list(GET _frontend_configs 0 _frontend_config)
    get_filename_component(_frontend_config_dir "${_frontend_config}" DIRECTORY)
    if(NOT obs-frontend-api_DIR)
      set(obs-frontend-api_DIR "${_frontend_config_dir}" CACHE PATH "OBS frontend CMake package directory" FORCE)
    endif()
  endif()
  list(PREPEND CMAKE_PREFIX_PATH "${OBS_SDK_ROOT}")
endif()

find_package(libobs CONFIG QUIET)
if(NOT libobs_FOUND)
  message(FATAL_ERROR
    "OBS development libraries are missing. The OBS app folder is not an SDK. "
    "Build/install the OBS 32 or 33 development libraries or use the official "
    "obs-plugintemplate dependency bootstrap, then pass "
    "-DOBS_SDK_ROOT=C:/your/real/obs-sdk OR -Dlibobs_DIR=... . "
    "Do not use C:/path/to/obs-and-qt-sdk (that was only a placeholder).")
endif()
find_package(obs-frontend-api CONFIG REQUIRED)
find_package(FFmpeg REQUIRED COMPONENTS avcodec avutil avformat)
find_package(Qt6 REQUIRED COMPONENTS Core Widgets Network WebSockets)

# Fail explicitly when a different major OBS SDK is supplied.
if(DEFINED libobs_VERSION AND NOT "${libobs_VERSION}" STREQUAL "")
  if(NOT libobs_VERSION VERSION_GREATER_EQUAL "${CREATORA_OBS_MAJOR}.0.0" OR
     NOT libobs_VERSION VERSION_LESS "${CREATORA_OBS_MAJOR}.999.999")
    message(FATAL_ERROR "Creatora OBS Companion targets OBS ${CREATORA_OBS_MAJOR}.x; found libobs ${libobs_VERSION}")
  endif()
  message(STATUS "Building Creatora against OBS libobs ${libobs_VERSION}")
else()
  message(WARNING "libobs package did not expose a version. Ensure this SDK is from OBS ${CREATORA_OBS_MAJOR}.x.")
endif()

add_library(creatora-obs-companion MODULE
  src/plugin.cpp
  src/companion.cpp
  src/viewer-login.cpp
  src/viewer-login.hpp
  src/event-dock.cpp
  src/event-dock.hpp
  src/chat-dock.cpp
  src/chat-dock.hpp
  src/broadcast-order.hpp
  src/live-viewer.cpp
  src/live-viewer.hpp
  src/companion.hpp
  src/plugin-inventory.hpp
  src/companion-io.cpp
  src/companion-io.hpp
  src/companion-applications.cpp
  src/companion-applications.hpp
  src/multistream.cpp
  src/multistream.hpp
  src/source-recording.cpp
  src/source-recording.hpp
  src/chapter-hotkeys.hpp
  src/recording-session.cpp
  src/recording-session.hpp
  src/recording-splitter.cpp
  src/recording-splitter.hpp
  src/filmcraft-project.cpp
  src/filmcraft-project.hpp
  src/recording-timeline.cpp
  src/recording-timeline.hpp
)
# Packager-provided Google installed-app registration. Never use a web client here.
set(CREATORA_GOOGLE_DESKTOP_JSON "" CACHE FILEPATH "Google Desktop OAuth client JSON for YouTube sign-in")
if(CREATORA_GOOGLE_DESKTOP_JSON)
  file(READ "${CREATORA_GOOGLE_DESKTOP_JSON}" _desktop_json)
  string(JSON _desktop_id GET "${_desktop_json}" installed client_id)
  string(JSON _desktop_secret GET "${_desktop_json}" installed client_secret)
  if(NOT _desktop_id MATCHES "^[A-Za-z0-9_-]+[.]apps[.]googleusercontent[.]com$" OR
     NOT _desktop_secret MATCHES "^[A-Za-z0-9_-]+$")
    message(FATAL_ERROR "Expected a Google Desktop OAuth registration")
  endif()
  target_compile_definitions(creatora-obs-companion PRIVATE
    CREATORA_YOUTUBE_DESKTOP_ID="${_desktop_id}"
    CREATORA_YOUTUBE_DESKTOP_SECRET="${_desktop_secret}")
endif()

# Use OBS's existing browser panel interface when the SDK includes obs-browser.
find_path(OBS_BROWSER_PANEL_DIR browser-panel.hpp
  HINTS "${libobs_DIR}/../../plugins/obs-browser/panel" "${OBS_SDK_ROOT}/plugins/obs-browser/panel")
if(OBS_BROWSER_PANEL_DIR)
  target_include_directories(creatora-obs-companion PRIVATE "${OBS_BROWSER_PANEL_DIR}")
  target_compile_definitions(creatora-obs-companion PRIVATE CREATORA_BROWSER_PANELS)
endif()

target_compile_definitions(creatora-obs-companion PRIVATE
  CREATORA_PLUGIN_VERSION="${PROJECT_VERSION}"
  CREATORA_RELEASE_CHANNEL="${CREATORA_RELEASE_CHANNEL}"
  CREATORA_RELEASE_REPOSITORY="${CREATORA_GITHUB_REPOSITORY}"
)
target_link_libraries(creatora-obs-companion PRIVATE
  OBS::libobs OBS::obs-frontend-api
  FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil
  Qt6::Core Qt6::Widgets Qt6::Network Qt6::WebSockets
)
if(WIN32)
  qt_add_resources(creatora-obs-companion "update_helper" PREFIX "/creatora" FILES scripts/apply-update.ps1)
  if(DEFINED ENV{CREATORA_UPDATE_MODULUS} AND NOT "$ENV{CREATORA_UPDATE_MODULUS}" STREQUAL "")
    if(NOT "$ENV{CREATORA_UPDATE_MODULUS}" MATCHES "^[A-Za-z0-9+/]+=*$")
      message(FATAL_ERROR "Invalid signing public modulus")
    endif()
    target_compile_definitions(creatora-obs-companion PRIVATE CREATORA_UPDATE_MODULUS="$ENV{CREATORA_UPDATE_MODULUS}")
  endif()
  target_link_libraries(creatora-obs-companion PRIVATE Crypt32)
endif()
set_target_properties(creatora-obs-companion PROPERTIES
  PREFIX ""
  OUTPUT_NAME "creatora-obs-companion"
)
install(TARGETS creatora-obs-companion
  LIBRARY DESTINATION "obs-plugins/64bit"
  RUNTIME DESTINATION "obs-plugins/64bit")

if(APPLE OR WIN32)
  add_executable(qt-tls-test EXCLUDE_FROM_ALL tests/qt-tls.cpp)
  target_link_libraries(qt-tls-test PRIVATE Qt6::Core Qt6::Network)
  set_target_properties(qt-tls-test PROPERTIES BUILD_WITH_INSTALL_RPATH OFF)
endif()

if(WIN32)
  add_executable(update-target-test EXCLUDE_FROM_ALL tests/update-target.cpp)
  target_include_directories(update-target-test PRIVATE src)
  target_link_libraries(update-target-test PRIVATE Qt6::Core)
  add_executable(recording-smoke EXCLUDE_FROM_ALL tests/recording-smoke.cpp src/recording-session.cpp
    src/recording-splitter.cpp src/filmcraft-project.cpp src/recording-timeline.cpp)
  target_include_directories(recording-smoke PRIVATE src)
  target_link_libraries(recording-smoke PRIVATE OBS::libobs Qt6::Core FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil)
endif()
