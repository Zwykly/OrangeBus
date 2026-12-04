/* Host test runner: links the real firmware sources against fakes/. */
#include <stdio.h>
#include <stdlib.h>

#include "test.h"

void suite_ibus_tx(void);
void suite_ibus_rx(void);
void suite_ui_scroll(void);
void suite_cdc(void);
void suite_ui_mir(void);
void suite_power(void);

static int s_run;
static int s_failed;
static int s_currentFailed;
static const char *s_current;

static void fail_header(const char *file, int line)
{
    if (!s_currentFailed) s_failed++;
    s_currentFailed = 1;
    printf("FAIL %s\n  %s:%d: ", s_current, file, line);
}

void test_fail(const char *file, int line, const char *msg)
{
    fail_header(file, line);
    printf("%s\n", msg);
}

void test_fail_eq(const char *file, int line, const char *expr, long expected, long actual)
{
    fail_header(file, line);
    printf("%s: expected %ld (0x%lX), got %ld (0x%lX)\n", expr, expected,
           (unsigned long)expected, actual, (unsigned long)actual);
}

static void print_hex(const uint8_t *b, uint8_t len)
{
    if (!b) {
        printf("(none)");
        return;
    }
    for (uint8_t i = 0; i < len; i++) printf("%02X ", b[i]);
}

void test_fail_mem(const char *file, int line, const char *expr,
                   const uint8_t *expected, uint8_t expectedLen,
                   const uint8_t *actual, uint8_t actualLen)
{
    fail_header(file, line);
    printf("%s\n    expected: ", expr);
    print_hex(expected, expectedLen);
    printf("\n    actual:   ");
    print_hex(actual, actualLen);
    printf("\n");
}

void test_run(const char *name, void (*fn)(void))
{
    s_current = name;
    s_currentFailed = 0;
    s_run++;
    fake_reset();
    fn();
    if (!s_currentFailed && getenv("OB_TEST_VERBOSE")) printf("ok   %s\n", name);
}

int main(void)
{
    suite_ibus_tx();
    suite_ibus_rx();
    suite_ui_scroll();
    suite_cdc();
    suite_ui_mir();
    suite_power();
    printf("%d tests, %d failed\n", s_run, s_failed);
    return s_failed ? 1 : 0;
}
