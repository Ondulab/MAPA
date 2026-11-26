# Copie le firmware des oiseaux dans le bundle : flasher_args.json et les seules images qu'il référence
# (flash_files), à leurs chemins relatifs. Appelé en POST_BUILD par app/CMakeLists.txt (MAPA_FIRMWARE_DIR).
#   -DSRC=<dossier build ESP-IDF>  -DDST=<MAPA Master.app/Contents/Resources/firmware>

file(READ "${SRC}/flasher_args.json" ARGS_JSON)
string(JSON CHIP GET "${ARGS_JSON}" extra_esptool_args chip)
if(NOT CHIP STREQUAL "esp32")
    message(FATAL_ERROR "flasher_args.json vise ${CHIP}, pas esp32")
endif()
file(REMOVE_RECURSE "${DST}")
file(MAKE_DIRECTORY "${DST}")
file(COPY "${SRC}/flasher_args.json" DESTINATION "${DST}")
string(JSON COUNT LENGTH "${ARGS_JSON}" flash_files)
math(EXPR LAST "${COUNT} - 1")
foreach(I RANGE ${LAST})
    string(JSON OFFSET MEMBER "${ARGS_JSON}" flash_files ${I})
    string(JSON REL GET "${ARGS_JSON}" flash_files "${OFFSET}")
    if(NOT EXISTS "${SRC}/${REL}")
        message(FATAL_ERROR "Image ${REL} (${OFFSET}) absente de ${SRC}")
    endif()
    get_filename_component(SUB "${REL}" DIRECTORY)
    file(COPY "${SRC}/${REL}" DESTINATION "${DST}/${SUB}")
    message(STATUS "Firmware : ${OFFSET} ${REL}")
endforeach()
