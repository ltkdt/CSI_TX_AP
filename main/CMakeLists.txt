idf_component_register(
    SRCS
        "main.c"
        "tx_board.c"
        "wifi_ap.c"
        "tx_gen.c"
        "tx_frame.c"
        "tx_stats.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_wifi esp_netif esp_event esp_timer nvs_flash lwip
)
