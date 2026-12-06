# The firmware files being tested, built without any changes.
# shim/ provides the few ESP32 chip definitions that do not exist when
# building for a computer.
set(fw "${CMAKE_CURRENT_LIST_DIR}/../../../../main")

idf_component_register(
    SRCS
        "${fw}/ibus/ibus_driver.c"
        "${fw}/ibus/ibus_protocol.c"
        "${fw}/ibus/ibus_debug.c"
        "${fw}/ibus/ibus_sniff.c"
        "${fw}/ui/ui_scroll.c"
        "${fw}/ui/ui_mir.c"
        "${fw}/emulator/cdc.c"
        "${fw}/power/power_manager.c"
    INCLUDE_DIRS
        "${fw}" "${fw}/app" "${fw}/board" "${fw}/common" "${fw}/ibus" "${fw}/bt"
        "${fw}/audio" "${fw}/ui" "${fw}/emulator" "${fw}/comfort" "${fw}/cli" "${fw}/power"
    PRIV_INCLUDE_DIRS "shim"
    REQUIRES freertos esp_driver_uart esp_driver_gpio log esp_common)
