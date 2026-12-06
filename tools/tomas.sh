#!/bin/sh
# Capturas 3D fuera de pantalla de un mundo.
# Uso: tools/tomas.sh <mundo> <carpeta de salida>   (usa presets/<mundo>.json y tools/tomas/<mundo>.txt)
m=$1; out=$2; mkdir -p "$out" .scratch
powershell -NoProfile -ExecutionPolicy Bypass -Command "& tools/offscreen.ps1 -Exe cmake-build-release-opengl/ProceduralTerrain.exe -Log '$out/tomas.log' -ExeArgs '--shots','tools/tomas/$m.txt','$out','--preset','presets/$m.json','--cache','.scratch/$m.bin'"
