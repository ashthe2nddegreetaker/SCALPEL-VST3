cmake_minimum_required(VERSION 3.22)
project(Scalpel VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(DEFINED JUCE_DIR)
  add_subdirectory(${JUCE_DIR} juce)
else()
  include(FetchContent)
  FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.8 GIT_SHALLOW ON)
  FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(Scalpel
  PRODUCT_NAME "SCALPEL"
  COMPANY_NAME "Scalpel Audio"
  PLUGIN_MANUFACTURER_CODE Sclp
  PLUGIN_CODE Sc01
  FORMATS VST3
  VST3_CATEGORIES Fx EQ
  NEEDS_WEB_BROWSER FALSE
  NEEDS_CURL FALSE)

target_sources(Scalpel PRIVATE Source/Plugin.cpp)
target_compile_definitions(Scalpel PUBLIC
  JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_USE_XINERAMA=0 JUCE_USE_XRANDR=0 JUCE_USE_XCURSOR=0)
target_link_libraries(Scalpel
  PRIVATE juce::juce_audio_processors juce::juce_dsp
  PUBLIC juce::juce_recommended_config_flags)
