# Panel firmware

Firmware for the RP2350B on the panel board: 17 pads, 32 buttons, 3 knobs and volume, encoder, 49 LEDs,
screen, and the link to the main board. **Not proven on hardware:** no panel has been built. The
portable part is tested on a PC; the drivers are only checked against datasheets and schematic.

| Folder | Contents |
|---|---|
| `core/` | The application without any hardware access |
| `boot/` | Image slots and update, likewise |
| `hw/` | Drivers, the two main programs, and the build for the chip |
| `selftest/` | The build of the self-test for the first power-up |
| `strikes/` | A recorder for the first test pad, for a Raspberry Pi Pico 2 |
| `tests/` | Tests for the PC: `bash tools/test_panel.sh` |

The messages are described in [`../protocol/messages.md`](../protocol/messages.md).

## Building

You need the Raspberry Pi Pico SDK 2 (tried with 2.3.1), `arm-none-eabi-gcc`, CMake, Ninja and Python 3.

    cmake -G Ninja -S firmware/panel/hw -B firmware/panel/build/hw -DPICO_SDK_PATH=path/to/pico-sdk
    cmake --build firmware/panel/build/hw

| File | What it is |
|---|---|
| `panel_boot.uf2` | The bootloader |
| `panel.uf2` | The application, for loading over USB |
| `panel.img` | The same with a 28-byte record in front, for an update by the main board |

**The firmware version** is defined once, in [`core/version.h`](core/version.h). Raise `PANEL_VERSION_MAJOR`
or `PANEL_VERSION_MINOR` there for every release that the main board is to install: the panel says it in HELLO,
`panel.img` carries it, and the main board updates when the two differ.

| Option | Effect |
|---|---|
| `-DPANEL_LCD_FLIP=ON` | Turns the picture by 180 degrees |
| `-DPANEL_LCD_HZ=37500000` | Faster screen, outside the datasheet's limit of 10 MHz |

The self-test works without a main board and shows what is touched. It is a project of its own, with its own
folder and file name, so that it cannot be mistaken for the real firmware:

    cmake -G Ninja -S firmware/panel/selftest -B firmware/panel/build/selftest -DPICO_SDK_PATH=path/to/pico-sdk
    cmake --build firmware/panel/build/selftest

This gives `panel_selftest.uf2`. Its screen always says SELF TEST at the top. The bootloader is the one from
above. The files are not in the repository.

## Loading over USB

The panel has no USB socket. Cut a USB cable and solder three of its wires to test points on the back:

| Test point | Signal | Usual colour | Contact in the USB-A plug |
|---|---|---|---|
| `TP11` | D+ | green | inner, beside ground |
| `TP12` | D- | white | inner, beside +5 V |
| `TP5` | ground | black | outer |
| none | +5 V | red | outer |

Leave the red wire off and insulate its end: the panel has its own supply. **Do not trust the colours:** some
cables use others. Check with a multimeter before soldering:

1. Plug unconnected, meter set to beep: find the wires of the two outer contacts, which are a little longer,
   and those of the two inner ones.
2. Keep the bare ends apart, put the plug into a USB charger and measure volts between the two outer wires.
   If the meter shows +5 V, its red lead is on +5 V and its black lead on ground. If it shows -5 V, it is the
   other way round.
3. Unplug. The inner contact beside +5 V is D-, the one beside ground D+.

Swapped D+ and D- do no harm, the drive just does not appear. A wrong ground or +5 V can.

1. Hold `PANEL_BOOT` (`J1` pin 14) to ground, connect `PANEL_RUN` (`J1` pin 8) to ground for a moment,
   then release `PANEL_BOOT`. This is the chip's BOOTSEL mode. It is in ROM, so it works whatever is in
   the flash, and it is the way back from any bad firmware. A chip with empty flash starts in it by itself.
2. A drive called RP2350 appears on the computer. Copy `panel.uf2` to it, or
   `panel_selftest.uf2` for the first power-up. The panel restarts.
3. With no bootloader yet the drive should come back; otherwise repeat step 1. Copy `panel_boot.uf2`.

