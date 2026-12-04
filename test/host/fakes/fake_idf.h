/* Controls for the fake ESP-IDF layer the host tests link against. */
#ifndef FAKE_IDF_H
#define FAKE_IDF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FAKE_TX_MAX_FRAMES 64
#define FAKE_TX_MAX_LEN 64

/* Clears the clock, UART buffers, GPIO levels and config. */
void fake_reset(void);

/* Clock (ms). xTaskGetTickCount() is this / 10, as on the board. */
void fake_set_ms(uint32_t ms);
void fake_advance_ms(uint32_t ms);
uint32_t fake_ms(void);

/* UART RX: bytes handed out by uart_read_bytes(). */
void fake_uart_feed(const uint8_t *bytes, size_t len);
size_t fake_uart_rx_pending(void);
/* When set, every TX write is also queued on RX, like the transceiver echo. */
void fake_uart_set_loopback(bool on);

/* UART TX: one entry per uart_write_bytes() call (the driver writes whole frames). */
int fake_tx_count(void);
const uint8_t *fake_tx_frame(int index, uint8_t *len);
void fake_tx_clear(void);

/* GPIO output level last written (-1 = never written). */
int fake_gpio_level(int pin);
/* Value returned by gpio_get_level() for a pin nobody drives. */
void fake_gpio_set_input(int pin, int level);
bool fake_gpio_is_output(int pin);

/* Values returned by ibus_config_get(); unknown keys read 0. */
void fake_config_set(const char *key, uint8_t value);

#endif
