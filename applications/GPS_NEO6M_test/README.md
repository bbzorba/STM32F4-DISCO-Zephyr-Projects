# GPS_NEO6M_test

Checks the NEO-6M GPS on the dotted sensor board of the STM32F407G-DISC1, before ArduPilot is used. The pins are those of the ArduPilot hwdef.

| GPS | DISC1 | Function |
|---|---|---|
| VCC | P2-3 | 5V |
| GND | P2-49 | GND |
| RX | P1-40 (PD8) | USART3 TX |
| TX | P1-41 (PD9) | USART3 RX |

The app runs behind the ArduPilot bootloader (flash from 0x08010000). Bootloader and ArduPilot parameters are not touched.
To go back, upload `arducopter.apj` the same way.

## Build, upload, read

One cable is enough: micro-USB, CN5. On Linux:

```sh
make build COMPILE_DIR=applications/GPS_NEO6M_test
python3 tools/sensor_test.py upload applications/GPS_NEO6M_test/build/gps_test.apj <ardupilot>/Tools/scripts/uploader.py
python3 tools/sensor_test.py monitor
```

Zephyr 3.7 does not build with every newer SDK; SDK 0.17.3 works.

## Report

| Step | Meaning |
|---|---|
| 1 GPS data on PD9 | wire GPS TX to PD9, power and GND are good. The baud rate is searched |
| 2 Text without errors | checksums of the NMEA sentences |
| 3 GPS answers on PD8 | the app asks for the version (UBX-MON-VER) and for PUBX,00. An answer proves the wire PD8 to GPS RX |
| 4 to 6 Time, satellites, fix | antenna and sky. A cold start takes minutes, at a window or outside |

If nothing arrives, the app looks at both pins and names the likely fault: no power, open wire, or RX and TX swapped.

Keys, each followed by Enter: `p` shows or hides the position (hidden at start), `r` starts again.
LEDs: green toggles with data, blue = fix, red = no data.

## Tests without hardware

* `test/test_gps_parse.c`: parser test on the PC, the command is in its first line.
* `sim/`: build for the Renode simulator, console on USART2:
  `west build -b stm32f4_disco applications/GPS_NEO6M_test -d applications/GPS_NEO6M_test/build-sim -- -DEXTRA_DTC_OVERLAY_FILE=sim/sim.overlay -DEXTRA_CONF_FILE=sim/sim.conf`

Not covered by them: USB, the start from the bootloader, the baud rate search and the detection of swapped wires.
