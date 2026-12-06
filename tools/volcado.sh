#!/bin/sh
# Uso: tools/volcado.sh <carpeta> <nombre> <preset.json>  → volcado + PNG 1024
d=.scratch/$1; n=$2; mkdir -p "$d"
powershell -NoProfile -Command "\$p = Start-Process -FilePath cmake-build-release-opengl/ProceduralTerrain.exe -ArgumentList '--dump-costa','$d/$n','$3' -NoNewWindow -PassThru -RedirectStandardOutput $d/$n.log -RedirectStandardError $d/$n.err; \$null=\$p.Handle; \$p.PriorityClass='BelowNormal'; \$p.WaitForExit(); 'codigo=' + \$p.ExitCode"
uv run --with pillow python -c "
from PIL import Image
import sys
for k in ['relieve','materiales']:
    Image.open(f'$d/$n-{k}.bmp').resize((1024,1024)).save(f'$d/$n-{k}.png')
"
grep -n "s\] \|^cumbre\|^lagos\|^paredes\|^pendiente de tierra\|^materiales\|rio seco\|picos de relieve\|perchada" "$d/$n.log" | cut -c1-330
