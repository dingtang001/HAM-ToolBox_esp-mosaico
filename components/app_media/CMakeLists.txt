idf_component_register(
    SRCS "app_media.c"
    INCLUDE_DIRS "include"
    REQUIRES app_core cjson
    PRIV_REQUIRES app_config esp-mosaico-bsp mosaico_nand_storage esp_wifi esp_netif esp_event
        esp_http_client esp-tls mbedtls esp_audio_simple_player esp_codec_dev esp_websocket_client
        nvs_flash driver esp_driver_uart esp_timer freertos log lwip)
