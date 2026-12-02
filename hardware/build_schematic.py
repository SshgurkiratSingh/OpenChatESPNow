#!/usr/bin/env python3
"""Generate an editable KiCad 6+ schematic and its carrier BOM."""
import csv
import json
from collections import defaultdict

from design import KEYS, NAME, PARTS, ROOT, uid


def q(value):
    return json.dumps(value, ensure_ascii=False)


def fmt(x):
    return f"{x:.4f}".rstrip("0").rstrip(".") or "0"


def pos(x, y):
    return f"{fmt(x)} {fmt(y)}"


def effect(size, extra=""):
    return f"(effects (font (size {size} {size})) {extra})"


def property_(key, value, number, x, y, size=1, extra=""):
    return f"(property {q(key)} {q(value)} (id {number}) (at {pos(x, y)} 0) {effect(size, extra)})"


def wire(a, b, key):
    return f"(wire (pts (xy {pos(*a)}) (xy {pos(*b)})) (stroke (width 0) (type default) (color 0 0 0 0)) (uuid {uid(key)}))"


def label(net, x, y, key):
    return f"(label {q(net)} (at {pos(x, y)} 0) {effect(0.92, '(justify left bottom)')} (uuid {uid(key)}))"


def graphic(a, b):
    return f"(polyline (pts (xy {pos(*a)}) (xy {pos(*b)})) (stroke (width 0.254) (type default) (color 0 0 0 0)) (fill (type none)))"


def annotation(text, x, y, size=1.27):
    return f"(text {q(text)} (at {pos(x, y)} 0) {effect(size, '(justify left)')} (uuid {uid(text)}))"


def pin(name, number, x, y, angle, length=2.54):
    return (f"(pin passive line (at {pos(x, y)} {angle}) (length {length}) "
            f"(name {q(name)} {effect(0.96)}) (number {q(number)} {effect(0.82)}))")


def sym_definition(symbol, part, half, pins, body, show_names):
    pname = "(pin_names (offset 0.762))" if show_names else "(pin_numbers hide) (pin_names (offset 0) hide)"
    title = "".join(property_(key, value, idx, 0, 0, 1, "hide")
                    for idx, (key, value) in enumerate([
                        ("Reference", part.ref.rstrip("0123456789")), ("Value", part.value),
                        ("Footprint", part.footprint), ("Datasheet", "")]))
    return (f"(symbol {q('OpenChat:' + symbol)} {pname} (in_bom yes) (on_board yes) {title}"
            f"(symbol {q(symbol + '_0_1')} {body})(symbol {q(symbol + '_1_1')} {''.join(pins)}))")


