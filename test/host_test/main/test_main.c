/* Unity runner. The FreeRTOS mock replaces the linux target's main(), so the
 * tests provide it (as in IDF's own host tests). Arguments follow Unity
 * fixture: -v lists every test, -g <group> / -n <name> filter. */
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
