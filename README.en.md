🇫🇷 [Français](README.md) · 🇬🇧 **English**

# A Zigbee light bulb gateway on ESP32-C6

A small **ESP32-C6** board that creates its own Zigbee network, lets color bulbs join it, and controls them from a phone: on/off, brightness, whites, colors. No store-bought gateway, no app to install, no cloud.

<p align="center"><img src="images/apercu.jpg" width="480" alt="Two bulbs controlled from the board's web page (frame from the video)"></p>

The gateway in 45 seconds (the web pages are the board's own; the bulbs, the board and the phone are drawn):

<div align="center">

https://github.com/user-attachments/assets/49c8f1bf-4f89-4788-9040-ad4a677d5267

</div>

The firmware is written in C++ with ESP-IDF. The code comments and the web page are in French.

## What it does

- **Add a bulb**: open the network for three minutes from the page, with a countdown and a button to close it.
- **Control each bulb**: on, off, brightness, white from 2000 to 6500 K, color.
- **Show its real state**: the board polls each bulb every thirty seconds and after each command. A bulb cut off at the wall switch is reported.
- **Name** a bulb, or remove it.
- **Check that the command was carried out**: the bulb has to answer it. With no answer within half a second, the command is sent again, and given up after 80 seconds at most.

The Zigbee network, the bulbs and their names survive a power cut.

<table>
<tr>
<td align="center"><img src="images/page-ampoule.png" width="260" alt="Controlling a bulb"><br>A bulb</td>
<td align="center"><img src="images/page-appairage.png" width="260" alt="The open network and its countdown"><br>Adding a bulb</td>
<td align="center"><img src="images/page-carte.png" width="260" alt="Board status"><br>Board status</td>
</tr>
</table>

These are the firmware's own pages, captured on a PC with sample values.

## Hardware

**The board**: Waveshare **ESP32-C6-DEV-KIT-N8**, with the **ESP32-C6-WROOM-1-N8** module ([Amazon France](https://www.amazon.fr/dp/B0CN66P5XY)).

| | |
|---|---|
| Processor | ESP32-C6, RISC-V at 160 MHz |
| Memory | 8 MB flash |
| Radio | 2.4 GHz: Wi-Fi 6 and 802.15.4 (Zigbee), sharing a single antenna |
| Wiring | one USB-C cable, nothing to solder |

**The bulbs**: **NOUS P3Z** (E27, whites and colors, Zigbee 3.0, [Amazon France](https://www.amazon.fr/dp/B0C5GJNN2L)), which identify themselves as Tuya `TS0505B`. The commands are standard Zigbee, so other color bulbs should work, but only the P3Z has been tested.

## Build and flash

1. Install [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/latest/esp32c6/get-started/) (developed with version 6.1.1).
2. Plug in the board over USB-C and find its port (`COM11`, `/dev/ttyACM0`…).
3. From the repository root:

```
idf.py build
idf.py -p <PORT> flash monitor
```

External components are downloaded during the first build, which takes a few minutes. `Ctrl+]` leaves the monitor.

After changing `sdkconfig.defaults`, delete `sdkconfig` before building again.

**Do not run `idf.py erase-flash` on a board in use**: it also erases the Zigbee network, and every bulb would have to be paired again.

**Firmware version**: `PROJECT_VER` in the project's `CMakeLists.txt`. It is shown at startup and at the bottom of the page.

## First start

1. With no known network, the board creates its own Wi-Fi, `lumi-xxxx`. **Its password is printed in the monitor** (`idf.py -p <PORT> monitor`), on the "Portail ouvert" line.
2. A phone that joins this Wi-Fi sees a page open: pick your home network and type its password. If the page does not open, go to `http://192.168.4.1/`.
3. The page gives the board's new address, `http://lumi-xxxx.local/`. On the first visit, you choose the password that will protect the page.

<table>
<tr>
<td align="center"><img src="images/page-wifi.png" width="240" alt="Choosing the Wi-Fi network"><br>Choosing the Wi-Fi network</td>
<td align="center"><img src="images/page-mot-de-passe.png" width="240" alt="Choosing the page password"><br>The page password</td>
</tr>
</table>

### Adding a bulb

1. On the page, tap "Ouvrir le réseau pendant 3 minutes" (open the network for 3 minutes).
2. Turn the bulb off and on **three times in a row** at the switch: it blinks, then joins the board.
3. It appears on the page within a few seconds. "Renommer" gives it a name.

### The BOOT button

Held for three seconds, it makes the board forget the Wi-Fi network and the page password, then create its own Wi-Fi again. The Zigbee network and the bulbs are kept.

## Why `esp-zigbee-lib` 2.1.1

The version of Espressif's Zigbee stack is pinned in `components/zigbee/idf_component.yml`, for a reason.

With 1.6.9, a received message sometimes waited inside the stack until the next one arrived: the bulb answered in 13 ms, but the program only learned about it several seconds later. The problem came and went, even in a minimal program without Wi-Fi. The measurements are in [esp-zigbee-sdk#961](https://github.com/espressif/esp-zigbee-sdk/issues/961#issuecomment-8129872340).

| | 1.6.9, during a bad period | 2.1.1 |
|---|---|---|
| Answer to a read, without Wi-Fi | 3.5 to 7 s | **23 ms** (median), 235 ms at worst |
| Command confirmed by the bulb, with Wi-Fi | 1.3 to 9 s, more with retries | **40 ms** (median), 0.6 s at worst |

For 2.1.1, the second row comes from 228 brightness commands sent over twelve minutes, all carried out. Measure again before changing the version.

## Kiwibi, optional

The board can also be connected to [Kiwibi](https://github.com/Stan92/kiwibi), a service to monitor and control your devices remotely, through the [kiwibi-esp-idf](https://github.com/Stan92/kiwibi-esp-idf) component. It takes a connection code pasted into the page. Without this code, the board does not contact the service and everything else works: it only asks a public server for the time (`pool.ntp.org`).

If the board cannot reach Kiwibi, its page says why (Wi-Fi password refused, key refused…).

## Repository layout

| Folder | Contents |
|---|---|
| `main` | the main program: startup, Wi-Fi, button |
| `components/lights` | what a bulb is, and the `ILightService` interface, the only one the rest of the program knows |
| `components/zigbee` | the Zigbee network, bulb state, command retries |
| `components/web` | the web server and pages |
| `components/wifi`, `components/portal` | the connection, and the network the board creates on first start |
| `components/access` | the page password |
| `components/remote` | the optional Kiwibi connection |
| `components/board` | pins and button |

## Tests

Logic that does not touch the hardware is tested on a PC, without the board: color conversions, bulb state, command retries, names, page text, Wi-Fi portal rules. All you need is `g++` (Linux, macOS, or WSL on Windows):

```
bash host_test/run.sh
```

Each component concerned has a `host_test` folder, which is not part of the firmware. The radio and the Wi-Fi are tested on the board.

## Limitations

- Tested with two bulbs. At most ten connect directly to the board; beyond that, bulbs would have to relay for others, which has not been tested.
- Wi-Fi works on 2.4 GHz only, and shares the radio with Zigbee.
- Zigbee only starts once the board is connected to Wi-Fi: the chip cannot run its own Wi-Fi network and a Zigbee network at the same time.
- The page uses plain HTTP, without encryption: its password protects access on your home network. Do not expose it to the Internet.
- No group control or light effects yet.
- The page is in French only.

## License

The code in this repository is under the MIT license (`LICENSE` file). Components downloaded at build time keep their own licenses.

## Thanks

- [ESP-IDF](https://github.com/espressif/esp-idf) and [esp-zigbee-sdk](https://github.com/espressif/esp-zigbee-sdk), by Espressif.
- [Zigbee2MQTT](https://www.zigbee2mqtt.io/devices/P3Z.html), for its description of the P3Z bulb.

## 🍹 Buy me a Caipi

This project is free and open, but Caipirinhas are not!

If you like my work or find this project useful, feel free to buy me a Caipi to support its development.

[![Buy me a Caipi](https://img.shields.io/badge/🍹_Buy_me_a_Caipi-A3E635?style=for-the-badge)](https://ko-fi.com/stan92200)

Thank you for your support, and cheers! 💚
