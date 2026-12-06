/*
 * Which ESP32 pin is wired to what on the OrangeBus board, plus a few
 * hardware-related sizes and timings.
 *
 * The two power timings at the bottom are the values BlueBus by Ted Salmon
 * uses (https://github.com/tedsalmon/BlueBus),
 * firmware/application/handler/handler_common.h.
 * Copyright 2018 Ted Salmon, BlueBus License - see THIRD_PARTY_NOTICES.md.
 */

#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#include <stdint.h>

/* --- Digital audio (I2S): sound out to the DAC, microphone in from the
 *     PCM1808 --- */
#define ORANGEBUS_I2S_BCK 26        /* bit clock */
#define ORANGEBUS_I2S_WS 25         /* left/right channel clock */
#define ORANGEBUS_I2S_DATA 22       /* sound data out */
#define ORANGEBUS_I2S_MCLK 0        /* master clock */
#define ORANGEBUS_I2S_MIC_DATA 35   /* microphone data in */

/* --- I-BUS serial port (9600 baud, 8 data bits, even parity, 1 stop bit) --- */
#define ORANGEBUS_IBUS_TX 17   /* send */
#define ORANGEBUS_IBUS_RX 16   /* receive */

#define ORANGEBUS_IBUS_UART_NUM UART_NUM_2
#define ORANGEBUS_IBUS_BAUD 9600
/* Receive buffer size. Big enough for our own messages coming back after we
 * send several in a row (a navigation screen update is about 7 messages,
 * up to about 350 bytes), plus whatever other modules send meanwhile. */
#define ORANGEBUS_IBUS_RX_BUF_SIZE 1024
/* Send buffer size. Must be 0 or larger than 128 (the size of the chip's
 * own hardware buffer). Exactly 128 makes the serial port set-up fail and
 * the I-BUS would not work at all. */
#define ORANGEBUS_IBUS_TX_BUF_SIZE 256
#define ORANGEBUS_IBUS_MAX_PKT 64   /* longest I-BUS message we handle, in bytes */

/* --- Power control ---
 * GPIO27 goes through channel 3 of the level-shifter board (BOB-12009) to
 * the EN pin of the I-BUS line driver chip (ATA663254; the CS pin of the
 * Click board's mikroBUS socket).
 * High (let go) = stay powered. To switch off, EN is pulled low while the
 * send pin (GPIO17) is also low - see power_manager.c. Both pins must stay
 * below GPIO32, so they can be changed with one single write.
 * GPIO27 has no special start-up role and no resistor of its own. Never turn
 * on its internal pull-down resistor, and never use pin hold or deep sleep
 * on it: any of these could switch the board off by accident. */
#define ORANGEBUS_PWR_HOLD 27

/* Switch off after this long without any byte on the I-BUS
 * (BlueBus HANDLER_POWER_TIMEOUT_MILLIS). */
#define ORANGEBUS_PWR_TIMEOUT_MS     61000
/* How often the switch-off rule is checked (BlueBus HANDLER_INT_POWEROFF). */
#define ORANGEBUS_PWR_POLICY_MS       1000

#endif
