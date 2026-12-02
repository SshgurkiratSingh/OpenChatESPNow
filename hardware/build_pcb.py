#!/usr/bin/env python3
"""Generate the OpenChat KiCad board. Requires KiCad pcbnew and NumPy."""
from collections import defaultdict
from heapq import heappop, heappush
from itertools import pairwise
from math import ceil, floor, hypot
from pathlib import Path
import re

import numpy as np
import pcbnew as p

from design import DEVKIT_BODY, HEIGHT, KEYS, NAME, NRF_BODY, OLED_ENVELOPE, ORIGIN, OUTLINE, PARTS, ROOT, THICKNESS, WIDTH, uid

LIB = Path("/usr/share/kicad/footprints")
LAYERS = (p.F_Cu, p.B_Cu, p.In2_Cu)
UNIT = p.FromMM
MM = p.ToMM
GRID = 0.25
NX, NY = round(WIDTH / GRID) + 1, round(HEIGHT / GRID) + 1
CLEARANCE = 0.22
VIA = 0.70
VIA_DRILL = 0.30
WIDTHS = {"3V3": 0.38, "GND": 0.32, "BUZZ_LOW": 0.38}


def pt(point):
    return p.wxPoint(UNIT(ORIGIN[0] + point[0]), UNIT(ORIGIN[1] + point[1]))


def xy(vector):
    return (round(MM(vector.x) - ORIGIN[0], 6), round(MM(vector.y) - ORIGIN[1], 6))


def local_grid(point):
    return (round(point[0] / GRID), round(point[1] / GRID))


def real(node):
    return (node[0] * GRID, node[1] * GRID)


def span(minimum, maximum, limit):
    return slice(max(0, floor(minimum / GRID)), min(limit, ceil(maximum / GRID) + 1))


def mark(mask, a, b, radius, is_box=False):
    x = span(min(a[0], b[0]) - radius, max(a[0], b[0]) + radius, NX)
    y = span(min(a[1], b[1]) - radius, max(a[1], b[1]) + radius, NY)
    xx = np.arange(x.start, x.stop)[:, None] * GRID
    yy = np.arange(y.start, y.stop)[None, :] * GRID
    if is_box:
        dx = np.maximum(np.maximum(a[0] - xx, xx - b[0]), 0)
        dy = np.maximum(np.maximum(a[1] - yy, yy - b[1]), 0)
    else:
        vx, vy = b[0] - a[0], b[1] - a[1]
        dot = np.clip(((xx - a[0]) * vx + (yy - a[1]) * vy) / (vx * vx + vy * vy), 0, 1) if a != b else 0
        dx, dy = xx - a[0] - dot * vx, yy - a[1] - dot * vy
    mask[x, y] |= dx * dx + dy * dy <= radius * radius


def edge_mask(radius):
    xx = np.arange(NX)[:, None] * GRID
    yy = np.arange(NY)[None, :] * GRID
    inside = np.zeros((NX, NY), dtype=bool)
    for (x1, y1), (x2, y2) in pairwise(OUTLINE + OUTLINE[:1]):
        if y1 != y2:
            inside ^= ((y1 > yy) != (y2 > yy)) & (xx < (x2 - x1) * (yy - y1) / (y2 - y1) + x1)
    forbidden = ~inside
    for a, b in pairwise(OUTLINE + OUTLINE[:1]):
        mark(forbidden, a, b, radius + 0.55)
    return forbidden


def draw_line(board, a, b, layer, width=0.10):
    shape = p.PCB_SHAPE(board)
    shape.SetShape(p.SHAPE_T_SEGMENT)
    shape.SetStart(pt(a))
    shape.SetEnd(pt(b))
    shape.SetLayer(layer)
    shape.SetWidth(UNIT(width))
    board.Add(shape)


