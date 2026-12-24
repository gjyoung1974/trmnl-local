idf_component_register(
    SRCS "main.c" "net.c" "epd.c" "term.c" "font.c" "weather.c" "wspr.c" "github.c" "muf.c" "space.c" "hn.c" "sky.c" "sat.c" "orbit.c" "aurora.c" "xkcd.c" "png.c" "httpdate.c" "jscan.c" "map.c" "mapdata.c" "gfx.c" "assets.c" "settings.c" "menu.c" "console.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_driver_spi esp_driver_gpio esp_driver_usb_serial_jtag esp_timer
                  esp_wifi esp_netif esp_event esp_http_client nvs_flash json mbedtls
)
