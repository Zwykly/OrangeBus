# CMock mock of the GPIO driver (replaces esp_driver_gpio for the linux target).
set(original_dir "$ENV{IDF_PATH}/components/esp_driver_gpio")

idf_component_mock(INCLUDE_DIRS "${original_dir}/include" "${original_dir}/include/driver"
    REQUIRES freertos hal soc esp_hal_gpio esp_common esp_rom
    MOCK_HEADER_FILES "${original_dir}/include/driver/gpio.h")
