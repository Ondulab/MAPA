cmake_minimum_required(VERSION 3.22)
project(MapaFileTests VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
if(NOT MAPA_JUCE_DIR)
    message(FATAL_ERROR "Pass -DMAPA_JUCE_DIR=<existing JUCE source directory>")
endif()
add_subdirectory("${MAPA_JUCE_DIR}" juce)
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
    ../source/files/HttpClient.cpp ../source/audio/PreviewEngine.cpp ../source/montage/Montage.cpp ../../firmware/node/main/voice.c ../../firmware/node/main/playback.c
    ../../protocol/mapa_fx.c ../../protocol/mapa_osc.c)
target_include_directories(MapaInteractionProbe PRIVATE ../source ../../protocol ../../firmware/node/main)
target_compile_definitions(MapaInteractionProbe PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(MapaInteractionProbe PRIVATE juce::juce_gui_basics juce::juce_audio_devices juce::juce_audio_formats juce::juce_cryptography)
