# GPS test on ChibiOS (STM32F407G-DISC1, NEO-6M)

Same job as `../GPS_NEO6M_test`, but on ChibiOS, the operating system under ArduPilot, and built with the ChibiOS copy of the ArduPilot folder.
It uses the same pins as the flight firmware: GPS TX -> PD9 (P1-41), GPS RX <- PD8 (P1-40), USART3. VCC is P2-3 (5V), GND is P2-49.

First it checks both wires with the pull resistors of the chip:

| Result | Meaning |
|---|---|
| SIGNAL | the GPS talks on this wire |
| held high | the GPS has power |
| LOADED | connected, but the GPS has no power, or a short to GND |
| OPEN | nothing connected |

If PD9 is silent it listens on all pins of the ports A to E, this finds a GPS on the wrong pin. During these 2.5 s the ST-LINK cannot connect.

Then it looks for the baud rate, checks the checksums, asks the GPS a question (proves the wire to its RX pin) and reports satellites and fix.
It never writes the position into the report.

    make                      # needs arm-none-eabi-gcc; CHIBIOS=<path> for another ChibiOS copy
    # write build/gps_chibios.bin to 0x08010000, the ArduPilot bootloader and the parameters stay

The report is the text in `gps_log` (RAM, 6144 bytes, address: `arm-none-eabi-nm build/gps_chibios.elf | grep gps_log`), read it over the ST-LINK (CN1).
LEDs: red = no GPS, green blinking = data, blue = position fix.

Run on the board on 2 Jan 2027: starts and reports. Only the result OPEN has been seen so far.
