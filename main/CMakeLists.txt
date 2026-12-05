# The display module needs the esp-idf-lib/sh1106 component, declared in
# main/idf_component.yml. It is a registry dependency, not a vendored copy: the
# library needs no modification for this chip (PLAN.md Q9).
if(CONFIG_CSI_TX_DISPLAY_ENABLE)
    idf_component_register(
        SRCS
            "main.c"
            "tx_board.c"
            "wifi_ap.c"
            "tx_gen.c"
            "tx_frame.c"
            "tx_stats.c"
            "i2c_scan.c"
            "display.c"
            "display_font5x7.c"
        INCLUDE_DIRS "."
        PRIV_REQUIRES esp_wifi esp_netif esp_event esp_timer nvs_flash lwip esp_driver_i2c esp_lcd
    )
else()
    idf_component_register(
        SRCS
            "main.c"
            "tx_board.c"
            "wifi_ap.c"
            "tx_gen.c"
            "tx_frame.c"
            "tx_stats.c"
            "i2c_scan.c"
        INCLUDE_DIRS "."
        PRIV_REQUIRES esp_wifi esp_netif esp_event esp_timer nvs_flash lwip esp_driver_i2c
    )
endif()
