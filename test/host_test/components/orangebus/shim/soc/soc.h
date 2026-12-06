/* For the tests only: when the firmware switches a pin directly, the change
 * goes to the tests' fake pins (test_support.c) instead of the chip. */
#pragma once

#include <stdint.h>

void test_reg_write(uint32_t reg, uint32_t value);
#define REG_WRITE(reg, value) test_reg_write((reg), (value))
