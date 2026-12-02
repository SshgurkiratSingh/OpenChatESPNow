# OpenChat

OpenChat is an ESP32-S3 handheld messenger with a keypad and OLED. The Next.js portal connects by Bluetooth and uses the handheld's ESP-NOW or nRF24L01+ radio to send messages. The portal also has a standalone demo workspace.

## PCB and 3D assembly

The [hardware folder](hardware/README.md) contains a routed 96 × 122 mm, four-layer carrier for the ESP32-S3 DevKitC-1 and nRF24L01+. It includes a 12-key matrix, an OLED connector, a buzzer driver, and footprints for direct-wired or I²C rotary controls.

- Open the [KiCad project](hardware/OpenChat-Carrier.kicad_pro) to edit the [schematic](hardware/OpenChat-Carrier.kicad_sch) and [PCB layout](hardware/OpenChat-Carrier.kicad_pcb). The design was generated and checked with KiCad 6.0.2 and its `pcbnew` Python API.
- Open the [STEP assembly](hardware/OpenChat-Assembly.step) in mechanical CAD or view the [3D preview](hardware/OpenChat-Assembly.png). OpenCascade generated the STEP model, and Pillow was used for the preview.
- See the [BOM](hardware/bom.csv) and [wiring notes](hardware/README.md) for parts, connector pinouts, and firmware build choices.

The [KiCad report](hardware/drc-report.txt) recorded zero design-rule violations and zero unconnected pads. The schematic and PCB were checked against the firmware pin map. The STEP model uses simplified component envelopes, so check physical fit and RF performance on the prototype.

## Flash the handheld

Use PlatformIO with the 8 MB ESP32-S3 DevKitC-1. Choose the environment that matches your OLED and navigation hardware.

| PlatformIO environment | OLED | Navigation |
| --- | --- | --- |
| `esp32-s3-devkitc-1` | 128×64 SSD1306 (0.96″) | Five buttons |
| `esp32-s3-sh1106` | 128×64 SH1106 | Five buttons |
| `esp32-s3-rotary` | 128×64 SSD1306 | Direct-wired encoder |
| `esp32-s3-rotary-i2c` | 128×64 SSD1306 | I²C seesaw encoder |
| `esp32-s3-oled-1p1` | 128×128 SH1107 (1.12″) | Five buttons |
| `esp32-s3-rotary-oled-1p1` | 128×128 SH1107 (1.12″) | Direct-wired encoder |
| `esp32-s3-rotary-i2c-oled-1p1` | 128×128 SH1107 (1.12″) | I²C seesaw encoder |

