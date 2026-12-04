/* Test shim: register writes go to the fake GPIO block of the tests
 * (test_support.c) instead of a memory address. */
#pragma once

#include <stdint.h>

void test_reg_write(uint32_t reg, uint32_t value);
#define REG_WRITE(reg, value) test_reg_write((reg), (value))