`panel.uf2` also removes the image in the second slot. It leaves the pad calibration alone.

## Flash, updates and what can go wrong

| Address | Size | Contents |
|---|---|---|
| 0x000000 | 64 KB | Bootloader; no code writes here |
| 0x010000 | 2 x 4 KB | Pad calibration, two copies with counter and CRC-32 |
| 0x040000 | 512 KB | Image slot 0 |
| 0x0C0000 | 512 KB | Image slot 1 |

The bootloader copies an image to RAM, checks its CRC-32 there and starts it. The application never runs
from flash, so both cores go on while flash is written.

- **An update** goes to the slot that is not needed. The slot's record is erased first and written last,
  after the image has been read back. If power fails anywhere in between, the old image starts. A test cuts
  the power in every single write.
- **Refused:** an image for another board, too large (over 448 KB), with a wrong CRC-32, or one that is
  not a RAM program.
- **Going back:** a new image has three starts to prove itself: link up and USB source known for 5 s. If
  it never does, the old one starts again. While a pad is held or calibrated the panel waits with this, but
  for 15 s of link at most. Then it confirms the image anyway, so a stuck pad or a calibration that nobody
  ends cannot bring the old image back. The calibration goes on.
- **A broken image that cannot take commands:** at each start the bootloader listens for 50 ms and stays
  for an update if the main board sends ENTER_BOOTLOADER.
- **Writing the calibration** replaces the older copy only. It takes 45 ms, at most 0.4 s, in which no pad
  is read. Held pads are released before, and what is pressed afterwards gives no late note. It waits until
  all answers about the calibration are sent, for 15 s at most, and a restart for an update waits for it.
  What flash holds already is not written again. If writing fails, the main board is told for each pad that
  would lose its new calibration at the next start (CALIBRATE_STATUS, state 4).

## The two cores

| | Core 0 | Core 1 |
|---|---|---|
| Does | pads, buttons, knobs, encoder, USB source, link, flash, watchdog | screen, LEDs, backlight |
| Rhythm | every 0.5 ms | as fast as it can; LEDs every 16 ms |
| Stack | 4 KB, at most about 1.7 KB used | 4 KB, at most about 0.9 KB used |

- **One queue** of 128 items carries messages, hits and state from core 0 to core 1. It needs no lock and
  never waits. If it is full, core 0 drops the item and asks the main board to send everything again.
- **The knobs and buttons are on core 0**, unlike in the work plan: the chip has one ADC, and button rows
  may only be switched while no pad is converted. They cost about 10 us per scan.
- **Watchdog:** 1 s. Core 0 feeds it only while core 1's counter moves. After a restart the bootloader
  darkens the LEDs first, because they keep their colours.
- **Dark first:** LEDs and backlight stay off until the USB source has been measured for 150 ms. On a
  500 mA source the LEDs stay within 40 mA and the backlight at half. The limit is the last step before
  the LED data goes out.

## Timing

Counted, not measured. `worst_us` in `hw/main.c` holds the longest scan; read it with a debugger.

| Part of the 500 us | us |
|---|---|
| 16 pads through the multiplexer: 3 conversions of 2 us each | 96 |
| 15 waits of 10 us after switching it; the other inputs are converted meanwhile | 150 |
| Sub pad, buttons, encoder | 7 |
| Timer steps and calls | up to 20 |
| Pad calculation | up to 100 (estimate) |
| Controls, received bytes, frames to send | up to 65 |
| **Together** | **up to 440** |

- **From touch to message:** 0.5 ms until the pad's turn, 1.5 ms velocity window, 0.26 ms to finish the
  scan, 0.1 ms calculation, 0.05 ms on the wire: at most **2.4 ms**. The plan's 2.1 ms did not count the
  waits after the multiplexer. Strikes still rising after 1.5 ms take up to 1.4 ms longer. The limit for pad
  to sound is 6 ms.
- **All 17 pads at once:** a hit is 45 us on the wire, so the last one leaves about 1 ms after the first.
- **Screen:** 9.375 MHz, because the ILI9341V's datasheet wants at least 100 ns per write cycle. The most
  that a page changes at once is sent in 21 ms, enough for 30 updates a second. A new page takes 131 ms.
