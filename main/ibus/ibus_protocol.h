#ifndef IBUS_PROTOCOL_H
#define IBUS_PROTOCOL_H

#include <stdint.h>

/* --- Offsety pol w pakiecie I-BUS --- */
#define ORANGEBUS_IBUS_PKT_SRC 0
#define ORANGEBUS_IBUS_PKT_LEN 1
#define ORANGEBUS_IBUS_PKT_DST 2
#define ORANGEBUS_IBUS_PKT_CMD 3
#define ORANGEBUS_IBUS_PKT_DB1 4

/* --- Adresy urzadzen na magistrali I-BUS --- */
#define ORANGEBUS_IBUS_DEV_GM 0x00
#define ORANGEBUS_IBUS_DEV_CDC 0x18
#define ORANGEBUS_IBUS_DEV_FUH 0x28
#define ORANGEBUS_IBUS_DEV_CCM 0x30
#define ORANGEBUS_IBUS_DEV_GT 0x3B
#define ORANGEBUS_IBUS_DEV_DIA 0x3F
#define ORANGEBUS_IBUS_DEV_EWS 0x44
#define ORANGEBUS_IBUS_DEV_CID 0x46
#define ORANGEBUS_IBUS_DEV_MFL 0x50
#define ORANGEBUS_IBUS_DEV_IHK 0x5B
#define ORANGEBUS_IBUS_DEV_PDC 0x60
#define ORANGEBUS_IBUS_DEV_RAD 0x68
#define ORANGEBUS_IBUS_DEV_DSP 0x6A
#define ORANGEBUS_IBUS_DEV_SM0 0x72
#define ORANGEBUS_IBUS_DEV_SDRS 0x73
#define ORANGEBUS_IBUS_DEV_CDCD 0x76
#define ORANGEBUS_IBUS_DEV_NAVE 0x7F
#define ORANGEBUS_IBUS_DEV_IKE 0x80
#define ORANGEBUS_IBUS_DEV_SES 0xB0
#define ORANGEBUS_IBUS_DEV_JNAV 0xBB
#define ORANGEBUS_IBUS_DEV_GLO 0xBF
#define ORANGEBUS_IBUS_DEV_MID 0xC0
#define ORANGEBUS_IBUS_DEV_TEL 0xC8
#define ORANGEBUS_IBUS_DEV_TCU 0xCA
#define ORANGEBUS_IBUS_DEV_LCM 0xD0
#define ORANGEBUS_IBUS_DEV_IRIS 0xE0
#define ORANGEBUS_IBUS_DEV_ANZV 0xE7
#define ORANGEBUS_IBUS_DEV_VM 0xED
#define ORANGEBUS_IBUS_DEV_BMBT 0xF0
#define ORANGEBUS_IBUS_DEV_LOC 0xFF

/* --- Komendy ogolne I-BUS --- */
#define ORANGEBUS_IBUS_CMD_CDC_REQUEST 0x38
#define ORANGEBUS_IBUS_CMD_CDC_RESPONSE 0x39
#define ORANGEBUS_IBUS_CMD_VOL_CTRL 0x32
#define ORANGEBUS_IBUS_CMD_MOD_STATUS_REQ 0x01
#define ORANGEBUS_IBUS_CMD_MOD_STATUS_RESP 0x02
#define ORANGEBUS_IBUS_CMD_IKE_IGN_REQ 0x10
#define ORANGEBUS_IBUS_CMD_IKE_IGN_RESP 0x11

/* Module status ("ping/pong") payload byte sent with CMD_MOD_STATUS_RESP.
 * READY answers a ping, ANNOUNCE tells everyone we (re)appeared after a reset. */
#define ORANGEBUS_IBUS_MOD_STATUS_READY 0x00
#define ORANGEBUS_IBUS_MOD_STATUS_ANNOUNCE 0x01

