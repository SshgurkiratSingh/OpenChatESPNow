#!/usr/bin/env python3
"""Build local KiCad 3D models, a STEP assembly and an isometric preview."""
from dataclasses import dataclass
from math import cos, sin, pi, radians
import re

import numpy as np
import pcbnew as p
from PIL import Image, ImageDraw, ImageFont
from OCP.BRep import BRep_Tool
from OCP.BRepAlgoAPI import BRepAlgoAPI_Cut
from OCP.BRepBuilderAPI import BRepBuilderAPI_MakeFace, BRepBuilderAPI_MakePolygon, BRepBuilderAPI_Transform
from OCP.BRepMesh import BRepMesh_IncrementalMesh
from OCP.BRepPrimAPI import BRepPrimAPI_MakeBox, BRepPrimAPI_MakeCylinder, BRepPrimAPI_MakePrism
from OCP.gp import gp_Ax1, gp_Ax2, gp_Dir, gp_Pnt, gp_Trsf, gp_Vec
from OCP.Quantity import Quantity_Color, Quantity_TOC_RGB
from OCP.STEPCAFControl import STEPCAFControl_Writer, STEPCAFControl_Reader
from OCP.STEPControl import STEPControl_AsIs
from OCP.TCollection import TCollection_ExtendedString
from OCP.TDataStd import TDataStd_Name
from OCP.TDocStd import TDocStd_Document
from OCP.TopAbs import TopAbs_FACE, TopAbs_REVERSED
from OCP.TopExp import TopExp_Explorer
from OCP.TopLoc import TopLoc_Location
from OCP.TopoDS import TopoDS
from OCP.TopTools import TopTools_ListOfShape
from OCP.XCAFDoc import XCAFDoc_ColorGen, XCAFDoc_DocumentTool
from OCP.IFSelect import IFSelect_RetDone

from design import DEVKIT_BODY, KEYS, NAME, NRF_BODY, OLED_ENVELOPE, ORIGIN, OUTLINE, PARTS, ROOT, THICKNESS

FR4, MODULE, BLACK = (0.056, 0.33, 0.26), (0.07, 0.41, 0.30), (0.10, 0.13, 0.15)
METAL, GOLD, WHITE = (0.65, 0.69, 0.72), (0.76, 0.58, 0.27), (0.87, 0.89, 0.85)
KEY, OLED, CERAMIC = (0.17, 0.22, 0.25), (0.065, 0.14, 0.18), (0.61, 0.48, 0.31)
FRONT = (0.21, 0.28, 0.27)


@dataclass(frozen=True)
class Solid:
    name: str
    color: tuple
    pos: tuple
    size: tuple
    cylinder: bool = False

    def make(self):
        x, y, z = self.pos
        if self.cylinder:
            return BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(x, -y, z), gp_Dir(0, 0, 1)), *self.size).Shape()
        dx, dy, dz = self.size
        return BRepPrimAPI_MakeBox(gp_Pnt(x, -y - dy, z), dx, dy, dz).Shape()

    def vrml(self):
        x, y, z = self.pos
        if self.cylinder:
            r, h = self.size
            xyz = (x, -y, z + h / 2)
            form = f"rotation 1 0 0 1.57079633 children [ Shape {{ geometry Cylinder {{ radius {r / 2.54:.5f} height {h / 2.54:.5f} }}"
        else:
            dx, dy, dz = self.size
            xyz = (x + dx / 2, -y - dy / 2, z + dz / 2)
            form = "children [ Shape { geometry Box { size " + " ".join(f"{i / 2.54:.5f}" for i in self.size) + " }"
        translation = " ".join(f"{i / 2.54:.5f}" for i in xyz)
        color = " ".join(str(i) for i in self.color)
        return f"Transform {{ translation {translation} {form} appearance Appearance {{ material Material {{ diffuseColor {color} }} }} }} ] }}"


def box(name, col, x, y, z, dx, dy, dz):
    return Solid(name, col, (x, y, z), (dx, dy, dz))


def round_part(name, col, x, y, z, r, h):
    return Solid(name, col, (x, y, z), (r, h), True)


def socket_rows(count, dual=False):
    x = -3.81 if dual else -1.27
    shapes = [box("socket", BLACK, x, -1.27, 0, 5.08 if dual else 2.54, count * 2.54, 8)]
    for j in range(count):
        for xx in ([0, -2.54] if dual else [0]):
            shapes.append(box("contact", GOLD, xx - 0.30, j * 2.54 - 0.30, 7.91, 0.60, 0.60, 0.12))
    return shapes


