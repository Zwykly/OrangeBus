#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#include <stdint.h>

/* --- I2S - wyjscie audio DAC / wejscie mikrofonu PCM1808 --- */
#define ORANGEBUS_I2S_BCK 26
#define ORANGEBUS_I2S_WS 25
#define ORANGEBUS_I2S_DATA 22
#define ORANGEBUS_I2S_MCLK 0
#define ORANGEBUS_I2S_MIC_DATA 35

/* --- I-BUS UART (9600 8E1) --- */
#define ORANGEBUS_IBUS_TX 17
#define ORANGEBUS_IBUS_RX 16

#define ORANGEBUS_IBUS_UART_NUM UART_NUM_2
#define ORANGEBUS_IBUS_BAUD 9600
/* Holds the echoes of a whole TX burst sent from ibus_task (BMBT dashboard:
 * ~7 frames, up to ~350 bytes) plus foreign traffic arriving meanwhile. */
#define ORANGEBUS_IBUS_RX_BUF_SIZE 1024
/* uart_driver_install() requires TX > 128 (the HW FIFO) or 0; 128 makes the
 * install fail and leaves the I-BUS dead (no RX, no TX). */
#define ORANGEBUS_IBUS_TX_BUF_SIZE 256
#define ORANGEBUS_IBUS_MAX_PKT 64

/* --- Power gating: GPIO27 -> BOB-12009 ch3 -> ATA663254 EN (Click mikroBUS CS) ---
 * released/high = stay powered. Power-off = EN low while TXD (GPIO17) is low,
 * see power_manager.c. Both pins must stay below GPIO32 (single W1TC write).
 * GPIO27 is not a strapping pin and has no default pull: never enable its
 * internal pull-down, never use gpio_hold_en() or deep sleep on it. */
#define ORANGEBUS_PWR_HOLD 27

/* BlueBus HANDLER_POWER_TIMEOUT_MILLIS: no I-BUS byte for this long -> power off. */
#define ORANGEBUS_PWR_TIMEOUT_MS     61000
/* BlueBus HANDLER_INT_POWEROFF: the policy runs (and EN toggles) once a second. */
#define ORANGEBUS_PWR_POLICY_MS       1000

#endif
