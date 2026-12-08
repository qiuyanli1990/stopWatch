cmake_minimum_required(VERSION 3.16)
set(PROJECT_VER "0.1.0")
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/third_party/M5PM1"
    "${CMAKE_CURRENT_LIST_DIR}/third_party/M5IOE1"
    "${CMAKE_CURRENT_LIST_DIR}/third_party/esp-webrtc-solution/components/av_render"
    "${CMAKE_CURRENT_LIST_DIR}/third_party/esp-webrtc-solution/components/media_lib_utils"
    "${CMAKE_CURRENT_LIST_DIR}/third_party/esp-webrtc-solution/components/webrtc_utils")
set(IDF_TARGET "esp32s3" CACHE STRING "M5Stack StopWatch uses ESP32-S3")
set(SDKCONFIG_DEFAULTS "sdkconfig.defaults")
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.local")
    list(APPEND SDKCONFIG_DEFAULTS "sdkconfig.local")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(stopwatch_mybot)

