/*
 * I-BUS driver: sends and receives messages on the car's I-BUS data line.
 *
 * Incoming messages are checked and handed to the callback registered for
 * their type. Outgoing messages get their length and checksum added here.
 *
 * The receive error counters are inspired by BlueBus by Ted Salmon
 * (https://github.com/tedsalmon/BlueBus), firmware/application/lib/ibus.c.
 * Copyright 2018 Ted Salmon, BlueBus License - see THIRD_PARTY_NOTICES.md.
 */

#ifndef IBUS_H
#define IBUS_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "orangebus.h"

/* Counters for everything received since start-up, similar to BlueBus's ERR_LEN,
 * ERR_CHK and ERR_TMO counters and UARTReportErrors. They help tell a wiring
 * fault ("nothing arrives at all") apart from a noisy line ("bytes arrive but
 * are damaged"). */
typedef struct {
    uint32_t bytes;        /* bytes received */
    uint32_t frames;       /* complete, valid messages from other modules */
    uint32_t echoes;       /* our own messages heard back (we hear everything we send) */
    uint32_t badLen;       /* thrown away: the length byte made no sense */
    uint32_t badCrc;       /* thrown away: the checksum did not match */
    uint32_t timeouts;     /* thrown away: a message stopped half-way */
    uint32_t parityErrs;   /* bytes that failed their parity check */
    uint32_t framingErrs;  /* bytes that did not end correctly */
    uint32_t breaks;       /* the line was held low for longer than one byte */
    uint32_t overflows;    /* bytes lost because they came in faster than we read them */
} ibus_rx_stats_t;

/* Creates the driver. Returns NULL if there is not enough memory. */

ibus_t *ibus_create(ibus_config_t *config);
void ibus_destroy(ibus_t *ibus);
/* Sets up the serial port and pins that connect to the I-BUS. */
esp_err_t ibus_init(ibus_t *ibus);
/* Reads everything received so far and handles each complete message. */
void ibus_process(ibus_t *ibus);
/* Waits until new data arrives or timeout_ms passes. True if data arrived. */
bool ibus_wait_for_data(ibus_t *ibus, uint32_t timeout_ms);
/* Sets the function to call when a message of the given type arrives. */
void ibus_register_callback(ibus_t *ibus, orangebus_ibus_event_t event, orangebus_ibus_cb_t cb);
/* Sends one message. Length and checksum are added automatically. */
void ibus_send_packet(ibus_t *ibus, uint8_t src, uint8_t dst, uint8_t cmd, const uint8_t *data, uint8_t dataLen);
/* Ready-made messages. Each builds one specific message and sends it. */
void ibus_send_cdc_status(ibus_t *ibus, uint8_t status, uint8_t function,
                          uint8_t discsLoaded, uint8_t discNumber);
void ibus_send_module_status(ibus_t *ibus, uint8_t src, uint8_t dst, uint8_t status);
void ibus_send_module_status_request(ibus_t *ibus, uint8_t src, uint8_t dst);
void ibus_send_ike_ignition_request(ibus_t *ibus);
void ibus_send_tel_status(ibus_t *ibus, uint8_t status);
void ibus_send_tel_led_status(ibus_t *ibus, uint8_t ledStatus);
void ibus_send_tel_title_text(ibus_t *ibus, uint8_t titleType, const char *text, uint8_t options);
void ibus_send_mid_text(ibus_t *ibus, uint8_t cmd, const char *text, uint8_t len);
void ibus_send_mid_set_mode(ibus_t *ibus, uint8_t mode, uint8_t type);
void ibus_send_gt_title(ibus_t *ibus, const char *text);
void ibus_send_gt_write_zone(ibus_t *ibus, uint8_t zone, const char *text);
void ibus_send_gt_write_index(ibus_t *ibus, uint8_t index, const char *text);
void ibus_send_gt_clear(ibus_t *ibus);
void ibus_send_business_nav_title(ibus_t *ibus, const char *text);
void ibus_send_dsp_config(ibus_t *ibus, uint8_t mode);
/* For testing: handles a made-up message as if another module had sent it.
 * Nothing is sent on the bus. Call from the car loop only. */
void ibus_inject_packet(ibus_t *ibus, uint8_t src, uint8_t dst, uint8_t cmd, const uint8_t *data, uint8_t dataLen);
/* When the last valid message from another module arrived, in ms since
 * start-up (start-up time if none yet). */
uint32_t ibus_get_last_rx_ms(const ibus_t *ibus);
/* When the last message from the radio arrived (made-up test messages
 * count too), in ms since start-up. Used to end KL-99 mode, like BlueBus
 * radLastMessage. */
uint32_t ibus_get_last_rad_ms(const ibus_t *ibus);
/* When the last byte of any kind arrived, our own echoes included, in ms
 * since start-up (0 = never). */
uint32_t ibus_get_last_rx_byte_ms(const ibus_t *ibus);
/* Copies the receive counters. Returns false if the serial port is not set
 * up. */
bool ibus_get_rx_stats(const ibus_t *ibus, ibus_rx_stats_t *out);
/* Current level of the receive pin: 1 = line idle (normal), 0 = line held
 * low (someone is sending, or the line is stuck). */
int ibus_get_rx_pin_level(void);
/* In debug mode the driver stops reading the bus and only logs what it would
 * send, so the serial port can be used for other tests. */
bool ibus_is_debug_mode(const ibus_t *ibus);
void ibus_set_debug_mode(ibus_t *ibus, bool enabled);
/* Calculates the checksum of a message (all bytes combined with XOR). */
uint8_t ibus_crc(const uint8_t *buf, uint8_t len);

#endif