def symbol_body(part):
    if part.ref.startswith("SW") and part.ref != "SW13":
        return "MatrixKey", 2.54, [("1", -5.08, 0, 0), ("2", 5.08, 0, 180)], (
            graphic((-2.54, 0), (-1.52, 0)) + graphic((1.52, 0), (2.54, 0))
            + graphic((-1.8, 0.95), (1.8, 0.95)) + graphic((0, 0.95), (0, 1.85))), False
    if part.ref.startswith(("R", "C", "D")):
        half = 1.6
        if part.ref.startswith("C"):
            shape = graphic((-0.7, -1.8), (-0.7, 1.8)) + graphic((0.7, -1.8), (0.7, 1.8))
            shape += graphic((-2.54, 0), (-0.7, 0)) + graphic((0.7, 0), (2.54, 0))
        elif part.ref.startswith("D"):
            shape = graphic((-0.9, -1.5), (-0.9, 1.5)) + graphic((-0.9, 0), (1.2, 1.4))
            shape += graphic((1.2, 1.4), (1.2, -1.4)) + graphic((1.2, -1.4), (-0.9, 0))
            shape += graphic((-2.54, 0), (-0.9, 0)) + graphic((1.2, 0), (2.54, 0))
        else:
            shape = "(rectangle (start -2.54 -1) (end 2.54 1) (stroke (width 0.254) (type default) (color 0 0 0 0)) (fill (type none)))"
        return part.ref, half, [("1", -5.08, 0, 0), ("2", 5.08, 0, 180)], shape, False
    if part.ref == "Q1":
        shape = graphic((-2.54, 0), (-0.8, 0)) + graphic((-0.8, -2), (-0.8, 2))
        shape += graphic((0, -2), (0, 2)) + graphic((0, -1.5), (2.54, -1.5)) + graphic((0, 1.5), (2.54, 1.5))
        shape += graphic((0.35, 0), (1.45, 0.55)) + graphic((0.35, 0), (1.45, -0.55))
        shape += graphic((1.45, -0.55), (1.45, 0.55)) + graphic((1.45, 0), (2.54, 0))
        shape += graphic((2.54, 0), (2.54, -1.5))
        return "AO3400A", 2.54, [("1", -5.08, 0, 0), ("2", 5.08, -1.5, 180), ("3", 5.08, 1.5, 180)], shape, False
    if not part.pins:
        return "MountingHole", 2, [], (
            "(circle (center 0 0) (radius 1.6) (stroke (width 0.254) (type default) (color 0 0 0 0)) (fill (type none)))"), False
    rows = list(part.pins)
    half = len(rows) * 1.27 + 1.27
    pins = [(number, -11.43, (len(rows) - 1) * 1.27 - i * 2.54, 0) for i, number in enumerate(rows)]
    shape = (f"(rectangle (start -8.89 {half}) (end 8.89 {-half}) "
             "(stroke (width 0.254) (type default) (color 0 0 0 0)) (fill (type background)))")
    return part.ref, half, pins, shape, True


def link_name(part, number):
    if part.ref in ("J1", "J2") and part.pins[number]:
        name = part.pins[number]
        return name.rpartition("_")[2] if "GPIO" in name else name
    if part.ref == "J3":
        return ("GND", "3V3", "CE", "CSN", "SCK", "MOSI", "MISO", "IRQ")[int(number) - 1]
    return {"MP": "Shell", "S1": "SW", "S2": "SW return"}.get(number, number)


