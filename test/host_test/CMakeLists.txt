# OrangeBus unit tests: ESP-IDF linux target, Unity + CMock.
# Build and run with test/host_test/run_tests.ps1 (Docker, espressif/idf:v6.0).
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(COMPONENTS main)

# Only the mocked FreeRTOS works on the linux target; it also lets the tests
# drive the clock (xTaskGetTickCount) instead of waiting in real time.
# components/ holds CMock mocks of the UART and GPIO drivers (IDF has none
# for the UART) and the firmware sources under test.
list(APPEND EXTRA_COMPONENT_DIRS
    "$ENV{IDF_PATH}/tools/mocks/freertos/"
    "${CMAKE_CURRENT_LIST_DIR}/components")

project(orangebus_host_test)
