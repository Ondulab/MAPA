# Codec OSC et constantes partagés avec l'app maître : Workspace_MAPA/protocol/
set(MAPA_PROTOCOL_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../../protocol")
idf_component_register(
    SRCS "${MAPA_PROTOCOL_DIR}/mapa_osc.c" "${MAPA_PROTOCOL_DIR}/mapa_config.c" "${MAPA_PROTOCOL_DIR}/mapa_fx.c" "${MAPA_PROTOCOL_DIR}/mapa_stream.c"
    INCLUDE_DIRS "${MAPA_PROTOCOL_DIR}"
)
