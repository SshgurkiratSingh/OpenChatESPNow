"""OpenChat carrier placement and electrical connections in millimetres."""
from dataclasses import dataclass
from pathlib import Path
from uuid import NAMESPACE_URL, uuid5

ROOT = Path(__file__).resolve().parent
NAME = "OpenChat-Carrier"
ORIGIN = (35, 25)
THICKNESS = 1.6
WIDTH, HEIGHT = 96, 122
OUTLINE = [(3, 0), (11.5, 0), (11.5, 17), (31.36, 17), (31.36, 0), (93, 0),
           (96, 3), (96, 119), (93, 122), (3, 122), (0, 119), (0, 105),
           (11, 105), (11, 80), (0, 80), (0, 3)]


def uid(key):
    return str(uuid5(NAMESPACE_URL, f"https://openchat.local/carrier-rev-a/{key}"))


@dataclass
class Part:
    ref: str
    value: str
    footprint: str
    at: tuple
    pins: dict
    section: str
    angle: float = 0


def numbered(*nets):
    return {str(i): net for i, net in enumerate(nets, 1)}


SOCKET = "Connector_PinSocket_2.54mm:PinSocket_"
HEADER = "Connector_PinHeader_2.54mm:PinHeader_"
RES = "Resistor_SMD:R_0805_2012Metric"
CAP = "Capacitor_SMD:C_0805_2012Metric"
SW = "Button_Switch_THT:SW_PUSH_6mm"
DEVKIT_LEFT = numbered("3V3", "3V3", None, "ROW1_GPIO4", "ROW2_GPIO5", "ROW3_GPIO6",
                       "ROW4_GPIO7", "COL1_GPIO15", "COL2_GPIO16", "COL3_GPIO17",
                       "ENC_A_GPIO18", "I2C_SDA_GPIO8", None, None, "I2C_SCL_GPIO9",
                       "NRF_CE_GPIO10", "SPI_MOSI_GPIO11", "SPI_SCK_GPIO12", "SPI_MISO_GPIO13",
                       "NRF_CSN_GPIO14", None, "GND")
DEVKIT_RIGHT = numbered("GND", None, None, None, None, None, "BUZZER_GPIO41", "ENC_SW_GPIO40",
                        None, None, None, None, None, None, None, None, None, "ENC_B_GPIO21",
                        None, None, "GND", "GND")
