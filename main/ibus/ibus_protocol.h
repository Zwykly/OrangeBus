/*
 * I-BUS message layout, module addresses and command codes.
 *
 * The I-BUS is the shared data line that BMW cars of this era use so the
 * radio, instrument cluster, steering wheel, lights and other modules can
 * talk to each other. Every message looks like this:
 *
 *   source | length | destination | command | data ... | checksum
 *
 * "length" counts everything after itself (destination, command, data and
 * checksum). The checksum is all the other bytes combined with XOR.
 *
 * Most of the addresses, command codes and values below are shared with the ones used by
 * BlueBus by Ted Salmon (https://github.com/tedsalmon/BlueBus),
 * firmware/application/lib/ibus.h. Copyright 2018 Ted Salmon, BlueBus
 * License - see THIRD_PARTY_NOTICES.md.
 */

#ifndef IBUS_PROTOCOL_H
#define IBUS_PROTOCOL_H

#include <stdint.h>

/* --- Position of each part within a message --- */
#define ORANGEBUS_IBUS_PKT_SRC 0
#define ORANGEBUS_IBUS_PKT_LEN 1
#define ORANGEBUS_IBUS_PKT_DST 2
#define ORANGEBUS_IBUS_PKT_CMD 3
#define ORANGEBUS_IBUS_PKT_DB1 4

/* --- Address of each module on the I-BUS --- */
#define ORANGEBUS_IBUS_DEV_GM 0x00     /* body control module (central locking, windows) */
#define ORANGEBUS_IBUS_DEV_CDC 0x18    /* CD changer - the module we pretend to be */
#define ORANGEBUS_IBUS_DEV_FUH 0x28    /* radio-controlled clock */
#define ORANGEBUS_IBUS_DEV_CCM 0x30    /* check control (warning messages) */
#define ORANGEBUS_IBUS_DEV_GT 0x3B     /* navigation computer / graphics stage */
#define ORANGEBUS_IBUS_DEV_DIA 0x3F    /* diagnostics tool */
#define ORANGEBUS_IBUS_DEV_EWS 0x44    /* immobiliser / ignition switch */
#define ORANGEBUS_IBUS_DEV_CID 0x46    /* central information display */
#define ORANGEBUS_IBUS_DEV_MFL 0x50    /* steering-wheel buttons */
#define ORANGEBUS_IBUS_DEV_IHK 0x5B    /* climate control */
#define ORANGEBUS_IBUS_DEV_PDC 0x60    /* parking sensors */
#define ORANGEBUS_IBUS_DEV_RAD 0x68    /* radio */
#define ORANGEBUS_IBUS_DEV_DSP 0x6A    /* sound processor (amplifier) */
#define ORANGEBUS_IBUS_DEV_SM0 0x72    /* seat memory */
#define ORANGEBUS_IBUS_DEV_SDRS 0x73   /* satellite radio */
#define ORANGEBUS_IBUS_DEV_CDCD 0x76   /* in-dash CD player */
#define ORANGEBUS_IBUS_DEV_NAVE 0x7F   /* navigation (Europe) */
#define ORANGEBUS_IBUS_DEV_IKE 0x80    /* instrument cluster (reports the ignition state) */
#define ORANGEBUS_IBUS_DEV_SES 0xB0    /* voice input system */
#define ORANGEBUS_IBUS_DEV_JNAV 0xBB   /* navigation (Japan) */
#define ORANGEBUS_IBUS_DEV_GLO 0xBF    /* "everyone": a message for all modules */
#define ORANGEBUS_IBUS_DEV_MID 0xC0    /* multi-information display (text display with buttons) */
#define ORANGEBUS_IBUS_DEV_TEL 0xC8    /* telephone - we pretend to be this too */
#define ORANGEBUS_IBUS_DEV_TCU 0xCA    /* telematics unit */
#define ORANGEBUS_IBUS_DEV_LCM 0xD0    /* light control module */
#define ORANGEBUS_IBUS_DEV_IRIS 0xE0   /* integrated radio information system */
#define ORANGEBUS_IBUS_DEV_ANZV 0xE7   /* front displays ("all displays") */
#define ORANGEBUS_IBUS_DEV_VM 0xED     /* video module (TV tuner) */
#define ORANGEBUS_IBUS_DEV_BMBT 0xF0   /* on-board monitor buttons (navigation screen) */
#define ORANGEBUS_IBUS_DEV_LOC 0xFF    /* "local" broadcast */

/* --- General commands --- */
#define ORANGEBUS_IBUS_CMD_CDC_REQUEST 0x38       /* radio -> CD changer: a command (play, stop...) */
#define ORANGEBUS_IBUS_CMD_CDC_RESPONSE 0x39      /* CD changer -> radio: its status */
#define ORANGEBUS_IBUS_CMD_VOL_CTRL 0x32          /* volume up/down */
#define ORANGEBUS_IBUS_CMD_MOD_STATUS_REQ 0x01    /* "are you there?" */
#define ORANGEBUS_IBUS_CMD_MOD_STATUS_RESP 0x02   /* "I am here" */
#define ORANGEBUS_IBUS_CMD_IKE_IGN_REQ 0x10       /* ask the instrument cluster for the ignition state */
#define ORANGEBUS_IBUS_CMD_IKE_IGN_RESP 0x11      /* the ignition state */

