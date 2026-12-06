# Third-party notices

## BlueBus

OrangeBus is a new ESP32 firmware, but much of what it does in the car follows
the BlueBus project by Ted Salmon:

- Project: https://github.com/tedsalmon/BlueBus
- Copyright 2018 Ted Salmon
- License: BlueBus License (reproduced in full below)

No BlueBus source file was copied as a whole. The OrangeBus code was written
for different hardware (ESP32 + ESP-IDF instead of a PIC24 with a separate
Bluetooth chip), but some of it repeats BlueBus's rules, timings, message
layouts and constant values, and some functions are modelled on BlueBus
functions. Every source file that does this starts with a note saying which
BlueBus files it follows, and the comments name the matching BlueBus function
or constant where it helps.

| OrangeBus file | What it takes from BlueBus | BlueBus source |
| --- | --- | --- |
| `main/app/app.c`, `main/app/app_private.h` | Startup sequence on the first bus message, ignition handling, KL-99 mode (radio on with the key out), paging the last phone, steering-wheel and volume handling | `handler/handler_ibus.c`, `handler/handler_common.h`, `handler/handler_bt.c` |
| `main/board/board_config.h`, `main/power/power_manager.c`, `main/power/power_manager.h` | The rule and timings for switching the board off when the bus goes quiet | `handler.c` (`HandlerTimerPoweroff`), `handler/handler_common.h` |
| `main/emulator/cdc.c`, `main/emulator/cdc.h` | CD changer emulation: announce timing, status replies, echoing unknown commands | `handler/handler_ibus.c` (`HandlerIBusCDCStatus`), `lib/ibus.c` |
| `main/emulator/tel.c`, `main/emulator/tel.h` | Telephone emulation status bits and messages | `lib/ibus.c`, `lib/ibus.h` |
| `main/ibus/*` | I-BUS message layout, device addresses, command codes, receive error counters and how they are reported | `lib/ibus.c`, `lib/ibus.h` |
| `main/ui/ui_scroll.c`, `main/ui/ui_scroll.h` | How long text scrolls on the radio display and how fast | `ui/cd53.c` |
| `main/ui/ui_mir.*`, `main/ui/ui_cd53.*`, `main/ui/ui_mid.*`, `main/ui/ui_bmbt.*` | When the radio display may be written to and how to win it back from the radio | `ui/cd53.c`, `ui/mid.c`, `ui/bmbt.c` |
| `main/comfort/comfort.c`, `main/comfort/comfort.h` | Comfort features (blinkers, locks, mirrors) and how the body and light modules are told apart | `handler/handler_ibus.c`, `lib/ibus.c` |
| `main/common/orangebus_types.h` | Names and numbers of the display types and of the body and light module versions | `lib/ibus.h`, `lib/config.h` |
| `test/host_test/main/test_ibus_tx.c` | Some of the example messages used in the tests come from BlueBus's documentation | BlueBus documentation |

### BlueBus License

```
Copyright 2018 Ted Salmon <tass2001@gmail.com>

BlueBus License

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived from this software without specific prior written permission.

4. Redistribution of the hardware models must not be done for profit.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```