def label(board, text, pos, size=1.05, layer=p.F_SilkS):
    obj = p.PCB_TEXT(board)
    obj.SetText(text)
    obj.SetTextSize(p.wxSize(UNIT(size), UNIT(size)))
    obj.SetTextThickness(UNIT(max(0.12, size * 0.15)))
    obj.SetPosition(pt(pos))
    obj.SetLayer(layer)
    board.Add(obj)


def assembly_box(board, rect, title):
    x, y, w, h = rect
    corners = [(x, y), (x + w, y), (x + w, y + h), (x, y + h), (x, y)]
    for a, b in pairwise(corners):
        draw_line(board, a, b, p.Dwgs_User)
    label(board, title, (x + w / 2, y + h / 2), layer=p.Dwgs_User)


class Router:
    def __init__(self, board, nets, pads):
        self.board, self.nets, self.pads = board, nets, pads
        self.wires = []
        self.vias = []
        self.mask_cache = {}

    def masks(self, net):
        width = WIDTHS.get(net, 0.26)
        radius, via_r = width / 2, VIA / 2
        if width not in self.mask_cache:
            self.mask_cache[width] = (edge_mask(radius), edge_mask(via_r))
        edge, via_edge = self.mask_cache[width]
        layers, via_mask = [edge.copy() for _ in LAYERS], via_edge.copy()
        for name, _, a, b, sides in self.pads:
            mark(via_mask, a, b, via_r + CLEARANCE, True)
            if name != net:
                for layer in sides:
                    mark(layers[layer], a, b, radius + CLEARANCE + 0.04, True)
        for other, layer, a, b, size in self.wires:
            if net != other:
                mark(layers[layer], a, b, radius + size / 2 + CLEARANCE + 0.03)
                mark(via_mask, a, b, via_r + size / 2 + CLEARANCE + 0.03)
        for other, at in self.vias:
            mark(via_mask, at, at, VIA + CLEARANCE)
            if net != other:
                for layer in layers:
                    mark(layer, at, at, radius + via_r + CLEARANCE + 0.03)
        return layers, via_mask

    def paths(self, net, a, b):
        pa, sa = a
        pb, sb = b
        if pa == pb:
            return
        layers, no_via = self.masks(net)
        start, goal = local_grid(pa), local_grid(pb)
        sources = [(start[0], start[1], z) for z in sa if not layers[z][start]]
        goals = {(goal[0], goal[1], z) for z in sb if not layers[z][goal]}
        if not sources or not goals:
            raise ValueError(f"Blocked pad on {net}: {a} -> {b}")

        def h(node):
            dx, dy = abs(node[0] - goal[0]), abs(node[1] - goal[1])
            return max(dx, dy) * 10 + min(dx, dy) * 4 + (0 if node[2] in sb else 105)

        queue = [(h(node), 0, node) for node in sources]
        back = dict.fromkeys(sources)
        dist = dict.fromkeys(sources, 0)
        moves = ((1, 0, 10), (-1, 0, 10), (0, 1, 10), (0, -1, 10),
                 (1, 1, 14), (-1, -1, 14), (-1, 1, 14), (1, -1, 14))
        while queue:
            _, cost, node = heappop(queue)
            if dist[node] != cost:
                continue
            if node in goals:
                route = [node]
                while back[node] is not None:
                    node = back[node]
                    route.append(node)
                self.emit(net, pa, pb, list(reversed(route)))
                return
            x, y, z = node
            candidates = [(dx, dy, z, step) for dx, dy, step in moves]
            if not no_via[x, y]:
                candidates += [(0, 0, nz, 105) for nz in range(len(LAYERS)) if nz != z]
            for dx, dy, nz, step in candidates:
                nx, ny = x + dx, y + dy
                target = (nx, ny, nz)
                if not (0 <= nx < NX and 0 <= ny < NY) or layers[nz][nx, ny]:
                    continue
                if dx and dy and (layers[z][nx, y] or layers[z][x, ny]):
                    continue
                total = cost + step
                if total >= dist.get(target, 1_000_000):
                    continue
                dist[target] = total
                back[target] = node
                heappush(queue, (total + h(target), total, target))
        raise ValueError(f"No route for {net} between {a} and {b}")

    def emit(self, net, pa, pb, route):
        size = WIDTHS.get(net, 0.26)

        def track(layer, a, b):
            if a == b:
                return
            wire = p.PCB_TRACK(self.board)
            wire.SetNet(self.nets[net])
            wire.SetLayer(LAYERS[layer])
            wire.SetStart(pt(a))
            wire.SetEnd(pt(b))
            wire.SetWidth(UNIT(size))
            self.board.Add(wire)
            self.wires.append((net, layer, a, b, size))

        track(route[0][2], pa, real(route[0]))
        first = route[0]
        delta = None
        for a, b in pairwise(route):
            change = (b[0] - a[0], b[1] - a[1])
            if delta != change or a[2] != b[2]:
                track(a[2], real(first), real(a))
                first = a
            if a[2] != b[2]:
                if (net, real(a)) not in self.vias:
                    via = p.PCB_VIA(self.board)
                    via.SetPosition(pt(real(a)))
                    via.SetWidth(UNIT(VIA))
                    via.SetDrill(UNIT(VIA_DRILL))
                    via.SetViaType(p.VIATYPE_THROUGH)
                    via.SetLayerPair(p.F_Cu, p.B_Cu)
                    via.SetNet(self.nets[net])
                    self.board.Add(via)
                    self.vias.append((net, real(a)))
                first = b
            delta = change
        track(route[-1][2], real(first), real(route[-1]))
        track(route[-1][2], real(route[-1]), pb)

    def route(self, net, terminals):
        wired = [terminals.pop(0)]
        while terminals:
            a, b = min(((a, b) for a in wired for b in terminals),
                       key=lambda pair: hypot(pair[0][0][0] - pair[1][0][0], pair[0][0][1] - pair[1][0][1]))
            self.paths(net, a, b)
            wired.append(b)
            terminals.remove(b)


