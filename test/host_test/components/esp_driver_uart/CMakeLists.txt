# CMock mock of the UART driver (replaces esp_driver_uart for the linux target).
# IDF's own uart.h needs ESP32 SoC capabilities, so the mock is generated from
# a linux stand-in with the same declarations (include/driver/uart.h). The
# test support code stubs it with a UART that records TX and plays back bytes
# fed by the tests.
idf_component_mock(INCLUDE_DIRS "include" "include/driver"
    REQUIRES freertos esp_common
    MOCK_HEADER_FILES "${CMAKE_CURRENT_LIST_DIR}/include/driver/uart.h")
