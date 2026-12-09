idf_component_register(
    SRCS "app_main.c"
         "presence.c"
         "credential.c"
         "mqtt_task.c"
         "ws_task.c"
         "led_mgr.c"
         "mcuboot_util.c"
         "mcuboot_startup.c"
    INCLUDE_DIRS "."
    REQUIRES driver
             esp_wifi
             esp_event
             nvs_flash
             esp_netif
             mqtt
             esp_websocket_client
             esp_http_client
             json
             lwip
             bootloader_support
             app_update
)

target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-u mcuboot_entry_point"
    "-u mcuboot_flash_meta"
)
