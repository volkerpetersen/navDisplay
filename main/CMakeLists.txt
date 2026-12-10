idf_component_register(SRCS 
    "main.cpp" "page1.cpp"
    INCLUDE_DIRS "."
    REQUIRES app_bsp port_bsp ui_bsp user_app
    PRIV_REQUIRES
        esp_event
        esp_wifi
        esp_netif
        esp_timer
        nvs_flash
        lwip
)
