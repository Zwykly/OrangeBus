/* Minimal test harness: CHECK* macros stop the current test on failure. */
#ifndef OB_TEST_H
#define OB_TEST_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "fake_idf.h"

void test_fail(const char *file, int line, const char *msg);
void test_fail_eq(const char *file, int line, const char *expr, long expected, long actual);
void test_fail_mem(const char *file, int line, const char *expr,
                   const uint8_t *expected, uint8_t expectedLen,
                   const uint8_t *actual, uint8_t actualLen);
void test_run(const char *name, void (*fn)(void));

#define CHECK(cond) do { \
        if (!(cond)) { test_fail(__FILE__, __LINE__, #cond); return; } \
    } while (0)

#define CHECK_EQ(expected, actual) do { \
        long e_ = (long)(expected), a_ = (long)(actual); \
        if (e_ != a_) { test_fail_eq(__FILE__, __LINE__, #actual, e_, a_); return; } \
    } while (0)

#define CHECK_STR(expected, actual) do { \
        const char *e_ = (expected), *a_ = (actual); \
        if (strcmp(e_, a_) != 0) { \
            char m_[256]; \
            snprintf(m_, sizeof(m_), "%s: expected \"%s\", got \"%s\"", #actual, e_, a_); \
            test_fail(__FILE__, __LINE__, m_); return; \
        } \
    } while (0)

/* Compares captured TX frame `index` with the expected bytes. */
#define CHECK_TX(index, ...) do { \
        const uint8_t e_[] = { __VA_ARGS__ }; \
        uint8_t l_ = 0; \
        const uint8_t *a_ = fake_tx_frame((index), &l_); \
        if (!a_ || l_ != sizeof(e_) || memcmp(e_, a_, l_) != 0) { \
            test_fail_mem(__FILE__, __LINE__, "TX frame " #index, e_, sizeof(e_), a_, l_); return; \
        } \
    } while (0)

/* Like CHECK_TX, but the expected bytes leave out the checksum: it is
 * computed here (XOR of all bytes) and must match the frame's last byte. */
#define CHECK_FRAME(index, ...) do { \
        const uint8_t b_[] = { __VA_ARGS__ }; \
        uint8_t e_[sizeof(b_) + 1]; \
        uint8_t x_ = 0; \
        for (size_t i_ = 0; i_ < sizeof(b_); i_++) { e_[i_] = b_[i_]; x_ ^= b_[i_]; } \
        e_[sizeof(b_)] = x_; \
        uint8_t l_ = 0; \
        const uint8_t *a_ = fake_tx_frame((index), &l_); \
        if (!a_ || l_ != sizeof(e_) || memcmp(e_, a_, l_) != 0) { \
            test_fail_mem(__FILE__, __LINE__, "TX frame " #index, e_, sizeof(e_), a_, l_); return; \
        } \
    } while (0)

#define RUN(fn) test_run(#fn, fn)

#endif
