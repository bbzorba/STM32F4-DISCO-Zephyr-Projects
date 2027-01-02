# Architecture

Seven small Zephyr RTOS (v3.7.0) applications for the STM32F4 Discovery board (STM32F407). Each app is built alone into one image.
How to set up and use the workspace: [README.md](README.md).

| App (`applications/`) | What it does | Hardware used |
|---|---|---|
| `Threaded_Button_LED_Blink` | Two threads: poll the button, run the LEDs | Button, 4 LEDs |
| `Intr_Btn_LED_Blink` | Each button press toggles all LEDs, interrupt driven | Button, 4 LEDs |
| `Intr_Btn_LED_Blink_pressed` | LEDs are on only while the button is held, interrupt driven | Button, 4 LEDs |
| `LIS302_accel_test` | Reads the on-board accelerometer and prints the values | SPI1 |
| `PX4_Takeoff_and_Land_simple` | Sends a fixed takeoff and land sequence to PX4 (MAVLink v1) | USART3 |
| `PX4_Takeoff_and_Land` | The same mission as a state machine under a small EDF scheduler | USART3 |
| `GPS_NEO6M_test` | Checks the wiring of a NEO-6M GPS step by step, report over USB (CN5). Runs behind the ArduPilot bootloader | USART3 (PD8, PD9), USB OTG FS, LEDs |

## 1. Block diagram

```mermaid
flowchart LR
    PC["PC<br/>west, OpenOCD"]
    subgraph BOARD["STM32F4 Discovery"]
        STL["ST-LINK"]
        subgraph MCU["STM32F407"]
            APP["One application<br/>+ Zephyr kernel and drivers"]
        end
        BTN["User button"]
        LEDS["4 user LEDs"]
        ACC["Accelerometer<br/>LIS302DL or LIS3DSH"]
    end
    PX4["PX4 flight controller<br/>TELEM1"]
    CON["Serial console adapter"]

    PC -- "USB" --> STL
    STL -- "SWD" --> APP
    BTN -- "PA0, active high" --> APP
    APP -- "PD12 PD13 PD14 PD15" --> LEDS
    APP -- "SPI1: PA5 PA6 PA7, CS PE3" --> ACC
    APP -- "USART3 PB10 TX, PB11 RX<br/>57600, MAVLink v1" --> PX4
    PX4 --> APP
    APP -- "USART2 PA2 / PA3, 115200" --> CON
```

## 2. Workspace and build

| Path | Content |
|---|---|
| `applications/<app>/` | `CMakeLists.txt`, `prj.conf`, `src/`, optional `app.overlay` and `inc/` |
| `Makefile` | Wrapper around `west`; `COMPILE_DIR` selects the app |
| `west.yml`, `manifest-local/west.yml` | Zephyr v3.7.0 and its modules |
| `zephyr/`, `modules/`, `bootloader/` | Third party, fetched by `west` |
| `tools/prepare_build_dir.py`, `clean_build_dir.py` | Remove stale or old build folders |

```mermaid
flowchart LR
    MK["make build"] --> PRE["prepare_build_dir.py<br/>remove stale build folder"]
    PRE --> W["west build -b stm32f4_disco"]
    BRD["board devicetree<br/>+ app.overlay"] --> W
    CFG["board defconfig<br/>+ prj.conf"] --> W
    SRC["app sources<br/>+ Zephyr"] --> W
    W -- "CMake, Ninja, Zephyr SDK" --> OUT["build/zephyr/<br/>zephyr.elf, .hex, .bin"]
```

The output is in `applications/<app>/build/`. `make` runs `west build --pristine=auto`.

| `prj.conf` options | Apps |
|---|---|
| `GPIO` | The three button apps |
| `GPIO`, `TICKLESS_KERNEL` | The two `Intr_Btn` apps |
| `SPI`, `GPIO` | `LIS302_accel_test` |
| `SERIAL`, `UART_INTERRUPT_DRIVEN`, `MAIN_STACK_SIZE=4096` | The two PX4 apps |

