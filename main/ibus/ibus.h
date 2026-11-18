#ifndef IBUS_H
#define IBUS_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "orangebus.h"

/* RX health counters since boot (like BlueBus ERR_LEN/ERR_CHK/ERR_TMO and
 * UARTReportErrors). They tell "nothing reaches the RX pin" apart from
 * "bytes arrive but are garbled". */
typedef struct {
    uint32_t bytes;        /* raw bytes read from the UART */
    uint32_t frames;       /* valid frames from other modules */
    uint32_t echoes;       /* our own frames looped back by the transceiver */
    uint32_t badLen;       /* resync: impossible length byte */
    uint32_t badCrc;       /* resync: checksum mismatch */
    uint32_t timeouts;     /* partial frame dropped after an inter-byte gap */
    uint32_t parityErrs;   /* UART parity errors (8E1) */
    uint32_t framingErrs;  /* UART framing errors (bad stop bit) */
    uint32_t breaks;       /* line held low for longer than a byte */
    uint32_t overflows;    /* RX FIFO / ring buffer overflow */
} ibus_rx_stats_t;

ibus_t *ibus_create(ibus_config_t *config);
void ibus_destroy(ibus_t *ibus);
esp_err_t ibus_init(ibus_t *ibus);
void ibus_process(ibus_t *ibus);
bool ibus_wait_for_data(ibus_t *ibus, uint32_t timeout_ms);
void ibus_register_callback(ibus_t *ibus, orangebus_ibus_event_t event, orangebus_ibus_cb_t cb);
void ibus_send_packet(ibus_t *ibus, uint8_t src, uint8_t dst, uint8_t cmd, const uint8_t *data, uint8_t dataLen);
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
/* Tick time (ms) of the last valid frame from another module (boot time if none). */
/* Debug: dispatch a fake frame from another module. ibus_task only. */
void ibus_inject_packet(ibus_t *ibus, uint8_t src, uint8_t dst, uint8_t cmd, const uint8_t *data, uint8_t dataLen);
uint32_t ibus_get_last_rx_ms(const ibus_t *ibus);
/* Tick time (ms) of the last frame from the radio, injected ones included
 * (boot time if none). Drives the KL-99 timeout, like BlueBus radLastMessage. */
uint32_t ibus_get_last_rad_ms(const ibus_t *ibus);
/* Tick time (ms) of the last raw byte on RX, echoes included (0 = never). */
uint32_t ibus_get_last_rx_byte_ms(const ibus_t *ibus);
/* Copies the RX counters. False when the UART is not installed. */
bool ibus_get_rx_stats(const ibus_t *ibus, ibus_rx_stats_t *out);
/* Current level of the RX pin (1 = idle/recessive, 0 = dominant/stuck low). */
int ibus_get_rx_pin_level(void);
bool ibus_is_debug_mode(const ibus_t *ibus);
void ibus_set_debug_mode(ibus_t *ibus, bool enabled);
uint8_t ibus_crc(const uint8_t *buf, uint8_t len);

#endif
