# OpenChat carrier · Rev A

A 96 × 122 mm, 1.6 mm, four-layer ESP32-S3 handheld carrier. The carrier uses socketed radio modules and a 12-key matrix. It has a through-hole EC11E rotary encoder footprint and a separate I²C encoder port. The OLED mounts to the enclosure and connects by cable.

## Design files

| File | Use |
| --- | --- |
| [OpenChat-Carrier.kicad_pro](OpenChat-Carrier.kicad_pro) | Open the KiCad project |
| [OpenChat-Carrier.kicad_sch](OpenChat-Carrier.kicad_sch) | Schematic with the radio, controls, display and buzzer circuits |
| [OpenChat-Carrier.kicad_pcb](OpenChat-Carrier.kicad_pcb) | Routed board with filled ground copper and linked local 3D models |
| [OpenChat-Assembly.step](OpenChat-Assembly.step) | Drilled carrier and component envelopes for enclosure CAD |
| [OpenChat-Assembly.png](OpenChat-Assembly.png) | Isometric view of the assembly with the direct-wired dial fitted |
| [bom.csv](bom.csv) | Carrier parts and plug-in modules |
| [drc-report.txt](drc-report.txt) | KiCad design-rule report |

The STEP assembly uses simplified module and connector geometry. Measure the actual OLED mounting features, USB plugs, buzzer and enclosure controls before committing the case tooling. Use the four M3 holes to locate the carrier.

## Connectors and build options

| Reference | Connection |
| --- | --- |
| J1 and J2 | DevKitC-1 v1.1 headers J1 and J3, respectively. Two 22-pin sockets on 2.54 mm pitch with 22.86 mm between rows. USB connectors face the keypad end. |
| J3 | 2×4 nRF24L01+ module. Pin order is GND, 3V3, CE, CSN, SCK, MOSI, MISO, IRQ. The antenna faces the side cutout. The firmware polls the radio. |
| J4 | Four-pin JST-PH OLED cable. Carrier pins 1–4 are SCL, SDA, 3V3, GND. Verify the PH-to-Grove harness pin order at both ends. |
| J5 | Four-pin JST-SH QT encoder. Pins 1–4 are GND, 3V3, SDA, SCL. Default encoder address is `0x36`. |
| J6 | Two-pin 3.3 V buzzer. Pin 1 is positive. Pin 2 is the MOSFET-switched return. |
| J7 | Optional 4×3 keypad harness. Pins 1–4 are rows 1–4. Pins 5–7 are columns 1–3. It shares the on-board matrix. |
| SW13 | EC11E rotary encoder with push switch and 20 mm shaft. A/B/switch use GPIO18, GPIO21 and GPIO40. |

Power the carrier via the DevKit's USB connector. Use a standard low-power PCB-antenna nRF24L01+ module at 3.3 V. Align the module's GND pin with the carrier's square pad. Leave the antenna cutouts clear and keep metal fasteners and enclosure hardware away from the antennas.

The default assembly fits SW13 and uses `esp32-s3-rotary-oled-1p1`. For a QT encoder, leave SW13 unpopulated, connect the QT module to J5, and use `esp32-s3-rotary-i2c-oled-1p1`. Set **Keypad lettering** to **ABC on 1** to match the board legends. R3 and R4 are optional 4.7 kΩ I²C pull-ups. Fit them only if the connected modules leave the bus without effective pull-ups.

The buzzer driver is an AO3400A low-side switch with a gate resistor, pull-down and SS14 flyback diode. The firmware can drive a 3.3 V active buzzer or PWM-controlled passive piezo. Use an I²C SH1107 128×128 display configured at `0x3C` with the 1.12-inch firmware variants.

## Verify and regenerate

The CAD generators use KiCad's `pcbnew` Python bindings and NumPy. The STEP and preview generator also uses Pillow and the OpenCascade Python bindings (`cadquery-ocp-novtk`). From the repository root:

```sh
/usr/bin/python3 -B hardware/build_schematic.py
/usr/bin/python3 -B hardware/build_pcb.py
/usr/bin/python3 -B hardware/build_3d.py
/usr/bin/python3 -B hardware/verify.py
```

`verify.py` checks that the saved schematic and PCB agree, that the firmware pin map matches, and that the PCB has zero unrouted connections. Run a prototype bench test for 3.3 V rail stability during radio operation, encoder direction, all keypad buttons, OLED cable orientation and buzzer polarity.

## Reference drawings

- [Espressif DevKitC-1 v1.1 pinout and mechanical files](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-devkitc-1/user_guide_v1.1.html)
- [Elechouse nRF24L01+ module pinout and spacing](https://www.elechouse.com/elechouse/images/product/1800-nrf24l01/)
- [Seeed Grove SH1107 1.12-inch OLED](https://wiki.seeedstudio.com/Grove-OLED-Display-1.12-SH1107_V3.0/)
- [Adafruit I²C QT encoder](https://learn.adafruit.com/adafruit-i2c-qt-rotary-encoder?view=all)