def devkit():
    return [
        box("DevKit PCB", MODULE, -1.27, -1.27, 8, 25.4, 62.74, 1.6),
        box("ESP32 antenna area", FRONT, 2.33, -0.90, 9.6, 18, 8, .82),
        box("ESP32 module substrate", FRONT, 2.33, 7.10, 9.6, 18, 17.2, .95),
        box("ESP32 radio shield", METAL, 2.90, 7.7, 10.55, 16.85, 15.6, .85),
        box("USB bridge IC", BLACK, 13.2, 44.4, 9.6, 5.1, 5.1, 1.0),
        box("Regulator body", BLACK, 4, 43.9, 9.6, 3.5, 4.0, 1.5),
        *[box(label, METAL, x, 54.4, 9.6, 8.1, 7.7, 3.1) for x, label in [(2.2, "UART USB-C"), (13.8, "Native USB-C")]],
        *[box("Pushbutton", BLACK, x, 53.1, 9.6, 3.7, 1.9, 1.1) for x in (1.4, 19.0)],
    ]


def radio():
    shapes = [
        box("nRF board", MODULE, -27.75, -3.95, 8, 29, 15, 1.5),
        box("Transceiver", BLACK, -14.9, 1.5, 9.5, 4.0, 4.0, .78),
        box("Crystal", METAL, -9.4, 4.9, 9.5, 3.2, 2.5, .76),
        box("Antenna area", FRONT, -27.70, -3.80, 9.5, 9.3, 14.7, .06),
    ]
    for i in range(6):
        shapes.append(box("Illustrative antenna", GOLD, -26.6 + i * 1.3, -1.6 if i % 2 else -0.3,
                          9.57, .40, 9.1, .045))
        if i:
            shapes.append(box("Illustrative antenna", GOLD, -27.9 + i * 1.3,
                              -1.6 if i % 2 == 0 else 7.05, 9.57, 1.65, .40, .045))
    return shapes


def display():
    x, y, w, h = OLED_ENVELOPE
    return [
        box("Case-mounted OLED envelope", (0.07, 0.27, 0.39), x, y, 5.4, w, h, 1.6),
        box("OLED bezel", BLACK, x + 2.5, y + 2.5, 7, w - 5, h - 5, 1.35),
        box("OLED glass", OLED, x + 3.6, y + 3.6, 8.35, w - 7.2, h - 7.2, 0.54),
        box("OLED cable socket", WHITE, x + 13, y + h - 3.3, 3.0, 9, 3.3, 2.4),
    ]


def bodies(ref):
    if ref == "J1":
        return socket_rows(22) + devkit()
    if ref == "J2":
        return socket_rows(22)
    if ref == "J3":
        return socket_rows(4, True) + radio()
    if ref == "J4":
        return [box("OLED cable connector", WHITE, -2, -2.25, 0, 10, 4.5, 5.8)]
    if ref == "J5":
        return [box("QT cable connector", WHITE, -3.15, -2.1, 0, 6.3, 4.2, 3.05),
                box("QT opening", BLACK, -1.95, 1.75, .45, 3.9, .46, 1.6)]
    if ref in ("J6", "J7"):
        count = 2 if ref == "J6" else 7
        return [box("Header", BLACK, -1.25, -1.25, 0, 2.5, 2.54 * count, 2.5)] + [
            box("Pin", GOLD, -.32, 2.54 * i - .32, 2.5, .64, .64, 4.0) for i in range(count)]
    if ref == "SW13":
        return [box("Encoder body", METAL, 2, -3.4, 0, 11.5, 11.8, 6.8),
                round_part("Encoder bushing", METAL, 7.5, 2.5, 6.8, 3.45, 2.6),
                round_part("Dial shaft", GOLD, 7.5, 2.5, 9.4, 2.75, 10.6),
                round_part("Illustrative knob", KEY, 7.5, 2.5, 12.5, 8.0, 9.0),
                box("Dial marker", GOLD, 7.2, -3.3, 21.5, .6, 3.0, .13)]
    if ref.startswith("SW"):
        return [box("Switch housing", BLACK, -.05, -.90, 0, 6.6, 6.3, 2.8),
                box("Switch lid", METAL, .20, -.65, 2.8, 6.1, 5.8, .24),
                round_part("Tactile plunger", KEY, 3.25, 2.25, 3.04, 1.8, 1.15)]
    if ref.startswith("C") or ref.startswith("R"):
        w, d = (3.2, 1.6) if ref == "C2" else (2.0, 1.25)
        return [box("Chip body", CERAMIC if ref.startswith("C") else BLACK, -w / 2, -d / 2, .15, w, d, .58),
                *[box("Termination", METAL, x, -d / 2, 0, .35, d, .74) for x in (-w / 2, w / 2 - .35)]]
    if ref.startswith("D"):
        return [box("Schottky diode", BLACK, -1.55, -.8, .16, 3.1, 1.6, .98),
                box("Cathode band", WHITE, -1.30, -.79, 1.13, .18, 1.58, .05)]
    if ref.startswith("Q"):
        return [box("SOT-23", BLACK, -.73, -1.43, .15, 1.46, 2.86, .94),
                *[box("Lead", METAL, x, y, 0, .55, .40, .20) for x, y in [(-1.25, -1.15), (-1.25, .75), (.72, -.20)]]]
    if ref.startswith("TP"):
        return [round_part("Exposed test pad", GOLD, 0, 0, 0, .75, .045)]
    return []


