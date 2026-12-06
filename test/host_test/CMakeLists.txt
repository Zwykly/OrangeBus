# OrangeBus automatic tests. They run the firmware code on a normal computer
# (not on the ESP32), with fake versions of the hardware, and check that it
# behaves correctly. Built with ESP-IDF for its "linux" target and the Unity
# (tests) and CMock (fake functions) tools.
# Build and run with test/host_test/run_tests.ps1 (inside Docker, image
# espressif/idf:v6.0).
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(COMPONENTS main)

# A fake FreeRTOS is used: the real one does not work on the linux target,
# and the fake one lets the tests move the clock forward instead of waiting
# in real time.
# components/ holds the fake serial port (UART) and pin (GPIO) drivers (ESP-IDF
# does not provide a fake UART) and the firmware files being tested.
list(APPEND EXTRA_COMPONENT_DIRS
    "$ENV{IDF_PATH}/tools/mocks/freertos/"
    "${CMAKE_CURRENT_LIST_DIR}/components")

project(orangebus_host_test)
