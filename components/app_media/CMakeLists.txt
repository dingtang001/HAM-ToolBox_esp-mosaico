configure_file("${CMAKE_CURRENT_LIST_DIR}/web/index.html"
    "${CMAKE_CURRENT_BINARY_DIR}/web.html" COPYONLY)

idf_component_register(
    SRCS "app_media.c"
    INCLUDE_DIRS "include"
    REQUIRES app_core cjson
    PRIV_REQUIRES app_config esp-mosaico-bsp mosaico_nand_storage mosaico_module_camera mosaico_module_interact esp_wifi esp_netif esp_event
        esp_http_client esp_http_server esp-tls mbedtls esp_audio_simple_player esp_codec_dev esp_websocket_client
        nvs_flash driver esp_adc esp_driver_gpio esp_driver_i2c esp_driver_uart esp_timer freertos log lwip
    EMBED_TXTFILES "${CMAKE_CURRENT_BINARY_DIR}/web.html")
