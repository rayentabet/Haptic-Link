idf_component_register(SRCS "main.c" "motor.c" "button.c" "morse.c" "decoder.c"
                    INCLUDE_DIRS "."
                    EMBED_TXTFILES "index.html"
                    REQUIRES esp_wifi esp_event esp_netif nvs_flash esp_http_server
                             esp_driver_gpio esp_driver_ledc esp_timer)