def place(shape, x, y, angle=0):
    transform = gp_Trsf()
    transform.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), radians(angle))
    transform.SetTranslationPart(gp_Vec(x, -y, 0))
    return BRepBuilderAPI_Transform(shape, transform, True).Shape()


def make_board(board):
    polygon = BRepBuilderAPI_MakePolygon()
    for x, y in OUTLINE:
        polygon.Add(gp_Pnt(x, -y, -THICKNESS))
    polygon.Close()
    blank = BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(polygon.Wire()).Face(), gp_Vec(0, 0, THICKNESS)).Shape()
    holes = TopTools_ListOfShape()
    for footprint in board.GetFootprints():
        for pad in footprint.Pads():
            drill = pad.GetDrillSize()
            w, h = p.ToMM(drill.x), p.ToMM(drill.y)
            if w <= 0 or h <= 0:
                continue
            at = pad.GetPosition()
            x, y = p.ToMM(at.x) - ORIGIN[0], p.ToMM(at.y) - ORIGIN[1]
            z, length = -THICKNESS - .1, THICKNESS + .2
            if abs(w - h) < .001:
                holes.Append(round_part("drill", BLACK, x, y, z, w / 2, length).make())
            else:
                horizontal = w >= h
                r = min(w, h) / 2
                d = (max(w, h) - min(w, h)) / 2
                for sign in (-1, 1):
                    cap = round_part("slot end", BLACK, sign * d if horizontal else 0, 0 if horizontal else sign * d, z, r, length).make()
                    holes.Append(place(cap, x, y, pad.GetOrientationDegrees()))
                a, b = (d, r) if horizontal else (r, d)
                core = box("slot core", BLACK, -a, -b, z, 2 * a, 2 * b, length).make()
                holes.Append(place(core, x, y, pad.GetOrientationDegrees()))
    for via in board.GetTracks():
        if isinstance(via, p.PCB_VIA):
            at = via.GetPosition()
            hole = round_part("via drill", BLACK, p.ToMM(at.x) - ORIGIN[0], p.ToMM(at.y) - ORIGIN[1],
                              -THICKNESS - .1, p.ToMM(via.GetDrillValue()) / 2, THICKNESS + .2)
            holes.Append(hole.make())
    cuts = BRepAlgoAPI_Cut()
    targets = TopTools_ListOfShape()
    targets.Append(blank)
    cuts.SetArguments(targets)
    cuts.SetTools(holes)
    cuts.SetRunParallel(True)
    cuts.Build()
    if not cuts.IsDone():
        raise RuntimeError("Unable to cut PCB drills")
    return cuts.Shape()


def save_step(objects):
    doc = TDocStd_Document(TCollection_ExtendedString("OpenChat"))
    shapes = XCAFDoc_DocumentTool.ShapeTool_s(doc.Main())
    colors = XCAFDoc_DocumentTool.ColorTool_s(doc.Main())
    for name, color, shape in objects:
        label = shapes.AddShape(shape, False)
        TDataStd_Name.Set_s(label, TCollection_ExtendedString(name))
        colors.SetColor(label, Quantity_Color(*color, Quantity_TOC_RGB), XCAFDoc_ColorGen)
    writer = STEPCAFControl_Writer()
    writer.Transfer(doc, STEPControl_AsIs)
    file = str(ROOT / "OpenChat-Assembly.step")
    if writer.Write(file) != IFSelect_RetDone:
        raise RuntimeError("STEP export failed")
    reader = STEPCAFControl_Reader()
    if reader.ReadFile(file) != IFSelect_RetDone:
        raise RuntimeError("STEP round-trip read failed")
    roundtrip = TDocStd_Document(TCollection_ExtendedString("Verification"))
    if not reader.Transfer(roundtrip):
        raise RuntimeError("STEP round-trip transfer failed")


