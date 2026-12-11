idf_component_register(
    SRCS
        "app_main.c"
        "dongle_transport.c"
        "ble_peer.c"
        "ble_dongle.c"
        "cli_cmds.c"
    INCLUDE_DIRS "."
    REQUIRES
        bt
        nvs_flash
        driver
        esp_driver_usb_serial_jtag
        esp_driver_uart
        esp_timer
)