## 3. Flash and memory

- `make flash` runs `west flash`. The board's default runner is OpenOCD over the on-board ST-LINK (J-Link is also configured).
- The image is linked for the start of flash, `0x08000000`. The chip has 1 MB flash and 128 KB SRAM (plus CCM RAM).
- No application bootloader is used (`CONFIG_BOOTLOADER_MCUBOOT` is not set), so there are no slots and no over-the-air update.
  The `bootloader/` folder is the MCUboot module that `west` fetches.

## 4. Start

1. Reset. The Cortex-M takes the stack pointer and reset vector from the vector table of the image.
2. `z_arm_reset` (`arch/arm/core/cortex_m/reset.S`) does early CPU setup and calls `z_prep_c`.
3. `z_prep_c` sets the vector table address, clears `.bss`, copies `.data`, sets up interrupts and calls `z_cstart`.
4. `z_cstart` runs the `EARLY`, `PRE_KERNEL_1` and `PRE_KERNEL_2` init levels. This starts the drivers and the clock:
   HSE 8 MHz through the PLL gives 168 MHz (board devicetree).
5. The kernel switches to the main thread. It runs `POST_KERNEL` and `APPLICATION` init and then calls the app's `main()`.

## 5. Activity diagrams

### Threaded_Button_LED_Blink

`main` sets up the pins, starts two threads of equal priority (5) and then only sleeps. The threads share one atomic flag.

```mermaid
flowchart TD
    M(["main"]) --> I["Configure 4 LEDs and button<br/>(pull-down)"]
    I --> C["Start button thread and LED thread"]
    C --> B1["Button thread:<br/>read pin, set flag,<br/>print on change"]
    B1 --> B2["sleep 20 ms"]
    B2 --> B1
    C --> L1{"LED thread:<br/>flag set?"}
    L1 -- yes --> ON["All LEDs on, sleep 50 ms"]
    ON --> L1
    L1 -- no --> T["Toggle the 4 LEDs one by one,<br/>250 ms each, stop early if flag set"]
    T --> L1
```

### Intr_Btn_LED_Blink and Intr_Btn_LED_Blink_pressed

Both wait on a semaphore that the button interrupt gives. They differ only in what a confirmed press and release do.

```mermaid
flowchart TD
    S(["main"]) --> I["Configure LEDs, button and callback<br/>interrupt on press edge"]
    I --> W["Wait for semaphore<br/>(CPU can sleep)"]
    ISR(["button ISR"]) -- "give semaphore" --> W
    W --> D["Sleep 30 ms (debounce), read pin"]
    D --> OK{"Level matches<br/>expected state?"}
    OK -- no --> W
    OK -- yes --> ST{"Waiting for release?"}
    ST -- no --> P["Press: toggle LEDs<br/>(_pressed app: LEDs on)<br/>then interrupt on release edge"]
    ST -- yes --> R["Release: _pressed app turns LEDs off<br/>then interrupt on press edge"]
    P --> W
    R --> W
```

If a GPIO call fails, `main` prints an error and returns.

### LIS302_accel_test

`lis302_accel.c` sets SPI1 to 400 kHz, mode 3, and reads `WHO_AM_I` (0x0F): `0x3B` is LIS302DL, `0x3F` is LIS3DSH.

```mermaid
flowchart TD
    S(["main"]) --> I{"SPI ready and<br/>known sensor?"}
    I -- no --> F["Print init failed, return"]
    I -- yes --> R["Read sample"]
    R --> C{"Result?"}
    C -- "no new data (LIS3DSH)" --> W1["sleep 10 ms"]
    C -- error --> W2["print, sleep 50 ms"]
    C -- ok --> P["Print raw values<br/>(LIS3DSH: also mg)"]
    P --> W3["sleep 50 ms"]
    W1 --> R
    W2 --> R
    W3 --> R
```