def schematic():
    x_y = {
        "J1": (52.07, 61), "J2": (107.95, 61), "J3": (165.10, 54.61),
        "C1": (153.67, 77.47), "C2": (153.67, 91.44),
        "J4": (223.52, 48.26), "J5": (279.40, 48.26), "SW13": (223.52, 80.01),
        "C3": (267.97, 87.63), "R3": (267.97, 71.12), "R4": (267.97, 100.33),
        "R1": (339.09, 48.26), "R2": (339.09, 63.5), "Q1": (339.09, 80.01),
        "D1": (339.09, 95.25), "J6": (388.62, 48.26),
        "TP1": (388.62, 76.20), "TP2": (388.62, 91.44),
        "J7": (231.14, 168.91),
    }
    for i in range(12):
        row, col = divmod(i, 3)
        x_y[f"SW{i + 1}"] = (46.99 + col * 57.15, 143.51 + row * 25.4)
    for i in range(4):
        x_y[f"H{i + 1}"] = (262.89 + i * 33.02, 155.575)
    lib, instances, items = {}, [], []
    for part in PARTS:
        symbol, height, pins, body, names = symbol_body(part)
        x, y = x_y[part.ref]
        if symbol not in lib:
            lib[symbol] = sym_definition(symbol, part, height,
                                         [pin(link_name(part, n), n, u, v, angle) for n, u, v, angle in pins], body, names)
        items.append(
            f"(symbol (lib_id {q('OpenChat:' + symbol)}) (at {pos(x, y)} 0) (unit 1) (in_bom yes) (on_board yes) (uuid {uid(part.ref)})"
            + property_("Reference", part.ref, 0, x, y - height - 2.54)
            + property_("Value", part.value, 1, x, y + height + 2.54)
            + property_("Footprint", part.footprint, 2, x, y, 1, "hide")
            + property_("Datasheet", "", 3, x, y, 1, "hide")
            + "".join(f"(pin {q(n)} (uuid {uid(part.ref + '/pin/' + n)}))" for n, *_ in pins) + ")")
        instances.append(f"(path {q('/' + uid(part.ref))} (reference {q(part.ref)}) (unit 1) "
                         f"(value {q(part.value)}) (footprint {q(part.footprint)}))")
        for number, u, v, angle in pins:
            px, py = x + u, y - v
            key = f"{part.ref}/{number}"
            net = part.pins[number]
            if not net:
                items.append(f"(no_connect (at {pos(px, py)}) (uuid {uid(key)}))")
            elif angle == 0:
                items.append(wire((px - 21.59, py), (px, py), key + "/wire"))
                items.append(label(net, px - 21.59, py, key + "/net"))
            else:
                items.append(wire((px, py), (px + 22.86, py), key + "/wire"))
                items.append(label(net, px + 1.27, py, key + "/net"))
    notes = [
        ("ESP32-S3 DevKitC-1 v1.1 sockets", 19.05, 23, 1.8),
        ("nRF24L01+ / 3.3 V only", 136, 23, 1.8),
        ("OLED and rotary controls", 198, 23, 1.8),
        ("Buzzer / low-side driver", 314, 23, 1.8),
        ("Use DevKit USB for power. The 5 V header pin is open.", 19.05, 104.14, 1.05),
        ("Use a standard PCB-antenna module. IRQ is open.", 135, 109.2, 1.02),
        ("R3/R4 are DNP when the I2C modules provide pull-ups.", 194, 112, 1.05),
        ("Fit the EC11E or the QT rotary module for the chosen firmware.", 194, 116, 1.05),
        ("KEY MATRIX  /  4 rows, 3 columns", 19.05, 128, 1.8),
        ("On-board keys and the optional harness share the matrix.", 176, 192.5, 1.1),
        ("Key legends use ABC on 1.", 176, 198, 1.1),
        ("MECHANICAL", 262, 136, 1.8),
        ("M3 enclosure mounts. OLED attaches to the front enclosure by cable.", 250, 171, 1.1),
        ("Leave the radio antenna cutouts and USB cable sweep clear.", 250, 177, 1.1),
    ]
    items += [annotation(*item) for item in notes]
    out = ROOT / (NAME + ".kicad_sch")
    out.write_text(
        f"(kicad_sch (version 20211123) (generator eeschema) (uuid {uid('sheet')}) (paper \"A3\")\n"
        '  (title_block (title "OpenChat carrier") (rev "A") (company "OpenChat"))\n'
        "  (lib_symbols\n    " + "\n    ".join(lib.values()) + "\n  )\n  "
        + "\n  ".join(items) + '\n  (sheet_instances (path "/" (page "1")))\n'
        + "  (symbol_instances\n    " + "\n    ".join(instances) + "\n  )\n)\n", encoding="utf8")


def bom():
    items = defaultdict(list)
    for part in PARTS:
        value = "6 mm through-hole tactile switch" if part.ref.startswith("SW") and part.ref != "SW13" else part.value
        if part.pins:
            items[(value, part.footprint)].append(part.ref)
    with (ROOT / "bom.csv").open("w", newline="", encoding="utf8") as file:
        out = csv.writer(file)
        out.writerow(["References", "Quantity", "Value / description", "Footprint or fit"])
        for (value, footprint), refs in items.items():
            out.writerow([", ".join(refs), len(refs), value, footprint])
        for value, fit in [
            ("ESP32-S3-DevKitC-1-N8 v1.1", "Fits J1/J2, 22 pins per row, 22.86 mm row spacing"),
            ("Low-power nRF24L01+ PCB-antenna module", "Fits J3, 2x4 / 2.54 mm, 3.3 V"),
            ("Seeed Grove OLED 1.12 in SH1107", "Enclosure mounted, PH-to-Grove cable to J4"),
            ("Adafruit QT rotary encoder #4991", "Optional alternative to SW13, cable to J5"),
            ("3.3 V active buzzer or passive piezo", "Cable to J6, pin 1 positive"),
        ]:
            out.writerow(["Module", 1, value, fit])


if __name__ == "__main__":
    schematic()
    bom()
