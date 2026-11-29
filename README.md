# KTM Husqvarna GasGas M3C Flasher

An ESP32-based tool for reading and writing the Continental/Bosch **M3C** ECU
(MC9S12-based) used on KTM/Husqvarna/GasGas TPI models over the CAN bus,
without commercial flashing software.

The protocol is fully **reverse-engineered**: it was reconstructed by sniffing
CAN bus traffic (SavvyCAN + CANable v2) while a commercial tool was running,
not from documentation (no official documentation is publicly available).

> ⚠️ **WARNING: READ BEFORE USE**
>
> This is a hobby project, not an official or supported tool. Writing ECU
> flash is **irreversible and can permanently damage ("brick") your
> motorcycle's ECU**. The author(s) accept no liability for any damage
> resulting from the use of this tool. Use entirely at your own risk.
>
> - Always do a **READ** first and store the original file safely before
>   any write.
> - Do not interrupt power during a write.
> - Flashing and diagnostics are **locked against each other** - see
>   [Diagnostics](#diagnostics).

This project is not affiliated with or endorsed by KTM AG, Continental AG,
Bosch GmbH or any other trademark mentioned.

---

## Project status

- ✅ **Tested and working on one (1) M3C ECU only.** Other ECU variants,
  model years or software versions may behave differently. If you test it
  on another ECU, please open an issue and report the result.
- ✅ **Checksum correction is built into the flasher.** Before every write
  the file's checksums are verified. If one is wrong, a corrected copy
  (`<name>_CHK_OK.bin`) is created on the SD card, re-verified from scratch
  and written instead of the original. A standalone checker/fixer is also
  available ([`tools/m3c_checksum_gui.py`](tools/m3c_checksum_gui.py)).
  See [Checksum correction](#checksum-correction).
- ✅ **VIN check before every write (firmware 2.3+).** The flash file
  carries the bike's VIN (17 characters, at file offset `0x3A01C` on the
  tested ECU). Before anything is sent to the ECU, the file's VIN must match
  the VIN the ECU reported at CONNECT. A file from another bike - or a file
  with no VIN in it - is refused and nothing is written.

## Hardware

- ESP32-S3 (or another ESP32 with a CAN transceiver)
- CAN transceiver module connected to the ECU CAN-H/CAN-L lines (500 kbit/s),
  e.g. a **TJA1050** module powered from 5 V (as in the diagram). A 3.3 V
  transceiver such as the SN65HVD230 also works - power it from 3V3 instead.
- SD card module (SPI)
- 12 V power supply for the ECU (battery or bench PSU)
- 5 V step-down (buck) module, e.g. MP1584EN mini module, to power the
  ESP32 from the same 12 V (not needed if the ESP32 is powered over USB)
- (optional) an Android phone for the Bluetooth app, or any phone/browser
  for the WiFi web interface

> Bluetooth needs an ESP32 with BLE (ESP32, ESP32-S3, ESP32-C3...). The
> ESP32-S2 has no Bluetooth - use the WiFi web interface or USB there.

### Parts used

| | Part | Notes |
|---|---|---|
| <img src="docs/esp32.jpg" width="140"> | **ESP32-S3 N16R8** (DevKitC-1 type, 16 MB flash, 8 MB PSRAM, dual USB-C) | Main board (WiFi + Bluetooth LE). Connect USB to a PC for uploading the firmware and for the desktop GUI. |
| <img src="docs/tja1050.jpg" width="140"> | **TJA1050 CAN module** | CAN transceiver, powered from 5 V. CANH/CANL go to ECU pins B1/C1. |
| <img src="docs/mp1584en.jpg" width="140"> | **MP1584EN mini buck module** | 12 V → 5 V for the ESP32 and the TJA1050. Set the trimmer to 5.0 V before connecting. |
| <img src="docs/sd_module.jpg" width="140"> | **microSD card breakout (SPI)** | Stores the read dumps and the files to write. Powered from 3V3. |

## Wiring

![Wiring diagram](docs/wiring.png)

**ECU connector A** (front view, pins marked in the diagram):

| ECU pin | Function |
|---------|----------|
| B1 | CAN-H |
| C1 | CAN-L |
| A4, B4 | +12 V (also acts as ignition, no separate ignition pin needed) |
| M4 | GND |

**ESP32 pins** (defined at the top of `firmware/ktm_m3c_flasher.ino`):

| ESP32 | Connects to |
|-------|-------------|
| GPIO 4 (`CAN_TX`) | Transceiver TX |
| GPIO 5 (`CAN_RX`) | Transceiver RX |
| GPIO 15 | SD card CS |
| GPIO 18 | SD card SCK |
| GPIO 17 | SD card MISO |
| GPIO 16 | SD card MOSI |
| 3V3 / GND | SD card VCC / GND |
| 5V / VIN | 5 V step-down OUT+ and transceiver VCC |
| GND | 5 V step-down OUT−, transceiver GND |

> Note: a TJA1050 powered from 5 V outputs about 5 V on RX, slightly above
> the ESP32's rated 3.6 V. It works in practice (tested), but for extra
> safety you can add a 1 kΩ / 2 kΩ divider between RX and GPIO 5.

**5 V step-down** (e.g. MP1584EN): IN+ → +12 V (same supply as ECU A4/B4),
IN− → GND (ECU M4), OUT+ → ESP32 5V/VIN + transceiver VCC,
OUT− → ESP32 GND + transceiver GND.

> ⚠️ These modules often come set to a higher output voltage. Turn the
> trimmer until a multimeter shows **5.0 V** on OUT+/OUT− **before**
> connecting the ESP32, otherwise the ESP32 can be destroyed.

> ESP32/transceiver/step-down GND **must** be connected to the ECU GND (M4),
> otherwise CAN communication will not work.

## Structure

```
firmware/
  ktm_m3c_flasher.ino   - Main Arduino sketch (CAN protocol, Connect/Read/Write)
  ota_update.h          - Firmware-update-over-SD (OTA from the /firmware folder)
  partitions.csv        - Dual-OTA partition table (two app slots)
  blocks.h              - Calibration blocks written to the ECU during Connect
  checksum.h            - Built-in CRC-16/MODBUS checksum check and correction
  ble_link.h            - Bluetooth LE link (Nordic UART Service) for the Android app
  diagnostics.h         - Diagnostics mode: live data, fault codes, ECU info + flash/diagnostics lock
  webui.h               - WiFi/phone web interface (Connect/Read/Write/SD files)
gui/
  ktm_m3c_flasher_gui.py - Desktop Python/Tkinter GUI (over USB Serial), FLASHER + DIAGNOSTICS mode
tools/
  m3c_checksum_gui.py    - Standalone checksum checker/fixer (Python/Tkinter)
android/                 - Android app (Kotlin/Jetpack Compose, Bluetooth LE)
```

## Protocol summary

Everything below has been verified against CAN logs at the transaction level,
with no dropped frames. See the code comments in `ktm_m3c_flasher.ino` for
details.

- **Diagnostic request/response ID:** `0x7E0` / `0x7E8`
- **CONNECT:** session (0x3E) → read ECU ID (VIN/Cal/Date/Ver, service
  0x1A) → security access seed/key (0x7D) → write 36 calibration blocks →
  second seed/key confirmation → 3× closing handshake
- **READ:** `52 00 PAGE COUNTER 00 01 00 00` for each 256-byte address,
  1024 addresses in total (4 pages × 256), response is 32×8 raw frames
- **WRITE:** 5 phases: erase Section 1 (128×`45`) → write Section 1
  (512×`02`+`57` pairs) → erase Section 2 → write Section 2 →
  end session (`01 00 00 02 01`)
- **"Disconnect":** there is no software command; the ECU state is only reset
  by a physical power cycle (same as the commercial software)

The write protocol has been tested on hardware: a full 256KB write +
read-back matches byte for byte.

## Usage

> **No Arduino IDE needed:** a blank ESP32-S3 can be flashed straight from
> the browser with the ready-made image from the
> [Releases](../../releases) page - see
> [First install on a blank ESP32](#first-install-on-a-blank-esp32-no-arduino-ide).
> The Arduino steps below are only needed if you want to build the firmware
> yourself.

1. Open the `firmware/` folder in the Arduino IDE and select
   **Tools → Board → ESP32S3 Dev Module**. For the ESP32-S3 N16R8 also set
   **Flash Size → 16MB** and **PSRAM → OPI PSRAM**. Set
   the partition table. A `partitions.csv` ships in the `firmware/` folder
   and gives two app slots for over-the-air updates; the Arduino IDE picks
   it up automatically. (If you prefer a built-in scheme, choose
   **Partition Scheme → Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)** -
   it also has a second slot. The old single-slot **Huge APP** works too,
   but then firmware updates over the SD card are not available.) Upload
   over USB.
2. Use one of the three interfaces - they all talk to the same firmware:
   - **Desktop:** connect over USB and run `gui/ktm_m3c_flasher_gui.py`
     (`pip install pyserial`).
   - **Android app:** see [Android app](#android-app) below.
   - **Web:** connect your phone to the WiFi network `M3C_Flasher`
     (password `flasher123`) and open `192.168.4.1` in a browser.
3. The desktop GUI has the same two modes as the app - switch with
   **FLASHER / DIAGNOSTICS** at the top (the safety lock applies here too).
   It loads the SD card file list as soon as it starts - you can
   upload, download and delete SD files without connecting to the ECU.
4. Press CONNECT, then READ FLASH before attempting any write.
5. **RESET ESP32** (desktop GUI and web page) restarts the ESP32 if anything
   gets stuck. After a reset, press CONNECT again.

## Diagnostics

Firmware 2.0 adds a diagnostics mode to the same ESP32 firmware (tested on a
2020 Husqvarna TE 300i). It never does security access and never writes the
flash.

- **Live data:** engine speed, throttle and coolant temperature from the
  frames the ECU broadcasts itself (`0x6B1` / `0x6B3`), plus standard OBD-II
  mode 01 PIDs on `0x7E0`/`0x7E8`: engine load, intake air temperature and
  pressure, ignition advance, fuel trims, barometric pressure, run time,
  check-engine light and number of stored codes.
- **Fault codes:** read (KWP2000 / OBD-II / UDS requests are tried one after
  another) and clear (OBD-II mode 04). The app shows an English description
  and the most likely blink code for each code.
- **ECU info:** VIN, calibration ID, software version, programming date.

**Safety lock - flashing and diagnostics never run at the same time.** Extra
traffic on the bus during a read or write could corrupt the transfer and
brick the ECU, so the firmware enforces:

- After **CONNECT** (and during READ / WRITE) every diagnostics command is
  refused with `ERR:LOCKED:FLASH` and no diagnostic frame is sent.
- While live data runs (or a diagnostic request is in progress), CONNECT,
  READ and WRITE are refused with `ERR:LOCKED:DIAG`.
- `ECU_RELEASE` ends a finished flash session so diagnostics can be used
  again (refused while a read or write runs). After a write, switch the
  ignition off and on before using diagnostics.
- Live data stops automatically when the phone disconnects.

Serial / BLE commands: `MODE`, `ECU_RELEASE`, `DIAG_LIVE:1` / `DIAG_LIVE:0`,
`INFO`, `DTC_READ`, `DTC_CLEAR:OBD` (or `KWP` / `UDS`). See the header of
`firmware/diagnostics.h` for the answer formats.

## First install on a blank ESP32 (no Arduino IDE)

Every [release](../../releases) has two firmware files:

| File | Use it for |
|---|---|
| `M3C-Firmware-vX.Y-FULL-first-install.bin` | **First install over USB** on a blank (or any) ESP32-S3: bootloader + two-slot partition table + firmware in one image, flashed at address `0x0` |
| `M3C-Firmware-vX.Y.bin` | **Later updates from the phone** (Firmware screen → Upload .bin → UPDATE ESP32). Never flash this one at `0x0` |

First install, using only a browser (Chrome or Edge on a computer - Safari
is not supported):

1. Download `M3C-Firmware-vX.Y-FULL-first-install.bin` from the latest
   release.
2. Open Espressif's web flasher:
   [espressif.github.io/esptool-js](https://espressif.github.io/esptool-js/).
3. Connect the ESP32-S3 over USB and press **Connect**, then pick its port.
   If it does not connect: hold the **BOOT** button, tap **RESET**, release
   BOOT and try again.
4. Press **Erase Flash** (clears whatever was on the board before).
5. Set **Flash Address** to `0x0`, choose the FULL file and press
   **Program**.
6. When it is done, press **RESET**. The board starts as `M3C_Flasher` -
   connect with the app and check the version on the Firmware screen.

After this one-time install, all further updates go over Bluetooth from the
phone (see the next section) - no cable needed.

## Firmware update over the SD card (no USB cable)

From firmware 2.2, the ESP32 can update itself from a file on the SD card,
so you do not need the USB cable after the first flash. It uses two app
slots (A/B): the running firmware stays in one slot while the update is
written to the other, verified and only then made the boot slot. A failed
or corrupt update never bricks the board - it just keeps the old version.

SD card layout:

```
/                 ECU tuning / dump files (262144 bytes)
/firmware/        firmware update files (ESP32 app .bin, ~1.5 MB)
```

The two folders never mix: the flasher file list shows only root files and
the firmware list shows only `/firmware/`. A firmware image must start with
`0xE9` and a tune file must be exactly 262144 bytes, so one can never be
used in place of the other.

How to update:

1. Download `M3C-Firmware-vX.Y.bin` from the latest release on the phone -
   or build it yourself in the Arduino IDE: **Sketch → Export Compiled Binary**. Use the plain
   app file (for example `ktm_m3c_flasher.ino.bin`), **not** the one ending
   in `.merged.bin`.
2. Put it on the SD card in `/firmware/` - from a card reader, or over
   Bluetooth / USB with the app's or desktop GUI's **Firmware** screen.
3. Press **UPDATE ESP32**. The ESP32 writes the new slot, verifies it and
   restarts on the new version. The app/GUI reconnects automatically.

The update is blocked while a flash or diagnostics session is running, the
same safety lock as everything else. Keep power connected during the update.

**One-time setup:** the two-slot partition table must be flashed once over
USB - either with the FULL release image (see
[First install](#first-install-on-a-blank-esp32-no-arduino-ide)) or with the
Arduino IDE (see Usage, step 1). After that every update goes through the SD card.
On the old single-slot layout the update reports `OTA:ERR:NO_OTA_PARTITION`.

Serial / BLE commands: `FW_LIST`, `OTA_INFO`, `OTA_UPDATE:<name>` (name is a
file in `/firmware`). Answers: `OTA:BEGIN:<bytes>`, `OTA:PROGRESS:<pct>`,
`OTA:DONE:REBOOT`, or `OTA:ERR:<reason>`.

## Android app

The `android/` folder contains a native Android app (Android 8.0+) that
connects to the ESP32 over **Bluetooth LE**. The ESP32 advertises as
`M3C_Flasher` using the Nordic UART Service, and the app uses the same text
protocol as the desktop GUI.

The start screen has two modes:

- **Flasher:** ECU CONNECT (VIN, calibration, date, version), READ FLASH to
  the SD card, SD card file list, upload from / save to the phone, delete,
  **WRITE TO ECU** with status and progress bar (VIN check → checksum check →
  erase → write).
- **Diagnostics** (firmware 2.0+): live data, fault codes with descriptions
  and a searchable code list, ECU info.

The buttons of the locked mode are greyed out (see the safety lock under
[Diagnostics](#diagnostics)); leaving the diagnostics screen stops live data.
ESP32 reset, the log and the wiring diagram are on the start screen.

If Bluetooth drops during a write, the ESP32 finishes the write on its own -
do not switch off the ignition; reconnect after a few minutes.

**Installing (easiest):** download the latest `M3C-Flasher-vX.X.apk` from
the [Releases](../../releases) page on your phone and open it. Android asks
to allow installing apps from this source - allow it and tap **Install**.
(Samsung: if installation is blocked, turn off *Settings → Security and
privacy → Auto Blocker*.) The app needs the **Nearby devices** permission to
find the ESP32 over Bluetooth.

The APK and the ESP32 firmware belong together - when a new release comes
out, update both.

**Building from source:**

1. Install [Android Studio](https://developer.android.com/studio) and open
   the `android/` folder.
2. On the phone enable **Developer options** (tap *Build number* 7 times) and
   **USB debugging**, then connect it with a USB cable.
   (Samsung: also turn off *Settings → Security and privacy → Auto Blocker*.)
3. Select the phone at the top of Android Studio and press **Run ▶**.

You can also test the Bluetooth link without the app, using any BLE UART
terminal (e.g. nRF Connect): send `PING` followed by a newline and the ESP32
answers `PONG`.

## Checksum correction

The M3C flash contains several checksum blocks. Each one starts with
`FF FF FF FF`, followed by a big-endian **CRC-16/MODBUS** and a list of the
address ranges it covers. A 256 KB read has four of them; a tune normally
only changes the calibration block at `0x6804`.

**The flasher does this automatically before every write** (see Project
status). The log shows each checksum block as OK or BAD, and the corrected
file appears in the SD card list as `<name>_CHK_OK.bin`. The same file name
is reused on every attempt, and a corrected copy that fails the self-check
is deleted instead of being left on the card.

To check or fix a file on your computer before uploading it,
`tools/m3c_checksum_gui.py` does the same thing. It uses only the Python
standard library (no `pip install` needed):

1. Run `python tools/m3c_checksum_gui.py` (or double-click it on Windows).
2. **Open file** and select your `.bin`. The panel turns **green** (checksum
   OK) or **red** (checksum needs correcting).
3. If red, press **Recalculate CHK**, then **Save**. The tool re-checks every
   block after fixing and refuses to continue if anything is still wrong.
4. Upload the saved file to the SD card and write it to the ECU.

> Tip: open your **unmodified original read** first. It should show green.
> If it doesn't, please open an issue before writing anything.

An in-browser version (no installation) is also available from NetworkDir:
[networkdir.github.io/moto-ecu-checksum](https://networkdir.github.io/moto-ecu-checksum/).

## Contributing

Help is very welcome! You can contribute in several ways:

- **Report test results:** tried it on another ECU or bike? Open an
  [issue](../../issues) with the bike model, year, ECU software version and
  whether Connect/Read/Write worked.
- **Report bugs:** open an issue describing what happened, ideally with the
  Serial log output.
- **Fix or improve the code:** fork the repository, make your changes and
  open a [pull request](../../pulls). Please describe what you changed and
  how you tested it.

Areas where help is especially needed:

- Support and testing on **other M3C variants / model years**
- Confirming the **DTC / Live Data** commands with real CAN logs

> ⚠️ Please do **not** upload full ECU dumps (`.bin`) or raw CAN logs to
> issues. They can contain your VIN and other identifying data.

## License

See [LICENSE](LICENSE).

---

## Credits

All code in this project was written with [Claude AI](https://claude.ai).
CAN bus logging and hardware testing were done by
[Oliver942701](https://github.com/Oliver942701).
The M3C checksum algorithm was identified by
[NetworkDir](https://github.com/NetworkDir) - see
[moto-ecu-checksum](https://github.com/NetworkDir/moto-ecu-checksum).

<sub>Powered by [Claude AI](https://claude.ai)</sub>
