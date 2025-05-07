idf_component_register(SRCS "app_main.c" "energy.c" "lab_mqtt.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES esp_event esp_hw_support esp_netif esp_timer
                                     esp_wifi freertos log mqtt nvs_flash)
