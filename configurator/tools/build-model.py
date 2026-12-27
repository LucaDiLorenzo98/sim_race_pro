"""Turns the CAD (STEP) into src/assets/rig.json, the geometry of the 3D preview.

    pip install cadquery-ocp==7.9.3.1.1
    python tools/build-model.py tools/model-v1.json <folder with the STEP files>

The manifest says which solid plays which role (button, paddle, pedal arm, ...).
The app only knows roles, so a new CAD model needs a new manifest and no code.
"""
import base64
import json
import struct
import sys
from pathlib import Path

from OCP.BRep import BRep_Tool
from OCP.BRepMesh import BRepMesh_IncrementalMesh
from OCP.Quantity import Quantity_Color
from OCP.STEPCAFControl import STEPCAFControl_Reader
from OCP.TCollection import TCollection_ExtendedString
from OCP.TDataStd import TDataStd_Name
from OCP.TDF import TDF_Label, TDF_LabelSequence
from OCP.TDocStd import TDocStd_Document
from OCP.TopAbs import TopAbs_FACE, TopAbs_REVERSED, TopAbs_SOLID
from OCP.TopExp import TopExp_Explorer
from OCP.TopLoc import TopLoc_Location
from OCP.TopoDS import TopoDS
from OCP.XCAFDoc import XCAFDoc_ColorType, XCAFDoc_DocumentTool

UNIT = 0.02          # mm per integer step of the stored points
DEFLECTION = 0.2     # mm between the mesh and the true surface
ANGLE = 0.45         # rad between neighbouring triangles on a curve


def read_solids(path):
    """{'component path#index': (solid placed in the assembly, colour)}"""
    doc = TDocStd_Document(TCollection_ExtendedString("doc"))
    reader = STEPCAFControl_Reader()
    reader.SetColorMode(True)
    reader.SetNameMode(True)
    reader.ReadFile(str(path))
    reader.Transfer(doc)
    shapes = XCAFDoc_DocumentTool.ShapeTool_s(doc.Main())
    colours = XCAFDoc_DocumentTool.ColorTool_s(doc.Main())
    found = {}

    def name(label):
        attribute = TDataStd_Name()
        text = attribute.Get().ToExtString() if label.FindAttribute(TDataStd_Name.GetID_s(), attribute) else ""
        return "" if text.startswith("=>") else text  # unnamed bodies of an assembly

    def colour_of(shape):
        colour = Quantity_Color()
        for kind in (XCAFDoc_ColorType.XCAFDoc_ColorSurf, XCAFDoc_ColorType.XCAFDoc_ColorGen):
            if colours.GetColor(shape, kind, colour):
                return [round(c, 4) for c in (colour.Red(), colour.Green(), colour.Blue())]
        return [0.35, 0.35, 0.35]

    def walk(label, location, path):
        target = label
        if shapes.IsReference_s(label):
            target = TDF_Label()
            shapes.GetReferredShape_s(label, target)
            location = location.Multiplied(shapes.GetLocation_s(label))
        if shapes.IsAssembly_s(target):
            children = TDF_LabelSequence()
            shapes.GetComponents_s(target, children)
            for i in range(1, children.Length() + 1):
                child = children.Value(i)
                own = name(child)
                walk(child, location, f"{path}/{own}" if path and own else own or (f"{path}/" if path else ""))
            return
        explorer = TopExp_Explorer(shapes.GetShape_s(target), TopAbs_SOLID)
        index = 0
        while explorer.More():
            solid = explorer.Current()
            found[f"{path}#{index}"] = (solid.Moved(location), colour_of(solid))
            index += 1
            explorer.Next()

    roots = TDF_LabelSequence()
    shapes.GetFreeShapes(roots)
    for i in range(1, roots.Length() + 1):
        walk(roots.Value(i), TopLoc_Location(), "")
    return found


def triangles(solid):
    """Mesh of a solid as (points in UNIT steps, corner indices), shared points merged."""
    BRepMesh_IncrementalMesh(solid, DEFLECTION, False, ANGLE, True)
    index, corners = {}, []
    explorer = TopExp_Explorer(solid, TopAbs_FACE)
    while explorer.More():
        face = TopoDS.Face_s(explorer.Current())
        location = TopLoc_Location()
        mesh = BRep_Tool.Triangulation_s(face, location)
        explorer.Next()
        if mesh is None:
            continue
        move = location.Transformation()
        ids = []
        for n in range(1, mesh.NbNodes() + 1):
            p = mesh.Node(n).Transformed(move)
            key = tuple(round(c / UNIT) for c in (p.X(), p.Y(), p.Z()))
            ids.append(index.setdefault(key, len(index)))
        flip = face.Orientation() == TopAbs_REVERSED
        for n in range(1, mesh.NbTriangles() + 1):
            a, b, c = (ids[k - 1] for k in mesh.Triangle(n).Get())
            if a != b and b != c and a != c:
                corners += (a, c, b) if flip else (a, b, c)
    return [c for point in index for c in point], corners


def pack(code, values):
    return base64.b64encode(struct.pack(f"<{len(values)}{code}", *values)).decode()


def main():
    manifest = json.loads(Path(sys.argv[1]).read_text())
    folder = Path(sys.argv[2])
    solids = {key: read_solids(folder / name) for key, name in manifest["files"].items()}
    meshes, count = [], 0
    for role, sources in manifest["roles"].items():
        for source in sources:
            file, path = source.split(":", 1)
            if path.endswith("*"):
                picked = [v for k, v in solids[file].items() if k.rsplit("#", 1)[0] == path[:-2]]
            else:
                picked = [solids[file][path]] if path in solids[file] else []
            if not picked:
                raise SystemExit(f"{role}: no solid '{source}'. Available:\n" + "\n".join(solids[file]))
            for solid, colour in picked:
                points, corners = triangles(solid)
                for i, mm in enumerate(manifest.get("shift", {}).get(role, (0, 0, 0))):
                    points[i::3] = [v + round(mm / UNIT) for v in points[i::3]]
                count += len(corners) // 3
                meshes.append({"role": role, "color": colour, "wide": len(points) // 3 > 65535,
                               "points": pack("h", points), "corners": pack("I" if len(points) // 3 > 65535 else "H", corners)})
    geometry = {k: v for k, v in manifest["geometry"].items() if k != "comment"}
    out = Path(__file__).parent.parent / "src/assets/rig.json"
    out.write_text(json.dumps({"unit": UNIT, "geometry": geometry, "meshes": meshes}, separators=(",", ":")))
    print(f"{len(meshes)} meshes, {count} triangles, {out.stat().st_size // 1024} KB")


main()