/* Data byte of an "I am here" reply. READY answers an "are you there?"
 * question; ANNOUNCE tells everyone we have just appeared (after start-up). */
#define ORANGEBUS_IBUS_MOD_STATUS_READY 0x00
#define ORANGEBUS_IBUS_MOD_STATUS_ANNOUNCE 0x01

/* --- Commands the radio sends to the CD changer --- */
#define ORANGEBUS_IBUS_CDC_CMD_GET_STATUS 0x00
#define ORANGEBUS_IBUS_CDC_CMD_STOP_PLAYING 0x01
#define ORANGEBUS_IBUS_CDC_CMD_PAUSE_PLAYING 0x02
#define ORANGEBUS_IBUS_CDC_CMD_START_PLAYING 0x03
#define ORANGEBUS_IBUS_CDC_CMD_SEEK 0x04
#define ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK_BL 0x05 /* track change as sent by Blaupunkt-made radios */
#define ORANGEBUS_IBUS_CDC_CMD_CD_CHANGE 0x06
#define ORANGEBUS_IBUS_CDC_CMD_SCAN 0x07
#define ORANGEBUS_IBUS_CDC_CMD_RANDOM_MODE 0x08
#define ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK 0x0A
/* Second data byte of both track-change commands: 0x00 = next, anything
 * else = previous. */
#define ORANGEBUS_IBUS_CDC_TRACK_NEXT 0x00

/* --- Status values the CD changer reports back to the radio --- */
#define ORANGEBUS_IBUS_CDC_STAT_STOP 0x00
#define ORANGEBUS_IBUS_CDC_STAT_PAUSE 0x01
#define ORANGEBUS_IBUS_CDC_STAT_PLAYING 0x02
#define ORANGEBUS_IBUS_CDC_STAT_FAST_REV 0x04
#define ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY 0x02
#define ORANGEBUS_IBUS_CDC_FUNC_PLAYING 0x09
#define ORANGEBUS_IBUS_CDC_FUNC_PAUSE 0x0C
#define ORANGEBUS_IBUS_CDC_FUNC_SCAN_MODE 0x19
#define ORANGEBUS_IBUS_CDC_FUNC_RANDOM_MODE 0x29
/* Extra bit added to the "function" byte of every status reply, as BlueBus
 * does. */
#define ORANGEBUS_IBUS_CDC_FUNC_FLAG 0x80
/* Which discs are "loaded" (one bit per disc) */
#define ORANGEBUS_IBUS_CDC_DISC_LOADED_1 0x01
#define ORANGEBUS_IBUS_CDC_DISC_ALL 0x3F
/* We report disc 7, which does not exist. The radio then sends us a command
 * for every disc button press, which the display modes without navigation
 * can use as extra buttons. */
#define ORANGEBUS_IBUS_CDC_DISC_NUMBER_VIRTUAL 0x07

/* --- Telephone: commands and status values --- */
#define ORANGEBUS_IBUS_TEL_CMD_LED_STATUS 0x2B    /* phone light on the radio */
#define ORANGEBUS_IBUS_TEL_CMD_STATUS 0x2C        /* phone status */
#define ORANGEBUS_IBUS_TEL_CMD_TITLE_TEXT 0x23    /* text on the display */

#define ORANGEBUS_IBUS_TEL_STATUS_NONE 0x00         /* no phone */
#define ORANGEBUS_IBUS_TEL_STATUS_POWER_HF 0x10     /* phone on, hands-free ready */
#define ORANGEBUS_IBUS_TEL_STATUS_POWER_CALL 0x35   /* phone on, call in progress */

#define ORANGEBUS_IBUS_TEL_LED_OFF 0x00
#define ORANGEBUS_IBUS_TEL_LED_RED_BLINK 0x03
#define ORANGEBUS_IBUS_TEL_LED_GREEN_BLINK 0x30
#define ORANGEBUS_IBUS_TEL_LED_GREEN_ON 0x10
#define ORANGEBUS_IBUS_TEL_LED_RED_ON 0x01

/* Where and how display text is shown */
#define ORANGEBUS_IBUS_TEL_TITLE_DEFAULT 0x00
#define ORANGEBUS_IBUS_TEL_TITLE_ON_CALL 0x02
#define ORANGEBUS_IBUS_TEL_TITLE_OPT_SET 0x30

