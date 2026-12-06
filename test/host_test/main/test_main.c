/* Starts the tests. (The fake FreeRTOS takes away the usual start-up code,
 * so the tests provide their own, as ESP-IDF's own tests do.) Options: -v
 * lists every test as it runs, -g <group> or -n <name> runs only some. */
#include "unity_fixture.h"

static void run_all_tests(void)
{
    RUN_TEST_GROUP(ibus_tx);
    RUN_TEST_GROUP(ibus_rx);
    RUN_TEST_GROUP(ui_scroll);
    RUN_TEST_GROUP(cdc);
    RUN_TEST_GROUP(ui_mir);
    RUN_TEST_GROUP(power);
}

int main(int argc, const char **argv)
{
    return UnityMain(argc, argv, run_all_tests);
}
