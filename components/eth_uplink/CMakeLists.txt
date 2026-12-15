idf_component_register(SRCS "eth_uplink.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_eth esp_netif esp_event driver esp_hw_support nvs_flash)
