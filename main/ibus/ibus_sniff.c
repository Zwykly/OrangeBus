/*
 * Bus logger: writes a readable line to the log for I-BUS messages, to help
 * find problems with the CD changer emulation.
 *
 * The meaning of the telephone status bits are indirectly taken from BlueBus by Ted Salmon
 * (https://github.com/tedsalmon/BlueBus), firmware/application/lib/ibus.h.
 * Copyright 2018 Ted Salmon, BlueBus License - see THIRD_PARTY_NOTICES.md.
 */

#include "ibus_private.h"
#include "ibus_protocol.h"
#include "ibus_config.h"
#include <stdio.h>
#include <string.h>
#include "esp_log.h"

/* Controlled by the "ibus_sniff" setting: 0 = off, 1 = only messages about
 * the CD changer and audio, 2 = every message on the bus.
 *
 * Each message gets one line: a readable description first, then the raw
 * bytes:
 *
 *   I (48211) CDC_BUS: RX  RAD->CDC  CDC_REQ PLAY | 68 05 18 38 03 00 4E
 *   I (48230) CDC_BUS: TX  CDC->RAD  CDC_STATUS status=PLAYING func=PLAYING ... | 18 0E 68 39 ...
 *
 * The first word says where the message came from: RX = received from
 * another module, TX = sent by us, TX* = sent by us a second time because it
 * did not come back the first time, INJ = made up by a DEBUG test command.
 * With setting 1 these messages are logged:
 *   - anything to or from the CD changer (presence checks, commands, status)
 *   - the radio saying "I am here" (after the radio restarts, the CD changer
 *     must announce itself again)
 *   - ignition state questions and answers (the CD changer only works with
 *     the ignition on)
 *   - text the radio writes on its displays ("CD 7-01", "NO DISC",
 *     "NO MAGAZINE")
 * The phone debug app reads this format, so keep it stable (see the SPP
 * document). */

#define TAG "CDC_BUS"
#define SNIFF_HEX_MAX 24        /* only this many bytes are shown; longer messages end with ".." */

/* True if the message matters for the CD changer or audio (setting 1). */
static bool cdc_relevant(const uint8_t *f, uint8_t len)
{
    uint8_t src = f[ORANGEBUS_IBUS_PKT_SRC];
    uint8_t dst = f[ORANGEBUS_IBUS_PKT_DST];
    uint8_t cmd = f[ORANGEBUS_IBUS_PKT_CMD];
    if (src == ORANGEBUS_IBUS_DEV_CDC || dst == ORANGEBUS_IBUS_DEV_CDC) return true;
    if (src == ORANGEBUS_IBUS_DEV_RAD && cmd == ORANGEBUS_IBUS_CMD_MOD_STATUS_RESP) return true;
    if (src == ORANGEBUS_IBUS_DEV_IKE && cmd == ORANGEBUS_IBUS_CMD_IKE_IGN_RESP) return true;
    if (dst == ORANGEBUS_IBUS_DEV_IKE && cmd == ORANGEBUS_IBUS_CMD_IKE_IGN_REQ) return true;
    /* Messages that can mute the radio or change what it plays. */
    if (src == ORANGEBUS_IBUS_DEV_TEL && (cmd == ORANGEBUS_IBUS_TEL_CMD_STATUS
                                          || cmd == ORANGEBUS_IBUS_TEL_CMD_LED_STATUS)) return true;
    if (cmd == ORANGEBUS_IBUS_CMD_VOL_CTRL) return true;
    if (cmd == ORANGEBUS_IBUS_DSP_CMD_CONFIG_SET) return true;
    if (src == ORANGEBUS_IBUS_DEV_RAD && cmd == ORANGEBUS_IBUS_CMD_GT_WRITE_TITLE
        && (dst == ORANGEBUS_IBUS_DEV_IKE || dst == ORANGEBUS_IBUS_DEV_MID
            || dst == ORANGEBUS_IBUS_DEV_GT)) return true;
    return false;
}

/* Name of a CD changer status value, or NULL if unknown. */
static const char *cdc_status_name(uint8_t status)
{
    switch (status) {
    case ORANGEBUS_IBUS_CDC_STAT_STOP:     return "STOP";
    case ORANGEBUS_IBUS_CDC_STAT_PAUSE:    return "PAUSE";
    case ORANGEBUS_IBUS_CDC_STAT_PLAYING:  return "PLAYING";
    case 0x03:                             return "FAST_FWD";
    case ORANGEBUS_IBUS_CDC_STAT_FAST_REV: return "FAST_REV";
    case 0x07:                             return "END";
    case 0x08:                             return "LOADING";
    default:                               return NULL;
    }
}

