/*
 * Types shared by the whole project: phone states, I-BUS message types,
 * display modes and the names of every module's data.
 *
 * The body/light module versions use the same names and numbering as BlueBus by Ted Salmon
 * (https://github.com/tedsalmon/BlueBus), firmware/application/lib/ibus.h
 * and lib/config.h. Copyright 2018 Ted Salmon, BlueBus License - see
 * THIRD_PARTY_NOTICES.md.
 */

#ifndef ORANGEBUS_TYPES_H
#define ORANGEBUS_TYPES_H

#include <stdint.h>
#include <stdbool.h>

/* --- Music connection state (A2DP: the Bluetooth music link) --- */
typedef enum {
    ORANGEBUS_A2DP_IDLE = 0,       /* no phone */
    ORANGEBUS_A2DP_CONNECTING,     /* a phone is connecting */
    ORANGEBUS_A2DP_CONNECTED,      /* connected, nothing playing yet */
    ORANGEBUS_A2DP_PLAYING,        /* music is playing */
    ORANGEBUS_A2DP_PAUSED,         /* music is paused */
} orangebus_a2dp_state_t;

/* --- Call connection state (HFP: the Bluetooth hands-free link) --- */
typedef enum {
    ORANGEBUS_HFP_IDLE = 0,        /* no phone connected for calls */
    ORANGEBUS_HFP_CONNECTED,       /* connected, no call */
    ORANGEBUS_HFP_AUDIO_OPEN,      /* call sound is going through us */
    ORANGEBUS_HFP_INCOMING,        /* the phone is ringing */
    ORANGEBUS_HFP_OUTGOING,        /* we are calling someone */
    ORANGEBUS_HFP_ACTIVE,          /* a call is in progress */
} orangebus_hfp_state_t;

/* --- Types of I-BUS message the application can be told about --- */
typedef enum {
    ORANGEBUS_IBUS_EVT_FIRST_FRAME = 0,   /* first valid message from another module since start-up */
    ORANGEBUS_IBUS_EVT_CDC_REQUEST,       /* radio -> CD changer command (0x38), status questions included */
    ORANGEBUS_IBUS_EVT_CDC_PING,          /* "CD changer, are you there?" (0x01) - already answered */
    ORANGEBUS_IBUS_EVT_MFL_BUTTON,        /* steering-wheel button (0x3B) */
    ORANGEBUS_IBUS_EVT_MFL_VOLUME,        /* steering-wheel volume buttons (0x32) */
    ORANGEBUS_IBUS_EVT_IGNITION_STATUS,   /* ignition state from the instrument cluster (0x11) */
    ORANGEBUS_IBUS_EVT_RAD_VOLUME,        /* radio volume knob in phone mode (0x32) */
    ORANGEBUS_IBUS_EVT_MID_BUTTON_PRESS,  /* button on the MID display */
    ORANGEBUS_IBUS_EVT_MID_MODE_CHANGE,   /* the MID display changed mode */
    ORANGEBUS_IBUS_EVT_BMBT_BUTTON_PRESS, /* button next to the navigation screen */
    ORANGEBUS_IBUS_EVT_GT_MENU_SELECT,    /* menu item chosen on the navigation screen */
    ORANGEBUS_IBUS_EVT_GT_CHANGE_UI_REQ,  /* the navigation screen asks to change what it shows */
    ORANGEBUS_IBUS_EVT_PDC_STATUS,        /* parking sensor message */
    ORANGEBUS_IBUS_EVT_GM_STATUS,         /* body module "I am here" reply (tells its version) */
    ORANGEBUS_IBUS_EVT_LM_STATUS,         /* light module "I am here" reply (tells its version) */
    ORANGEBUS_IBUS_EVT_DOOR_LOCK,         /* remote key lock/unlock button */
    ORANGEBUS_IBUS_EVT_RAD_CD_TEXT,       /* the radio wrote its own CD text on the MIR display (0x23 C4) */
    ORANGEBUS_IBUS_EVT_GT_SCREEN_MODE,    /* the navigation took over or gave back the screen (0x45) */
    ORANGEBUS_IBUS_EVT_COUNT,             /* number of types (not a real type) */
} orangebus_ibus_event_t;

/* A function called when a message of a given type arrives. It receives the
 * message's data bytes and how many there are. */
typedef void (*orangebus_ibus_cb_t)(uint8_t *data, uint8_t len);

/* --- Display modes: which kind of display the car's radio has --- */
typedef enum {
    ORANGEBUS_UI_MODE_CD53 = 1,   /* one-line radio display (e.g. Business CD) */
    ORANGEBUS_UI_MODE_BMBT = 2,   /* navigation screen with the on-board monitor */
    ORANGEBUS_UI_MODE_MID = 3,    /* multi-information display */
    ORANGEBUS_UI_MODE_MIR = 5,    /* Business navigation radio display (MIR) */
} orangebus_ui_mode_t;

/* --- Body control module (GM / ZKE) versions --- */
typedef enum {
    ORANGEBUS_COMFORT_GM_UNKNOWN = 0,
    ORANGEBUS_COMFORT_GM_ZKE3_GM1,
    ORANGEBUS_COMFORT_GM_ZKE3_GM5,
    ORANGEBUS_COMFORT_GM_ZKE5,
} orangebus_comfort_gm_variant_t;

/* --- Light control module (LCM / LSZ) versions --- */
typedef enum {
    ORANGEBUS_COMFORT_LM_UNKNOWN = 0,
    ORANGEBUS_COMFORT_LM_LME38,
    ORANGEBUS_COMFORT_LM_LCM,
    ORANGEBUS_COMFORT_LM_LCM_II,
    ORANGEBUS_COMFORT_LM_LSZ,
} orangebus_comfort_lm_variant_t;

/* Information about the current track, as sent by the phone. */
typedef struct {
    char title[81];
    char artist[81];
    char album[81];
} orangebus_metadata_t;

/* Names of each part's private data. Only the part itself knows what is
 * inside; everyone else just passes a pointer around. */
typedef struct audio_output_t audio_output_t;
typedef struct avrcp_controller_t avrcp_controller_t;
typedef struct a2dp_sink_t a2dp_sink_t;
typedef struct hfp_client_t hfp_client_t;
typedef struct cli_t cli_t;
typedef struct eq_processor_t eq_processor_t;
typedef struct spp_server_t spp_server_t;
typedef struct ibus_t ibus_t;
typedef struct ibus_config_t ibus_config_t;
typedef struct cdc_t cdc_t;
typedef struct tel_t tel_t;
typedef struct ui_cd53_t ui_cd53_t;
typedef struct ui_mir_t ui_mir_t;
typedef struct ui_mid_t ui_mid_t;
typedef struct ui_bmbt_t ui_bmbt_t;
typedef struct comfort_t comfort_t;

#endif