DISPLAY = numbered("I2C_SCL_GPIO9", "I2C_SDA_GPIO8", "3V3", "GND")
QT = numbered("GND", "3V3", "I2C_SDA_GPIO8", "I2C_SCL_GPIO9")
PARTS = [
    Part("J1", "DevKitC-1 / J1", SOCKET + "1x22_P2.54mm_Vertical", (10, 8.3), DEVKIT_LEFT, "Controller"),
    Part("J2", "DevKitC-1 / J3", SOCKET + "1x22_P2.54mm_Vertical", (32.86, 8.3), DEVKIT_RIGHT, "Controller"),
    Part("J3", "nRF24L01+ socket", SOCKET + "2x04_P2.54mm_Vertical", (23, 88.8),
         numbered("GND", "3V3", "NRF_CE_GPIO10", "NRF_CSN_GPIO14", "SPI_SCK_GPIO12",
                  "SPI_MOSI_GPIO11", "SPI_MISO_GPIO13", None), "Radio"),
    Part("J4", "OLED / Grove cable", "Connector_JST:JST_PH_B4B-PH-K_1x04_P2.00mm_Vertical",
         (45, 29), DISPLAY, "Display / controls", 90),
    Part("J5", "QT encoder / 0x36", "Connector_JST:JST_SH_SM04B-SRSS-TB_1x04-1MP_P1.00mm_Horizontal",
         (50, 54), {**QT, "MP": None}, "Display / controls"),
    Part("J6", "3.3 V buzzer", HEADER + "1x02_P2.54mm_Vertical", (28.5, 114), numbered("3V3", "BUZZ_LOW"), "Buzzer", 90),
    Part("J7", "Keypad / optional harness", HEADER + "1x07_P2.54mm_Vertical", (38.5, 88.8),
         numbered("ROW1_GPIO4", "ROW2_GPIO5", "ROW3_GPIO6", "ROW4_GPIO7",
                  "COL1_GPIO15", "COL2_GPIO16", "COL3_GPIO17"), "Keypad"),
    Part("SW13", "EC11E with push switch", "Rotary_Encoder:RotaryEncoder_Alps_EC11E-Switch_Vertical_H20mm",
         (67, 54), {"A": "ENC_A_GPIO18", "B": "ENC_B_GPIO21", "C": "GND", "S1": "ENC_SW_GPIO40",
                    "S2": "GND", "MP": "GND"}, "Display / controls"),
    Part("R1", "100R", RES, (21.5, 106.5), numbered("BUZZER_GPIO41", "BUZZ_GATE"), "Buzzer"),
    Part("R2", "100k", RES, (20.7, 111.3), numbered("BUZZ_GATE", "GND"), "Buzzer", 90),
    Part("R3", "4.7k (DNP)", RES, (38, 25), numbered("3V3", "I2C_SDA_GPIO8"), "Display / controls"),
    Part("R4", "4.7k (DNP)", RES, (38, 29), numbered("3V3", "I2C_SCL_GPIO9"), "Display / controls"),
    Part("Q1", "AO3400A", "Package_TO_SOT_SMD:SOT-23", (24.2, 110), numbered("BUZZ_GATE", "GND", "BUZZ_LOW"), "Buzzer"),
    Part("D1", "SS14", "Diode_SMD:D_SOD-123", (29.5, 109.5), numbered("3V3", "BUZZ_LOW"), "Buzzer"),
    Part("C1", "100nF", CAP, (27.4, 87.4), numbered("3V3", "GND"), "Radio"),
    Part("C2", "22uF", "Capacitor_SMD:C_1206_3216Metric", (31.4, 91), numbered("3V3", "GND"), "Radio", 90),
    Part("C3", "100nF", CAP, (42, 36), numbered("3V3", "GND"), "Display / controls"),
    Part("TP1", "3V3", "TestPoint:TestPoint_Pad_D1.5mm", (36.6, 114), numbered("3V3"), "Buzzer"),
    Part("TP2", "GND", "TestPoint:TestPoint_Pad_D1.5mm", (36.6, 118), numbered("GND"), "Buzzer"),
]
KEYS = [("1", "ABC"), ("2", "DEF"), ("3", "GHI"), ("4", "JKL"), ("5", "MNO"), ("6", "PQRS"),
        ("7", "TUV"), ("8", "WXYZ"), ("9", ".,?!"), ("*", "DEL"), ("0", "SPACE"), ("#", "MODE")]
ROW_NETS = [DEVKIT_LEFT[str(i)] for i in range(4, 8)]
COL_NETS = [DEVKIT_LEFT[str(i)] for i in range(8, 11)]
for i, (key, _) in enumerate(KEYS):
    row, col = divmod(i, 3)
    PARTS.append(Part(f"SW{i + 1}", f"Key {key}", SW, (49.75 + col * 15, 72 + row * 12),
                      numbered(ROW_NETS[row], COL_NETS[col]), "Keypad"))
for i, at in enumerate([(4.3, 5.5), (91, 5.5), (4.8, 115), (91.5, 118)], 1):
    PARTS.append(Part(f"H{i}", "M3 enclosure", "MountingHole:MountingHole_3.2mm_M3", at, {}, "Mechanical"))

DEVKIT_BODY = (8.73, 7.03, 25.4, 62.74)
NRF_BODY = (-4.75, 84.85, 29.0, 15.0)
OLED_ENVELOPE = (54, 7.5, 35, 35)
