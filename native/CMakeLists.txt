cmake_minimum_required(VERSION 3.24)
project(FrameLabs2Pro VERSION 0.1.0 LANGUAGES CXX)
set(FL2PRO_VERSION "${PROJECT_VERSION}" CACHE STRING "Version displayed by FrameLabs 2 Pro and used by FLUS")

if(NOT WIN32)
  message(FATAL_ERROR "FrameLabs 2 Pro desktop currently targets Windows only.")
endif()

if(NOT DEFINED WEBVIEW2_SDK_DIR)
  message(FATAL_ERROR "Set WEBVIEW2_SDK_DIR to the extracted Microsoft.Web.WebView2 NuGet package directory.")
endif()

set(WEBVIEW2_INCLUDE_DIR "${WEBVIEW2_SDK_DIR}/build/native/include")
set(WEBVIEW2_LOADER_LIB "${WEBVIEW2_SDK_DIR}/build/native/x64/WebView2LoaderStatic.lib")

if(NOT EXISTS "${WEBVIEW2_INCLUDE_DIR}/WebView2.h")
  message(FATAL_ERROR "WebView2.h was not found under ${WEBVIEW2_INCLUDE_DIR}")
endif()
if(NOT EXISTS "${WEBVIEW2_LOADER_LIB}")
  message(FATAL_ERROR "WebView2LoaderStatic.lib was not found under ${WEBVIEW2_LOADER_LIB}")
endif()

add_executable(FrameLabs2Pro WIN32 src/main.cpp src/Updater.cpp)
target_compile_features(FrameLabs2Pro PRIVATE cxx_std_17)
target_include_directories(FrameLabs2Pro PRIVATE "${WEBVIEW2_INCLUDE_DIR}" include)
target_link_libraries(FrameLabs2Pro PRIVATE "${WEBVIEW2_LOADER_LIB}" ole32 oleaut32 user32 winhttp bcrypt shell32)
target_compile_definitions(FrameLabs2Pro PRIVATE UNICODE _UNICODE NOMINMAX FL2PRO_VERSION="${FL2PRO_VERSION}")
