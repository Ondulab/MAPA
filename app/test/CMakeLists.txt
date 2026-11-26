cmake_minimum_required(VERSION 3.22)
project(MapaFileTests VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
if(NOT MAPA_JUCE_DIR)
    message(FATAL_ERROR "Pass -DMAPA_JUCE_DIR=<existing JUCE source directory>")
endif()
add_subdirectory("${MAPA_JUCE_DIR}" juce)
if(DEFINED ENV{IDF_PATH})
    set(MAPA_CJSON_DIR "$ENV{IDF_PATH}/components/json/cJSON")
else()
    set(MAPA_CJSON_DIR "$ENV{HOME}/esp/esp-idf/components/json/cJSON")
endif()
set_source_files_properties("${MAPA_CJSON_DIR}/cJSON.c" PROPERTIES COMPILE_OPTIONS "-w")
juce_add_console_app(MapaFileSyncProbe)
juce_generate_juce_header(MapaFileSyncProbe)
target_sources(MapaFileSyncProbe PRIVATE file_sync_probe.cpp ../source/nodes/FirmwareBundle.cpp ../source/files/FileSyncJob.cpp ../source/files/HttpClient.cpp ../../protocol/mapa_fx.c ../../protocol/mapa_osc.c)
target_include_directories(MapaFileSyncProbe PRIVATE ../source ../../protocol)
target_compile_definitions(MapaFileSyncProbe PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
target_link_libraries(MapaFileSyncProbe PRIVATE juce::juce_core juce::juce_cryptography)

juce_add_console_app(MapaInteractionProbe)
juce_generate_juce_header(MapaInteractionProbe)
target_sources(MapaInteractionProbe PRIVATE interactions.cpp
    ../source/midi/MidiLearn.cpp ../source/nodes/NodeManager.cpp ../source/nodes/DocSync.cpp ../source/project/ProjectStore.cpp
    ../source/cues/CueList.cpp ../source/files/FileSyncService.cpp ../source/files/AudioConvert.cpp ../source/files/FileSyncJob.cpp
    ../source/files/HttpClient.cpp ../source/audio/PreviewEngine.cpp ../source/montage/Montage.cpp ../source/audio/PitchRender.cpp ../source/spatial/Spatial.cpp ../source/spatial/SpatialRender.cpp ../source/stream/StreamSender.cpp ../../firmware/node/main/stream_rx.c ../../firmware/node/main/voice.c ../../firmware/node/main/playback.c ../../firmware/node/main/score_json.c ${MAPA_CJSON_DIR}/cJSON.c
    ../../protocol/mapa_fx.c ../../protocol/mapa_osc.c ../../protocol/mapa_stream.c ../source/update/AppUpdater.cpp)
# MapaVersion.h (AppUpdater) : généré depuis app/VERSION, sans incrément
execute_process(COMMAND ${CMAKE_COMMAND} -DVERSION_FILE=${CMAKE_CURRENT_SOURCE_DIR}/../VERSION
    -DOUTPUT_HEADER=${CMAKE_CURRENT_BINARY_DIR}/generated/MapaVersion.h -DINCREMENT=OFF
    -P ${CMAKE_CURRENT_SOURCE_DIR}/../cmake/generate_version_header.cmake)
target_include_directories(MapaInteractionProbe PRIVATE ../source ../../protocol ../../firmware/node/main ${MAPA_CJSON_DIR} ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_definitions(MapaInteractionProbe PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(MapaInteractionProbe PRIVATE juce::juce_gui_basics juce::juce_audio_devices juce::juce_audio_formats juce::juce_cryptography)

# Rubber Band (GPL, compatible GPL v3+) : hauteur indépendante de la vitesse, rendue hors ligne (plan 0.3, Q5).
# Facultatif : liaison statique s'il est installé (brew install rubberband), sinon la fonction est désactivée.
find_path(MAPA_RUBBERBAND_INCLUDE rubberband/RubberBandStretcher.h HINTS /opt/homebrew/include /usr/local/include)
find_library(MAPA_RUBBERBAND_LIB NAMES librubberband.a HINTS /opt/homebrew/lib /usr/local/lib)
find_library(MAPA_SAMPLERATE_LIB NAMES libsamplerate.a HINTS /opt/homebrew/lib /usr/local/lib)
if(MAPA_RUBBERBAND_INCLUDE AND MAPA_RUBBERBAND_LIB AND MAPA_SAMPLERATE_LIB)
    set(MAPA_RUBBERBAND_FOUND ON)
    message(STATUS "Rubber Band : ${MAPA_RUBBERBAND_LIB}")
else()
    set(MAPA_RUBBERBAND_FOUND OFF)
    message(STATUS "Rubber Band absent : hauteur indépendante désactivée")
endif()
function(mapa_link_rubberband target)
    if(MAPA_RUBBERBAND_FOUND)
        target_compile_definitions(${target} PRIVATE MAPA_HAS_RUBBERBAND=1)
        target_include_directories(${target} PRIVATE ${MAPA_RUBBERBAND_INCLUDE})
        target_link_libraries(${target} PRIVATE ${MAPA_RUBBERBAND_LIB} ${MAPA_SAMPLERATE_LIB} "-framework Accelerate")
    else()
        target_compile_definitions(${target} PRIVATE MAPA_HAS_RUBBERBAND=0)
    endif()
endfunction()
mapa_link_rubberband(MapaInteractionProbe)
