idf_component_register(
    SRCS
        "main.c"
        "audio_engine.c"
        "clock_sync.c"
        "codec.c"
        "http_server.c"
        "net.c"
        "node_config.c"
        "sdcard.c"
        "ui.c"
        "wav.c"
    INCLUDE_DIRS "."
    REQUIRES
        mapa_protocol
        esp_driver_i2s esp_driver_i2c esp_driver_gpio esp_driver_sdmmc sdmmc fatfs
        esp_wifi esp_netif esp_event esp_timer esp_psram esp_http_server app_update
        nvs_flash spi_flash esp_app_format lwip
)
