cmake_minimum_required(VERSION 3.22)
if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
endif()
project(RAL VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
option(RAL_BUILD_PLUGIN "Build the JUCE plugin formats" ON)

include(FetchContent)
set(USE_TLS ON CACHE BOOL "" FORCE)
set(USE_OPEN_SSL ON CACHE BOOL "" FORCE)
set(USE_ZLIB OFF CACHE BOOL "" FORCE)
set(IXWEBSOCKET_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(ixwebsocket GIT_REPOSITORY https://github.com/machinezone/IXWebSocket.git
    GIT_TAG 2efe037c9cc96fd536774f17bdb5215161ee5087)
FetchContent_MakeAvailable(ixwebsocket)

add_library(ral_stream STATIC plugin/src/Stream.cpp)
target_include_directories(ral_stream PUBLIC plugin/src)
target_link_libraries(ral_stream PRIVATE ixwebsocket)

if(RAL_BUILD_PLUGIN)
    FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG d6181bde38d858c283c3b7bf699ce6340c050b5d)
    FetchContent_Declare(clap_extensions GIT_REPOSITORY https://github.com/free-audio/clap-juce-extensions.git
        GIT_TAG 6da5b6dc5b3c342c99409410c2251c3f95a0b761)
    FetchContent_MakeAvailable(juce clap_extensions)
    juce_add_plugin(RAL COMPANY_NAME "RAL Project" BUNDLE_ID org.ralproject.ral
        PLUGIN_MANUFACTURER_CODE RalP PLUGIN_CODE Ral1 FORMATS VST3 PRODUCT_NAME "RAL")
    clap_juce_extensions_plugin(TARGET RAL CLAP_ID "org.ralproject.ral"
        CLAP_FEATURES audio-effect stereo)
    target_sources(RAL PRIVATE plugin/src/Processor.cpp)
    target_compile_definitions(RAL PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(RAL PRIVATE ral_stream juce::juce_audio_processors)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(ral_probe tests/probe.cpp)
    target_link_libraries(ral_probe PRIVATE ral_stream)
    add_test(NAME queue COMMAND ral_probe)
    if(RAL_BUILD_PLUGIN)
        add_executable(ral_insert_test tests/insert.cpp)
        target_link_libraries(ral_insert_test PRIVATE RAL)
        target_include_directories(ral_insert_test PRIVATE $<TARGET_PROPERTY:RAL,INCLUDE_DIRECTORIES>)
        target_compile_definitions(ral_insert_test PRIVATE $<TARGET_PROPERTY:RAL,COMPILE_DEFINITIONS>)
        add_test(NAME insert COMMAND ral_insert_test)
    endif()
endif()
