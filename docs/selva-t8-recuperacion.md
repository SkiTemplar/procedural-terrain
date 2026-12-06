# T8: recuperacion de selva (2026-12-06)

Motor recuperado del worktree de Claude: migracion del eje por curvatura
Howard-Knutson, cortas de cuello, acrecion lateral y crecidas que construyen
barras, diques y bajios; terraza de tierra firme erosionada por LEM. Preset
`presets/selva.json`, tomas `tools/tomas/selva.txt`.

La red macro recibe una cuenca exterior de 1e10 m2. El priority-flood parte
ahora de todo el eje activo, evitando reorientar un arbol que pudiera entrar
en ciclo con el cauce. Incluye el ultimo punto del eje y define receptores
locales cuando el eje no cruza la rejilla. Cinco tests verifican la receta,
conservacion de cuenca y ausencia de ciclos, eje vacio, corta con oxbow y
pipeline con cotas finitas y aporte exterior. El diagnostico anterior sin
assertions se sustituyo por estos contratos.

## Limites de esta entrega

T8 NO se considera terminado. No contiene un delta costero ni un modelo de
avulsion; las cortas de cuello no equivalen a avulsiones. La apariencia del
dosel tropical depende de biomas y assets de las otras ramas. La integracion
con la hidrologia fina todavia necesita revisar el seguimiento del cauce
activo: las capturas anteriores mostraban tramos secos y oxbows conectados
por lagos inundados. El motor de meandros por si solo no prueba continuidad
del agua renderizada.

Capturas de verificacion a 1024 celdas, 1280x720, en
`.scratch/selva/final/` del worktree original; logs `shots-final.log` y
`ctest-final.log` en `.scratch/`. Estas capturas no son validacion visual a
4096 ni una medida de rendimiento en maquina libre.
