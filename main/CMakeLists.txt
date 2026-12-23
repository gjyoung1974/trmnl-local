idf_component_register(
    SRCS "main.c" "net.c" "epd.c" "term.c" "font.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_driver_spi esp_driver_gpio esp_timer
                  esp_wifi esp_netif esp_event esp_http_client nvs_flash
)