/* --- Komendy emulatora CDC (zmieniacza CD) --- */
#define ORANGEBUS_IBUS_CDC_CMD_GET_STATUS 0x00
#define ORANGEBUS_IBUS_CDC_CMD_STOP_PLAYING 0x01
#define ORANGEBUS_IBUS_CDC_CMD_PAUSE_PLAYING 0x02
#define ORANGEBUS_IBUS_CDC_CMD_START_PLAYING 0x03
#define ORANGEBUS_IBUS_CDC_CMD_SEEK 0x04
#define ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK_BL 0x05 /* Blaupunkt radios */
#define ORANGEBUS_IBUS_CDC_CMD_CD_CHANGE 0x06
#define ORANGEBUS_IBUS_CDC_CMD_SCAN 0x07
#define ORANGEBUS_IBUS_CDC_CMD_RANDOM_MODE 0x08
#define ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK 0x0A
/* Second data byte of CHANGE_TRACK / CHANGE_TRACK_BL: 0x00 = next, else previous */
#define ORANGEBUS_IBUS_CDC_TRACK_NEXT 0x00

/* --- Statusy i flagi funkcjonalne CDC --- */
#define ORANGEBUS_IBUS_CDC_STAT_STOP 0x00
#define ORANGEBUS_IBUS_CDC_STAT_PAUSE 0x01
#define ORANGEBUS_IBUS_CDC_STAT_PLAYING 0x02
#define ORANGEBUS_IBUS_CDC_STAT_FAST_REV 0x04
#define ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY 0x02
#define ORANGEBUS_IBUS_CDC_FUNC_PLAYING 0x09
#define ORANGEBUS_IBUS_CDC_FUNC_PAUSE 0x0C
#define ORANGEBUS_IBUS_CDC_FUNC_SCAN_MODE 0x19
#define ORANGEBUS_IBUS_CDC_FUNC_RANDOM_MODE 0x29
/* Bit OR-ed into the function byte of every CDC status frame (as BlueBus does) */
#define ORANGEBUS_IBUS_CDC_FUNC_FLAG 0x80
/* "Discs loaded" bitmask and reported disc number */
#define ORANGEBUS_IBUS_CDC_DISC_LOADED_1 0x01
#define ORANGEBUS_IBUS_CDC_DISC_ALL 0x3F
/* Reporting disc 7 (which does not exist) makes the radio send a CDC command
 * for every disc button press - used for non-navigation UIs. */
#define ORANGEBUS_IBUS_CDC_DISC_NUMBER_VIRTUAL 0x07

/* --- Komendy i statusy emulatora TEL (telefonu) --- */
#define ORANGEBUS_IBUS_TEL_CMD_LED_STATUS 0x2B
#define ORANGEBUS_IBUS_TEL_CMD_STATUS 0x2C
#define ORANGEBUS_IBUS_TEL_CMD_TITLE_TEXT 0x23

#define ORANGEBUS_IBUS_TEL_STATUS_NONE 0x00
#define ORANGEBUS_IBUS_TEL_STATUS_POWER_HF 0x10
#define ORANGEBUS_IBUS_TEL_STATUS_POWER_CALL 0x35

#define ORANGEBUS_IBUS_TEL_LED_OFF 0x00
#define ORANGEBUS_IBUS_TEL_LED_RED_BLINK 0x03
#define ORANGEBUS_IBUS_TEL_LED_GREEN_BLINK 0x30
#define ORANGEBUS_IBUS_TEL_LED_GREEN_ON 0x10
#define ORANGEBUS_IBUS_TEL_LED_RED_ON 0x01

#define ORANGEBUS_IBUS_TEL_TITLE_DEFAULT 0x00
#define ORANGEBUS_IBUS_TEL_TITLE_ON_CALL 0x02
#define ORANGEBUS_IBUS_TEL_TITLE_OPT_SET 0x30

/* --- Stany zaplonu (IKE) --- */
#define ORANGEBUS_IBUS_IGNITION_OFF 0x00
#define ORANGEBUS_IBUS_IGNITION_KLR 0x01
#define ORANGEBUS_IBUS_IGNITION_KL15 0x03
#define ORANGEBUS_IBUS_IGNITION_KL50 0x07

/* --- GM (ZKE central locking) --- */
#define ORANGEBUS_IBUS_GM_CMD_REMOTE 0x72
/* The key-fob action is the HIGH nibble of the first data byte
 * (low nibble = key number), e.g. 0x12 = lock with key 2, 0x22 = unlock. */