The 1.12″ target uses the Seeed Grove SH1107 128×128 configuration at `0x3C`. Check the controller, resolution, and I²C address of your module before choosing this build. [Seeed display details](https://wiki.seeedstudio.com/Grove-OLED-Display-1.12-SH1107_V3.0/)

```sh
pio run -e esp32-s3-rotary-i2c-oled-1p1 -t upload
pio device monitor -b 115200
```

| Hardware | ESP32-S3 GPIO |
| --- | --- |
| OLED SDA / SCL | 8 / 9 |
| nRF24 CE / CSN | 10 / 14 |
| nRF24 SCK / MOSI / MISO | 12 / 11 / 13 |
| Keypad rows | 4, 5, 6, 7 |
| Keypad columns | 15, 16, 17 |
| Up / Down / Left / Right / OK (switch to ground) | 18 / 21 / 42 / 39 / 40 |
| Direct rotary A / B / switch | 18 / 21 / 40 |
| I²C rotary SDA / SCL | 8 / 9, shared with OLED |
| Buzzer signal or transistor driver | 41 |

Use a 3.3 V supply and common ground for the OLED, nRF24, and encoder. Direct-wired encoder common and switch return go to GND. The direct-wired build frees two GPIO net. The Adafruit QT rotary module uses I²C address `0x36` on the existing OLED bus and frees all five navigation GPIO. Adjust [Board.h](include/Board.h) for another wiring layout or OLED address. [I²C encoder wiring](https://learn.adafruit.com/adafruit-i2c-qt-rotary-encoder?view=all)

For a buzzer module, connect its signal input to GPIO41 and share ground. For a bare buzzer that exceeds the GPIO's drive capability, use a transistor driver with a supply suited to the buzzer. Choose **Active buzzer** or **Passive piezo** under **Settings → Sound**. **Test buzzer** plays a two-pulse check from the OLED or a connected portal. Direct messages, send completion, failed delivery, and pairing have audible feedback by default. Key clicks, broadcast alerts, and startup sound are optional.

Generate one random group key with `openssl rand -hex 32`. In each handheld's USB serial terminal, enter `KEY` followed by a space and the same 64 hex digits. Use a terminal with local echo and session logging disabled. `STATUS` displays the device's station MAC and reports whether the key is loaded. Keep the key outside source control.

With five buttons, use Up/Down to move, OK to select and Left to go back. With the encoder, turn to move or change values, click to select or save, and hold to go back. In a conversation, turn through message pages and click to reply. **Broadcast** includes separate compose and history options. Set **Reverse dial direction** and, for a direct-wired encoder, **Transitions per detent** if needed.

The numeric keypad remains available in all builds. Repeat a number to cycle its letters, hold it to enter the digit, use `*` to delete and `#` to toggle numeric input. Change **Keypad lettering** to put ABC on 1 or 2. For manual MAC entry, use 12 hex digits. Keys 2 and 3 cycle A–F.

## Open the phone or desktop portal

```sh
npm ci
npm run dev
```

Open [localhost:3000](http://localhost:3000) on that computer. To use the portal from another device, serve the `out/` directory from an HTTPS static host after running `npm run build`. Web Bluetooth requires a secure context and a supported browser, such as Chrome on Android. [Browser requirements](https://developer.chrome.com/docs/capabilities/bluetooth)

On the OLED, choose **Phone bridge** and press OK or click the encoder. In the portal, select **Connect device**, choose the OpenChat handheld, and enter the passkey shown on its OLED when the operating system prompts. Opening the bridge starts a time-limited discoverability window. Select the panel action again to end the phone session.

The portal handles direct chats, broadcasts, contact changes, nearby pairing, radio status and 54 shared settings. The five-button build shows 51 settings, the I²C rotary build shows 53, and the direct rotary build shows all 54. The handheld stores contacts, message history and settings in NVS. Messages are limited to 140 UTF-8 bytes. Both interfaces use the same [settings schema](shared/settings.json).

## Automated checks

```sh
npm test
npm run build
c++ -std=c++17 -Wall -Wextra -Iinclude tests/controls.cpp -o /tmp/openchat-controls
/tmp/openchat-controls
pio run -e esp32-s3-rotary-i2c-oled-1p1
```

## Verify with two handhelds

1. Provision the same key on both devices. Match the ESP-NOW channel and, when using nRF24, its channel and data rate.
2. Start **Pair nearby** on both. Select the other device, compare the six-digit codes, and confirm on both to save the contacts. You can also add a contact by MAC.
3. Try a direct message and a broadcast in ESP-NOW only, nRF only, failover, and redundant modes. Direct messages show **Delivered** after the receiver stores the message and sends an acknowledgement. Broadcasts show **Sent** when a radio accepts the transmission and have no recipient acknowledgement.
4. In redundant mode, confirm that one logical message creates one inbox entry. For failover, set the receiver to the sender's secondary radio and confirm delivery after the configured timeout.
5. Connect the browser over BLE, send a reply, change a setting, and verify both on the OLED.
6. Run **Settings → Sound → Test buzzer** from the OLED and the portal. Also verify the encoder's turn, click, and hold behavior while receiving a long message.

The initial radio protocol uses AES-256-GCM with a shared group key for both direct and broadcast traffic. All key holders can decrypt group traffic. Pairing compares discovery codes to save the intended contact and does not establish a separate encryption key. The default PlatformIO build stores data in ordinary NVS. Hardware checks cover the pinout, OLED, buzzer, Bluetooth pairing and radio timing.
