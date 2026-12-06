/*
 * Test commands for the debug app on a phone.
 *
 * Each command arrives as a text line starting with "DEBUG:". Some commands
 * only report state, some send real messages onto the car's I-BUS, and some
 * pretend a car message arrived (without sending anything) so features can
 * be tested on the bench without a car.
 */

#include "app_debug.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_output.h"
#include "avrcp_controller.h"
#include "a2dp_sink.h"
#include "hfp_client.h"
#include "eq_processor.h"
#include "spp_server.h"
#include "ibus.h"
#include "ibus_config.h"
#include "cdc.h"
#include "tel.h"
#include "ui_cd53.h"
#include "ui_mir.h"
#include "ui_mid.h"
#include "ui_bmbt.h"
#include "comfort.h"
#include "power_manager.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_avrc_api.h"
#include "freertos/task.h"

#define TAG "DEBUG"
#define DEBUG_LINE_MAX 128   /* longest command accepted, in characters */
#define DEBUG_QUEUE_LEN 4    /* how many commands can wait to be run */

/* One command waiting to be run. */
typedef struct {
    char line[DEBUG_LINE_MAX];
} debug_line_t;

/* ---------- helpers ---------- */

/* Sends one line of text back to the debug app (works like printf). */
static void reply(ibus_ctx_t *ic, const char *fmt, ...)
{
    char buf[256];
    va_list args;
    va_start(args, fmt);
    int len = vsnprintf(buf, sizeof(buf) - 2, fmt, args);
    va_end(args);
    if (len < 0) return;
    if (len > (int)sizeof(buf) - 3) len = sizeof(buf) - 3;
    buf[len++] = '\r';
    buf[len++] = '\n';
    buf[len] = '\0';
    spp_server_send(ic->spp, buf);
}

/* Readable name of a display setting. */
static const char *ui_mode_name(uint8_t mode)
{
    switch (mode) {
    case ORANGEBUS_UI_MODE_CD53: return "CD53";
    case ORANGEBUS_UI_MODE_BMBT: return "BMBT";
    case ORANGEBUS_UI_MODE_MID:  return "MID";
    case ORANGEBUS_UI_MODE_MIR:  return "MIR";
    default: return "UNKNOWN";
    }
}

/* Readable name of the reason the chip last restarted. */
static const char *reset_reason_name(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:   return "POWERON";
    case ESP_RST_EXT:       return "EXT";
    case ESP_RST_SW:        return "SW";
    case ESP_RST_PANIC:     return "PANIC";
    case ESP_RST_INT_WDT:   return "INT_WDT";
    case ESP_RST_TASK_WDT:  return "TASK_WDT";
    case ESP_RST_WDT:       return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:  return "BROWNOUT";
    case ESP_RST_SDIO:      return "SDIO";
    default:                return "UNKNOWN";
    }
}

/* Turns hex text such as "68 05 18 38 03 00" or "680518380300" into bytes.
 * Returns how many bytes were read, or -1 if the text is not valid hex. */
static int parse_hex(const char *hex, uint8_t *out, int outMax)
{
    int n = 0;
    while (*hex && n < outMax) {
        while (*hex == ' ') hex++;
        if (!hex[0] || !hex[1]) break;
        char pair[3] = { hex[0], hex[1], '\0' };
        char *end;
        unsigned long v = strtoul(pair, &end, 16);
        if (*end != '\0') return -1;
        out[n++] = (uint8_t)v;
        hex += 2;
    }
    return n;
}

/* Pretends a message arrived from the car. It is handled exactly like a real
 * one, but nothing is sent on the bus. */
static void inject(ibus_ctx_t *ic, uint8_t src, uint8_t dst, uint8_t cmd, const uint8_t *data, uint8_t len)
{
    ibus_inject_packet(ic->ibus, src, dst, cmd, data, len);
}

/* True if a phone is connected for music. */
static bool a2dp_connected(ibus_ctx_t *ic)
{
    return a2dp_sink_get_state(ic->a2dp) >= ORANGEBUS_A2DP_CONNECTED;
}

/* True if a phone is connected for calls. */
static bool hfp_connected(ibus_ctx_t *ic)
{
    return hfp_client_get_state(ic->hfp) != ORANGEBUS_HFP_IDLE;
}

/* ---------- system ---------- */

static void cmd_help(ibus_ctx_t *ic, const char *arg);

/* SYS? - uptime, free memory, last restart reason, time since the last car
 * message and the ESP-IDF version. */
