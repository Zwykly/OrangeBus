/* MIR (Business Nav) display: when we may write, replacing the radio's own
 * CD text, handing the screen to the navigation, blanking on ignition off. */
#include "test.h"

#include "ibus.h"
#include "ui_mir.h"
#include "ui_scroll.h"

typedef struct {
    ibus_t *ibus;
    ui_mir_t *ui;
} rig_t;

static rig_t new_rig(void)
{
    rig_t r;
    r.ibus = ibus_create(NULL);
    ibus_init(r.ibus);
    fake_set_ms(1000);
    r.ui = ui_mir_create(r.ibus, NULL);
    ui_mir_init(r.ui);
    ui_mir_set_active(r.ui, true);
    ui_mir_on_ignition(r.ui, true);
    return r;
}

static void free_rig(rig_t *r)
{
    ui_mir_destroy(r->ui);
    ibus_destroy(r->ibus);
}

static void run_ms(rig_t *r, uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 100) {
        fake_advance_ms(100);
        ui_mir_tick(r->ui);
    }
}

/* Expected RAD -> GT 0x23 title frame with layout 40 30 and `text`. */
static int title_is(int index, const char *text, int line)
{
    uint8_t e[64];
    uint8_t n = 0;
    size_t len = strlen(text);
    e[n++] = 0x68;
    e[n++] = (uint8_t)(len + 5);
    e[n++] = 0x3B;
    e[n++] = 0x23;
    e[n++] = 0x40;
    e[n++] = 0x30;
    memcpy(e + n, text, len);
    n += (uint8_t)len;
    e[n] = ibus_crc(e, n);
    n++;
    uint8_t actualLen = 0;
    const uint8_t *a = fake_tx_frame(index, &actualLen);
    if (!a || actualLen != n || memcmp(a, e, n) != 0) {
        test_fail_mem(__FILE__, line, "MIR title frame", e, n, a, actualLen);
        return 0;
    }
    return 1;
}

#define CHECK_TITLE(index, text) do { if (!title_is((index), (text), __LINE__)) return; } while (0)

static void silent_until_radio_is_on_cd(void)
{
    rig_t r = new_rig();
    ui_mir_show_title(r.ui, "Song");
    run_ms(&r, 15000);
    CHECK_EQ(0, fake_tx_count());
    /* The radio switches to CD: our text replaces its "CD 7-.." at once. */
    ui_mir_on_cdc_start(r.ui);
    CHECK_EQ(1, fake_tx_count());
    CHECK_TITLE(0, "Song");
    free_rig(&r);
}

static void default_text_before_metadata(void)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    CHECK_TITLE(0, "Bluetooth");
    free_rig(&r);
}

static void long_title_scrolls(void)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    fake_tx_clear();
    ui_mir_show_title(r.ui, "Artist - Song");
    CHECK_EQ(1, fake_tx_count());
    CHECK_TITLE(0, "Artist - So");
    run_ms(&r, UI_SCROLL_START_HOLD_MS);
    CHECK_EQ(2, fake_tx_count());
    CHECK_TITLE(1, "rtist - Son");
    run_ms(&r, UI_SCROLL_STEP_MS + 100);
    CHECK_EQ(3, fake_tx_count());
    CHECK_TITLE(2, "tist - Song");
    free_rig(&r);
}

static void radio_text_is_overwritten_at_once(void)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    ui_mir_show_title(r.ui, "Artist - Song");
    run_ms(&r, UI_SCROLL_START_HOLD_MS);
    fake_tx_clear();
    ui_mir_on_radio_text(r.ui);
    CHECK_EQ(1, fake_tx_count());
    CHECK_TITLE(0, "rtist - Son");
    free_rig(&r);
}

static void navigation_owns_the_screen(void)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    fake_tx_clear();
    ui_mir_on_screen_mode(r.ui, true);
    ui_mir_show_title(r.ui, "Hidden");
    ui_mir_on_radio_text(r.ui);
    run_ms(&r, 15000);
    CHECK_EQ(0, fake_tx_count());
    /* Screen back to the radio: the current text goes out again. */
    ui_mir_on_screen_mode(r.ui, false);
    CHECK_EQ(1, fake_tx_count());
    CHECK_TITLE(0, "Hidden");
    free_rig(&r);
}

static void ignition_off_blanks_once(void)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    fake_tx_clear();
    ui_mir_on_ignition(r.ui, false);
    CHECK_EQ(1, fake_tx_count());
    CHECK_TITLE(0, "");
    run_ms(&r, 15000);
    CHECK_EQ(1, fake_tx_count());
    /* Ignition back on: wait for the radio to select CD again. */
    ui_mir_on_ignition(r.ui, true);
    run_ms(&r, 15000);
    CHECK_EQ(1, fake_tx_count());
    ui_mir_on_cdc_start(r.ui);
    CHECK_EQ(2, fake_tx_count());
    CHECK_TITLE(1, "Bluetooth");
    free_rig(&r);
}

static void cd_stop_hands_screen_back_to_radio(void)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    ui_mir_on_cdc_stop(r.ui);
    fake_tx_clear();
    ui_mir_show_title(r.ui, "Next song");
    run_ms(&r, 15000);
    CHECK_EQ(0, fake_tx_count());
    free_rig(&r);
}

static void short_text_refreshed_every_10s(void)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    run_ms(&r, 9900);
    CHECK_EQ(1, fake_tx_count());
    run_ms(&r, 200);
    CHECK_EQ(2, fake_tx_count());
    CHECK_TITLE(1, "Bluetooth");
    free_rig(&r);
}

static void deactivating_clears_display(void)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    fake_tx_clear();
    ui_mir_set_active(r.ui, false);
    CHECK_EQ(1, fake_tx_count());
    CHECK_TITLE(0, "");
    run_ms(&r, 15000);
    CHECK_EQ(1, fake_tx_count());
    free_rig(&r);
}

void suite_ui_mir(void)
{
    RUN(silent_until_radio_is_on_cd);
    RUN(default_text_before_metadata);
    RUN(long_title_scrolls);
    RUN(radio_text_is_overwritten_at_once);
    RUN(navigation_owns_the_screen);
    RUN(ignition_off_blanks_once);
    RUN(cd_stop_hands_screen_back_to_radio);
    RUN(short_text_refreshed_every_10s);
    RUN(deactivating_clears_display);
}
