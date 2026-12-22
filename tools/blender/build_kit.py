"""Regenera el kit completo de vegetación y rocas en assets/models/.

Uso (desde la raíz del repo; nunca abre la ventana de Blender):
  blender --background --factory-startup --python tools/blender/build_kit.py [-- <carpeta>]

O todo en uno (kit, tabla de verificación y lámina): sh tools/blender/build_kit.sh
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import kit_arid  # noqa: E402
import kit_atlantic  # noqa: E402
import kit_jungle  # noqa: E402
import kit_lib as kl  # noqa: E402
import kit_rocks  # noqa: E402
import kit_trees  # noqa: E402
import kit_tropical  # noqa: E402

FAMILIES = [kit_trees.BUILDERS, kit_arid.BUILDERS, kit_tropical.BUILDERS, kit_rocks.BUILDERS,
            kit_jungle.BUILDERS, kit_atlantic.BUILDERS]


def main():
    builders = {}
    for family in FAMILIES:
        builders.update(family)
    missing = set(kl.SPECIES) - set(builders)
    if missing:
        raise RuntimeError(f"especies sin constructor: {sorted(missing)}")
    kl.run_family(builders)


if __name__ == "__main__":
    main()
