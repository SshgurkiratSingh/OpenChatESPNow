#!/usr/bin/env python3
"""Compare the saved KiCad connectivity and the independent schematic connections."""
from collections import defaultdict
import json
import re

import pcbnew as p

from design import NAME, PARTS, ROOT


def read_sexpr(path):
    tokens = re.findall(r'"(?:[^"\\]|\\.)*"|[^()\s"]+|[()]', path.read_text(encoding="utf8"))
    stack = [[]]
    for token in tokens:
        if token == "(":
            child = []
            stack[-1].append(child)
            stack.append(child)
        elif token == ")":
            stack.pop()
        else:
            stack[-1].append(json.loads(token) if token.startswith('"') else token)
    assert len(stack) == 1 and len(stack[0]) == 1, "Malformed KiCad file"
    return stack[0][0]


def entries(form, tag):
    return [item for item in form[1:] if isinstance(item, list) and item[0] == tag]


def spaced(x, y):
    return round(float(x), 4), round(float(y), 4)


def verify_schematic():
    root = read_sexpr(ROOT / (NAME + ".kicad_sch"))
    library = {item[1]: item for item in entries(entries(root, "lib_symbols")[0], "symbol")}
    labels = defaultdict(set)
    for label in entries(root, "label"):
        labels[spaced(*entries(label, "at")[0][1:3])].add(label[1])
    wires = []
    for wire in entries(root, "wire"):
        xy = entries(entries(wire, "pts")[0], "xy")
        wires.append((spaced(*xy[0][1:]), spaced(*xy[1][1:])))
    nc = {spaced(*entries(mark, "at")[0][1:]) for mark in entries(root, "no_connect")}
    schematic = {}
    for symbol in entries(root, "symbol"):
        ref = next(item[2] for item in entries(symbol, "property") if item[1] == "Reference")
        lib = library[entries(symbol, "lib_id")[0][1]]
        x, y = spaced(*entries(symbol, "at")[0][1:3])
        symbol_net = {}
        for sub in entries(lib, "symbol"):
            for pin in entries(sub, "pin"):
                px, py = spaced(*entries(pin, "at")[0][1:3])
                at = spaced(x + px, y - py)
                number = entries(pin, "number")[0][1]
                if at in nc:
                    assert not any(at in edge for edge in wires), f"No-connect overlaps wire at {ref}.{number}"
                    symbol_net[number] = None
                else:
                    links = [edge for edge in wires if at in edge]
                    assert len(links) == 1, f"{ref}.{number} has {len(links)} schematic wires"
                    a, b = links[0]
                    nets = {net for point, tags in labels.items() if (a[1] == b[1] == point[1]
                            and min(a[0], b[0]) <= point[0] <= max(a[0], b[0])) for net in tags}
                    assert len(nets) == 1, f"{ref}.{number} maps to {nets}"
                    symbol_net[number] = nets.pop()
        schematic[ref] = symbol_net
    return schematic


def verify_firmware_pin_labels():
    board = (ROOT.parent / "include" / "Board.h").read_text()
    for name, expected in {"sda": 8, "scl": 9, "ce": 10, "mosi": 11, "sck": 12, "miso": 13, "csn": 14,
                           "buzzer": 41, "encoderA": 18, "encoderB": 21, "encoderSwitch": 40}.items():
        assert re.search(rf"\b{name}\s*=\s*{expected}\s*;", board), name
    for name, pins in {"rows": (4, 5, 6, 7), "columns": (15, 16, 17)}.items():
        result = re.search(rf"\b{name}\[\]\s*=\s*\{{([^}}]+)\}}", board).group(1)
        assert tuple(map(int, result.split(","))) == pins


def verify():
    verify_firmware_pin_labels()
    schematic = verify_schematic()
    board = p.LoadBoard(str(ROOT / (NAME + ".kicad_pcb")))
    board.BuildConnectivity()
    assert board.GetCopperLayerCount() == 4
    assert board.GetUnconnectedNetCount() == 0
    assert len(schematic) == len(list(board.GetFootprints())) == len(PARTS)
    pin_count = 0
    for fp in board.GetFootprints():
        ref = fp.GetReference()
        pins = schematic[ref]
        for pad in fp.Pads():
            number = pad.GetNumber()
            assert (pad.GetNetname().removeprefix("/") or None) == pins.get(number), f"PCB/schematic mismatch at {ref}.{number}"
            pin_count += 1
        for model in fp.Models():
            path = model.m_Filename.replace("${KIPRJMOD}/", "")
            assert (ROOT / path).is_file(), (ref, path)
    for part in PARTS:
        assert schematic[part.ref] == part.pins, part.ref
    print(f"Verified {len(schematic)} symbols, {pin_count} PCB pads, firmware GPIOs, 3D links and zero unrouted items.")


if __name__ == "__main__":
    verify()
