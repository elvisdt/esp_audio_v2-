idf_component_register(SRCS "main.c" "tts_player.c"
                    INCLUDE_DIRS "."
                    REQUIRES esp_driver_gpio esp_driver_i2s heap)
