# OpenChat

OpenChat is an ESP32-S3 handheld messenger with a keypad and OLED. The Next.js portal connects by Bluetooth and uses the handheld's ESP-NOW or nRF24L01+ radio to send messages. The portal also has a standalone demo workspace.

## Flash the handheld

Use PlatformIO with the 8 MB ESP32-S3 DevKitC-1. Choose the environment that matches your 128×64 OLED controller.

```sh
pio run -e esp32-s3-devkitc-1 -t upload  # SSD1306
pio run -e esp32-s3-sh1106 -t upload   # SH1106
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
| Optional active buzzer driver | 41 |

Use a 3.3 V supply and common ground for the OLED and nRF24 module. Adjust [Board.h](include/Board.h) for another wiring layout or OLED address.

Generate one random group key with `openssl rand -hex 32`. In each handheld's USB serial terminal, enter `KEY` followed by a space and the same 64 hex digits. Use a terminal with local echo and session logging disabled. `STATUS` displays the device's station MAC and reports whether the key is loaded. Keep the key outside source control.

Use Up/Down to select, OK to open and Left to return. On the keypad, repeat a number to cycle its letters, hold it to enter the digit, use `*` to delete and `#` to toggle numeric input. Change **Keypad lettering** in Settings to put ABC on 1 or 2. For manual MAC entry, use 12 hex digits. Keys 2 and 3 cycle A–F.

## Open the phone or desktop portal

```sh
npm ci
npm run dev
```

Open [localhost:3000](http://localhost:3000) on that computer. To use the portal from another device, serve the `out/` directory from an HTTPS static host after running `npm run build`. Web Bluetooth requires a secure context and a supported browser, such as Chrome on Android. [Browser requirements](https://developer.chrome.com/docs/capabilities/bluetooth)

On the OLED, choose **Phone bridge** and press OK. In the portal, select **Connect device**, choose the OpenChat handheld, and enter the passkey shown on its OLED when the operating system prompts. Opening the bridge starts a time-limited discoverability window. Press OK in the bridge panel to end the phone session.

The portal handles direct chats, broadcasts, contact changes, nearby pairing, radio status and 36 settings. The handheld stores contacts, message history and settings in NVS. Messages are limited to 140 UTF-8 bytes. The OLED uses the same [settings schema](shared/settings.json) as the portal.

## Verify with two handhelds

1. Provision the same key on both devices. Match the ESP-NOW channel and, when using nRF24, its channel and data rate.
2. Start **Pair nearby** on both. Select the other device, compare the six-digit codes, and confirm on both to save the contacts. You can also add a contact by MAC.
3. Try a direct message and a broadcast in ESP-NOW only, nRF only, failover, and redundant modes. Direct messages show **Delivered** after the receiver stores the message and sends an acknowledgement. Broadcasts show **Sent** when a radio accepts the transmission and have no recipient acknowledgement.
4. In redundant mode, confirm that one logical message creates one inbox entry. For failover, set the receiver to the sender's secondary radio and confirm delivery after the configured timeout.
5. Connect the browser over BLE, send a reply, change a setting, and verify both on the OLED.

The initial radio protocol uses AES-256-GCM with a shared group key for both direct and broadcast traffic. All key holders can decrypt group traffic. Pairing compares discovery codes to save the intended contact and does not establish a separate encryption key. The default PlatformIO build stores data in ordinary NVS. The project has separate build targets for the two OLED controllers and live hardware validation is needed for the pinout, Bluetooth pairing and radio timing.