/* --- Ignition states reported by the instrument cluster --- */
#define ORANGEBUS_IBUS_IGNITION_OFF 0x00    /* key out or in position 0 */
#define ORANGEBUS_IBUS_IGNITION_KLR 0x01    /* accessory position */
#define ORANGEBUS_IBUS_IGNITION_KL15 0x03   /* ignition on */
#define ORANGEBUS_IBUS_IGNITION_KL50 0x07   /* engine cranking */

/* --- Body module: remote key --- */
#define ORANGEBUS_IBUS_GM_CMD_REMOTE 0x72   /* a remote key button was pressed */
/* The button is in the upper four bits of the first data byte, the key number
 * in the lower four. For example 0x12 = lock with key 2, 0x22 = unlock
 * with key 2. */
#define ORANGEBUS_IBUS_GM_REMOTE_ACTION(db1) (((db1) >> 4) & 0x0F)
#define ORANGEBUS_IBUS_GM_REMOTE_LOCK 0x01
#define ORANGEBUS_IBUS_GM_REMOTE_UNLOCK 0x02

/* --- MID (multi-information display) commands --- */
#define ORANGEBUS_IBUS_MID_CMD_MODE 0x20
#define ORANGEBUS_IBUS_MID_CMD_SET_MODE 0x27
#define ORANGEBUS_IBUS_MID_BUTTON_PRESS 0x31
#define ORANGEBUS_IBUS_MID_MAX_CHARS 24   /* characters that fit on the MID text line */

/* --- Steering-wheel buttons (MFL) --- */
/* Buttons arrive with command 0x3B, volume keys with 0x32. The radio also
 * turns next/previous into CD changer commands, so we only act on the voice
 * (R/T) button ourselves. */
#define ORANGEBUS_IBUS_MFL_CMD_BTN_PRESS 0x3B
#define ORANGEBUS_IBUS_MFL_CMD_VOL_PRESS 0x32
#define ORANGEBUS_IBUS_MFL_BTN_NEXT_REL 0x21
#define ORANGEBUS_IBUS_MFL_BTN_PREV_REL 0x28
#define ORANGEBUS_IBUS_MFL_BTN_VOICE_PRESS 0x80   /* R/T pressed */
#define ORANGEBUS_IBUS_MFL_BTN_VOICE_HOLD 0x90    /* R/T held down */
#define ORANGEBUS_IBUS_MFL_BTN_VOICE_REL 0xA0     /* R/T released */
/* Volume data byte (from the steering wheel and from the radio): the lowest
 * bit is the direction (1 = up), the upper four bits the number of steps. */
#define ORANGEBUS_IBUS_VOL_DIR_UP_MASK 0x01
#define ORANGEBUS_IBUS_VOL_STEPS(db1) (((db1) >> 4) & 0x0F)

/* --- Comfort features: central locking (body module) and lights (LCM) --- */
#define ORANGEBUS_IBUS_GLO_CMD_LOCK 0x0B
#define ORANGEBUS_IBUS_GLO_CMD_UNLOCK 0x0A
#define ORANGEBUS_IBUS_LCM_CMD_BLINK_ON 0x0C
#define ORANGEBUS_IBUS_LCM_CMD_BLINK_OFF 0x04
#define ORANGEBUS_IBUS_GM_CMD_MIRROR 0x64

/* --- Sound processor (DSP) --- */
#define ORANGEBUS_IBUS_DSP_CMD_CONFIG_SET 0x36
#define ORANGEBUS_IBUS_DSP_CFG_INPUT_RADIO 0xA1   /* play the radio's analog input */
#define ORANGEBUS_IBUS_DSP_CFG_INPUT_SPDIF 0xA0   /* play the digital input */

/* --- Navigation screen (GT / on-board monitor) commands --- */
#define ORANGEBUS_IBUS_CMD_GT_WRITE_TITLE 0x23
#define ORANGEBUS_IBUS_CMD_GT_WRITE_ZONE 0x62
#define ORANGEBUS_IBUS_CMD_GT_WRITE_INDEX 0x60
#define ORANGEBUS_IBUS_CMD_GT_CLEAR 0x63
#define ORANGEBUS_IBUS_CMD_GT_CHANGE_UI_REQ 0x20
#define ORANGEBUS_IBUS_CMD_GT_MENU_SELECT 0x31
#define ORANGEBUS_IBUS_CMD_GT_SCREEN_MODE_SET 0x45 /* who owns the screen: lowest bit 1 = navigation, 0 = radio */

/* --- MIR radio display (Business navigation) --- */
#define ORANGEBUS_IBUS_MIR_MAX_CHARS 11   /* characters that fit on the display */
/* Layout byte the radio uses when it writes its own CD text ("CD 7-..") */
#define ORANGEBUS_IBUS_RAD_TITLE_CDC_MIR 0xC4
/* A character the display shows as a blank. Used at the start of a line,
 * where the display would drop a normal space. */
#define ORANGEBUS_IBUS_RAD_SPACE_CHAR_ALT 0x9D

#endif