/* Name of a CD changer "function" value, or NULL if unknown. */
static const char *cdc_function_name(uint8_t function)
{
    switch (function & (uint8_t)~ORANGEBUS_IBUS_CDC_FUNC_FLAG) {
    case ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY:    return "NOT_PLAYING";
    case ORANGEBUS_IBUS_CDC_FUNC_PLAYING:     return "PLAYING";
    case ORANGEBUS_IBUS_CDC_FUNC_PAUSE:       return "PAUSE";
    case ORANGEBUS_IBUS_CDC_FUNC_SCAN_MODE:   return "SCAN";
    case ORANGEBUS_IBUS_CDC_FUNC_RANDOM_MODE: return "RANDOM";
    default:                                  return NULL;
    }
}

/* Describes a command from the radio to the CD changer (38 xx yy). */
static void describe_cdc_request(char *out, size_t size, const uint8_t *d, uint8_t n)
{
    if (n < 1) { snprintf(out, size, "CDC_REQ (empty)"); return; }
    uint8_t arg = (n >= 2) ? d[1] : 0x00;
    switch (d[0]) {
    case ORANGEBUS_IBUS_CDC_CMD_GET_STATUS:    snprintf(out, size, "CDC_REQ GET_STATUS"); break;
    case ORANGEBUS_IBUS_CDC_CMD_STOP_PLAYING:  snprintf(out, size, "CDC_REQ STOP"); break;
    case ORANGEBUS_IBUS_CDC_CMD_PAUSE_PLAYING: snprintf(out, size, "CDC_REQ PAUSE"); break;
    case ORANGEBUS_IBUS_CDC_CMD_START_PLAYING: snprintf(out, size, "CDC_REQ PLAY"); break;
    case ORANGEBUS_IBUS_CDC_CMD_SEEK:
        snprintf(out, size, "CDC_REQ SEEK %s", arg ? "FWD" : "REV"); break;
    case ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK_BL:
    case ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK:
        snprintf(out, size, "CDC_REQ TRACK %s%s", arg == ORANGEBUS_IBUS_CDC_TRACK_NEXT ? "NEXT" : "PREV",
                 d[0] == ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK_BL ? " (BL)" : "");
        break;
    case ORANGEBUS_IBUS_CDC_CMD_CD_CHANGE:
        snprintf(out, size, "CDC_REQ DISC %u", arg); break;
    case ORANGEBUS_IBUS_CDC_CMD_SCAN:
        snprintf(out, size, "CDC_REQ SCAN %s", arg == 0x01 ? "ON" : "OFF"); break;
    case ORANGEBUS_IBUS_CDC_CMD_RANDOM_MODE:
        snprintf(out, size, "CDC_REQ RANDOM %s", arg == 0x01 ? "ON" : "OFF"); break;
    default:
        snprintf(out, size, "CDC_REQ UNKNOWN_%02X arg=%02X", d[0], arg); break;
    }
}

/* Describes a CD changer status reply to the radio
 * (39 status function errors discs 00 disc track ...). */
static void describe_cdc_status(char *out, size_t size, const uint8_t *d, uint8_t n)
{
    if (n < 2) { snprintf(out, size, "CDC_STATUS (short)"); return; }
    const char *st = cdc_status_name(d[0]);
    const char *fn = cdc_function_name(d[1]);
    char stBuf[8], fnBuf[8];
    if (!st) { snprintf(stBuf, sizeof(stBuf), "0x%02X", d[0]); st = stBuf; }
    if (!fn) { snprintf(fnBuf, sizeof(fnBuf), "0x%02X", d[1]); fn = fnBuf; }
    if (n >= 7) {
        snprintf(out, size, "CDC_STATUS status=%s func=%s err=%02X discs=%02X disc=%u track=%u",
                 st, fn, d[2], d[3], d[5], d[6]);
    } else {
        snprintf(out, size, "CDC_STATUS status=%s func=%s", st, fn);
    }
}

/* Describes an ignition state message. */
static void describe_ignition(char *out, size_t size, const uint8_t *d, uint8_t n)
{
    if (n < 1) { snprintf(out, size, "IGN_STATUS (empty)"); return; }
    const char *name = "OFF";
    if (d[0] & 0x04) name = "START (KL50)";
    else if (d[0] & 0x02) name = "ON (KL15)";
    else if (d[0] & 0x01) name = "ACC (KL-R)";
    snprintf(out, size, "IGN_STATUS %s", name);
}

/* Describes text the radio writes on a display (23 layout options text...).
 * What the radio shows in CD mode tells us whether it can see the
 * changer. */
static void describe_radio_text(char *out, size_t size, const uint8_t *d, uint8_t n)
{
    char text[40];
    size_t t = 0;
    for (uint8_t i = 2; i < n && t < sizeof(text) - 1; i++) {
        text[t++] = (d[i] >= 0x20 && d[i] < 0x7F) ? (char)d[i] : '.';
    }
    text[t] = '\0';
    snprintf(out, size, "RADIO_TEXT layout=%02X \"%s\"", n >= 1 ? d[0] : 0, text);
}