def ground_zone(board, net, layer):
    zone = p.ZONE(board)
    zone.SetLayer(layer)
    zone.SetNet(net)
    zone.SetLocalClearance(UNIT(0.25))
    zone.SetMinThickness(UNIT(0.24))
    zone.SetPadConnection(p.ZONE_CONNECTION_THERMAL)
    zone.SetThermalReliefGap(UNIT(0.30))
    zone.SetThermalReliefSpokeWidth(UNIT(0.28))
    zone.Outline().NewOutline()
    for x, y in OUTLINE:
        point = pt((x, y))
        zone.Outline().Append(point.x, point.y)
    board.Add(zone)


def build():
    board = p.BOARD()
    board.SetCopperLayerCount(4)
    board.GetDesignSettings().SetBoardThickness(UNIT(THICKNESS))
    board.GetDesignSettings().SetCopperEdgeClearance(UNIT(0.45))
    for a, b in pairwise(OUTLINE + OUTLINE[:1]):
        draw_line(board, a, b, p.Edge_Cuts, 0.05)
    nets = {}
    for name in sorted({net for part in PARTS for net in part.pins.values() if net}):
        nets[name] = p.NETINFO_ITEM(board, "/" + name)  # Root-sheet local label naming.
        board.Add(nets[name])
    points = defaultdict(list)
    pads = []
    for part in PARTS:
        library, name = part.footprint.split(":")
        footprint = p.FootprintLoad(str(LIB / (library + ".pretty")), name)
        if footprint is None:
            raise ValueError(part.footprint)
        footprint.SetFPID(p.LIB_ID(library, name))
        footprint.SetReference(part.ref)
        footprint.SetValue(part.value)
        footprint.SetPath(p.KIID_PATH("/" + uid("sheet") + "/" + uid(part.ref)))
        footprint.SetPosition(pt(part.at))
        footprint.SetOrientationDegrees(part.angle)
        footprint.Reference().SetVisible(False)
        footprint.Value().SetVisible(False)
        footprint.Models().clear()
        if part.ref[0] != "H":
            model = p.FP_3DMODEL()
            pattern = re.sub(r"\d+$", "", part.ref)
            key = part.ref if pattern in ("J", "C") or part.ref == "SW13" else pattern
            model.m_Filename = "${KIPRJMOD}/models/" + key + ".wrl"
            footprint.Add3DModel(model)
        board.Add(footprint)
        for pad in footprint.Pads():
            number = pad.GetNumber()
            net = part.pins.get(number)
            center = xy(pad.GetPosition())
            box = pad.GetBoundingBox()
            a, b = xy(box.GetOrigin()), xy(box.GetEnd())
            sides = (0, 1, 2) if pad.GetAttribute() in (p.PAD_ATTRIB_PTH, p.PAD_ATTRIB_NPTH) else (0,)
            pads.append((net, center, a, b, sides))
            if net:
                pad.SetNet(nets[net])
                points[net].append((center, sides))
    router = Router(board, nets, pads)
    order = [net for net in points if net not in ("GND", "3V3")]
    order.sort(key=lambda net: (0 if re.match(r"ROW|COL", net) else 1, -len(points[net]), net))
    order = ["3V3"] + order + ["GND"]
    for net in order:
        router.route(net, points[net].copy())
    for layer in (p.F_Cu, p.In1_Cu, p.B_Cu):
        ground_zone(board, nets["GND"], layer)
    for i, (digit, letters) in enumerate(KEYS):
        row, col = divmod(i, 3)
        x, y = 53 + col * 15, 72 + row * 12
        label(board, f"{digit}  {letters}", (x, y - 2.85), 1.02)
    for text, where, size in [
        ("OPENCHAT", (67, 4.5), 2.0), ("ESP32-S3  /  REV A", (67, 45), 1.0),
        ("OLED", (51.7, 29), 0.9), ("QT", (50, 59), 0.9), ("DIAL", (74.5, 65), 1.0),
        ("KEYPAD", (38.5, 85.0), 0.9), ("USB ACCESS", (21, 73), 1.0),
        ("nRF24", (20, 100), 0.9), ("3V3 ONLY", (21, 102.6), 0.85),
        ("BUZZ", (26.7, 117), 0.85), ("+", (29.0, 116), 0.85),
        ("J1 / 3V3", (8, 2.55), 0.70), ("J3 / GND", (35.6, 4.7), 0.72),
    ]:
        label(board, text, where, size)
    assembly_box(board, DEVKIT_BODY, "ESP32-S3-DevKitC-1 v1.1")
    assembly_box(board, NRF_BODY, "nRF24L01+ envelope")
    assembly_box(board, OLED_ENVELOPE, "1.12 in OLED on enclosure")
    file = ROOT / (NAME + ".kicad_pcb")
    p.SaveBoard(str(file), board)
    board = p.LoadBoard(str(file))
    board.BuildConnectivity()
    if not p.ZONE_FILLER(board).Fill(board.Zones()):
        raise RuntimeError("Ground plane fill failed")
    board.BuildConnectivity()
    p.SaveBoard(str(file), board)
    print(f"{file.name}: {len(PARTS)} footprints, {len(nets)} nets, {len(router.wires)} segments, {len(router.vias)} vias")
    print(f"Unconnected items: {board.GetUnconnectedNetCount()}")
    report = ROOT / "drc-report.txt"
    if not p.WriteDRCReport(board, str(report), p.EDA_UNITS_MILLIMETRES, True):
        raise RuntimeError("Failed to write the KiCad DRC report")
    report.write_text(report.read_text().replace(str(file), file.name), encoding="utf8")


if __name__ == "__main__":
    build()
