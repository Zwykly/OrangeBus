idf_component_register(
    SRCS
        "test_main.c"
        "test_support.c"
        "test_ibus_tx.c"
        "test_ibus_rx.c"
        "test_ui_scroll.c"
        "test_cdc.c"
        "test_ui_mir.c"
        "test_power.c"
    INCLUDE_DIRS "."
    PRIV_INCLUDE_DIRS "../components/orangebus/shim"
    PRIV_REQUIRES unity cmock orangebus freertos esp_driver_uart esp_driver_gpio
    WHOLE_ARCHIVE)
