idf_component_register(
    SRCS
        "main.c"
        "audio_engine.c"
        "audio_fx.c"
        "clock_sync.c"
        "codec.c"
        "console.c"
        "config_file.c"
        "http_server.c"
        "file_integrity.c"
        "net.c"
        "node_config.c"
        "playback.c"
        "score_json.c"
        "score_store.c"
        "sdcard.c"
        "stream_rx.c"
        "ui.c"
        "voice.c"
        "wav.c"
    INCLUDE_DIRS "."
    REQUIRES
        mapa_protocol
        esp_driver_i2s esp_driver_i2c esp_driver_gpio esp_driver_sdmmc esp_driver_uart sdmmc fatfs
        esp_wifi esp_netif esp_event esp_timer esp_psram esp_http_server app_update
        mbedtls nvs_flash spi_flash esp_app_format lwip json
)
