cmake_minimum_required(VERSION 3.22)
if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
endif()
project(RAL VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
option(RAL_BUILD_PLUGIN "Build the JUCE plugin formats" ON)

include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
set(USE_TLS ON CACHE BOOL "" FORCE)
if(APPLE)
    set(USE_OPEN_SSL OFF CACHE BOOL "" FORCE)
    set(USE_SECURE_TRANSPORT ON CACHE BOOL "" FORCE)
    if("arm64" IN_LIST CMAKE_OSX_ARCHITECTURES AND "x86_64" IN_LIST CMAKE_OSX_ARCHITECTURES)
        # Opus detects SIMD for the host CPU only during a fat build.
        set(OPUS_DISABLE_INTRINSICS ON CACHE BOOL "" FORCE)
    endif()
else()
    set(USE_OPEN_SSL ON CACHE BOOL "" FORCE)
endif()
set(USE_ZLIB OFF CACHE BOOL "" FORCE)
set(IXWEBSOCKET_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(ixwebsocket
    URL https://codeload.github.com/machinezone/IXWebSocket/tar.gz/2efe037c9cc96fd536774f17bdb5215161ee5087
    URL_HASH SHA256=df061a0a255c938b680d4c738e2b3da74ee9dd5340bf636118061e1e0092170d)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(opus
    URL https://codeload.github.com/xiph/opus/tar.gz/v1.5.2
    URL_HASH SHA256=9480e329e989f70d69886ded470c7f8cfe6c0667cc4196d4837ac9e668fb7404)
FetchContent_Declare(samplerate
    URL https://codeload.github.com/libsndfile/libsamplerate/tar.gz/0.2.2
    URL_HASH SHA256=16e881487f184250deb4fcb60432d7556ab12cb58caea71ef23960aec6c0405a)
FetchContent_Declare(json
    URL https://codeload.github.com/nlohmann/json/tar.gz/v3.12.0
    URL_HASH SHA256=4b92eb0c06d10683f7447ce9406cb97cd4b453be18d7279320f7b2f025c10187)
function(ral_audio_dependencies)
    set(BUILD_TESTING OFF)
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    FetchContent_MakeAvailable(ixwebsocket opus samplerate json)
    if(OPENSSL_USE_STATIC_LIBS AND NOT APPLE)
        find_package(OpenSSL REQUIRED)
        target_link_libraries(ixwebsocket PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    endif()
endfunction()
ral_audio_dependencies()

add_library(ral_stream STATIC plugin/src/Stream.cpp)
target_include_directories(ral_stream PUBLIC plugin/src)
target_link_libraries(ral_stream PRIVATE ixwebsocket opus SampleRate::samplerate nlohmann_json::nlohmann_json)
if(WIN32)
    target_compile_definitions(ral_stream PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()


if(RAL_BUILD_PLUGIN)
    FetchContent_Declare(juce
        URL https://codeload.github.com/juce-framework/JUCE/tar.gz/d6181bde38d858c283c3b7bf699ce6340c050b5d
        URL_HASH SHA256=ab02a58f4cc0e42102a22e863e8bbe3aaa1c3e72899fd567154a5a1aa7898219)
    FetchContent_Declare(clap_extensions GIT_REPOSITORY https://github.com/free-audio/clap-juce-extensions.git
        GIT_TAG 6da5b6dc5b3c342c99409410c2251c3f95a0b761)
    FetchContent_MakeAvailable(juce clap_extensions)
    juce_add_plugin(RAL COMPANY_NAME "wavelogik" BUNDLE_ID org.ralproject.ral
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
        if(UNIX AND NOT APPLE)
            add_executable(ral_clap_bypass_test tests/clap_bypass.cpp)
            target_link_libraries(ral_clap_bypass_test PRIVATE clap-core ${CMAKE_DL_LIBS})
            add_dependencies(ral_clap_bypass_test RAL_CLAP)
            add_test(NAME clap-bypass COMMAND ral_clap_bypass_test $<TARGET_FILE:RAL_CLAP>)
        endif()
    endif()
endif()
