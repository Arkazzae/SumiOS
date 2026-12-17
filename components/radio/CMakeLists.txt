idf_component_register(
    SRCS "src/bluetooth.c" "src/download.c" "src/machine.c" "src/wifi.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES bt esp_event esp_http_client esp_netif esp_timer esp_wifi heap mbedtls nvs_flash)