- **LEDs:** at most 0.33 ms of core 1 every 16 ms, and 1.47 ms on the wire by DMA.

Size: the application takes 90 KB of flash and 267 KB of the 520 KB of RAM, 150 KB of that for the
picture. The bootloader takes 15 KB.

## Pins

`tools/tests/test_panel_pins.py` compares this table with `hw/pins.h` and with the board's netlist.

| GPIO | Net | In `pins.h` | Use |
|---|---|---|---|
| 0 | `UART_P2M` | `PIN_UART_TX` | to the main board, 2 Mbaud |
| 1 | `UART_RX` | `PIN_UART_RX` | from the main board |
| 2 | `SCREEN_SCK` | `PIN_LCD_SCK` | |
| 3 | `SCREEN_MOSI` | `PIN_LCD_MOSI` | |
| 4 | `SCREEN_DC` | `PIN_LCD_DC` | low for commands |
| 5 | `SCREEN_CS` | `PIN_LCD_CS` | |
| 6 | `SCREEN_RES` | `PIN_LCD_RESET` | low is reset |
| 7 | `LED_DATA` | `PIN_LED_DATA` | |
| 8 | `MUX_S0` | `PIN_MUX_S0` | pad multiplexer |
| 9 | `MUX_S1` | `PIN_MUX_S0 + 1` | |
| 10 | `MUX_S2` | `PIN_MUX_S0 + 2` | |
| 11 | `MUX_S3` | `PIN_MUX_S0 + 3` | |
| 12 | `ROW0` | `PIN_ROW0` | low selects the row |
| 13 | `ROW1` | `PIN_ROW0 + 1` | |
| 14 | `ROW2` | `PIN_ROW0 + 2` | |
| 15 | `ROW3` | `PIN_ROW0 + 3` | |
| 16 | `COL0` | `PIN_COL0` | low is pressed |
| 17 | `COL1` | `PIN_COL0 + 1` | |
| 18 | `COL2` | `PIN_COL0 + 2` | |
| 19 | `COL3` | `PIN_COL0 + 3` | |
| 20 | `COL4` | `PIN_COL0 + 4` | |
| 21 | `COL5` | `PIN_COL0 + 5` | |
| 22 | `COL6` | `PIN_COL0 + 6` | |
| 23 | `COL7` | `PIN_COL0 + 7` | |
| 24 | `ENC_A` | `PIN_ENC_A` | |
| 25 | `ENC_B` | `PIN_ENC_B` | |
| 26 | `ENC_SW` | `PIN_ENC_SW` | low is pressed |
| 27 | `STATUS_LED` | `PIN_STATUS_LED` | |
| 28 | `SCREEN_BL` | `PIN_BACKLIGHT` | PWM, 20 kHz |
| 40 | `PAD_ADC` | `PIN_ADC_PADS` | pads 1-16 |
| 41 | `PAD17_ADC` | `PIN_ADC_PAD17` | sub pad |
| 42 | `KNOB1` | `PIN_ADC_KNOB1` | |
| 43 | `KNOB2` | `PIN_ADC_KNOB1 + 1` | |
| 44 | `KNOB3` | `PIN_ADC_KNOB1 + 2` | |
| 45 | `VOLUME` | `PIN_ADC_KNOB1 + 3` | |
| 46 | `CC1_ADC` | `PIN_ADC_CC1` | USB source |
| 47 | `CC2_ADC` | `PIN_ADC_CC2` | |

GPIO 29 to 39 are not connected.

## Measuring the first test pad

The velocity code rests on guesses about how fast a strike rises. Before the board is ordered, measure one
pad with the real sheet and cap on the copper tape stand-in of
[`hardware/panel/fab/README.md`](../../hardware/panel/fab/README.md), "A pad test without a board". Do that test
first. You also need a Raspberry Pi Pico 2 and one resistor.

**Choose the resistor.** The board uses 10 kilohm, but the stand-in has roughly three times the board's
resistance (estimated), so 10 kilohm would read far too low here.

