/* Test helpers: the fake FreeRTOS, serial port and pins are given simple
 * behaviour - a clock the tests move forward by hand, a serial port that
 * records what is sent, and a set of pins. The firmware runs unchanged and
 * every test gives the same result every time. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"

#define TEST_TX_MAX_FRAMES 64
#define TEST_TX_MAX_LEN 64

/* Call at the start and end of every test (TEST_SETUP / TEST_TEAR_DOWN). */
void test_support_setup(void);
void test_support_teardown(void);

/* The fake clock, in milliseconds. The firmware sees it in 10 ms steps, as
 * on the real board. */
void test_set_ms(uint32_t ms);
void test_advance_ms(uint32_t ms);
uint32_t test_ms(void);

/* Bytes the firmware will receive from the serial port. */
void test_uart_feed(const uint8_t *bytes, size_t len);
/* When on, everything the firmware sends is also received back, as on the
 * real bus (where the line driver echoes our own messages). */
void test_uart_set_loopback(bool on);

/* What the firmware sent: one entry per message. */
int test_tx_count(void);
const uint8_t *test_tx_frame(int index, uint8_t *len);
void test_tx_clear(void);

/* The level last set on a pin (-1 = never set). */
int test_gpio_level(int pin);
bool test_gpio_is_output(int pin);

/* Settings the firmware reads (instead of flash); unknown ones read 0. */
void test_config_set(const char *key, uint8_t value);

/* Checks that sent message number `index` is exactly `expected`. */
void test_assert_tx(int index, const uint8_t *expected, uint8_t len, int line);
/* The same, but the check byte at the end is worked out automatically. */
void test_assert_tx_crc(int index, const uint8_t *body, uint8_t len, int line);

#define ASSERT_TX(index, ...) do { \
        const uint8_t e_[] = { __VA_ARGS__ }; \
        test_assert_tx((index), e_, sizeof(e_), __LINE__); \
    } while (0)

#define ASSERT_FRAME(index, ...) do { \
        const uint8_t e_[] = { __VA_ARGS__ }; \
        test_assert_tx_crc((index), e_, sizeof(e_), __LINE__); \
    } while (0)