static void cmd_sys(ibus_ctx_t *ic, const char *arg)
{
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
    reply(ic, "SYS:UP=%llus,HEAP=%lu,MINHEAP=%lu,MAXBLOCK=%u,IBUS_STACK=%u,RESET=%s,BUS_IDLE=%lus,IDF=%s",
          (unsigned long long)(esp_timer_get_time() / 1000000),
          (unsigned long)esp_get_free_heap_size(),
          (unsigned long)esp_get_minimum_free_heap_size(),
          (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
          (unsigned)uxTaskGetStackHighWaterMark(NULL),
          reset_reason_name(esp_reset_reason()),
          (unsigned long)((now - ibus_get_last_rx_ms(ic->ibus)) / 1000),
          esp_get_idf_version());
}

/* STATUS? - one-line summary of the phone, audio, ignition and display. */
static void cmd_status(ibus_ctx_t *ic, const char *arg)
{
    reply(ic, "STATUS:A2DP=%s,HFP=%s,VOL=%u,MUTE=%d,EQ=%s,CDC=%s,IGN=%s,TEL=%d,CALL=%d,UI=%s,AUDIO_DROPS=%lu,RATE=%lu",
          a2dp_sink_state_str(a2dp_sink_get_state(ic->a2dp)),
          hfp_client_state_str(hfp_client_get_state(ic->hfp)),
          audio_output_get_volume(ic->audio),
          audio_output_is_muted(ic->audio),
          eq_processor_is_enabled(ic->eq) ? "ON" : "OFF",
          cdc_is_playing(ic->cdc) ? "PLAYING" : "STOPPED",
          ic->kl99 ? "KL99" : (cdc_is_ignition_on(ic->cdc) ? "ON" : "OFF"),
          tel_is_connected(ic->tel),
          tel_is_call_active(ic->tel),
          ui_mode_name(ibus_config_get(ic->config, "ui_mode")),
          (unsigned long)audio_output_get_drop_count(ic->audio),
          (unsigned long)audio_output_get_rate(ic->audio));
}

/* META? - title, artist and album of the current track. */
static void cmd_meta(ibus_ctx_t *ic, const char *arg)
{
    orangebus_metadata_t meta;
    avrcp_controller_copy_metadata(ic->avrcp, &meta);
    reply(ic, "META:%.60s|%.60s|%.60s", meta.title, meta.artist, meta.album);
}

/* REBOOT - restarts the board. */
static void cmd_reboot(ibus_ctx_t *ic, const char *arg)
{
    reply(ic, "OK:REBOOT");
    ESP_LOGW(TAG, "Reboot requested over SPP");
    vTaskDelay(pdMS_TO_TICKS(300));     /* give the reply time to reach the phone */
    esp_restart();
}

/* IBUS:STATS? - counters for everything received from the car, to find
 * wiring faults:
 * - nothing arrives at the receive pin (GPIO16): BYTES=0 and RX_PIN=1;
 * - bytes arrive but are damaged: PARITY, FRAMING or BAD_CRC keep rising;
 * - the line is stuck low: RX_PIN=0 and BREAKS keep rising;
 * - ECHOES stays 0 while we are sending: the receive wire is not connected
 *   (we should always hear our own messages). */
static void cmd_ibus_stats(ibus_ctx_t *ic, const char *arg)
{
    ibus_rx_stats_t st;
    bool uartOk = ibus_get_rx_stats(ic->ibus, &st);
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
    uint32_t lastByte = ibus_get_last_rx_byte_ms(ic->ibus);
    char ago[16];
    if (lastByte == 0) snprintf(ago, sizeof(ago), "NEVER");
    else snprintf(ago, sizeof(ago), "%lus", (unsigned long)((now - lastByte) / 1000));
    reply(ic, "IBUS_RX:UART=%s,RX_PIN=%d,BYTES=%lu,FRAMES=%lu,ECHOES=%lu,BAD_LEN=%lu,BAD_CRC=%lu,"
              "TIMEOUTS=%lu,PARITY=%lu,FRAMING=%lu,BREAKS=%lu,OVF=%lu,LAST_BYTE=%s,BUS_IDLE=%lus",
          uartOk ? "OK" : "DOWN", ibus_get_rx_pin_level(),
          (unsigned long)st.bytes, (unsigned long)st.frames, (unsigned long)st.echoes,
          (unsigned long)st.badLen, (unsigned long)st.badCrc, (unsigned long)st.timeouts,
          (unsigned long)st.parityErrs, (unsigned long)st.framingErrs, (unsigned long)st.breaks,
          (unsigned long)st.overflows, ago,
          (unsigned long)((now - ibus_get_last_rx_ms(ic->ibus)) / 1000));
}

/* ---------- I-BUS: real messages sent to the car ---------- */

/* REGISTER_CD - tells the radio again that a CD changer is present. */
static void cmd_register_cd(ibus_ctx_t *ic, const char *arg)
{
    cdc_announce(ic->cdc);
    reply(ic, "OK:REGISTER_CD");
}

/* IGN_REQUEST - asks the instrument cluster for the ignition state. */
static void cmd_ign_request(ibus_ctx_t *ic, const char *arg)
{
    ibus_send_ike_ignition_request(ic->ibus);
    reply(ic, "OK:IGN_REQUEST");
}

/* ---------- I-BUS: pretend messages (handled here, never sent) ---------- */

/* INJECT:<SRC LEN DST CMD DATA..> - pretends any message arrived. Written in
 * hex, without the checksum byte at the end. */
static void cmd_inject(ibus_ctx_t *ic, const char *arg)
{
    uint8_t buf[ORANGEBUS_IBUS_MAX_PKT];
    int n = parse_hex(arg, buf, sizeof(buf));
    if (n < 4) {
        reply(ic, "ERR:FORMAT (SRC LEN DST CMD DATA.., hex, no CRC)");
        return;
    }
    inject(ic, buf[0], buf[2], buf[3], &buf[4], (uint8_t)(n - 4));
    reply(ic, "OK:INJECTED");
}

/* IGN:ON|ACC|OFF - pretends the ignition changed. */
static void cmd_ign(ibus_ctx_t *ic, const char *arg)
{
    uint8_t state;
    if (strcmp(arg, "ON") == 0) state = ORANGEBUS_IBUS_IGNITION_KL15;
    else if (strcmp(arg, "ACC") == 0) state = ORANGEBUS_IBUS_IGNITION_KLR;
    else if (strcmp(arg, "OFF") == 0) state = ORANGEBUS_IBUS_IGNITION_OFF;
    else { reply(ic, "ERR:ARG (ON|ACC|OFF)"); return; }
    inject(ic, ORANGEBUS_IBUS_DEV_IKE, ORANGEBUS_IBUS_DEV_GLO, ORANGEBUS_IBUS_CMD_IKE_IGN_RESP, &state, 1);
    reply(ic, "OK:IGN:%s", arg);
}

/* CDC:... - pretends the radio sent a command to the CD changer. */
static void cmd_cdc(ibus_ctx_t *ic, const char *arg)
{
    if (strcmp(arg, "PING") == 0) {
        inject(ic, ORANGEBUS_IBUS_DEV_RAD, ORANGEBUS_IBUS_DEV_CDC, ORANGEBUS_IBUS_CMD_MOD_STATUS_REQ, NULL, 0);
        reply(ic, "OK:CDC:PING");
        return;
    }
    uint8_t req[2] = { 0, 0 };
    if (strcmp(arg, "STATUS") == 0) req[0] = ORANGEBUS_IBUS_CDC_CMD_GET_STATUS;
    else if (strcmp(arg, "PLAY") == 0) req[0] = ORANGEBUS_IBUS_CDC_CMD_START_PLAYING;
    else if (strcmp(arg, "PAUSE") == 0) req[0] = ORANGEBUS_IBUS_CDC_CMD_PAUSE_PLAYING;
    else if (strcmp(arg, "STOP") == 0) req[0] = ORANGEBUS_IBUS_CDC_CMD_STOP_PLAYING;
    else if (strcmp(arg, "NEXT") == 0) req[0] = ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK;
    else if (strcmp(arg, "PREV") == 0) { req[0] = ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK; req[1] = 0x01; }
    else { reply(ic, "ERR:ARG (PING|STATUS|PLAY|PAUSE|STOP|NEXT|PREV)"); return; }
    inject(ic, ORANGEBUS_IBUS_DEV_RAD, ORANGEBUS_IBUS_DEV_CDC, ORANGEBUS_IBUS_CMD_CDC_REQUEST, req, sizeof(req));
    reply(ic, "OK:CDC:%s", arg);
}

/* MFL:... - pretends a steering-wheel button was pressed. RT_HOLD sends the
 * press, hold and release messages of a long press. */
static void cmd_mfl(ibus_ctx_t *ic, const char *arg)
{
    const uint8_t press = ORANGEBUS_IBUS_MFL_BTN_VOICE_PRESS;
    const uint8_t hold = ORANGEBUS_IBUS_MFL_BTN_VOICE_HOLD;
    const uint8_t release = ORANGEBUS_IBUS_MFL_BTN_VOICE_REL;
    if (strcmp(arg, "RT") == 0 || strcmp(arg, "RT_HOLD") == 0) {
        bool held = (arg[2] == '_');
        inject(ic, ORANGEBUS_IBUS_DEV_MFL, ORANGEBUS_IBUS_DEV_TEL, ORANGEBUS_IBUS_MFL_CMD_BTN_PRESS, &press, 1);
        if (held) {
            inject(ic, ORANGEBUS_IBUS_DEV_MFL, ORANGEBUS_IBUS_DEV_TEL, ORANGEBUS_IBUS_MFL_CMD_BTN_PRESS, &hold, 1);
        }
        inject(ic, ORANGEBUS_IBUS_DEV_MFL, ORANGEBUS_IBUS_DEV_TEL, ORANGEBUS_IBUS_MFL_CMD_BTN_PRESS, &release, 1);
    } else if (strcmp(arg, "VOL_UP") == 0 || strcmp(arg, "VOL_DOWN") == 0) {
        uint8_t vol = (arg[4] == 'U') ? 0x11 : 0x10;      /* one step; lowest bit set = up */
        inject(ic, ORANGEBUS_IBUS_DEV_MFL, ORANGEBUS_IBUS_DEV_RAD, ORANGEBUS_IBUS_MFL_CMD_VOL_PRESS, &vol, 1);
    } else {
        reply(ic, "ERR:ARG (RT|RT_HOLD|VOL_UP|VOL_DOWN)");
        return;
    }
    reply(ic, "OK:MFL:%s", arg);
}

/* RAD:VOL_UP|VOL_DOWN - pretends the radio's volume knob was turned while in
 * phone mode. */
static void cmd_rad(ibus_ctx_t *ic, const char *arg)
{
    uint8_t vol;
    if (strcmp(arg, "VOL_UP") == 0) vol = 0x11;
    else if (strcmp(arg, "VOL_DOWN") == 0) vol = 0x10;
    else { reply(ic, "ERR:ARG (VOL_UP|VOL_DOWN)"); return; }
    inject(ic, ORANGEBUS_IBUS_DEV_RAD, ORANGEBUS_IBUS_DEV_TEL, ORANGEBUS_IBUS_CMD_VOL_CTRL, &vol, 1);
    reply(ic, "OK:RAD:%s VOL=%u", arg, audio_output_get_volume(ic->audio));
}

/* KEY:LOCK|UNLOCK - pretends a remote key button was pressed. */
static void cmd_key(ibus_ctx_t *ic, const char *arg)
{
    uint8_t action;
    if (strcmp(arg, "LOCK") == 0) action = ORANGEBUS_IBUS_GM_REMOTE_LOCK << 4;
    else if (strcmp(arg, "UNLOCK") == 0) action = ORANGEBUS_IBUS_GM_REMOTE_UNLOCK << 4;
    else { reply(ic, "ERR:ARG (LOCK|UNLOCK)"); return; }
    inject(ic, ORANGEBUS_IBUS_DEV_GM, ORANGEBUS_IBUS_DEV_GLO, ORANGEBUS_IBUS_GM_CMD_REMOTE, &action, 1);
    reply(ic, "OK:KEY:%s", arg);
}

/* ---------- comfort features ---------- */

/* COMFORT? - which body and light module versions were found, and the comfort
 * settings. COMFORT:BLINK - flashes the turn signals once as a test. */
static void cmd_comfort(ibus_ctx_t *ic, const char *arg)
{
    static const char *const gmNames[] = { "UNKNOWN", "ZKE3_GM1", "ZKE3_GM5", "ZKE5" };
    static const char *const lmNames[] = { "UNKNOWN", "LME38", "LCM", "LCM_II", "LSZ" };
    if (strcmp(arg, "?") == 0) {
        unsigned gm = comfort_get_gm_variant(ic->comfort);
        unsigned lm = comfort_get_lm_variant(ic->comfort);
        reply(ic, "COMFORT:GM=%s,LM=%s,BUSY=%d,BLINK=%u,LOCKS=%u,MIRRORS=%u",
              gm < 4 ? gmNames[gm] : "?", lm < 5 ? lmNames[lm] : "?",
              comfort_is_busy(ic->comfort),
              ibus_config_get(ic->config, "comfort_blink"),
              ibus_config_get(ic->config, "comfort_locks"),
              ibus_config_get(ic->config, "comfort_mirrors"));
    } else if (strcmp(arg, ":BLINK") == 0) {
        comfort_send_test_blink(ic->comfort);
        reply(ic, "OK:COMFORT:BLINK");
    } else {
        reply(ic, "ERR:ARG (COMFORT? | COMFORT:BLINK)");
    }
}

/* ---------- display ---------- */

/* UI:TEXT:<text> shows any text, UI:CLEAR empties the display, UI:REFRESH
 * shows the current track again. */
static void cmd_ui(ibus_ctx_t *ic, const char *arg)
{
    if (strncmp(arg, "TEXT:", 5) == 0) {
        orangebus_metadata_t meta;
        memset(&meta, 0, sizeof(meta));
        strncpy(meta.title, arg + 5, sizeof(meta.title) - 1);
        send_metadata_to_ui(ic, &meta, true);
        reply(ic, "OK:UI:TEXT");
    } else if (strcmp(arg, "CLEAR") == 0) {
        switch (ibus_config_get(ic->config, "ui_mode")) {
        case ORANGEBUS_UI_MODE_CD53: ui_cd53_clear(ic->uiCd53); break;
        case ORANGEBUS_UI_MODE_BMBT: ui_bmbt_clear(ic->uiBmbt); break;
        case ORANGEBUS_UI_MODE_MID:  ui_mid_clear(ic->uiMid); break;
        case ORANGEBUS_UI_MODE_MIR:  ui_mir_clear(ic->uiMir); break;
        default: break;
        }
        reply(ic, "OK:UI:CLEAR");
    } else if (strcmp(arg, "REFRESH") == 0) {
        set_active_ui(ic);
        orangebus_metadata_t meta;
        avrcp_controller_copy_metadata(ic->avrcp, &meta);
        send_metadata_to_ui(ic, &meta, a2dp_sink_get_state(ic->a2dp) == ORANGEBUS_A2DP_PLAYING);
        reply(ic, "OK:UI:REFRESH");
    } else {
        reply(ic, "ERR:ARG (TEXT:<text>|CLEAR|REFRESH)");
    }
}

/* ---------- Bluetooth: phone control ---------- */

/* BT:... - music remote control buttons sent to the phone. */
static void cmd_bt(ibus_ctx_t *ic, const char *arg)
{
    uint8_t pt;
    if (strcmp(arg, "PLAY") == 0) pt = ESP_AVRC_PT_CMD_PLAY;
    else if (strcmp(arg, "PAUSE") == 0) pt = ESP_AVRC_PT_CMD_PAUSE;
    else if (strcmp(arg, "NEXT") == 0) pt = ESP_AVRC_PT_CMD_FORWARD;
    else if (strcmp(arg, "PREV") == 0) pt = ESP_AVRC_PT_CMD_BACKWARD;
    else if (strcmp(arg, "VOICE") == 0) pt = AVRCP_PT_CMD_VOICE_RECOG;
    else { reply(ic, "ERR:ARG (PLAY|PAUSE|NEXT|PREV|VOICE)"); return; }
    if (!a2dp_connected(ic)) { reply(ic, "ERR:A2DP_NOT_CONNECTED"); return; }
    avrcp_controller_send_passthrough(ic->avrcp, pt);
    reply(ic, "OK:BT:%s", arg);
}

/* HFP:... - call controls sent to the phone. */
static void cmd_hfp(ibus_ctx_t *ic, const char *arg)
{
    if (!hfp_connected(ic)) { reply(ic, "ERR:HFP_NOT_CONNECTED"); return; }
    if (strcmp(arg, "ANSWER") == 0) hfp_client_answer(ic->hfp);
    else if (strcmp(arg, "REJECT") == 0) hfp_client_reject(ic->hfp);
    else if (strcmp(arg, "REDIAL") == 0) hfp_client_redial(ic->hfp);
    else if (strcmp(arg, "VOICE") == 0) hfp_client_toggle_voice_recognition(ic->hfp);
    else { reply(ic, "ERR:ARG (ANSWER|REJECT|REDIAL|VOICE)"); return; }
    reply(ic, "OK:HFP:%s", arg);
}

/* VOL:UP|DOWN|0-100 - changes our own output volume. */
static void cmd_vol(ibus_ctx_t *ic, const char *arg)
{
    if (strcmp(arg, "UP") == 0) {
        audio_output_adjust_volume(ic->audio, 5);
    } else if (strcmp(arg, "DOWN") == 0) {
        audio_output_adjust_volume(ic->audio, -5);
    } else {
        char *end;
        long v = strtol(arg, &end, 10);
        if (*arg == '\0' || *end != '\0' || v < 0 || v > 100) {
            reply(ic, "ERR:ARG (UP|DOWN|0-100)");
            return;
        }
        audio_output_set_volume(ic->audio, (uint8_t)v);
    }
    reply(ic, "OK:VOL=%u", audio_output_get_volume(ic->audio));
}

/* MUTE - switches mute on or off. */
static void cmd_mute(ibus_ctx_t *ic, const char *arg)
{
    audio_output_toggle_mute(ic->audio);
    reply(ic, "OK:MUTE=%d", audio_output_is_muted(ic->audio));
}

/* ---------- power and settings ---------- */

/* POWER? shows the power state. POWER:OFF switches the board off now (it
 * stays on while powered from USB). */
static void cmd_power(ibus_ctx_t *ic, const char *arg)
{
    if (strcmp(arg, "?") == 0) {
        char status[128];
        power_manager_format_status(ic->power, status, sizeof(status));
        reply(ic, "POWER:%s", status);
    } else if (strcmp(arg, ":OFF") == 0) {
        power_manager_request_off(ic->power);
        reply(ic, "OK:POWER:OFF (USB power keeps the board on)");
    } else {
        reply(ic, "ERR:ARG (POWER? | POWER:OFF)");
    }
}

/* CONFIG? lists every setting. CONFIG:<name>:<value> changes one setting
 * (value 0-255) and saves it. */
static void cmd_config(ibus_ctx_t *ic, const char *arg)
{
    if (strcmp(arg, "?") == 0) {
        char list[160];
        ibus_config_format(ic->config, list, sizeof(list));
        reply(ic, "CONFIG:%s", list);
        return;
    }
    /* What is left of the command looks like ":<name>:<value>". */
    const char *keyStart = arg + 1;
    const char *sep = strrchr(keyStart, ':');
    char key[16];
    if (arg[0] != ':' || !sep || sep == keyStart || (size_t)(sep - keyStart) >= sizeof(key)) {
        reply(ic, "ERR:FORMAT (CONFIG? | CONFIG:<key>:<0-255>)");
        return;
    }
    memcpy(key, keyStart, sep - keyStart);
    key[sep - keyStart] = '\0';
    char *end;
    long val = strtol(sep + 1, &end, 10);
    if (!ibus_config_has_key(key)) { reply(ic, "ERR:KEY"); return; }
    if (sep[1] == '\0' || *end != '\0' || val < 0 || val > 255) { reply(ic, "ERR:VALUE"); return; }
    ibus_config_set(ic->config, key, (uint8_t)val);
    if (strcmp(key, "ui_mode") == 0) ic->uiModeChanged = true;
    reply(ic, "OK:CONFIG:%s=%u", key, ibus_config_get(ic->config, key));
}

/* ---------- finding the right command ---------- */

/* One command: its name and the function that runs it. */
typedef struct {
    const char *name;       /* a name ending in ':' is followed by an argument; others must match exactly */
    void (*fn)(ibus_ctx_t *ic, const char *arg);
} debug_cmd_t;

/* List of all commands. COMFORT, POWER and CONFIG have no ':' at the end
 * because they can be written either as a question ("POWER?") or with an
 * argument ("POWER:OFF"); their function gets "?" or ":<argument>". */
static const debug_cmd_t s_cmds[] = {
    { "HELP",        cmd_help },
    { "SYS?",        cmd_sys },
    { "STATUS?",     cmd_status },
    { "META?",       cmd_meta },
    { "REBOOT",      cmd_reboot },
    { "IBUS:STATS?", cmd_ibus_stats },
    { "REGISTER_CD", cmd_register_cd },
    { "IGN_REQUEST", cmd_ign_request },
    { "INJECT:",     cmd_inject },
    { "IGN:",        cmd_ign },
    { "CDC:",        cmd_cdc },
    { "MFL:",        cmd_mfl },
    { "RAD:",        cmd_rad },
    { "KEY:",        cmd_key },
    { "COMFORT",     cmd_comfort },
    { "UI:",         cmd_ui },
    { "BT:",         cmd_bt },
    { "HFP:",        cmd_hfp },
    { "VOL:",        cmd_vol },
    { "MUTE",        cmd_mute },
    { "POWER",       cmd_power },
    { "CONFIG",      cmd_config },
};

static const char *const s_help[] = {
    "DEBUG commands (prefix every line with DEBUG:):",
    " SYS? STATUS? META? REBOOT HELP  IBUS:STATS? - RX counters + RX pin",
    " REGISTER_CD IGN_REQUEST          - real frames on the I-BUS",
    " IGN:ON|ACC|OFF  KEY:LOCK|UNLOCK  - simulated, not sent",
    " CDC:PING|STATUS|PLAY|PAUSE|STOP|NEXT|PREV - simulated radio",
    " MFL:RT|RT_HOLD|VOL_UP|VOL_DOWN  RAD:VOL_UP|VOL_DOWN - simulated",
    " INJECT:<SRC LEN DST CMD DATA..> - simulated frame, hex, no CRC",
    " IBUS:SNIFF:ON (CDC+audio) / IBUS:SNIFF:ALL (every frame) - CDC_BUS log",
    " UI:TEXT:<text>|CLEAR|REFRESH  COMFORT? COMFORT:BLINK",
    " BT:PLAY|PAUSE|NEXT|PREV|VOICE  HFP:ANSWER|REJECT|REDIAL|VOICE",
    " VOL:UP|DOWN|0-100  MUTE  POWER? POWER:OFF",
    " CONFIG? CONFIG:<key>:<value>",
    "Also: LOG:ON|OFF LOG:LEVEL:[tag:]E|W|I LOG?  IBUS:SEND/TEL/CDC  EQ...",
};

/* HELP - sends the command list above. */
static void cmd_help(ibus_ctx_t *ic, const char *arg)
{
    for (size_t i = 0; i < sizeof(s_help) / sizeof(s_help[0]); i++) {
        reply(ic, "%s", s_help[i]);
    }
}

/* Finds the command that matches the line and runs it. */
static void run_line(ibus_ctx_t *ic, const char *line)
{
    for (size_t i = 0; i < sizeof(s_cmds) / sizeof(s_cmds[0]); i++) {
        const char *name = s_cmds[i].name;
        size_t len = strlen(name);
        bool prefix = (name[len - 1] == ':') || strcmp(name, "COMFORT") == 0
                      || strcmp(name, "POWER") == 0 || strcmp(name, "CONFIG") == 0;
        if (prefix ? strncmp(line, name, len) == 0 : strcmp(line, name) == 0) {
            ESP_LOGI(TAG, "DEBUG:%s", line);
            s_cmds[i].fn(ic, line + (prefix ? len : 0));
            return;
        }
    }
    reply(ic, "ERR:UNKNOWN_DEBUG (try DEBUG:HELP)");
}

/* Called by the Bluetooth debug link for every command it receives. Only
 * copies the command into the waiting list; it never waits, so Bluetooth is
 * never held up. */
static void submit(void *ctx, const char *cmd)
{
    ibus_ctx_t *ic = (ibus_ctx_t *)ctx;
    debug_line_t item;
    if (strlen(cmd) >= sizeof(item.line)) {
        reply(ic, "ERR:TOO_LONG");
        return;
    }
    strcpy(item.line, cmd);
    if (xQueueSend(ic->debugQueue, &item, 0) != pdTRUE) {
        reply(ic, "ERR:BUSY");
    }
}

void app_debug_init(ibus_ctx_t *ic)
{
    if (!ic || !ic->spp) return;
    ic->debugQueue = xQueueCreate(DEBUG_QUEUE_LEN, sizeof(debug_line_t));
    if (!ic->debugQueue) {
        ESP_LOGE(TAG, "No memory for the debug queue");
        return;
    }
    spp_server_set_debug_handler(ic->spp, submit, ic);
}

void app_debug_poll(ibus_ctx_t *ic)
{
    if (!ic->debugQueue) return;
    debug_line_t item;
    /* Run everything that is waiting, without waiting for more. */
    while (xQueueReceive(ic->debugQueue, &item, 0) == pdTRUE) {
        run_line(ic, item.line);
    }
}