/* Describes a phone status message. The bits:
 * 0x01 hands-free, 0x04 call being set up, 0x10 phone on, 0x20 call active.
 * With hands-free or call active, the radio mutes its own sound and uses its
 * volume knob for the phone instead. */
static void describe_tel_status(char *out, size_t size, const uint8_t *d, uint8_t n)
{
    if (n < 1) { snprintf(out, size, "TEL_STATUS (empty)"); return; }
    uint8_t s = d[0];
    snprintf(out, size, "TEL_STATUS %02X%s%s%s%s%s", s,
             (s & 0x10) ? " POWER" : "", (s & 0x01) ? " HANDSFREE" : "",
             (s & 0x04) ? " DIALING" : "", (s & 0x20) ? " ON_CALL" : "",
             (s & 0x21) ? " (radio muted for phone)" : "");
}

/* Writes a readable description of any message. */
static void describe(char *out, size_t size, const uint8_t *f, uint8_t len)
{
    uint8_t src = f[ORANGEBUS_IBUS_PKT_SRC];
    uint8_t cmd = f[ORANGEBUS_IBUS_PKT_CMD];
    const uint8_t *d = &f[ORANGEBUS_IBUS_PKT_DB1];
    uint8_t n = len - 5;    /* number of data bytes: all except source, length, destination, command and checksum */

    switch (cmd) {
    case ORANGEBUS_IBUS_CMD_MOD_STATUS_REQ:
        snprintf(out, size, "PING");
        break;
    case ORANGEBUS_IBUS_CMD_MOD_STATUS_RESP:
        if (n >= 1 && d[0] == ORANGEBUS_IBUS_MOD_STATUS_ANNOUNCE) {
            snprintf(out, size, "%s", src == ORANGEBUS_IBUS_DEV_CDC ? "ANNOUNCE (CDC registers)"
                                                                     : "ANNOUNCE (module reset)");
        } else {
            snprintf(out, size, "PONG status=%02X", n >= 1 ? d[0] : 0);
        }
        break;
    case ORANGEBUS_IBUS_CMD_CDC_REQUEST:
        describe_cdc_request(out, size, d, n);
        break;
    case ORANGEBUS_IBUS_CMD_CDC_RESPONSE:
        describe_cdc_status(out, size, d, n);
        break;
    case ORANGEBUS_IBUS_CMD_IKE_IGN_REQ:
        snprintf(out, size, "IGN_REQUEST");
        break;
    case ORANGEBUS_IBUS_CMD_IKE_IGN_RESP:
        describe_ignition(out, size, d, n);
        break;
    case ORANGEBUS_IBUS_CMD_GT_WRITE_TITLE:
        describe_radio_text(out, size, d, n);
        break;
    case ORANGEBUS_IBUS_CMD_VOL_CTRL:
        if (n >= 1) {
            snprintf(out, size, "VOLUME %s %u", (d[0] & 0x01) ? "UP" : "DOWN", d[0] >> 4);
        } else {
            snprintf(out, size, "VOLUME (empty)");
        }
        break;
    case ORANGEBUS_IBUS_TEL_CMD_STATUS:
        if (src == ORANGEBUS_IBUS_DEV_TEL) {
            describe_tel_status(out, size, d, n);
        } else {
            snprintf(out, size, "CMD_%02X", cmd);
        }
        break;
    case ORANGEBUS_IBUS_TEL_CMD_LED_STATUS:
        snprintf(out, size, "TEL_LED %02X", n >= 1 ? d[0] : 0);
        break;
    case ORANGEBUS_IBUS_DSP_CMD_CONFIG_SET:
        snprintf(out, size, "DSP_CONFIG %02X", n >= 1 ? d[0] : 0);
        break;
    default:
        snprintf(out, size, "CMD_%02X", cmd);
        break;
    }
}

/* Logs one message if the setting asks for it (or always, with force). */
void ibus_sniff(ibus_t *ibus, const char *dir, const uint8_t *frame, uint8_t len, bool force)
{
    if (!ibus || !frame || len < 5) return;
    uint8_t level = ibus_config_get(ibus->config, "ibus_sniff");
    if (!force && level == 0) return;
    if (!force && level < 2 && !cdc_relevant(frame, len)) return;

    char desc[96];
    describe(desc, sizeof(desc), frame, len);

    char hex[SNIFF_HEX_MAX * 3 + 3];
    int pos = 0;
    uint8_t shown = len > SNIFF_HEX_MAX ? SNIFF_HEX_MAX : len;
    for (uint8_t i = 0; i < shown; i++) {
        pos += snprintf(hex + pos, sizeof(hex) - pos, i ? " %02X" : "%02X", frame[i]);
    }
    if (shown < len) snprintf(hex + pos, sizeof(hex) - pos, " ..");

    ESP_LOGI(TAG, "%-3s %s->%s %s | %s", dir,
             ibus_device_name(frame[ORANGEBUS_IBUS_PKT_SRC]),
             ibus_device_name(frame[ORANGEBUS_IBUS_PKT_DST]), desc, hex);
}
