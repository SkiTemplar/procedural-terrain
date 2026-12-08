#!/bin/sh
# Regenera el kit de vegetación y rocas, imprime la tabla de verificación,
# comprueba el LOD2 y renderiza las láminas de revisión (Blender siempre en
# segundo plano, sin ventana).
# Uso desde la raíz del repo: sh tools/blender/build_kit.sh [carpeta_laminas]
set -e
BLENDER="${BLENDER:-C:/Program Files/Blender Foundation/Blender 5.2/blender.exe}"
SHEETS="${1:-.scratch/sheet}"
mkdir -p "$SHEETS"
"$BLENDER" --background --factory-startup --python tools/blender/build_kit.py
uv run python tools/blender/kit_table.py
uv run python tools/blender/verify_lods.py
"$BLENDER" --background --factory-startup --python tools/blender/render_sheet.py -- \
    assets/models "$SHEETS/lamina.png" "$SHEETS/variantes.png"
"$BLENDER" --background --factory-startup --python tools/blender/render_sheet.py -- \
    --lods assets/models "$SHEETS/lods.png"
