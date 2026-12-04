#ifndef FAKE_SOC_H
#define FAKE_SOC_H

#include <stdint.h>

/* Register writes go to the fake GPIO block (fake_idf.c). */
void fake_reg_write(uint32_t reg, uint32_t value);
#define REG_WRITE(reg, value) fake_reg_write((reg), (value))

#endif
