"""Tabla de verificación del kit: triángulos y caja envolvente por malla.

Lee assets/models/manifest.json (que escribe build_kit.py a partir de las
mallas que exporta) y los tamaños de los .glb. No necesita Blender:
  uv run python tools/blender/kit_table.py [carpeta_modelos]
"""

import json
import os
import sys

REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))


def main():
    models = sys.argv[1] if len(sys.argv) > 1 else os.path.join(REPO, "assets", "models")
    with open(os.path.join(models, "manifest.json"), encoding="utf-8") as f:
        manifest = json.load(f)
    print(f"{'malla':<32}{'tri':>6}{'ancho':>8}{'alto':>8}{'fondo':>8}  rango de altura")
    total_bytes = 0
    failures = 0
    for species, entry in sorted(manifest["species"].items()):
        lo, hi = entry["height_m"]
        size = os.path.getsize(os.path.join(models, entry["file"]))
        total_bytes += size
        for m in entry["meshes"]:
            w, h, d = m["size"]
            budget = {"lod0": entry["lod0_budget"], "lod2": entry.get("lod2_budget")}.get(m["name"][-4:])
            ok = lo <= h <= hi and (budget is None or m["tris"] <= budget)
            failures += not ok
            print(f"{m['name']:<32}{m['tris']:>6}{w:>8.2f}{h:>8.2f}{d:>8.2f}  [{lo}, {hi}] m"
                  f"{'' if ok else '  FUERA'}")
        print(f"  -> {entry['file']}: {size / 1024:.0f} KiB")
    print(f"total .glb: {total_bytes / 1024:.0f} KiB; mallas fuera de especificación: {failures}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