def triangles(objects):
    for _, rgb, shape in objects:
        BRepMesh_IncrementalMesh(shape, .22, False, .28, True)
        faces = TopExp_Explorer(shape, TopAbs_FACE)
        while faces.More():
            face = TopoDS.Face_s(faces.Current())
            location = TopLoc_Location()
            mesh = BRep_Tool.Triangulation_s(face, location)
            if mesh:
                trans = location.Transformation()
                xyz = [tuple(mesh.Node(i).Transformed(trans).Coord()) for i in range(1, mesh.NbNodes() + 1)]
                for i in range(1, mesh.NbTriangles() + 1):
                    a, b, c = mesh.Triangle(i).Get()
                    order = (a, c, b) if face.Orientation() == TopAbs_REVERSED else (a, b, c)
                    yield np.array([xyz[index - 1] for index in order]), rgb
            faces.Next()


def preview(objects):
    w, h = 1700, 1460
    direction = np.array([.62, -.48, 1.22])
    direction /= np.linalg.norm(direction)
    right = np.cross([0, 0, 1], direction)
    right /= np.linalg.norm(right)
    up = np.cross(direction, right)
    light = np.array([-.27, .33, .91])
    light /= np.linalg.norm(light)
    scale = 9.0
    recenter = np.array([46, -61, 0])
    background = np.zeros((h, w, 3), dtype=np.uint8)
    background[:] = (20, 28, 35)
    depths = np.full((h, w), -1000, dtype=np.float32)
    for tri, color in triangles(objects):
        normal = np.cross(tri[1] - tri[0], tri[2] - tri[0])
        length = np.linalg.norm(normal)
        if length < 1e-6 or normal @ direction <= 0:
            continue
        centered = tri - recenter
        xx, yy, zz = centered @ right * scale + w / 2, -centered @ up * scale + h / 2 + 65, centered @ direction
        x0, y0 = max(0, int(np.floor(xx.min()))), max(0, int(np.floor(yy.min())))
        x1, y1 = min(w, int(np.ceil(xx.max())) + 1), min(h, int(np.ceil(yy.max())) + 1)
        if x1 <= x0 or y1 <= y0:
            continue
        sx, sy = np.mgrid[y0:y1, x0:x1][::-1] + .5
        den = (yy[1] - yy[2]) * (xx[0] - xx[2]) + (xx[2] - xx[1]) * (yy[0] - yy[2])
        if abs(den) < 1e-6:
            continue
        u = ((yy[1] - yy[2]) * (sx - xx[2]) + (xx[2] - xx[1]) * (sy - yy[2])) / den
        v = ((yy[2] - yy[0]) * (sx - xx[2]) + (xx[0] - xx[2]) * (sy - yy[2])) / den
        q = 1 - u - v
        z = u * zz[0] + v * zz[1] + q * zz[2]
        target = depths[y0:y1, x0:x1]
        hit = (u >= -1e-5) & (v >= -1e-5) & (q >= -1e-5) & (z > target)
        target[hit] = z[hit]
        shade = .49 + .55 * max(0.0, normal @ light / length)
        background[y0:y1, x0:x1][hit] = np.clip(np.array(color) * 255 * shade, 0, 255)
    image = Image.fromarray(background)
    draw = ImageDraw.Draw(image)
    sans = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
    bold = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
    draw.text((70, 47), "OPENCHAT", font=ImageFont.truetype(bold, 58), fill=(237, 245, 242))
    draw.text((74, 121), "ESP32-S3 HANDHELD CARRIER   /   REV A", font=ImageFont.truetype(sans, 24), fill=(139, 197, 178))
    draw.text((70, h - 72), "96 × 122 mm   •   4 layers   •   1.6 mm FR-4", font=ImageFont.truetype(sans, 26), fill=(194, 208, 210))
    draw.text((w - 71, h - 74), "ASSEMBLY ENVELOPES", anchor="ra", font=ImageFont.truetype(sans, 24), fill=(139, 197, 178))
    image.save(ROOT / "OpenChat-Assembly.png", optimize=True)


def build():
    models = ROOT / "models"
    models.mkdir(exist_ok=True)
    board = p.LoadBoard(str(ROOT / (NAME + ".kicad_pcb")))
    objects = [("OpenChat 4-layer PCB / 1.6 mm", FR4, make_board(board))]
    for part in PARTS:
        parts = bodies(part.ref)
        if not parts:
            continue
        prefix = re.sub(r"\d+$", "", part.ref)
        key = part.ref if prefix in ("J", "C") or part.ref == "SW13" else prefix
        (models / (key + ".wrl")).write_text(
            "#VRML V2.0 utf8\n" + "\n".join(solid.vrml() for solid in parts) + "\n", encoding="ascii")
        if "(DNP)" not in part.value:
            objects.extend((f"{part.ref} {solid.name}", solid.color, place(solid.make(), *part.at, part.angle)) for solid in parts)
    objects.extend((solid.name, solid.color, solid.make()) for solid in display())
    save_step(objects)
    preview(objects)
    print(f"Wrote {len(objects)} colored shapes and verified STEP round trip")


if __name__ == "__main__":
    build()