#define ORANGEBUS_IBUS_GM_REMOTE_ACTION(db1) (((db1) >> 4) & 0x0F)
#define ORANGEBUS_IBUS_GM_REMOTE_LOCK 0x01
#define ORANGEBUS_IBUS_GM_REMOTE_UNLOCK 0x02

/* --- Komendy MID (wielofunkcyjny wyswietlacz) --- */
#define ORANGEBUS_IBUS_MID_CMD_MODE 0x20
#define ORANGEBUS_IBUS_MID_CMD_SET_MODE 0x27
#define ORANGEBUS_IBUS_MID_BUTTON_PRESS 0x31
#define ORANGEBUS_IBUS_MID_MAX_CHARS 24

/* --- Przyciski MFL (kierownica multifunkcyjna) --- */
/* MFL sends button events with CMD 0x3B and volume keys with CMD 0x32.
 * Next/Prev are also translated by the radio into CDC commands, so we only
 * act on the voice (R/T / speak) button here. */
#define ORANGEBUS_IBUS_MFL_CMD_BTN_PRESS 0x3B
#define ORANGEBUS_IBUS_MFL_CMD_VOL_PRESS 0x32
#define ORANGEBUS_IBUS_MFL_BTN_NEXT_REL 0x21
#define ORANGEBUS_IBUS_MFL_BTN_PREV_REL 0x28
#define ORANGEBUS_IBUS_MFL_BTN_VOICE_PRESS 0x80
#define ORANGEBUS_IBUS_MFL_BTN_VOICE_HOLD 0x90
#define ORANGEBUS_IBUS_MFL_BTN_VOICE_REL 0xA0
/* Volume data byte (both MFL and radio): bit0 = direction (1 = up),
 * high nibble = number of steps. */
#define ORANGEBUS_IBUS_VOL_DIR_UP_MASK 0x01
#define ORANGEBUS_IBUS_VOL_STEPS(db1) (((db1) >> 4) & 0x0F)

/* --- Komfort: centralny zamek (GM/ZKE) i swiatla (LCM) --- */
#define ORANGEBUS_IBUS_GLO_CMD_LOCK 0x0B
#define ORANGEBUS_IBUS_GLO_CMD_UNLOCK 0x0A
#define ORANGEBUS_IBUS_LCM_CMD_BLINK_ON 0x0C
#define ORANGEBUS_IBUS_LCM_CMD_BLINK_OFF 0x04
#define ORANGEBUS_IBUS_GM_CMD_MIRROR 0x64

/* --- DSP (procesor audio) --- */
#define ORANGEBUS_IBUS_DSP_CMD_CONFIG_SET 0x36
#define ORANGEBUS_IBUS_DSP_CFG_INPUT_RADIO 0xA1
#define ORANGEBUS_IBUS_DSP_CFG_INPUT_SPDIF 0xA0

/* --- Komendy GT (nawigacja graficzna / BMBT) --- */
#define ORANGEBUS_IBUS_CMD_GT_WRITE_TITLE 0x23
#define ORANGEBUS_IBUS_CMD_GT_WRITE_ZONE 0x62
#define ORANGEBUS_IBUS_CMD_GT_WRITE_INDEX 0x60
#define ORANGEBUS_IBUS_CMD_GT_CLEAR 0x63
#define ORANGEBUS_IBUS_CMD_GT_CHANGE_UI_REQ 0x20
#define ORANGEBUS_IBUS_CMD_GT_MENU_SELECT 0x31
#define ORANGEBUS_IBUS_CMD_GT_SCREEN_MODE_SET 0x45 /* GT: DB1 bit0 = 1 nav owns the screen, 0 radio */

/* --- MIR (Business Nav) - maks. dlugosc tekstu --- */
#define ORANGEBUS_IBUS_MIR_MAX_CHARS 11
/* RAD -> GT 0x23 layout byte the radio uses for its own CD text ("CD 7-..") */
#define ORANGEBUS_IBUS_RAD_TITLE_CDC_MIR 0xC4
/* Shows as a blank where a leading 0x20 would be dropped by the display */
#define ORANGEBUS_IBUS_RAD_SPACE_CHAR_ALT 0x9D

#endif