### PX4 apps: shared parts

The USART3 receive interrupt puts bytes into a 256 byte ring buffer. A byte parser reads MAVLink v1 frames (start byte `0xFE`)
and checks their CRC. MAVLink v2 frames are not parsed. Frames are sent as system id 255 with blocking `uart_poll_out`.
The commands are `DO_SET_MODE` (176), `ARM_DISARM` (400), `TAKEOFF` (22) and `LAND` (21).

### PX4_Takeoff_and_Land_simple

One thread runs the steps in order. While it waits it reads the buffer every 100 ms and sends a heartbeat every second.

```mermaid
flowchart TD
    S(["main"]) --> HB{"HEARTBEAT from PX4?"}
    HB -- no --> SH["Send heartbeat,<br/>listen 1 s"]
    SH --> HB
    HB -- yes --> M["Set AUTO mode, wait 5 s"]
    M --> A["Arm, wait 5 s"]
    A --> T["Takeoff 10 m, wait 5 s,<br/>wait for ACK up to 30 s"]
    T --> H["Hover 5 s"]
    H --> L["Land, wait 5 s,<br/>wait for ACK up to 30 s"]
    L --> D["Disarm, mission complete"]
```

A rejected or missing acknowledgement is printed, and the sequence continues.

### PX4_Takeoff_and_Land

One loop calls a cooperative Earliest Deadline First scheduler every 1 ms. A task that ends late prints a warning.

| Task | Period | Deadline | Work |
|---|---|---|---|
| `rx_parse` | 50 ms | 40 ms | Parse the received bytes |
| `mission` | 500 ms | 450 ms | One step of the state machine |
| `heartbeat` | 1000 ms | 900 ms | Send a heartbeat |

```mermaid
flowchart TD
    L(["every 1 ms"]) --> A["Mark due tasks ready"]
    A --> R{"Any ready?"}
    R -- no --> L
    R -- yes --> E["Run the one with the<br/>earliest deadline"]
    E --> N["Set next wake time,<br/>warn if late"]
    N --> L
```

Mission state machine (one step per `mission` run):

```mermaid
flowchart TD
    I(["IDLE"]) --> SM["SET_MODE: send AUTO"]
    SM --> WM{"WAIT_MODE_ACK"}
    WM -- rejected --> SM
    WM -- accepted --> AR["ARM: send arm"]
    AR --> WA{"WAIT_ARM_ACK"}
    WA -- rejected --> AR
    WA -- accepted --> TO["TAKEOFF: send 10 m"]
    TO --> CL{"CLIMBING:<br/>altitude 9 m or more?"}
    CL -- no --> CL
    CL -- yes --> HV["HOVERING: 3 s"]
    HV --> LA["LAND: send land"]
    LA --> DE{"DESCENDING:<br/>altitude 0.5 m or less?"}
    DE -- no --> DE
    DE -- yes --> DN(["DONE"])
```

The altitude comes from `GLOBAL_POSITION_INT`. The acknowledgement states have no time limit: without an answer the mission stays there.
This app does not wait for a PX4 heartbeat and does not send a disarm command.

## 6. Debug

- Console: `printk` / `printf` on USART2 (PA2 / PA3), 115200 baud, from the board devicetree. `make monitor` uses
  `tools/monitor.ps1` on Windows.
- VS Code: `Debug: Active App (from Makefile)` uses Cortex-Debug with OpenOCD, the board's `openocd.cfg` and
  `.vscode/openocd_fixup.tcl`. The pre-launch task reads `COMPILE_DIR` and `BOARD` from the `Makefile`
  (`.vscode/gen_debug_context.py`), then does a clean build.
- `openocd_fixup.tcl` halts only on the first GDB connection and uses hardware breakpoints (6 on this chip).
- The board defconfig enables the MPU and hardware stack protection.