1. With only the multimeter on the stand-in's two wires, note the resistance at rest and pressed **hard**
   with a finger.
2. Take **three times the hard value**, the nearest resistor you have. A hard press then reads about 3000 of
   4096 counts, as intended on the board.

Example: 9 kilohm pressed hard, 400 kilohm at rest. Take 27 kilohm: hard gives 4096 x 27 / (27 + 9) = 3072
counts, rest 4096 x 27 / (27 + 400) = 259. To stay below the limit of 400 counts, the sheet must have at
least nine and a half times the resistor at rest, here about 250 kilohm.

What the hard value says about the board, if the factor of three is right:

| Stand-in, pressed hard | The board's 10 kilohm (`R12`-`R28`) |
|---|---|
| 3 to 11 kilohm | fits: 3000 to 3700 counts |
| 11 to 30 kilohm | works with less range: 2000 to 3000 counts |
| above 30 or below 3 kilohm | do not order yet; the best value is about the stand-in's hard value itself |

**Connect it**, with the Pico unplugged and the multimeter taken off:

| From | To the Pico 2 |
|---|---|
| upper wire of the stand-in (strips 1, 3, 5, 7) | 3V3, pin 36 |
| lower wire (strips 2, 4, 6, 8) | GP26, pin 31 |
| the resistor | between GP26, pin 31, and AGND, pin 33 |

The two stand-in wires may be swapped. They are bare: keep them apart from each other and from all other pins.

**Record.**

1. Build with `-S firmware/panel/strikes -B firmware/panel/build/strikes` and the same
   `-DPICO_SDK_PATH`. Hold BOOTSEL while plugging in the Pico, and copy `strikes.uf2` to its drive.
2. Open its serial port and save what it prints. Strike the pad with a finger softly, normally and hard,
   30 times each, and note the order.

Each strike gives one line: number, resting reading, peak, the time from 10 to 90 % of the force in
microseconds, and 440 readings 50 us apart. What matters, **with the resistor chosen as above**:

- Rise times above 3 ms: the velocity window needs a change. They do not depend on the resistor.
- A peak of much less than 3000 counts for a hard strike: strikes press less hard than your finger did. Work
  out the resistance, resistor x (4096 / peak - 1), and use it in the table above in place of the hard value.
- A resting reading above about 400 counts: the sheet conducts too well unpressed.
- Curves that fall back to rest and rise again within 20 ms: the pad bounces.

With any other resistor the limits of 3000 and 400 counts do not hold.

**Keep for the real board:** the resistance at rest and pressed hard, the resistor used, the saved lines with
their order, and which sheet and cap it was. When the first board is calibrated, read
`application.pads.cal[0].full` with a debugger and divide it by 16: that is pad 1's hard press in counts. Its
resistance is 10 kilohm x (4096 / counts - 1). It should be about a third of the stand-in's hard value. If it
is not, the estimate was wrong, and the real value decides about `R12`-`R28`.

## First power-up

Do this in order and stop at the first step that fails. Use a supply set to 5.0 V with a limit of 0.3 A.
Everything here is expected from the design, not measured.

**1. Without power**, with a multimeter:

- [ ] No short from `TP5` (ground) to `TP1` (+5V), `TP2` (+3V3), `TP3` (+3V3A), `TP4` (+1V1) or `TP13` (+5V_LED).
      The capacitors make the reading climb; that is fine.
- [ ] The screen module's pin labels match the board, and its pins are trimmed.

**2. Power on `J1`** (pins 1 and 2 are +5V, 3 and 4 ground), flash still empty:

| Point | Expected |
|---|---|
| Supply current | below 0.1 A |
| `TP1` | 5.0 V |
| `TP13` | 0.3 to 0.4 V below `TP1` |
| `TP2` | 3.3 V |
| `TP3` | at most 0.1 V below `TP2` |
| `TP4` | 1.1 V |
| `TP10` (`PANEL_RUN`), `J1` pin 14 (`PANEL_BOOT`) | 3.3 V |
| `J2` pin 8 (backlight) | about 0.3 V |
| `J2` pin 4 (screen reset) | 0 V |

