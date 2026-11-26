cmake_minimum_required(VERSION 3.22)

# ---------------------------------------------------------------------------
# MAPA Master — application maître (JUCE, CMake). Même socle que Sp3ctra_VST.
# Version x.y.z dans app/VERSION ; le patch z s'incrémente à chaque build
# (en-tête généré MapaVersion.h), comme Sp3ctra.
# ---------------------------------------------------------------------------
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" MAPA_BASE_VERSION)
string(STRIP "${MAPA_BASE_VERSION}" MAPA_BASE_VERSION)

# macOS 12 minimum : à fixer AVANT project(), qui crée sinon l'entrée de cache vide (binaire limité au macOS
# de la machine de build, constaté : minos 27.2). FORCE répare aussi les dossiers build déjà configurés.
if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "macOS minimum" FORCE)
endif()

project(MapaMaster VERSION ${MAPA_BASE_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(APPLE)
    # ar+ranlib sans avertissements « no symbols » (modules JUCE vides), cf. Sp3ctra.
    set(CMAKE_C_ARCHIVE_CREATE   "<CMAKE_AR> qc <TARGET> <LINK_FLAGS> <OBJECTS>")
    set(CMAKE_C_ARCHIVE_FINISH   "<CMAKE_RANLIB> -no_warning_for_no_symbols -c <TARGET>")
    set(CMAKE_CXX_ARCHIVE_CREATE "<CMAKE_AR> qc <TARGET> <LINK_FLAGS> <OBJECTS>")
    set(CMAKE_CXX_ARCHIVE_FINISH "<CMAKE_RANLIB> -no_warning_for_no_symbols -c <TARGET>")
endif()

# JUCE : même version que Sp3ctra_VST. scripts/build_app.sh passe
# -DFETCHCONTENT_SOURCE_DIR_JUCE=<juce-src de Sp3ctra> s'il existe, pour éviter
# un nouveau téléchargement.
include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        9.0.1
)
FetchContent_MakeAvailable(JUCE)

option(MAPA_INCREMENT_VERSION "Increment patch version on build" ON)

juce_add_gui_app(MapaMaster
    PRODUCT_NAME "MAPA Master"
    COMPANY_NAME "Ondulab"
    BUNDLE_ID "com.ondulab.mapa.master"
    VERSION ${MAPA_BASE_VERSION}
    # Icône « Ondes » : générée par tools/make_icon.py (variante B), puis
    # rsvg-convert -w 1024 mapa_icon_B.svg -o mapa_icon_1024.png
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/resources/icon/mapa_icon_1024.png"
    # Diffusion en direct (plan 0.3, lot 5, voie C) : entrée audio du Mac.
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "MAPA Master diffuse en direct une entrée audio du Mac vers les oiseaux."
    # macOS 15+ : permission « Réseau local » (UDP/OSC vers les nœuds, mDNS).
    PLIST_TO_MERGE [[
<plist><dict>
  <key>NSLocalNetworkUsageDescription</key>
  <string>MAPA Master pilote les nœuds audio sur le réseau local (OSC/UDP, HTTP).</string>
  <key>NSBonjourServices</key>
  <array><string>_mapa._udp</string></array>
</dict></plist>
]]
)

juce_generate_juce_header(MapaMaster)

set(MAPA_PROTOCOL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../protocol")
# moteur de lecture de l'oiseau (C portable), compilé aussi dans l'app pour la pré-écoute
set(MAPA_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../firmware/node/main")
# cJSON (MIT) d'ESP-IDF : la pré-écoute lit les lecteurs avec le même code que l'oiseau (score_json.c)
# Sans ESP-IDF (CI, première compilation) : la même version que celle d'ESP-IDF 5.5.6 est téléchargée.
if(NOT MAPA_CJSON_DIR)
    if(DEFINED ENV{IDF_PATH})
        set(MAPA_CJSON_DIR "$ENV{IDF_PATH}/components/json/cJSON")
    else()
        set(MAPA_CJSON_DIR "$ENV{HOME}/esp/esp-idf/components/json/cJSON")
    endif()
endif()
if(NOT EXISTS "${MAPA_CJSON_DIR}/cJSON.c")
    message(STATUS "cJSON absent de ${MAPA_CJSON_DIR} : téléchargement de cJSON 1.7.19 (version d'ESP-IDF 5.5.6)")
    FetchContent_Declare(cjson
        GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
        GIT_TAG        v1.7.19
        SOURCE_SUBDIR  _aucun) # sources seulement : pas de add_subdirectory
    FetchContent_MakeAvailable(cjson)
    set(MAPA_CJSON_DIR "${cjson_SOURCE_DIR}")
endif()
set_source_files_properties("${MAPA_CJSON_DIR}/cJSON.c" PROPERTIES COMPILE_OPTIONS "-w")

target_sources(MapaMaster PRIVATE
    source/Main.cpp
    source/MainComponent.cpp
    source/nodes/NodeManager.cpp
    source/nodes/DocSync.cpp
    source/nodes/SerialWifi.cpp
    source/nodes/SerialFlasher.cpp
    source/nodes/FirmwareBundle.cpp
    source/midi/MidiLearn.cpp
    source/project/ProjectStore.cpp
    source/files/HttpClient.cpp
    source/files/FileSyncService.cpp
    source/files/FileSyncJob.cpp
    source/files/AudioConvert.cpp
    source/ui/PlayersView.cpp
    source/audio/PreviewEngine.cpp
    source/montage/Montage.cpp
    source/audio/PitchRender.cpp
    source/spatial/Spatial.cpp
    source/spatial/SpatialRender.cpp
    source/stream/StreamSender.cpp
    source/ui/MontageView.cpp
    ${MAPA_ENGINE_DIR}/voice.c
    ${MAPA_ENGINE_DIR}/playback.c
    ${MAPA_ENGINE_DIR}/score_json.c
    ${MAPA_CJSON_DIR}/cJSON.c
    source/ui/CuesView.cpp
    source/cues/CueList.cpp
    source/ui/HeaderBar.cpp
    source/ui/PlanView.cpp
    source/ui/MixerView.cpp
    source/ui/EffectsPanel.cpp
    source/ui/FxGraphs.cpp
    source/ui/NodesView.cpp
    source/ui/UsbPanel.cpp
    source/update/AppUpdater.cpp
    ${MAPA_PROTOCOL_DIR}/mapa_osc.c
    ${MAPA_PROTOCOL_DIR}/mapa_config.c
    ${MAPA_PROTOCOL_DIR}/mapa_fx.c
    ${MAPA_PROTOCOL_DIR}/mapa_stream.c
)

# ---------------------------------------------------------------------------
# Version auto-incrémentée (repris de Sp3ctra_VST)
# ---------------------------------------------------------------------------
set(MAPA_VERSION_HEADER_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(MAPA_VERSION_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/generate_version_header.cmake")
execute_process(COMMAND ${CMAKE_COMMAND}
    -DVERSION_FILE=${CMAKE_CURRENT_SOURCE_DIR}/VERSION
    -DOUTPUT_HEADER=${MAPA_VERSION_HEADER_DIR}/MapaVersion.h
    -DINCREMENT=OFF
    -P ${MAPA_VERSION_SCRIPT})
add_custom_target(MapaVersionHeader
    COMMAND ${CMAKE_COMMAND}
        -DVERSION_FILE=${CMAKE_CURRENT_SOURCE_DIR}/VERSION
        -DOUTPUT_HEADER=${MAPA_VERSION_HEADER_DIR}/MapaVersion.h
        -DINCREMENT=${MAPA_INCREMENT_VERSION}
        -P ${MAPA_VERSION_SCRIPT}
    COMMENT "Bumping MAPA patch version"
    VERBATIM)
add_dependencies(MapaMaster MapaVersionHeader)

target_include_directories(MapaMaster PRIVATE
    ${MAPA_VERSION_HEADER_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/source
    ${MAPA_PROTOCOL_DIR}
    ${MAPA_ENGINE_DIR}
    ${MAPA_CJSON_DIR}
)

target_compile_definitions(MapaMaster PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:MapaMaster,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:MapaMaster,JUCE_VERSION>"
)

target_link_libraries(MapaMaster
    PRIVATE
        juce::juce_cryptography
        juce::juce_gui_extra
        juce::juce_audio_utils
        juce::juce_audio_devices
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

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
mapa_link_rubberband(MapaMaster)

# ---------------------------------------------------------------------------
# Firmware des oiseaux intégré (diffusion publique) : -DMAPA_FIRMWARE_DIR=<dossier build ESP-IDF ou copie>
# contenant flasher_args.json et ses images. Copié dans « MAPA Master.app/Contents/Resources/firmware »,
# où UsbPanel (carte vierge) et l'onglet Oiseaux (mise à jour Wi-Fi) le trouvent (FirmwareBundle::embeddedDir).
# Le bundle doit être re-signé après cette copie (CI : codesign ad hoc ; build_app.sh : « Sp3ctra Dev »).
# ---------------------------------------------------------------------------
set(MAPA_FIRMWARE_DIR "" CACHE PATH "Dossier build du firmware à intégrer dans l'app (vide : aucun)")
if(MAPA_FIRMWARE_DIR)
    if(NOT EXISTS "${MAPA_FIRMWARE_DIR}/flasher_args.json")
        message(FATAL_ERROR "MAPA_FIRMWARE_DIR=${MAPA_FIRMWARE_DIR} ne contient pas flasher_args.json")
    endif()
    message(STATUS "Firmware intégré depuis ${MAPA_FIRMWARE_DIR}")
    add_custom_command(TARGET MapaMaster POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            -DSRC=${MAPA_FIRMWARE_DIR}
            -DDST=$<TARGET_BUNDLE_CONTENT_DIR:MapaMaster>/Resources/firmware
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_firmware.cmake
        COMMENT "Intégration du firmware des oiseaux"
        VERBATIM)
endif()