- [ ] Screen and all LEDs are dark. Nothing gets warm.

**3. Close the CC pins, then load the self-test.** Without a main board nothing holds the two inputs that
tell how much current the USB source can give. Two jumper caps (2.54 mm) on `J1` connect them to ground.
Switch the supply off first.

`J1` is on the back. Pin 1 has the square solder pad and "J1 pin 1" printed beside it. The row of pin 1 has the
odd numbers, the other row the even ones:

    1   3   5   7   9   11  13==15      == and || are the jumper caps
                        ||
    2   4   6   8   10  12  14  16

This shows the order, not which way round the board lies: always count from pin 1.

- [ ] One cap on pins **11 and 12**: the sixth pair, across the two rows.
- [ ] One cap on pins **13 and 15**: the last two in the row of pin 1, along the row. Not on 14: that is
      `PANEL_BOOT`.
- [ ] With the multimeter, pins 12 and 13 now beep against `TP5` (ground), and pin 14 does not.
- [ ] `TP1` (+5V), `TP2` (+3V3), `TP3` (+3V3A) and `TP4` (+1V1) do **not** beep against `TP5`, apart from a
      short beep while capacitors charge. If `TP1` does, the caps were counted from the wrong end of `J1` and
      short the supply: do not switch on.

**Take both caps off before a main board is connected.** The self-test also keeps to the limits of a
500 mA source whatever these pins read; the caps protect the real firmware in step 4.

Load `panel_selftest.uf2` and then `panel_boot.uf2` as described under "Loading over USB":

- [ ] The screen says SELF TEST at the top and "SELF TEST, 500 mA LIMIT" below.
- [ ] The status LED is on steadily. (The bootloader alone blinks it fast, about four times a second.)
- [ ] The LEDs stay dark at first, then light faintly: `LED1` blue, the other pads red, the buttons
      green. LEDs that show wrong colours or only the first few lit: look at `TP9` and the first dark LED.
- [ ] The screen is half bright and shows **RED** in red. Blue instead means that red and blue are swapped:
      0x08 in `MADCTL`, `hw/lcd.c`. A negative picture means that command 0x21 has to be 0x20.
- [ ] The text is upright and not mirrored. Upside down: build with `-DPANEL_LCD_FLIP=ON`.
- [ ] Turning the encoder clockwise counts **up** by one per click and moves the blue light from `LED1` to
      `LED2` and so on, along the pads and then `SW1` to `SW32`. If it counts down, swap A and B in
      `matrix_read`. Pushing it changes the title to WHITE, AMBER, RED.
- [ ] Each button shows its own number, `SW1` to `SW32`, and its own LED turns white.
- [ ] Each pad shows its own number, and its LED turns white until the pad is let go. The pads are not
      calibrated yet, so a neighbour of a struck pad may show up too; that is no fault of the board.
- [ ] No pad reports anything when none is touched, also while the encoder is turned.
- [ ] Knobs 1 to 3 and volume (4) run from 0 to 127, clockwise is more.
- [ ] The supply current stays below 0.25 A.

**4. Load the real firmware**, `panel.uf2`. Without a main board, and with the two jumper caps still on, the
screen shows STARTING, "Waiting for main board", without SELF TEST, and the status LED blinks once a second.
Then switch off, **take both jumper caps off**, and connect the main board:

- [ ] The main board's page appears. When its link cable or firmware stops, NO CONNECTION appears after
      0.5 s and all LEDs go dark; when it returns, so does the page.
- [ ] The source on the main board's settings page matches the USB supply (500 mA, 1.5 A, 3 A).
- [ ] With a debugger, after playing for a minute and before calibrating anything: `worst_us` is below 500.
      (The self-test is no measure for this. It plays the main board too and may take about 550.)
- [ ] Calibrate the pads, pressing each one hard and all of them equally hard. Then strike each pad hard: no
      neighbour may sound. If one does, calibrate again with more equal presses.
- [ ] Switch off and on: the calibration is still there.
- [ ] Update the panel from the main board, once undisturbed and once pulling the plug in the middle.

Only after this try a faster screen, step by step: 18.75 and 37.5 MHz.
