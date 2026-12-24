# Procedural Terrain — Plan Maestro (Hiper Plan)

> **Generado:** 2026-07-06 · modo HIGH · skill hiper-plans
> **Canónico:** `docs/plan-maestro.md` (este fichero, en el repo) · copia en `~/.ultron/plans/2026-07-06-procedural-terrain-macro-plan.md`
> **Estado:** ACTIVO
> **Propósito:** que cualquier persona o agente (Sonnet, Opus, humano) pueda continuar el proyecto **sin contexto previo de conversación**. Todo lo necesario está aquí o enlazado desde aquí.

> **SESIÓN 2026-12-24 (noche, 2) — REALISMO DE BIOMAS, RONDA 6 (`feat/realismo-biomas`; pendiente del juicio visual de Rodrigo):** batería en verde. **Roca sin estratos a pocos metros** (fiordos, cordillera, isla, volcán): tres escalas de ruido de gradiente giradas entre sí, de 97, 17 y 3 cm. Descartado tras verlo: láminas de foliación (estrías radiales cuando la pared es paralela a ellas) y ruido plegado (laberintos y gusanos). **Suelo entre las hierbas** (`render/soil_grain_glsl.h`): terrones y tallos tumbados, solo por debajo de 5 cm por píxel; la selva no lo lleva. **Matas secas:** el color de hoja de `ShrubSage` no era el de su malla (`kSageFoliage`, con prueba); estepa y sabinar tiran a gris oliva salvo junto al cauce. **Luna:** microcráteres con contorno, edad y densidad propios, acotados a su celda. **Coste frente a la ronda 5:** entre 0 y +0,27 ms (p05, 1080p MSAA 4); el máximo, a tres metros de una pared de fiordos. Marte, dunas y selva, sin cambio. **Sigue flojo:** a menos de dos metros la roca es grano uniforme, sin grietas ni bloques; las copas de los pinos de la meseta del cañón siguen muy verdes; el suelo de la meseta tiene pocas piedras; bloques sueltos de Marte (decide Rodrigo).

> **SESIÓN 2026-12-24 (noche) — REALISMO DE BIOMAS, RONDA 5 (`feat/realismo-biomas`; pendiente del juicio visual de Rodrigo):** batería en verde. **Cañón:** más matas en estepa y sabinar, y el suelo toma el tono del matorral en los mismos corros de la siembra (`scrub_cover`). **Volcán:** las manchas claras en fila de las coladas eran derrubio con el color de fractura de las calizas; ahora es basalto oscuro (`kBasaltScree`). **Luna:** el suelo a ras lleva microcráteres de cuatro tamaños y grano (`render/regolith_glsl.h`). **Fiordos:** las escalas finas de la roca aguantan más cerca y la hoja de clima frío pierde saturación (`cold_foliage`; también en cordillera, isla y volcán). **Coste frente a la ronda 4:** entre −0,47 y +0,20 ms (p05, 1080p MSAA 4); la pradera usa ruido 2D. **Ladera del volcán, +1,40 ms desde la base:** 0,19 ms pradera, 0,08 ms relieve de roca y contactos, y 1,13 ms de vista más abierta (antes una loma tapaba la montaña). **Generación de fiordos a 4096² en Release, sin caché:** 76-78 s antes de ordenar la erosión por drenaje (`ab1e71e`), 58-60 s ahora; por fases, relieve 29 s, desprendimientos 15 s e hidrología 8 s. **Sigue flojo:** roca de fiordos a pocos metros aún blanda, suelo liso entre las hierbas, matas del cañón muy verdes, bloques sueltos de Marte (decide Rodrigo).

> **SESIÓN 2026-12-24 (tarde, 2) — REALISMO DE BIOMAS, RONDAS 3 Y 4 (`feat/realismo-biomas`; pendiente del juicio visual de Rodrigo):** batería en verde. **Dunas:** la cobertura de arena sale del espesor simulado (`sand_sheet_cover`), no del material por celda. **Fiordos y cordillera:** roca cercana con más grano y pradera menos saturada. **Marte y cañón:** los contactos entre estratos ondulan de cerca (`weathered_contact`). **Marte:** más luz difusa en la umbría, coherente con su τ de polvo. **Coste:** hasta 0,1 ms por ronda. **NaN del agua:** 0 tomas de 252 en cañón, fiordos, isla y selva. **Clasificación, de menos a más realista (criterio propio sobre tomas fijas, antes del cambio de Marte):** Marte, cañón, volcán, fiordos, Luna, isla, cordillera, dunas, selva. **Siguiente:** meseta vacía del cañón, manchas claras en fila sobre las coladas del volcán, roca a pocos metros y copas saturadas en fiordos, suelo a ras de la Luna.

> **SESIÓN 2026-12-24 (tarde) — REALISMO DE BIOMAS, RONDA 2 (`feat/realismo-biomas`; pendiente del juicio visual de Rodrigo):** batería en verde. **Roca** (`render/rock_relief_glsl.h`): el relieve solo se estiraba en vertical y en laderas de 45-60° quedaba isótropo (moteado); las dos escalas mayores siguen ahora la línea de caída. **Pradera** (`render/turf_glsl.h`): manchas de vigor y macollas en fiordos, cordillera, isla y volcán. **Cráter del volcán**: `TerrainData::ground_heat_c` resta al balance de nieve y deja roca donde sale el gas; caché v16. **GPU a 1080p, MSAA 4x, percentil 5 de dos pasadas, base (`9935f70`) → ahora:** fiordo medio 7,4 → 7,65 ms, cabecera 5,25 → 5,6-5,75; valle de cordillera 8,2 → 8,5; isla +0,05-0,15 (a ras de suelo hasta +0,65); borde del cráter 5,1 → 5,6; ladera del volcán 5,9 → 7,4-7,5, en parte porque el relieve nuevo deja ver más terreno. Cañón, Marte, dunas, selva y Luna no cambian respecto a la ronda 1 (diferencia máxima de 1 nivel sobre 255). **Descartado:** diaclasas en bloques (de cerca, cristales rotos). **Flojo:** roca a pocos metros, algo de moteado en el pico de la cabecera, verdes saturados en fiordos y borde dentado entre arena y suelo en dunas.

> **SESIÓN 2026-12-24 — REALISMO DE BIOMAS, RONDA 1 (`feat/realismo-biomas`; pendiente del juicio visual de Rodrigo):** clasificación de partida, de menos a más realista: Marte, cañón, dunas, volcán, fiordos, cordillera, isla, Luna, selva. **Hecho, con batería en verde (262 tests, 0 fallos):** el agua no deja manchas negras por NaN; el efluente de un lago no se corta; el sotobosque se desvanece en vez de desaparecer; la erosión fluvial recorre las celdas en orden de drenaje (LEM de fiordos a 4096²: 102,6 → 48,5 s, idéntico bit a bit); cañón con los bancos de cada formación; volcán sin surcos de gotas y con G = 1,6 (mediana natural de Guérit et al. 2019); Marte con bloques de impacto (`veg/ejecta_blocks.*`), estratos finos y color menos saturado; pavimento de piedras en Marte y dunas (`render/stony_ground_glsl.h`). Caché v15. **Descartado:** roca con más octavas de ruido (otro moteado) y con grietas dibujadas (garabatos). **A juzgar por Rodrigo:** los bloques de Marte, porque los peñascos sueltos se quitaron de praderas y montañas y no deben volver allí.

> **SESIÓN 2026-12-23 (tarde) — VISTA OBLICUA, BORDE DE LOS ÁRBOLES Y LAGOS DEL OESTE (pendiente del juicio visual de Rodrigo):** sustituye a las cifras y defectos que da la nota siguiente. **Selva a 1080p, MSAA 4x, mediana de GPU, dos pasadas, equipo reservado en la cola, sin Unreal y 25-38 % de carga de fondo, antes → ahora:** oblicua 17,5/17,6 → 11,9/12,1 ms, a ras de suelo 16,8/16,1 → 14,1/13,6, cenital 4,8/4,7 → 4,7/4,5; fotograma completo de la oblicua 19,2 → 13,3/13,6 ms. Sale de una profundidad previa del terreno (`kDepthTerrainVert`) y de dibujar árboles hasta 2000 m en vez de 2600. **Borde de los árboles:** cada árbol desaparece en su propio tramo al azar (`veg_far_fade`) y el terreno pinta copas por píxel con el color, el grano y la sombra calibrados contra los árboles reales (`crown_dome`, `canopy_far`); el círculo no se aprecia en las capturas de selva, isla, fiordos ni volcán. **Lagos del borde oeste:** su sillín cae fuera del recorte y la hidrología fina los vaciaba por el lecho del borde; ahora el borde hereda la lámina del dominio simulado (`window_border_pool`) en los tramos con más de 0,8 m de fondo. Vuelven dos, sin perder ninguno. Solo afecta a la selva; caché v9. **Los estrechos siguen perdidos:** conservan la cubeta, pero en su mayoría con 0,4-0,9 m de fondo, bajo el mínimo de 1,2 m de `compute_hydrology`. Bajarlo a 0,8 m en ríos aluviales recupera dos, pero inunda un arroyo del oeste y deja una mancha con forma de meandros; probado y descartado. Recuperarlos bien exige distinguir arroyo inundado de meandro colmatado: decide Rodrigo.
>
> **SESIÓN 2026-12-23 — RÍO DE LA SELVA INTEGRADO (pendiente del juicio visual de Rodrigo):** arroyos de la llanura con meandros migrados y tallados en el macro (`terrain/floodplain_streams.*`), arena solo en la barra de punta y lagos con talud de labio redondeado (`slumped_bank`) y crestas filtradas a 4 celdas (`terrain/floodplain.cpp`). La dinámica del río usa su propia sección (`bank_`), así que el trazado no cambia al retocar el relieve. Caché de mundos v8. Efecto conocido en la seed del preset: se pierden el lago del borde oeste y tres estrechos, porque un arroyo los captura o los deja sin cubeta; el resultado es muy sensible al relieve y no se arregla con el breach, el freático ni `kLakeDeepM` (probado). Vista desde muy alto se nota el círculo donde la vegetación pasa al dosel pintado (desvanecido en 3D de `a8a1e06`). **Selva a 1080p, mediana de GPU, equipo reservado en la cola y 28-40 % de carga de fondo en reposo (ULTRON, Wallpaper Engine):** a MSAA 4x, dos pasadas, oblicua 16,9 y 16,9 ms, a ras de suelo 15,6 y 16,3 ms, cenital 4,6 y 4,7 ms; a 8x, 17,7, 18,2 y 6,2 ms. La oblicua queda 0,2 ms por encima de los 16,7 ms, y el fotograma completo de `--bench` tarda entre 1,2 y 1,7 ms más que la GPU.

> **SESIÓN 2026-12-22 (3) — ISLA Y RENDIMIENTO DE SELVA (pendiente del juicio visual de Rodrigo):** dunas costeras por transporte eólico y captura en la planta (`terrain/foredune.*`, caché de mundos v7 (v8 desde el 23), golden de altura recalibrado, materiales sin cambios) y mosaico de landa en las laderas, con el mismo campo que siembra las matas (`terrain::shrub_patch`). Rendimiento: bandas de LOD 350/900 m (árboles) y 80/200 m (matas), un nivel menos de detalle por cascada de sombra y desvanecido de la vegetación por distancia en 3D (antes horizontal: desde 6500 m de altura se dibujaban 30 Mtri de árboles invisibles). **Selva a 1080p, mediana de GPU, con otras aplicaciones ocupándola al ~28 %:** a MSAA 4x (el del juego) oblicua 16,5 ms, a ras de suelo 16,3 ms, cenital 5,0 ms: objetivo de 16,7 ms cumplido; a MSAA 8x (el que usaba `--bench` por defecto en las cifras anteriores) 20,2, 17,7 y 6,1 ms. Falta repetir la medida con la GPU libre.

> **SESIÓN 2026-12-22 (2) — FAUNA Y SUELO DE SELVA (pendiente del juicio visual de Rodrigo):** fauna aérea animada en `src/fauna/` (guacamayo, urubú, garza y morpho en la selva; gaviota y pardela en mundos con mar), con reparto por hábitat simulado y pose como función pura del tiempo; orientación, batido y color comprobados en secuencias de tres instantes; coste ≤ 0,01 ms en las tres tomas medidas. Hojarasca procedural bajo las copas (`render/forest_floor_glsl.h`), gobernada por la cobertura de dosel y por lo poco herbáceo que sea el suelo del bioma (no aparece en la isla atlántica); luz difusa de la selva en `kJungleSky`. Matas y lianas solo proyectan sombra en la cascada cercana: a ras de suelo, 33,5 → 26,8 Mtri y 11,2 → 9,0 ms en sombras de vegetación. **GPU a 1080p, mediana:** oblicua 22,4 ms, a ras de suelo 21,5 ms, cenital 17,5 ms, con otras aplicaciones usando la GPU; el objetivo de 16,7 ms sigue abierto.

> **SESIÓN 2026-12-22 — KITS DE SELVA E ISLAS ATLÁNTICAS (pendiente del juicio visual de Rodrigo):** 21 especies nuevas en Blender (10 de selva: `tools/blender/kit_jungle.py` + `kit_jungle_lod2.py`; 11 atlánticas: `kit_atlantic.py`), con nichos de costa, orilla y claro, plantas de borde de agua (`veg/shore_plants.*`: hojas flotantes, carrizal, barrón, madera de deriva), viento en vegetación y sombras, hoja translúcida y hierba gobernada por el bioma. **Pruebas (Release):** 206 registradas, 204 pasan, 1 saltada (faltan `assets/textures/terrain`), 1 desactivada. **GPU a 1080p, mediana en ms, `HEAD` c4a8441 → nuevo** (rondas 2 y 3 alternas, con Unreal abierto en la misma GPU): selva oblicua 20,2 → 19,5, a ras de suelo 18,9 → 20,8, cenital 16,8 → 15,7; isla boca 12,1 → 12,9, playa 10,2 → 11,2, bosque 10,5 → 11,1. A ras de suelo en selva sigue lejos de 16,7 ms. **Flojo según revisión de láminas:** LOD2 de la higuera estranguladora (parece una seta) y del brezo (gris malva), discos pentagonales en el LOD1 del nenúfar, puntas finas del barrón (vigilar aliasing). `feat/selva-agua` se integró el 2026-12-23 (ver arriba).
>
> **SESIÓN 2026-12-08/09 — SELVA APROBADA (detalle en §12, fila T8):** Rodrigo da por buena la selva tras el río de ~120 m con lagos en herradura completos, los claros con regenerado y el dosel sin árboles en flor; en la misma sesión se optimiza el render de vegetación (LOD2 en el kit, recorte y LOD por tesela, dibujo indirecto): la selva pasa de 2-3 fps a unos 30-40 a 1080p. Quedan como opcionales lianas y más densidad sin más árboles, y abierto el objetivo de 60 fps. Siguiente según la bitácora: costas marinas (fiordos, luego isla) y el resto de mundos.
>
> **SESIÓN 2026-12-05 — ACTUALIZACIÓN DE TERRENOS (reabre el alcance; detalle en §12):** Rodrigo abre una tanda nueva: el generador deja de ser solo «isla» y pasa a producir **recortes de paisaje** (cordillera, cañón y mesas, badlands, dunas, Luna, Marte, selva, delta, volcán, fiordos), con biomas por clima, agua repasada y assets nuevos hechos en Blender. Decisiones suyas: arquitectura de **pipeline único con recetas de procesos** (`terrain/world_recipe.h`), dominio de 10 km para todos, cráteres con perfil analítico por impacto, y **se levanta la norma de «cero assets externos»** (los assets de bioma se modelan en Blender). Hecho en esta sesión: tag `isla-pre-biomas-2026-12-05`; **T0 base** (tipo de mundo en el config y en los presets, clima paramétrico `mean_precip_mm`/`annual_range_c`, LEM con margen simulado y borde cerrado) y **T1 cordillera** (`presets/cordillera.json`). La isla no cambia (hash golden intacto).
>
> **SESIÓN 2026-10-30 — LOOP DE ARTE LOW-POLY, iteración 1 (rama `portfolio-2026-10`):** dirección de arte decidida por Rodrigo: **low-poly estilizado** (facetas planas con color por cara de campos físicos, árboles low-poly con variación por instancia, buena luz, agua estilizada) y forma de montaña realista. Hecho: ① **topografía** — uplift tectónico continuo (percentil 85, ridged^0.7) + LEM con cabeceras de (40 m)² y θ = 0.22 (antes (150 m)²: ladera neutra → rampas planas kilométricas y peine de barrancos); red dendrítica, cumbre 1157 m (seed 20260711), Golden recalibrado. ② Integradas las ramas de **CSM** (4 cascadas, vegetación proyecta), **atmósfera** (Rayleigh + Mie + bruma de valle en HDR y ACES común) y **agua** (mar hasta el horizonte, Fresnel/GGX/Beer-Lambert/espuma). ③ **Terreno facetado** (`terrain/faceted_mesh.*`, `Palette::face`), sin texturas fotográficas por defecto. ④ Tinte de copa por instancia (idea de la rama 4; sus materiales fotográficos NO entran). **Pendiente:** espiga de barrancos a 45° (sesgo D8) en lóbulos de poco uplift, moiré residual del mar, bosque como alfombra uniforme vista desde el aire. Capturas: `~/.ultron/.tmp/terrain-shots/loop/iter1/`.
>
> **SESIÓN 2026-07-13 (3) — REVIEW EN VIVO de Rodrigo, agua+ríos (commits `a17da10`…`121ce21`):** su diagnóstico ("agua en un plato llano, sin recipiente") era correcto: la lámina se asentaba `bed0 + calado` SOBRE el terreno y el único cuenco era el socavón de 0.35 m → **FRANCOBORDO** (`kFreeboard 0.45`, hydrology paso 2): la lámina nace bajo el terreno original y el río va DENTRO de su cauce — perchado 31.5k→17.6k (costero 10k→2.6k). **Delta-tapón**: el lóbulo rellenaba el canal activo hasta sea+0.35 y el río moría en seco contra su propio delta (contador nuevo "río seco": 683 celdas, peor un caudal 1.47M en la boca SW) → el lóbulo ya no deposita sobre celdas con caudal ≥ umbral → **río seco 0**. **Barras**: el núcleo elíptico recto sellaba el canal en curvas → nunca pisa el thalweg (barras laterales, como las reales). Shader: paredes de agua del borde de cinta desvanecidas (salvo cascadas whitewater), fresnel escalado por calado, turquesa somero apagado, moiré del mar roto con fase modulada por ruido, tren corto solo <850 m. **Marisma −20.2%** (160.4k→128.0k; e<0.20, supply>0.68, rel<1.2). Todo medido con el dump (histograma de orillas y contador de río seco nuevos). 29/29 tests. **Sigue pendiente del ojo de Rodrigo**; siguiente trabajo acordado: **shadow map cercano** para que los modelos proyecten sombra (decisión Rodrigo 2026-07-13, radio ~250 m, sol fijo).
>
> **SESIÓN 2026-07-13 (2) — N2 COMPLETADA con ranks 2+19 (`15e87ed`):** acantilados por **exposición** (fetch de 16 rayos con la rosa de vientos sobre la máscara del prior, calculado ANTES del uplift) × **litología** (dureza de la formación local) — fuera el fbm `cliff_raw` y el proxy `headland`; campo nuevo `TerrainData::coast_cliff` (grid macro). Aplanado de costa y anchura de orilla anclados a él (fin del banding por `climate`, recalibrado 0.25+0.6·(1−cliff) para no saturar). Visual: la costa gana tramos rocosos grises en sectores expuestos y playas en abrigo; silueta más mordida. Métrica: el contador de perchado r=4 queda desenmascarado como estructuralmente inflado por ríos anchos (radio ~12 celdas > ventana 4) — detalles en §7-N2; flotación real (>3 m) sigue 0. **N2 queda a falta únicamente del juicio in-game de Rodrigo.**
>
> **SESIÓN 2026-07-13 — N2 COSTA EMERGENTE, núcleo implementado (commiteado, build+26/26 verdes):** 3 commits por sub-paso (plan de rollback §8 respetado): ① `97213ed` LEM en **modo batimetría** (fondo marino con signo desde prior de plataforma; sin incisión fluvial bajo el agua; ríos gradan al NIVEL DEL MAR; lluvia orográfica se recarga sobre el mar vivo; test nuevo `Lem.FondoMarinoRealEIsloteEmergente`) · ② `0d883ea` **costa emergente**: continentalidad → prior débil de uplift (muere la caída analítica `h -= drop·sea_depth` y el anillo satélite), **transgresión** `coast_flood_m` ~6 m (mecanismo real de las rías, slider "transgresion marina"), fade de borde por **Chebyshev** (rank 22), puerta de **estuario** en hydrology (la cinta del río no pinta lámina sobre terreno ahogado) y desglose del contador de agua perchada en el dump · ③ `197e850` **skerries emergentes**: cadenas de uplift submarino alineadas con el eje tectónico (warpeadas para no delatar la rejilla), la mayoría se queda en bajío, algunas asoman. Verificación: dump (archipiélago NO con estrecho, cadena SE, bajíos legibles bajo el agua) + captura 3D de costa con islote. **Residuo**: agua perchada 12.3k→19.6k celdas (baseline REAL de esta seed medido con stash — el 3.2k del plan era de otra seed); domina el falso positivo de laderas (>2 m: 17-18k, peor caso igual), la parte nueva es llanura costera a cota de mar. **Falta el juicio visual in-game de Rodrigo** (silueta macro, rías, skerries, llanuras costeras); el tuning de cuánta tierra/lóbulos/transgresión es suyo. Quedan del dossier A: acantilados por exposición (rank 2) y banding climático (rank 19).
>
> **SESIÓN 2026-07-09 — AUDITORÍA DE NATURALIDAD (workflow ultracode) + barrido de quick-wins (commiteado, build+24/24 verdes):** Auditoría multi-agente (48 agentes: 7 revisores por dimensión → verificación adversarial de cada finding contra el código → síntesis). 40 findings, **31 supervivientes**. Veredicto: el interior (LEM) es sólido; lo que "canta" se concentra en **costa/islotes estampados** (N2 pendiente), **depósito hidrológico pintado por ruido/hash** (deltas, barras, ibones en rosario, sinuosidad), **agua sin física visual** (sin profundidad/flujo/glitter/espuma) y **luz plana** (sin sombras arrojadas ni AO). Hallazgo relevante: el **"perchado de río" documentado quedó REFUTADO** por el verificador (4 mecanismos lo impiden: incisión solo talla hacia abajo, D8 al vecino más bajo, `enforce_monotone_beds` ×2, sobreexcavación glaciar puerteada a caudal) → reclasificado a mejora menor, NO es el bug que se temía.
> **Barrido elegido por Rodrigo (mejor ratio impacto/esfuerzo), commiteado (2747307…5a9893d):** (#15) **nieve de umbría — BUG de aspecto invertido** (`+n.z` premiaba la solana con el sol default az 135°; ahora el bonus va a la cara opuesta al sol, `generator.cpp`) · (#17) orilla de arena de lago sin corte-isohipsa duro en 60 m (jitter 26–74 m) · (#12) borde de bosque **graduado por `forest_density`** (fin del muro binario `density>0.5`, `veg_renderer.cpp`) · (#21) matas/arbustos sin confeti subpixel (cutoff 900→400 m) · (#13) césped que **empardece con el suelo** (clima+altitud, `grass_field.cpp`) · (#16) estratos de roca sin coherencia global (fase/frecuencia por zona, `chunked_terrain.cpp`) · (#7) comentario de sinuosidad reconciliado con el código. Verificación: dump de sanidad N0 sin cambios (agua flotante 0, litoral 0, 4 regímenes de orilla vivos); residuos de relieve/hidrología **pre-existentes e intactos** (perchado 3248 celdas, picos de relieve base 133/16,8 m — el barrido no los tocaba). **Falta el juicio visual in-game de Rodrigo** (nieve en umbría, césped pardo, feathering de bosque, estratos).
> **Pendiente de la auditoría (NO en el barrido; direcciones para más adelante, Rodrigo decide orden):** **N2 costa emergente** (#1 silueta disco radial → corte LEM×mar, #2 acantilados por oleaje, #20 islotes emergentes, #19 banding climático costero) · **Agua+Luz C4** (#8 sombras CSM+AO, #9 normal analítica de ola/glitter, #10 profundidad Beer-Lambert, #11 flujo D8 en ríos) · **depósito no-fakear** (#3 delta, #4 barras, #5 ibones en rosario, #6 estratos `sharpen_crags` por floor de cota) · no-naturalidades medias sueltas (#18 roca/hierba alpino binario = las "rayas de hierba en vaguada", #14 árboles clonados por tipo mismo VBO). **Ranking completo (31 findings con file:line) + dossiers de implementación por dirección en `docs/auditoria-naturalidad-2026-07-09.md`.**
>
> **SESIÓN 2026-07-08 (tarde) — feedback in-game, commiteado (24/24 tests cada uno):** troncos solo en llano (no flotan) · menos agua en riachuelos (lámina base 0.35→0.15, umbral caudal 1200→2000) · río nace más abajo · césped fuera del backshore de playa · **color menos blocky** (domain warp del borde de material, cerca y media distancia + más variación tonal) · rápidos más confinados (margen 1.15→1.05) · **LUCES** (rebalance sol/ambiente + tonemapping ACES → contraste y volumen, fin del look plano) · **ríos grandes** (cauce principal 20→30 m) · **clamp de picos de un vértice** del relieve (>6 m sobre vecinas). **Queda de la lista de Rodrigo:** glaciares (N4, sim de circos — subjetivo), acantilados naturales (ligado a N2 costa emergente), marisma (afinar look). Sombras proyectadas CSM = siguiente paso mayor de luces.

> **LOOP AUTÓNOMO 2026-07-08 (Rodrigo fuera ~1h) — registro para tu review:**
> **Hecho y commiteado (build+24/24 tests verdes cada uno):** N0 bugs (agua en torres, verde en playa, dithering) ✅ · N1/HP-6 suelo sin cuadraditos + agua sin picos ✅ · césped **grass cards con briznas procedurales (alpha)** — método óptimo, viento, altura por zona, fade sin pop ✅ · peñascos sueltos eliminados ✅ · más árboles + treeline +90 m ✅ · marisma reducida a estuarios muy abrigados ✅ · **río elevado**: agua flotante sobre el lecho 101→0 celdas (cap 3.5→2.5 m, lagos fuera del suavizado) ✅ · **B tamaños de árbol variados** (edad cuadrática 0.5–2.0×) ✅.
> **Residuos documentados (no bloqueantes, para decidir contigo):** (a) *perchado de río* — 3172 celdas de río sin orilla en r=4, peor 13,4 m; la mayoría son falsos positivos (ríos en ladera empinada), pero algún lecho queda sobre un alto local → issue de riverscape de fondo, no urgente. (b) *color en cuadrado* — los bordes de material (hierba↔roca) siguen la rejilla; suavizarlos es render-only pero **subjetivo** (mezclar verde+gris puede embarrar) → tu criterio. (c) *nieve* (N3) — el bonus de cara (`n.z`) puede estar invertido respecto al sol; corregirlo es objetivo pero depende de la convención de sol → confirmar contigo.
> **NO hecho a propósito (te toca juzgar el look):** **N2 costa emergente** y **N4 lagos glaciares** son refactors de generación grandes y de resultado subjetivo (regeneran/retocan el mundo). Hacerlos a ciegas arriesga un mundo feo que te encuentres al volver. Plan de implementación listo en B.1b/B.4 y `investigacion-naturalidad.md`; los ejecutamos con tu visto bueno visual.

> **Actualización 2026-07-08 (2) — NATURALIDAD:** decisiones razonadas de Rodrigo tras `docs/investigacion-naturalidad.md`: (1) **A2 oxbows DESCARTADO por diseño** — en esta isla los ríos fluyen por relieve montañoso, no por llanuras aluviales blandas tipo Amazonas donde se forman los meandros; Agua v2 queda **cerrada en 8/9**. (2) Entra el track de naturalidad: **N1** picos de un vértice (diagnóstico+fix), **N2** costa emergente del LEM (opción B del informe: la silueta y los islotes emergen del contorno h=0 del relieve, fuera el disco radial y el anillo satélite estampado), y **C4 ampliado** con luz (sombras CSM + AO + tonemapping + cielo) y agua (profundidad real + espuma por `wave_energy` + flujo D8 + oleaje direccional). Tras el feedback in-game del mismo día se añaden **N0** (bugs: agua en torres, verde en playa, dithering de orilla) y **N4 lagos glaciares** (circos simulados, HP-5 cerrada). **Orden confirmado por Rodrigo: N0 → N1 → N2 → N4 glaciares → N3 nieve → B árboles → C (C4 ampliado) → E.**

> **Actualización 2026-07-08 — REFOCUS (sustituye a la nota TFG del 2026-07-07):** este proyecto pasa a ser un **proyectín personal**: un mundo generado proceduralmente **realista y lo más natural posible**, sin framing de portfolio Aechelon/Shield AI. Decisiones de Rodrigo (2026-07-08): (1) el track de amplificación de DEMs queda **DESCARTADO como TFG** — el TFG saldrá de un problema que Rodrigo encuentre e investigue él mismo, en un proyecto futuro aparte; la carpeta `tfg/` y sus resultados (E0, T1b) se conservan como experimento archivado (Apéndice C, tombstone). (2) El alcance final es la **isla v1.0**: Fases A2 → B → C → E y cierre; la Fase D (planeta cube-sphere) queda **descartada** (tombstone en B.4). (3) Rige el **Protocolo Socrático** (`~/.claude/CLAUDE.md`): la IA escribe el código; las decisiones no triviales de arquitectura/resolución las toma Rodrigo.

---

## 0. CÓMO RETOMAR ESTE PROYECTO SIN CONTEXTO (léeme primero)

Si estás leyendo esto sin acceso a las conversaciones previas (otro modelo, otra sesión, otro humano), este es el orden de arranque:

1. **Lee este plan entero.** Es el artefacto canónico: estado, fases, criterios y manual de operaciones. Ante conflicto entre este plan y el README, **gana este plan**.
2. **Documentos de soporte, en este orden:**
   - `docs/superpowers/specs/2026-07-02-procedural-terrain-design.md` — el diseño aprobado del juego/motor.
   - `docs/investigacion-agua-v2.md` — algoritmos y fuentes de los 9 pasos de agua (8 ✅; 9 oxbows ❌ descartado por diseño 2026-07-08).
   - `docs/investigacion-naturalidad.md` — diagnóstico y opciones elegidas del track de naturalidad (N1 picos, N2 costa emergente, C4 luz+agua).
   - `docs/auditoria-naturalidad-2026-07-09.md` — auditoría multi-agente (31 findings verificados) con ranking file:line y dossiers de implementación por dirección (N2 costa, Agua+Luz C4, depósito no-fakear). Punto de partida ejecutable para el siguiente frente.
   - `docs/investigacion-lem.md` — trasfondo del LEM si tocas `terrain/lem`.
   - (📦 archivado 2026-07-08, ya no es parte del proyecto) `docs/investigacion-amplificacion-dem.md` y `tfg/` — el antiguo track TFG; solo consultar si algún día se retoma como proyecto aparte.
3. **Estado a 2026-07-08:** Fase A **CERRADA en 8/9** (A1 ✅; A2 oxbows descartado por diseño). Siguiente: **N1 picos de un vértice** → N2 costa emergente → B → C (C4 ampliado con luz+agua) → E y cierre en `v1.0-isla`. El track TFG está descartado (ver notas de cabecera).
   **Estado a 2026-07-10:** luz precomputada ✅ (parte de C4-L: sombra arrojada ray-marched + AO de cielo horneados por vértice sobre grid ≤1024, sol fijo 135°/40° — si se mueve el sol del panel, la sombra baked NO le sigue; aplicada a terreno, césped y modelos). **Glaciación (N4) ELIMINADA**: daba lagos-pozo >100 m y su tope estaba acoplado al drenaje (agua perchada ×6); los lagos de altura ahora emergen solo de relieve+priority-flood — **N4 DESCARTADO definitivo (decisión de Rodrigo confirmada 2026-07-11)**: la isla v1.0 no lleva ibones de circo. Seed por defecto 20260711 (mundo regenerado). **Ríos naciendo en cresta RESUELTO** (breach de depresiones someras: el sillín fino se rompe y drena en vez de embalsarse; el charco de cota 930 en (1300, 492) confirmado breached, 0 lagos de montaña restantes; test `UnCharcoSomeroEnAltoNoSeEmbalsa`). **Disección uniforme del LEM ("U de cabeceras", feedback in-game 2026-07-10):** diagnóstico con el hillshade del dump (`--dump-costa` ahora escribe `-relieve.bmp`) — UNA longitud de onda de barrancos en toda la isla por constantes globales del LEM. Rodrigo eligió las 4 vías físicas; **hechas 2 de 4** (secuencial, un commit por mecanismo): ① **litología por formaciones** (bandas cuantizadas en coords tectónicas modulan K ±1.7× y el área crítica A₀ ±2.5× — A₀ es quien fija la anchura de barranco) y ② **precipitación orográfica** (viento por seed + advección de humedad con recarga marina y sombra de lluvia, caudal del LEM = área×lluvia, normalizada a media 1 con suelo 0.5 — suelo 0.3 pasaba el contrato de cota 1.30×: cumbre 1862 vs 1820). Pendientes ③ uplift transitorio (pulsos/knickpoints — el más invasivo, esperar visto bueno visual de ① + ②) y ④ (absorbida en ①: la resistencia de roca ya modula los umbrales). Verificación: grano por sectores + asimetría barlovento/sotavento visibles en el hillshade; 25/25 tests.
   **Estado a 2026-07-13:** N2 costa emergente — núcleo ✅ (LEM batimetría + prior débil + transgresión + skerries, ver nota de sesión en cabecera). Pendiente: juicio in-game de Rodrigo (paleta C4, litología/orográfica ①②, barrido quick-wins Y ahora N2), acantilados por exposición (rank 2), banding climático (rank 19). Después: N3 sotavento (opcional) → B vegetación → C → E.
4. **Comandos esenciales (desde la raíz del repo, en PowerShell):**
   - Compilar + tests: `tools\build.ps1 -Test` (recarga vcvars64 siempre; ver A.1).
   - Ejecutar: `cmake-build-debug-opengl\ProceduralTerrain.exe [seed [x z yaw pitch [alt]]]` (pose de cámara para capturas; ver A.3).
   - Dump de verificación sin ventana: `ProceduralTerrain.exe --dump-costa <prefijo> [seed]` → BMPs de materiales y oleaje.
   - Captura de pantalla: `tools\capture.ps1 -Out foto.png`.
5. **Reglas de oro que NO se negocian:** "no fakear nada" (A.5), determinismo por seed (los tests lo protegen), tests verdes antes de commit, verificación visual de todo cambio de render/terreno (A.3), commits pequeños `tipo: descripción` en minúsculas.
6. **Objetivo del autor (refocus 2026-07-08):** proyectín personal — que el mundo sea **lo más natural y realista posible** y el proyecto quede **cerrado y shippeable** (isla v1.0). No hay agenda de portfolio: al priorizar, pesa lo que hace el mundo más creíble y el cierre más limpio. Rige el Protocolo Socrático: la IA escribe el código; la arquitectura y la resolución de problemas no triviales las decide Rodrigo (opciones + trade-offs, elección razonada).

---

## 1. PROBLEM

El proyecto tiene el diseño aprobado (`docs/superpowers/specs/2026-07-02-procedural-terrain-design.md`) y ~70 % de la Fase 1 implementada, pero el conocimiento de *qué queda, en qué orden y con qué criterios de aceptación* vive disperso entre la conversación con el modelo, el historial de git y dos informes de investigación. Si se pierde el acceso al modelo actual, se pierde el rumbo. Este documento consolida el objetivo final y las fases restantes en un artefacto ejecutable y persistente.

**Objetivo final del proyecto (refocus 2026-07-08):** un juego de exploración en primera persona sobre una **isla procedural de 10×10 km realista y natural**, con relieve, ríos, lagos, costas y biomas que **emergen de simulación física** (LEM stream-power, erosión, hidrología) — nunca estampados. Estética low-poly flat-shaded, cero assets externos, todo generado por código y determinista por seed. No hay combate ni mecánicas: **el terreno es el juego**. El proyecto se cierra en `v1.0-isla`; el planeta cube-sphere (antigua Fase 2) quedó descartado.

## 2. NON-GOALS

- Multijugador, guardado de partida, gameplay más allá de explorar.
- Texturas realistas / PBR / normal maps — el flat shading por material es decisión estética cerrada. ⚠ 2026-07-08: Rodrigo ha puesto el facetado en duda (HP-6, resolución escalonada) — sigue cerrado hasta la re-evaluación de la fase 1 de HP-6.
- Assets externos (modelos, texturas, sonidos importados). Todo por código.
- Streaming infinito de chunks (el mundo es finito: la isla).
- Generación en GPU (compute). El pipeline es CPU, offline, determinista.
- Migrar de OpenGL a Vulkan/DX12.
- Editor de mundo. El panel ImGui + presets JSON es toda la herramienta.
- **Planeta cube-sphere caminable (antigua Fase 2/D)** — descartado 2026-07-08; tombstone en B.4.
- **TFG / portfolio Aechelon-Shield AI** — fuera de este proyecto desde 2026-07-08; el antiguo track queda archivado (Apéndice C).

## 3. CONSTRAINTS

| Tipo | Duro (no cambia) | Blando (negociable) |
|---|---|---|
| Arquitectura | El generador no conoce OpenGL; el render no conoce el pipeline de generación. Módulos: `core/ render/ terrain/ veg/ player/ ui/` | Ficheros <400 líneas objetivo (800 máx) |
| Determinismo | Misma seed ⇒ mismo mundo (test de hash existente debe seguir verde) | — |
| Filosofía | **No fakear nada**: los rasgos (lagos, cascadas, deltas, playas) salen de la simulación; el ruido solo modula procesos, nunca pinta resultados | Ajustes cosméticos locales (p. ej. breaching del labio de un lago) permitidos si respetan la física |
| Estética | Low-poly, flat shading, color por material, sin assets | Paleta y niebla tuneables |
| Rendimiento | >60 fps en Release con el mundo completo | Tiempo de generación 4096²: objetivo <30 s Release (hoy es asíncrono con progreso, tolerable más) |
| Stack | C++20, OpenGL 4.6 core, GLFW+GLAD+GLM+ImGui vía vcpkg manifest, CMake+Ninja, GoogleTest | Añadir deps de vcpkg si hace falta (p. ej. nlohmann-json para presets) |
| Validación | Tests deterministas del pipeline (`tests/terrain_tests.cpp`) verdes; render se valida visualmente con capturas | — |

## 4. INPUTS (estado verificado a 2026-07-06)

**Documentos (leer antes de tocar código):**
- Spec de diseño aprobado: `docs/superpowers/specs/2026-07-02-procedural-terrain-design.md`
- Investigación Agua v2 (9 pasos, con fuentes y parámetros): `docs/investigacion-agua-v2.md`
- Investigación LEM: `docs/investigacion-lem.md`
- Manual de operaciones (build/verificación/commits): **Apéndice A** de este documento.

**Código (`src/`), estado real:**

| Módulo | Ficheros | Estado |
|---|---|---|
| Núcleo | `core/window`, `core/input`, `core/frame_clock` | ✅ Hito 1 completo |
| Render | `render/shader`, `mesh`, `instanced_mesh`, `camera`, `terrain_shaders.h` | ✅ con niebla, sol, flat shading |
| Terreno | `terrain/noise`, `heightfield`, `lem`, `erosion`, `hydrology`, `riverscape`, `coast`, `generator`, `terrain_config`, `detail`, `mesher`, `chunked_terrain` | ✅ mundo 10×10 km, heightfield 4096² (~2.4 m/celda), LEM O(n) Braun-Willett + uplift anisótropo, erosión de gotas, priority-flood + D8, clima regional. **LOD por chunks ya existe**. 10 materiales (con `Gravel`/`Marsh`), `wave_energy` en `TerrainData` |
| Agua v2 | `riverscape.*` + `coast.*` | ✅ pasos 1–8 de 9 (efluentes de lagos, Leopold & Maddock, lecho monótono, cascadas y rápidos, confluencias, deltas, islotes fluviales, **playas por energía de oleaje**). ❌ paso 9 (oxbows) pendiente |
| Herramientas | `tools/build.ps1`, `tools/capture.ps1`, `tools/wave_stats.py`, `tools/material_stats.py`, modo `--dump-costa` del exe | ✅ lazo de build/verificación reproducible sin IDE (ver A.1/A.3) |
| TFG (📦 archivado) | `tfg/` (proyecto uv: e0/, amplify/, t1b/, papers/) | 📦 Archivado 2026-07-08 — E0 y T1b hechos; ya no es parte del proyecto (Apéndice C) |
| Vegetación | `veg/models` (pino, frondoso, roca, mata, arbusto, tronco caído), `veg/veg_renderer` | ✅ instanciado, culling por celdas de 512 m, colocación determinista pisando el suelo. Pendiente: auditoría de densidades/variedad por bioma |
| Player | `player/controller` | ✅ andar/volar completo (F alterna, colisión de suelo) |
| UI | `ui/debug_ui` | ✅ sliders en vivo + regenerar. ❌ sin presets JSON, ❌ sin minimapas de campos |
| Tests | `tests/terrain_tests.cpp` | ✅ existen (hash de seed, invariantes de hidrología) |

**Nota histórica:** el Hito 3 original (placas tectónicas Voronoi) fue **sustituido** por el LEM stream-power como esqueleto del relieve (commit `233cf00` "fuera placas"). No reimplementar placas: decisión cerrada.

**Estado del README:** desactualizado respecto al código (dice Hito 5 pendiente; la vegetación ya está mayormente implementada). Fiarse de esta tabla, no del README.

## 5. MVP

**MVP del plan = la isla cerrada y shippeable:** isla 10×10 km con Agua v2 cerrada en 8/9 (oxbows descartados por diseño), costa e islotes emergentes (N2), sin picos artificiales (N1), luz y agua del C4 ampliado, vegetación por biomas auditada, presets JSON con 3–4 mundos de demo, minimapas de depuración y >60 fps en Release. Eso es un juego de exploración completo por sí mismo — y desde el refocus 2026-07-08 el MVP **es** el proyecto entero: no hay Fase 2.

## 6. FAIL-FAST ORDER — mapa de fases

Ordenadas por dependencia y riesgo. **El detalle ejecutable de cada fase está en el Apéndice B.**

| # | Fase | Contenido | Riesgo | ETA (sesiones) |
|---|---|---|---|---|
| A | Agua v2 — cierre | ✅ **CERRADA 2026-07-08 en 8/9**: A1 playas por oleaje ✅ · A2 oxbows ❌ descartado por diseño (ríos de montaña, no llanura aluvial) | — | — |
| N0 | Bugs de feedback (2026-07-08) | ✅ **CERRADA 2026-07-08** (commits `1e42e93`…`c8ee9f3`): agua flotante 45.652→0 celdas sobre invariante (3 causas: regla de mínimo en pisos de cascada, tope de rampa, invariante de lámina ≤3.5 m) · verde a pie de agua 0 celdas (ángulo de reposo en la puerta de orilla) · dithering 4.149→143 (filtro de moda 2 pasadas). Sanidad instrumentada en `--dump-costa` | — | — |
| N1/HP-6 | Cuadraditos del suelo + agua rota | ✅ **CERRADA 2026-07-08** (commit `2b757d9`, verificado en captura): jitter de vértices + diagonal alternada + tinte por value-noise + smooth-blend cercano → suelo sin rejilla; suavizado de lámina de río (3 pasadas) + invariante acotado → agua sin picos. Seed reiniciada 31416→20260709. **Pendiente picos de un vértice del RELIEVE** (detail_amplitude), que es distinto de la retícula ya resuelta |
| N1b | Picos de relieve + rayas de hierba en ladera | 🟡 **Parcial**: (a) clamp de picos de un vértice >6 m hecho (`8ad0d70`); contador 73→60 tras precipitación orográfica (`47d7c2e`) — residuo no bloqueante · (b) rayas de hierba = finding #18 de la auditoría (roca/hierba alpino binario), pendiente de decisión de Rodrigo (¿natural o artefacto?) | BAJO | residuo |
| N2 | Costa emergente del LEM | ✅ **IMPLEMENTADA COMPLETA 2026-07-13** (`97213ed`…`15e87ed`): LEM en modo batimetría, prior débil, transgresión (rías), skerries emergentes, fade Chebyshev, acantilados por exposición×litología (rank 2) y fin del banding climático de costa (rank 19). 26/26 tests, dumps y capturas verificados — **pendiente SOLO el juicio in-game de Rodrigo** (silueta/tuning: lóbulos, radio, transgresión) | BAJO (tuning) | 0–1 |
| ~~N4~~ | ~~Lagos glaciares (circos)~~ | ❌ **DESCARTADO 2026-07-10 (confirmado por Rodrigo 2026-07-11)**: se implementó (`7e8ddce`, `786f1aa`) y se **eliminó** en `6c17d2f` — daba lagos-pozo >100 m y agua perchada acoplada al drenaje (×6). Los lagos de altura emergen solo de relieve + priority-flood. La isla v1.0 no lleva ibones | — | — |
| N3 | Nieve realista | 🟡 **Parcial**: inversión de aspecto CORREGIDA (`2747307`, la umbría ya retiene nieve — pendiente juicio in-game). Queda: acumulación a sotavento con la rosa de vientos (opcional, decidir si aporta) | BAJO | 0–1 |
| B | Vegetación — **AMPLIADA** (feedback 2026-07-08) | 🟡 **Auditoría B.2 HECHA 2026-07-13** (`d867231`): censo por tipo en ImGui+log, marisma con matas (estaba estéril), densidades por bioma revisadas (rocas=0 por decisión). Antes (2026-07-08): césped v2 con viento/altura por zona/fade, árboles ×2, treeline +90 m, tamaños por edad cuadrática. **Pendiente: verificación in-game de Rodrigo** (censo, marisma, viento/densidad del césped, repetición rank 14) | BAJO | 0–1 |
| C | Hito 6 — pulido | C1 presets JSON ✅ **2026-07-13** (`7cc69e5`, 3 tests, verificación de hash en runtime) · C2 minimapas ✅ **2026-07-13** (`23c60f9`, verificado con captura) · C3 rendimiento 🟢 **medido 2026-07-13**: 114-126 fps Release en las vistas más caras y generación 18 s — nada que optimizar; confirmar en vuelo libre · **C4 AMPLIADO**: luz ✅ (L1 CSM descartado — sol fijo; L2 AO ✅; L3 ACES ✅; L4 cielo ✅) + agua 🟡 **implementada completa 2026-07-13 SIN verificar en pantalla** (W1 calado Beer-Lambert, W2 espuma por `wave_energy`, W3 flujo D8, W4 mar direccional — detalle en B.1b; review visual de Rodrigo pendiente) + **paleta** 🟡: 1ª pasada `0ba3edb`; review xhigh 2026-07-11 → 11 hallazgos (raíz: cotas hardcodeadas desacopladas de snow_line/mountain_height/sea_level + formaciones de ruido no-seeded en vez de litología LEM); **fix profundo (opción A) HECHO 2026-07-11**: `palette.{h,cpp}` compartida render+dump, anclada a litología LEM / snow line efectiva / cumbre real / sea_level / lámina local; verificado con dump (25/25 tests, hash intacto) — **pendiente juicio in-game de Rodrigo** | MEDIO (C3) | 4–8 |
| E | Release | Build Release empaquetada, README final, capturas, presets de demo | BAJO | 1 |

(La antigua Fase D — planeta — está descartada desde 2026-07-08; tombstone en B.4.)

Reglas de tránsito entre fases:
- No se abre una fase con la anterior en rojo (tests o criterios de la §7 sin cumplir).
- **Al cerrar C: crear tag `v1.0-isla`.**
- E se ejecuta tras C y **cierra el proyecto**.

## 7. SUCCESS CRITERIA (checkeables)

**Fase A (cerrada 8/9):**
- [x] Captura de costa: se distinguen ≥3 tipos de orilla (playa disipativa ancha, grava/acantilado expuesto, marisma/roca abrigada) correlacionados con el mapa de energía de oleaje (visible en minimapa o dump). **Cumplido 2026-07-07**: dump por octantes (E 0.57 barlovento NO vs 0.15 sotavento), 4 regímenes presentes (arena 112k / grava 18k / marisma 71k celdas) y captura 3D de costa sur con disipativa+marisma.
- ~~Oxbows (paso 9)~~ **DESCARTADO por diseño 2026-07-08**: los meandros exigen llanura aluvial de pendiente ~nula y orillas blandas; los ríos de esta isla son cortos y de montaña.

**Fase N0 (✅ cerrada 2026-07-08):**
- [x] Contador offline en `--dump-costa`: **0 celdas** de río con lámina por encima del invariante (≤3.5 m sobre lecho; antes 45.652 celdas, peor caso 50.7 m). Pendiente de confirmación in-game por Rodrigo en (455, −1335) y (−2941, 231).
- [x] Dump de materiales: **0 celdas** de hierba/bosque a pie de agua (rel<3.9 m, sin filtro de pendiente). El test `SinHierbaAPieDeAgua` ya no copia el agujero del clasificador.
- [x] Dithering de orilla 4.149 → **143 celdas** (−96.6%); recorte visual verificado: bandas coherentes, transiciones orgánicas.

**Fase N1:**
- [ ] Culpable identificado con evidencia (H1/H2/H3 del informe §3, capturas antes/después).
- [ ] Contador de picos (celda > máx. de sus 8 vecinos + umbral talus) ≈ 0 tras el fix, sin planchar crestas legítimas (captura de la misma cumbre antes/después).
- [ ] `ctest` verde (hash regenerado solo si el fix toca generación, con justificación en el commit).

**Fase N2 (núcleo implementado 2026-07-13, commits `97213ed`/`0d883ea`/`197e850` — pendiente juicio in-game de Rodrigo):**
- [x] La silueta y los islotes salen del contorno h=0 del relieve LEM: sin `max()` de anillo satélite ni smoothstep radial como forma dominante (solo prior débil + condición de borde). **Hecho**: LEM en modo batimetría (fondo marino con signo, sin incisión fluvial bajo el agua, ríos gradando al nivel del mar) + transgresión `coast_flood_m` (~6 m, mecanismo real de las rías).
- [x] Captura aérea: bahías/rías donde hay valles, cabos donde hay divisorias, ≥2 islotes/skerries emergentes de tamaño no uniforme. **Verificado en dump 2026-07-13** (archipiélago NO con estrecho, cadena SE alargada, islote NE; bajíos sumergidos visibles) + captura 3D de la costa. Falta el veredicto visual de Rodrigo.
- [x] El mar sigue rodeando el dominio (invariante isla, ahora con fade Chebyshev al borde) y los 4 regímenes de orilla de A1 sobreviven (`EsUnaIslaConMarAlrededor` y `VariedadDeOrillas` verdes).
- [x] `ctest` verde (26/26; test nuevo `Lem.FondoMarinoRealEIsloteEmergente`). Nota: no había hash golden que regenerar — el test de seed es de determinismo puro.
- [x] **Rank 2 HECHO 2026-07-13 (`15e87ed`)**: acantilado = **fetch real** sobre la máscara del prior (16 rayos, misma rosa de vientos que el oleaje, ANTES del uplift — rompe la circularidad costa↔oleaje) × **resistencia litológica** (la misma formación que consume el LEM). Fuera el `cliff_raw` fbm y el proxy `headland`. El campo viaja en `TerrainData::coast_cliff` (grid macro).
- [x] **Rank 19 HECHO 2026-07-13 (mismo commit)**: el aplanado de costa y la anchura base de orilla se anclan en `coast_cliff` local (frente acantilado → orla estrecha de roca; costa abrigada/blanda → playa ancha), no en el sector global de `climate`. Rango del aplanado recalibrado (0.25+0.6·(1−cliff)): a 0.9 saturaba y duplicaba el perchado costero.
- El tuning macro de silueta (fuerza de lóbulos, `island_radius`, `coast_flood_m` como slider "transgresion marina") lo decide Rodrigo en vivo.
- **Hallazgo de métrica (2026-07-13)**: el contador "agua perchada r=4" está estructuralmente inflado por los ríos ANCHOS — con `river_max_width_m=30` el cauce tiene radio ~12 celdas y la ventana r=4 cae entera dentro de la lámina (los bancos quedan fuera de la ventana en cuanto hay pendiente), así que cuenta el interior del río como "sin orillas". Baseline real de esta seed 12.3k; tras N2 completo ~31k (más río ancho en llanura costera). El contador de flotación REAL (lámina >3 m sobre lecho) sigue en **0**. Si se quiere una métrica útil, subir la ventana a r>radio_max o excluir el interior del canal — decidir con Rodrigo.

**~~Fase N4 (lagos glaciares)~~ — DESCARTADA 2026-07-10 (confirmado 2026-07-11):**
- Se implementó y verificó (`7e8ddce`: ibones 844–871 m, hasta 236 celdas; `786f1aa`: valle en U), pero producía lagos-pozo >100 m y agua perchada acoplada al drenaje (×6) → **eliminada en `6c17d2f`**. Los lagos de altura emergen solo de relieve + priority-flood. La isla v1.0 no lleva ibones de circo.

**Fase B (auditoría hecha 2026-07-13, `d867231` — pendiente verificación in-game):**
- [x] Contador de instancias por tipo: panel ImGui "Vegetacion" (pinos/frondosos/rocas/matas/arbustos/troncos + total) y línea `vegetacion: ...` en el log al cocer el mundo. **Criterio enmendado**: son 5/6 modelos en uso — las rocas están a 0 **por decisión de Rodrigo** (feedback 2026-07-08 "quitar los peñascos"), el contador lo hace visible, no se reintroducen.
- [x] Densidad respeta bioma: sin árboles en arena/roca/nieve/agua ✓ (switch solo Forest/Grass/Sand/Marsh); matas en pradera ✓; troncos solo en bosque y suelo llano ✓; borde de bosque graduado por `forest_density` ✓ (2026-07-09). **Nuevo**: la marisma ya no está estéril — matas de junco densas (tuft 0.12) y arbusto ocasional, sin árboles (suelo anegado).
- [ ] Verificación in-game de Rodrigo: censo en el panel (troncos > 0, matas de marisma visibles) + repetición de siluetas de árbol (rank 14, mismo VBO por tipo — solo si "canta" en vivo). Capturas de esta sesión abortadas: el PC estaba en uso.

**Fase C:**
- [x] **C1 HECHO 2026-07-13 (`7cc69e5`)**: Guardar/Cargar presets `presets/*.json` (nlohmann-json vía vcpkg; `terrain/preset.{h,cpp}` serializa el `TerrainConfig` COMPLETO campo a campo, con `height_hash` FNV-1a del heightfield al guardar). Cargar → regenerar verifica el hash en runtime y lo reporta en panel+log. Protegido por 3 tests (`Preset.RoundTripDeConfigCompleta`, `Preset.CargarYRegenerarReproduceElMundo` — el criterio §7-C exacto —, `Preset.CargarFicheroCorruptoNoRevienta`). 4 presets de demo commiteados (isla-canonica, archipielago-bajo, macizo-alpino, isla-verde-suave) — **su carácter visual lo valida Rodrigo** (los 3 nuevos son parámetros razonados sin verificar en pantalla; el hash se estampa al guardarlos desde la app).
- [x] **C2 HECHO 2026-07-13 (`23c60f9`)**: pestaña "Campos" en ImGui con 5 minimapas (`ui/field_maps.{h,cpp}`, texturas 512² reconstruidas al montar mundo, coste cero cerrada): altura (hipsométrico+batimetría), caudal (log), clima, biomas (color por material) y oleaje. Verificado con captura (altura/caudal/clima renderizando; el caudal sale pálido a 256 px — si molesta, subir contraste de la rampa).
- [x] **C3 MEDIDO 2026-07-13** (instrumentación ya existía: fps/ms + "ultima generacion" en el panel): Release, muestras en las vistas más caras — panorámica 2500 m con 1414/4096 chunks: **114.6 fps**; ras de bosque denso con 2673/4096 chunks: **126.0 fps**. Según B.3-C3.2, con ≥60 no se optimiza nada. *Pendiente solo la confirmación de Rodrigo en vuelo libre a 100 m/s* (las muestras son poses estáticas).
- [x] **Generación 4096² Release: 18.0 s** (cronometrada con el dump completo incluido) ≤ 30 s ✓.

**Fase E:**
- [ ] `cmake --build cmake-build-release-opengl` limpio; el exe corre en una máquina sin vcpkg (deps estáticas o DLLs junto al exe).
- [ ] README actualizado con estado real, controles y 3+ capturas.

## 8. ROLLBACK

- Commits pequeños por sub-tarea (convención existente: `feat:`/`fix:` + descripción en minúsculas). Cada sub-tarea de apéndice = 1–2 commits como máximo.
- Fallo en una sub-tarea ⇒ `git revert <commit>` (preferido) o `git reset --hard HEAD~1` si aún no se ha empujado nada encima.
- **N2 (costa emergente) es el cambio de generación más gordo:** commits pequeños por sub-paso (prior de uplift → fondo marino → islotes), captura de verificación en cada uno, y el hash del test se regenera UNA vez al final con justificación. Si el resultado no convence tras 2 intentos de tuning, revert y se replantea con dumps.
- Al cerrar la Fase C: `git tag v1.0-isla && git push --tags` — la isla estable en `main` es el estado final del proyecto.
- No hay BD ni estado externo: el rollback es siempre puro git.

## 9. TOKEN BUDGET (si ejecuta un agente)

| Fase | Estimación |
|---|---|
| A | ✅ cerrada |
| N1 | 20–40 K (diagnóstico instrumentado + fix + capturas) |
| N2 | 80–150 K (iteración visual fuerte: la costa nueva se tunea mirando) |
| B | 20–30 K |
| C | 90–150 K (C4 ampliado: luz + agua, con sus ciclos de captura) |
| E | 15–25 K |

Referencia de modo: MEDIUM ~3 K · HIGH ~8 K · ULTRA ~15 K por turno de planificación. La iteración visual (captura → ajuste → captura) es lo que dispara el gasto: presupuestar 3–5 ciclos por rasgo visual nuevo.

## 10. VERIFICATION QUESTIONS (auto-chequeo CoVe)

- [x] ¿El plan asume algo que no está en INPUTS? — No: el estado de código se verificó fichero a fichero el 2026-07-06 (tabla §4). El único supuesto es que los tests actuales están verdes; el primer paso de la Fase A es comprobarlo.
- [x] ¿Cada criterio de §7 es checkeable y no interpretable? — Sí: comandos, contadores, hashes, fps medidos y capturas con rasgo concreto que buscar.
- [x] ¿El ROLLBACK cubre el peor caso? — Sí: el peor caso real es A2 (descarte documentado tras 2 intentos).
- [x] ¿FAIL-FAST ataca primero el mayor bloqueo? — Sí: A2 es lo más arriesgado pendiente.
- [x] ¿Algún paso exige decisión humana que no esté en OPEN QUESTIONS? — Las decisiones de alcance quedaron cerradas el 2026-07-08 (refocus); el resto tiene defaults.
- [x] ¿Los NON-GOALS son realmente out-of-scope? — Sí: todos vienen del spec aprobado o del refocus 2026-07-08.
- [x] ¿El TOKEN BUDGET es consistente con el modo y las ETAs? — Sí: escala con las sesiones estimadas y con el coste conocido de la iteración visual.

## 11. OPEN QUESTIONS

| ID | Pregunta | Default si no hay respuesta | Owner |
|---|---|---|---|
| HP-1 | ¿El objetivo final añade algo más al "explorar" (foto-modo, ciclo día/noche, puntos de interés)? | No. Explorar es el juego. Stretch post-v1.0 solo si apetece | Rodrigo |
| ~~HP-2~~ | ~~¿Se mantiene ~sept 2026 como arranque de Fase 2?~~ | **CERRADA 2026-07-08**: no hay Fase 2 (planeta descartado) | — |
| ~~HP-3~~ | ~~¿Oxbows (A2) compensa su riesgo?~~ | **CERRADA 2026-07-08**: descartado por diseño — ríos de montaña, no llanura aluvial | — |
| HP-4 | Presets JSON: ¿nlohmann-json por vcpkg o serializador a mano? | nlohmann-json (battle-tested, header-only, ya en vcpkg) | Rodrigo |
| ~~HP-5~~ | ~~Lagos de montaña: ¿cómo?~~ | **CERRADA 2026-07-08**: erosión glaciar simulada (Fase N4) — es el proceso real de los ibones y encaja con A.5 | — |
| HP-6 | Suelo "geométrico" — aclarado 2026-07-08: "veo cuadraditos, no es smooth al 100% como la vida real" + el facetado low-poly le convence menos | **Resolución ESCALONADA**: fase 1 (dentro de N1/C4) romper la retícula sin abandonar el estilo — jitter determinista de vértices XZ (mata los cuadraditos), blended-smooth más agresivo con la distancia, densidad de malla lejana (LOD); fase 2: re-evaluar con capturas — si sigue sin convencer, decisión de pilar estético (smooth shading, reabre §2) que toma Rodrigo explícitamente | Rodrigo |

## 12. ACTUALIZACIÓN DE TERRENOS (abierta 2026-12-05)

**Qué cambia respecto al refocus de julio.** El proyecto ya no se cierra en la isla: la isla es una receta más. Siguen vigentes «no fakear nada» (cada paisaje sale de su proceso simulado), el determinismo por seed, la separación generador/render y la verificación visual. Quedan enmendados: §2 «assets externos» (los modelos de bioma se hacen en Blender y se importan; el terreno sigue saliendo de simulación) y el objetivo final de §1 (isla → colección de paisajes de 10×10 km).

**Arquitectura.** `TerrainConfig::world` (`WorldKind`) elige una `WorldRecipe` (`terrain/world_recipe.h`): contorno (océano o recorte de tierra firme con margen simulado), y los motores que aplica el pipeline único. Un mundo nuevo = una fila en la receta + el motor que le falte, nunca un generador paralelo. En los mundos sin océano las alturas son altitudes reales (`base_altitude_m` + relieve) y `sea_level` queda por debajo de todo: las etapas de costa, oleaje, abrasión y remanso se saltan por receta.

| # | Fase | Motor / contenido | Estado |
|---|---|---|---|
| T0 | Base | `WorldKind` + receta, presets con `world`, clima paramétrico, LEM con margen y borde cerrado (`closed_border`), mar oculto en el render sin océano, `--preset` en el modo offscreen | ✅ 2026-12-05 |
| T1 | Cordillera | LEM existente; nivel de base en los dos antepaíses paralelos al eje, divisoria que cruza el recorte | 🟡 2026-12-06: genera en `presets/cordillera.json` (cumbre 3115 m sobre base de 900 m, 24 % de la tierra a más de 45° frente al 12 % de la isla, 139 s a 4096² en Release), 9 tests, zócalo de roca limpio sin vetas de dosel ni sombras CSM (`build_domain_plinth`), capturas en `.scratch/entregas/cordillera/`. Falta el juicio visual de Rodrigo |
| T2 | Cañón, mesas y badlands | Estratos horizontales (erodibilidad por cota), río exógeno que entra por el borde con el caudal de su cuenca exterior, clima árido | 🟡 2026-12-06: `presets/canon.json` (4096², 143 s). Serie de Island in the Sky en el LEM (`strata.h`), río alóctono de 3·10⁹ m² equivalentes, diaclasas regionales y borde sellado salvo salida (`crop_window.h`). Medido a 4096²: 58 % bajo 10°, 15 % sobre 50°, desnivel meseta-río 768 m, 3 modas en cotas. Tras biomas + pulido (`sharp_normals`, sin `alpine_turf` en estratos, clima árido 210 mm / treeline 3650 m): desaparece el pinar de borde y las manchas verdes en bancos, las paredes recuperan arista y el río usa cinta T3. Capturas en `.scratch/entregas/canon/`. Falta el juicio visual de Rodrigo; queda retícula leve de diaclasas en meseta |
| T3 | Agua | Mar: oleaje multiescala, espuma en líneas paralelas a la orilla, borde de orilla suave. Ríos: cauce con anchura real y trazado sin zigzag de rejilla. Diagnóstico con capturas en `.scratch/agua-antes/` (2026-12-05) | 🟡 2026-12-06: mar con 12 trenes direccionales (118 a 1.4 m, filtrado anisótropo y varianza no resuelta al GGX) y rizado capilar; tren de costa por el tiempo de viaje τ de la eikonal \|∇τ\| = 1/c(h) (`terrain/shore_waves`, canal b de la textura del fondo): crestas refractadas, rotura por H ≥ γh con altura por cresta, espuma de bore, turbidez de rompiente, sobreelevación y lavado sobre la playa (`build_shore_sheet`); ríos como cinta sobre el eje suavizado con semiancho de la geometría hidráulica (`terrain/river_ribbon`); relieve y golden intactos. Capturas en `.scratch/entregas/agua/`. Falta el juicio visual de Rodrigo. Defecto conocido del terreno: la abrasión costera deja en playas de arena un escalón de berma de ~0.8 m sobre una plataforma a −0.55 m (se ve atenuado a través del agua) |
| T4 | Dunas | Transporte eólico (autómata de Werner): barjanes, transversales y estrella según régimen de viento y aporte de arena | 🟡 2026-12-06: `presets/dunas.json` (4096², 63 s). Motor eólico `terrain/aeolian.*`, `aeolian_fine.*`, `worlds/dunes.*` sobre sustrato LEM de deflación: barjanes y crestas transversales, pendiente máx. 34,4°, caras de avalancha 30-34°, dunas de 67-82 m. Tras pulido: `relief_snowfields = false` (fin del reg blanco), sin matas verdes en arena móvil, sol a 20° + `sharp_normals` para contraste de avalancha, horizonte desértico y rizaduras eólicas a corta distancia. 8 tests (`tests/worlds/dunes_tests.cpp`), capturas en `.scratch/entregas/dunas/`. Falta el juicio visual de Rodrigo |
| T5 | Luna | Bombardeo con distribución de tamaños real, perfil morfométrico por impacto, eyecta y degradación por difusión; cielo sin atmósfera | 🟡 2026-12-06: motor `terrain/impacts.*` + `worlds/moon.*` (producción N(>D) -3/-2, cronología de Neukum, Pike, eyecta r⁻³, difusión ∝ flujo por épocas implícitas, mar de lava por inundación, albedo por composición y madurez), receta `has_water/has_atmosphere/has_life/sun_altitude_deg`, paleta de regolito, cielo negro y micro-regolito fino en shader a corta distancia; `presets/luna.json` (seed 2: cráter de ~11 km inundado por mar), 9 tests, 27 s a 4096² en Release. Capturas en `.scratch/entregas/luna/`. Falta el juicio visual de Rodrigo |
| T6 | Marte | Combinación de T2 + T4 + T5 | 🟡 2026-12-06: `presets/marte.json` (4096², 168 s). `worlds/mars.*`: cañón estratificado antiguo (LEM con capas) + historia tardía (`late_history`): bombardeo de impactos posteriores (`impacts.*`) y arena basáltica oscura atrapada en depresiones y cráteres (`dunes.*`), atmósfera de CO₂ y polvo marciano (`kMarsSky`, disco solar 0,18°, horizonte ocre) y paleta `kMarsRegolith`. 4 tests en `tests/worlds/mars_tests.cpp`, capturas en `.scratch/entregas/marte/`. Falta el juicio visual de Rodrigo |
| T7 | Biomas y assets | Clasificación por temperatura y lluvia (Whittaker), materiales nuevos, kits de vegetación en Blender por bioma, cargador de modelos | 🟡 2026-12-06: 11 biomas (`biome.*`, `biome_field.*`) por clima regional, PET y encharcamiento + sucesión primaria por edad de superficie; 13 especies modeladas en Blender con 3 variantes y 2 LODs (`assets/models/*.glb`, `tools/blender/`), cargador GLB endurecido (`veg/model_loader.*`) conectado al `species_registry.*` y `veg_renderer.cpp` con fallback procedural. Caché de mundos v6. Tests en `tests/biome_tests.cpp` y `tests/model_loader_tests.cpp`; capturas del kit en `.scratch/entregas/assets/`. Falta el juicio visual de Rodrigo |
| T8 | Selva y delta | Llanura aluvial con migración de meandros, oxbows, avulsión; dosel denso multiestrato | ✅ selva aprobada por Rodrigo el 2026-12-09 (el delta sigue sin hacer; origen 2026-12-06, ver `docs/selva-t8-recuperacion.md`): `presets/selva.json` (4096², 95 s). Motor de migración Howard-Knutson (`terrain/meander.*`), cortas de cuello, oxbows, barras de punta, levées y terraza erosionada (`terrain/floodplain.*`, `worlds/jungle.*`), conectado a bioma selva y assets tropicales (ceiba, palmera, sotobosque). 5 tests en `tests/worlds/jungle_tests.cpp`, capturas en `.scratch/entregas/selva/`. **Pulido 2026-12-07/09:** río de ~120 m (antes 300 m) para que los lagos en herradura de la simulación quepan enteros en la ventana de 10 km (lazos de 2-4,5 km), relleno por desbordamiento más lento y cinturón de meandros centrado; claros del mosaico de rodales cerrados por regenerado (`gap_regrowth`), dosel lejano con capas de copa apiladas que iguala al cercano, lecho aluvial de limo según edad, dosel mezclado pie a pie y sin árboles en flor. **Rendimiento de vegetación:** kit con LOD2 (árboles a 48 triángulos), recorte por frustum y LOD por tesela de 64 m, un `glMultiDrawElementsIndirect` por pase, mallas soldadas y sombras recortadas por cascada: de 347-523 ms a 27-36 ms por fotograma a 1080p en Release con 3,1 M de árboles (objetivo de 16,7 ms aún abierto). **Ronda 3 (2026-12-11):** terreno en un único buffer con un `glMultiDrawArraysIndirect` por pase (`render/vertex_pool.h`: pase de terreno de 10-11 ms a 2,5-3 ms) y recorte por oclusión Hi-Z de la vegetación en dos pasadas (`render/occlusion.h`: la profundidad del fotograma anterior predice y la de este corrige, sin árboles que aparezcan tarde al andar; las sombras de vegetación van sin recorte). Medido en la misma tanda a 1080p: cenital 23,3 → 15,6 ms, oblicua 34,6 → 19,5 ms, a ras de suelo 26,0 → 16,9 ms. Verificado contra `HEAD` con 8 tomas fijas y 2 recorridos de 361 fotogramas (diferencias de menos de 220 píxeles sueltos por fotograma). Sigue abierto: oblicua y sombras de vegetación a ras de suelo (7-10 ms). Ideas opcionales de Rodrigo al aprobar: lianas y más densidad visual sin añadir árboles. Pendiente: modelo de delta costero/avulsión, líneas rectas de arroyo en la mitad sur (pie de terraza), franja clara en la orilla de corte, contorno escalonado de los brazos abandonados, troncos que de lejos parecen palos |
| T9 | Volcán | Flujo de lava sobre el relieve, cono y caldera | 🟡 2026-12-06: `presets/volcan.json` (4096², 49 s). Historia eruptiva (`terrain/volcano_history.*`, `terrain/volcanism.*`): ~1170 erupciones (coladas de Bingham, piroclastos a 33°, conos de flanco, colapso de cumbre) + erosión por edad de superficie. Tras biomas + pulido (`snow_line_m = 2760`, `treeline_m = 1800`, escoria basáltica oscura sin tinte morado, `sharp_normals`, bosque Blender en faldas bajas y zócalo limpio): lectura de estratovolcán con coladas oscuras y casquete nival. 8 tests en `tests/worlds/volcano_tests.cpp`, capturas en `.scratch/entregas/volcan/`. 2026-12-23: la roca volcánica se siembra según la edad de la colada, la pendiente, la cota y el bioma (`terrain/lithosol.*`): pioneras de grieta en la joven, césped y matorral en la vieja; antes la paleta la pintaba de verde y la siembra la saltaba por ser `Material::Rock`. Falta el juicio visual de Rodrigo (y valorar si el interior del cráter se quiere sin nieve) |
| T10 | Fiordos | Erosión glaciar (antecedente: N4 falló con lagos-pozo; replantear antes de implementar) | 🟡 rehecho el 2026-12-11 (la versión del 06-12 eran dos islas-montaña con barrancos en V y estrechos tipo tajo): `presets/fiordos.json` (4096², ~95 s). El mundo es ahora un **recorte de costa** (`has_ocean` + `sim_margin = 0.3`): mar abierto a un lado y tierra que sigue más allá de los otros tres, con zócalo en los bordes de tierra y mar abierto más allá del dominio en el shader. Priors (`worlds/fjord.cpp`): meseta paleica de ~900 m que sube tierra adentro, fracturas como ceros de campos suaves (sinuosas, ramificadas, de intensidad variable) con `fracture_k`, y ríos antecedentes que entran por las fracturas troncales del borde interior (`inflow_m2`). Motor glaciar nuevo (`terrain/glacial.*`): superficie de hielo plástico integrada desde el frente de desprendimiento en la costa exterior, caudal de balance repartido por H³·Δs, acoplamiento lateral de la velocidad, base fría bajo hielo delgado (la meseta se conserva) y desprendimiento de paredes socavadas a ~55° (artesa). Pulido del 2026-12-12: (1) el fiordo troncal acaba en una **cabecera** dentro de la ventana y sigue tierra adentro como valle glaciar colgado: cuenca antecedente pequeña (`kHinterlandAreaM2 = 4e6`), surco inicial de fractura de 120 m (el resto del valle previo lo encajan los ríos) y `erosion_k = 0.35e-4` (antes el rebaje saturaba en el tope de sobreexcavación en todo el recorrido y el fiordo cruzaba la ventana); el brazo oeste queda como valle en U con lagos. (2) **Suelo postglaciar**: donde hubo hielo la superficie tiene 11 000 años y la denudación fluvial preglaciar ya no cuenta, así que el bosque sube por las laderas hasta ~40° (bosque 8 % → 15 % de la tierra). (3) **Zócalo cristalino** (`WorldRecipe::crystalline_basement`): gneis gris con foliación casi vertical y regueros oscuros, sin estratos sedimentarios ni liquen ocre. (4) **Mar solo hacia fuera**: `terrain::open_sea_halfplane` (coast.h) mide el semiplano de mar abierto; el plano del mar y el horizonte del cielo continúan con llanura por los bordes de tierra (`u_open_sea`). Resultado: fiordo de ~7 km y 450-600 m de ancho, fondo hasta −250 m, paredes de ~1000 m, meseta nevada. 8 tests en `tests/worlds/fjord_tests.cpp`, capturas en `.scratch/entregas/fiordos-2/`. Falta el juicio visual de Rodrigo. Pendiente: la generación a 4096² subió de 69 s a ~95-100 s (la etapa de relieve, sin perfilar); cascadas de los valles colgados; delta en la cabecera; espuma de orilla al pie de pared (ya discreta con `shore_width_scale = 0.4`, sin revisar de cerca en juego); la llanura exterior es plana y a cota del mar (convención de los recortes) |
| T11 | Islandia | Combinación de T9 + T10: meseta de basalto en coladas apiladas (escarpe en escalones), casquete glaciar con lenguas de salida (motor de `terrain/glacial.*`), sandur de arena negra con ríos trenzados y fiordos cortos. Lo nuevo respecto a lo existente: erupción fisural y volcanes bajo el hielo (tuyas), y la llanura de lavado glaciar | ⬜ pedido por Rodrigo el 2026-12-12; sin abrir. Va después de cerrar T10 |

**Acabado de imagen (2026-12-23).** La escena se dibuja en HDR y `render/post_process.*` aplica cinco mejoras, cada una con su interruptor en el panel y en `--finish` (`hdr`, `color`, `bruma`, `oclusion`, `rayos`):

- Resplandor y curva tonal en el último pase; gradación por mundo (`render/color_grade.h`), cuyo tinte se apaga hacia el blanco para no teñir cielo ni nieve.
- Bruma baja: campo de cota del fondo de valle y humedad (`terrain/valley_fog.*`) integrado de forma analítica a media resolución. Sin campo en la Luna ni en Marte.
- Oclusión ambiental (`render/screen_ao_shaders.h`) y rayos de sol sobre las cascadas de sombra (`render/valley_fog_shaders.h`).
- Coste medido en la selva a 1080p y MSAA 4×, con Unity y Unreal abiertos: 10,4-11,1 ms en oblicua, 13,0-13,1 ms a ras de suelo y 4,9-5,1 ms en cenital (objetivo: 16,7 ms).

**Roca (2026-12-23).** Fuera las bandas senoidales por cota donde no hay estratos simulados (cordillera, isla): eran un patrón pintado. La roca empinada lleva relieve fino continuo en el shader (`render/rock_relief_glsl.h`) y las umbrías reciben rebote del terreno y luz del horizonte.

**Repaso de mundos (2026-12-23, `feat/terrenos`).** Corregido, con capturas antes/después y batería completa en verde:

- Suelo: nieve, arena y estratos se resuelven por píxel (`render/ground_layers_glsl.h`); roca sin facetas ni trama. La siembra lee la misma nieve que se pinta (`veg/snow_mask.h`).
- Agua: oleaje sin trama de rejilla, orilla sin banda blanca en las paredes, cascadas de agua blanca y reflejo de la ribera en ríos y lagos.
- Cañón: el río alóctono es una lámina continua de pared a pared, con lecho de pendiente ≤ 1 % (tope impuesto, no emergente) y sin barras.
- Dunas: barlovento sin escalones de losa. Marte: los cráteres jóvenes conservan el cuenco, su pared es brecha y no roca, y los canchales no dejan conos de una celda.
- Volcán: hierba y matorral según la edad de la colada.
- Torrentes (`terrain/torrent_section.h`): lecho y lámina perpendiculares a la corriente, cauce encajado entre sus dos orillas, sin tramos secos y con el afluente pegado capturado por el río mayor. Auditoría a 4096 en isla, cordillera, fiordos y volcán: agua flotando 9501 → 259 celdas; ríos a seco 119 → 0; lagos inclinados 4 → 0 (medido antes de dos retoques finales, repetido a 2048 después de ellos).
- Auditoría de generación (`tests/world_audit.h`): `AuditoriaMontana` corre a 512 en cada batería; con `PT_AUDIT_CACHES` o `PT_AUDIT_SEEDS` se auditan mundos completos u otras semillas. Los cauces secos a la salida de los lagos de la selva son correctos: el lago está en el freático, bajo su vertedero.
- Ríos: el hilo central del cauce queda abierto también en llano (las celdas laterales tapaban el agua a trozos), el calado es continuo, la anchura alterna pozas y rápidos (Leopold 1964), la orilla es irregular y la espuma va en hilos a lo largo de la corriente. El río del cañón refleja la roca de la pared. `PT_AUDIT_VIEWS=8` imprime tomas repartidas por los ríos de un mundo para `--shots`.
- Caché de mundos en versión 12 (la 10 cambió cañón, dunas y Marte; la 11, los torrentes).
- Coste en la selva a 1080p, MSAA 4× y GPU sin otra carga, `af721e4` → final (mediana): oblicua 9,8 → 10,6 ms; a ras de suelo 11,7 → 12,4 ms; contraluz 8,9 → 9,1 ms; río al sol 12,4 → 13,0 ms. Objetivo: 16,7 ms.

**Pendiente del repaso:**

- Torrentes: quedan orillas más bajas que el agua (hasta 2,8 m a 4096) y saltos de lámina en confluencias de afluentes colgados; en fiordos, `1600 -2895 40 25 6`, tres cintas se juntan con aristas visibles.
- Dentado fino de las sombras en la cascada 2 (dunas).
- Contacto entre hierba y roca, todavía por vértice.
- Reflejo de las paredes de los fiordos en el mar: arena donde hay roca (`reflected_land_albedo`).
- Marte: mancha de arena en forma de corazón en la meseta y motas sueltas en la pared del cañón.
- Sin comprobar: agua en movimiento, y reflejo de ribera en lagos y ríos estrechos.

**Criterios por fase** (se concretan al abrir cada una): preset en `presets/`, tests propios en `tests/world_recipe_tests.cpp` o fichero nuevo, dump de relieve y materiales revisado, capturas offscreen, golden de la isla intacto salvo cambio intencionado.

**Limitaciones conocidas de T1:** el caudal de los ríos solo cuenta la cuenca dentro del recorte (el aporte exterior entra en T2); sin glaciares (valles en V, no en U).

---
---

# APÉNDICE A — Manual de operaciones (sin Fable)

Todo lo operativo que no está en el README y que hace falta para trabajar en este repo desde Windows.

## A.1 Build (MSVC + Ninja)

- Requiere MSVC Build Tools 2022, vcpkg en `C:/vcpkg`, Ninja (está en `C:\vcpkg\downloads\tools`, añadirlo al PATH si no se usa CLion).
- `vcvars64` necesita `vswhere` en el PATH.
- **Usar PowerShell**, no `cmd /c` desde Git Bash (la conversión MSYS de `/c` lo rompe).
- **El entorno de vcvars64 NO persiste entre invocaciones de shell** (cada llamada de un agente es una shell nueva). Usar siempre el wrapper, que lo recarga:

```powershell
tools\build.ps1 -Test            # Debug + ctest
tools\build.ps1 -Target release  # Release (para medir rendimiento SIEMPRE en Release)
```

- Configurar la primera vez (si no existen los directorios de build): consola con vcvars64 cargado → `cmake --preset Debug-OpenGL` / `cmake --preset Release-OpenGL`.
- **Matar el exe antes de recompilar** (el linker falla si el binario está en uso): `taskkill /IM ProceduralTerrain.exe /F`.
- **Al añadir/quitar campos de un struct compartido entre TUs (p. ej. `TerrainData` en `generator.h`), rebuild LIMPIO** — `cmake --build cmake-build-debug-opengl --clean-first`. El build incremental puede dejar `.obj` stale con el layout viejo (`terrain_tests.obj` vs `generator.obj`) → `sizeof` distinto → **RTC #2 "Stack around variable corrupted"** en cada `generate()` (ventana modal de Debug que cuelga los tests horas). Precedente: el desbordamiento de `counts[8]` de 2026-07-07. Diagnosticado y resuelto 2026-07-09 tras añadir `shadow`/`sky_ao`/`light_res`.

## A.2 Tests

```powershell
cmake --build cmake-build-debug-opengl
ctest --test-dir cmake-build-debug-opengl --output-on-failure
```

Invariantes que protegen: misma seed ⇒ mismo hash de heightmap; tras priority-flood no quedan sumideros interiores; todo río alcanza mar o lago. **Cualquier cambio en `terrain/` debe dejar esto verde o actualizar el test con justificación.**

## A.3 Verificación visual (obligatoria para todo cambio de render/terreno)

El render no se testea con píxeles: se mira. Dos vías complementarias, ambas probadas:

**Vía rápida — dump sin ventana (ideal para materiales/campos):**
1. `cmake-build-debug-opengl\ProceduralTerrain.exe --dump-costa <prefijo> [seed]` → escribe `<prefijo>-materiales.bmp` y `<prefijo>-oleaje.bmp` a 4096² (~150 s en Debug, sin abrir ventana).
2. Recortar zonas a resolución nativa (System.Drawing) o reducir a ~1400² para vista general.
3. Análisis numérico si hace falta: `tools\wave_stats.py <png-oleaje>` (energía media por octante de brújula — así se cazó el bug de convención de viento) y `tools\material_stats.py <bmp-materiales>` (histograma exacto por color de paleta). Correr con el uv de `tfg/` (`cd tfg; uv run python ..\tools\wave_stats.py <ruta-absoluta>`).

**Vía completa — captura 3D in-game:**
1. Lanzar el exe con pose de cámara: `ProceduralTerrain.exe <seed> <x> <z> <yaw> <pitch> [alt]` — coordenadas de mundo en metros (mundo ≈ (grid − res/2) × 2.44 a 4096²; el centro del mapa es (0,0)). **Convención de yaw: 0 = +x (este del mapa), 90 = +z (sur, abajo en los dumps); pitch en grados, negativo mira hacia abajo; alt = metros sobre el terreno.**
2. Esperar la generación (**~150 s** en Debug a 4096²) y capturar: `tools\capture.ps1 -Out foto.png`.
3. Comparar contra el criterio de aceptación de la sub-tarea (§7 / Apéndice B). Iterar: presupuestar 3–5 ciclos por rasgo visual nuevo.
4. Al terminar: `taskkill /IM ProceduralTerrain.exe /F` antes de recompilar.

## A.4 Git

- Mensajes: `<tipo>: <descripción>` en minúsculas, tipos `feat|fix|refactor|docs|test|chore|perf`.
- Commits multilínea desde PowerShell: **no** usar here-string con `@` en el texto; escribir el mensaje a un fichero del scratchpad y `git commit -F <fichero>`.
- Todo en `main`; el proyecto se cierra taggeando `v1.0-isla`.

## A.5 Principio rector (el más importante)

> **"No fakear nada."** Diseño emergente: los rasgos salen de la simulación; el ruido solo modula procesos (uplift, humedad, resistencia), nunca estampa resultados. Si una feature pide "pintar" un lago/cascada/delta directamente, la respuesta es rediseñar el proceso que lo produce. Excepción tolerada: retoques cosméticos locales derivados de un resultado físico ya calculado (p. ej. la muesca del labio de un lago cuyo saddle ya dio el priority-flood).

---

# APÉNDICE B — Fases super detalladas

## B.1 · FASE A — Cierre de Agua v2 (pasos 8–9 de `docs/investigacion-agua-v2.md`)

**Precondición:** build y `ctest` verdes tal cual está el repo. Verificar antes de tocar nada.

### A1 — Variedad de playa por energía de oleaje (paso 8) — ✅ HECHO (2026-07-07)

Implementado en `src/terrain/coast.{h,cpp}` (REI/fetch 16 rayos + rosa de vientos en convención brújula + aporte fluvial por desembocaduras + blur de contorno + banda litoral BFS). Materiales nuevos `Gravel` y `Marsh`; clasificación de 4 regímenes en `classify_materials`; sliders viento/focalización/anchura; campo `wave_energy` en `TerrainData` (para el minimapa de C2). Verificado: 22/22 tests (2 nuevos de costa), dump por octantes (E media 0.57 barlovento NO vs 0.15 sotavento), captura 3D de costa sur con disipativa+marisma. Herramienta nueva `--dump-costa` (BMP de materiales y oleaje sin ventana) para el lazo de verificación. Nota: cazado y corregido desbordamiento de `counts[8]` en main.cpp al crecer el enum (RTC stack corruption).

Detalle algorítmico completo en `docs/investigacion-agua-v2.md` §8 (REI/fetch). Resumen de integración:

1. **Mapa de energía de oleaje** (nuevo campo, probablemente en `hydrology.cpp` o fichero nuevo `coast.cpp` si supera ~200 líneas): para cada celda de costa, lanzar 16 rayos (paso 4 celdas, cap ~2.5 km) y ponderar por la rosa de vientos del clima regional ya existente. Salida: `E` por celda de costa.
2. **Clasificación de orilla** con (E, pendiente, aporte fluvial de desembocaduras cercanas): E alto + pendiente alta → grava/acantilado; E alto + aporte → playa disipativa ancha; E bajo + aporte → marisma con charcas; E bajo sin aporte → roca.
3. **Anchura de playa** = f(E, S) con blur 1D a lo largo del contorno de costa (evita cambios bruscos de material entre celdas vecinas).
4. Exponer 2–3 parámetros físicos en `terrain_config.h` + sliders en `debug_ui` (p. ej. dirección/fuerza del viento dominante, escala de anchura).
5. Materiales nuevos (grava, marisma) → paleta en `terrain_shaders.h`.

- Commits sugeridos: `feat: mapa de energia de oleaje REI/fetch` · `feat: playas por energia — grava, disipativa, marisma y roca`.
- Aceptación: criterio §7-A capturas; el test de hash cambia (regenerar hash esperado con justificación en el commit).

### A2 — Oxbows / meandros (paso 9) — ❌ DESCARTADO por diseño (2026-07-08)

Decisión razonada de Rodrigo: los oxbows exigen llanura aluvial ancha, de pendiente ~nula y orillas blandas (tipo Amazonas); los ríos de esta isla son cortos y de montaña — estampar meandros aquí sería exactamente el "fakeo" que prohíbe A.5. Agua v2 queda cerrada en **8/9**. El detalle técnico que había (Howard-Knutson, cutoffs, `aparis69/Meandering-rivers`) queda en el historial de git de este fichero por si un futuro mundo de llanura lo justificara.

## B.1b · FASES N1 y N2 — Naturalidad (detalle en `docs/investigacion-naturalidad.md`)

### N1 — Picos de un vértice (diagnóstico ANTES de fix)

1. Instrumentar contador de picos sobre el heightfield (celda > máx. de sus 8 vecinos + umbral talus) y localizarlos (¿roca? ¿crestas? ¿conos de deyección?).
2. A/B barato: `detail_amplitude_m = 0` (H1, panel ImGui, sin recompilar) → si desaparecen, el culpable es el ruido de detalle del mesher; si no, probar sin `sharpen_crags` (H2) y mirar el contador pre-mesher (H3, gotas).
3. Fix según culpable (informe §3): H1 → grano fino a color/normal o amortiguado por curvatura; H2 → suavizar el borde del banco; H3 → depósito 3×3 como ya hace la erosión.
- Commits: `fix: ...` según culpable. Verificación: capturas de la misma cumbre antes/después + contador ≈ 0.

### N2 — Costa emergente del LEM (opción B del informe §1)

1. **Prior débil**: `coast_at` deja de devolver LA forma — el smoothstep radial pasa a prior de uplift (con sus lóbulos y el eje tectónico) y condición de borde (mar garantizado en el perímetro).
2. **Fondo marino real**: el dominio del LEM se extiende bajo el nivel del mar (la caída analítica `h −= drop·sea_depth` desaparece o queda residual).
3. **Costa = contorno h=0** tras LEM+erosión: adaptar `shape_coast`/flatten para operar sobre la costa emergente.
4. **Islotes skerries**: retirar el bloque `satellite` estampado (generator.cpp:62-68); los islotes deben emerger como picos del prior que asoman. Si no asoman, se tunea el prior, no se estampan.
5. Re-validar A1 (4 regímenes de orilla sobreviven), capturas aéreas + `--dump-costa`, hash del test regenerado UNA vez con justificación.
- Commits pequeños por sub-paso. Es el cambio de generación más gordo del track: cada paso con su captura.

### N0 — Bugs del feedback in-game (2026-07-08)

1. **Agua en torres**: `build_water_mesh` (mesher.cpp:68) usa `water_level` propio sin clamp contra el terreno actual — instrumentar contador `wl − h > 2 m`, localizar (¿knickpoints? ¿celdas con terreno mutado post-hidrología?) y arreglar la causa (clamp físico o recomputar `wl` tras la última mutación del heightfield), no el síntoma.
2. **Verde en playa**: dentro de la banda litoral, `slope ≥ 0.35` cae al clasificador general → Grass (generator.cpp:465). Fix candidato: dentro de la banda, los no-orilla caen a arena/roca según pendiente (una duna empinada es arena, no prado) — verificar con dump.
3. **Dithering grava/roca en arena**: umbrales duros (e≈0.45, supply≈0.30) sin histéresis — suavizar la frontera del régimen a lo largo del contorno (el blur de anchura ya existe; falta para el TIPO).

### ~~N4 — Lagos glaciares / circos~~ (TOMBSTONE — descartado 2026-07-10, confirmado 2026-07-11)

Se implementó tal como estaba planeado (máscara por ELA → sobreexcavación de cabeceras → priority-flood llena las cubetas; `7e8ddce` + refinado `786f1aa`) y **funcionó** (ibones de circo reales a 844–871 m). Se descartó igualmente en `6c17d2f`: la sobreexcavación producía lagos-pozo >100 m de profundidad y su tope estaba acoplado al drenaje (agua perchada ×6). Decisión de Rodrigo: la isla v1.0 va **sin glaciación**; los lagos de altura emergen solo de relieve + priority-flood. El detalle técnico queda en el historial de git de erosion.cpp/hydrology.cpp por si un futuro mundo lo justificara.

### C4 ampliado — luz y agua (se ejecuta dentro de la Fase C)

- Luz: L1 sombras CSM (2-3 cascadas) — ❌ **DESCARTADO 2026-07-11 por decisión de Rodrigo**: sol fijo, la sombra arrojada precomputada se mantiene (día/noche sigue siendo stretch post-v1.0, HP-1) · L2 AO por vértice precomputado ✅ (2026-07-10) · L3 tonemapping+gamma ✅ ACES (2026-07-08) · L4 ✅ **HECHO 2026-07-11**: pase de cielo fullscreen (gradiente cenit→horizonte + disco solar + halo Mie), niebla exponencial CON ALTURA (integral analítica, H=500 m + término residual de perspectiva aérea), `sky_color(dir)` compartido por GLSL para que la niebla de todos los materiales funda exacto al cielo, océano infinito analítico bajo el horizonte (la malla del mar y su far-clip ya no se ven: olas aplanadas a >4 km y alpha→0.97 a >6 km), fresnel del agua reflejando el cielo real. Verificado en 3 vistas (hacia el sol, altura anti-sol, pie de playa).
- Agua: ✅ **IMPLEMENTADA COMPLETA 2026-07-13 (`6a855be`/`90ffc3e`/`68559ff`) — SIN VERIFICAR EN PANTALLA (petición de Rodrigo: "completa y luego reviso, no ejecutes")**. W1 color+alpha por calado real (Beer-Lambert por canal; ríos con calado por vértice en `a_normal.y`, mar por píxel desde textura RG16F 2048² calado+oleaje que main hornea al montar mundo) · W3 ríos que fluyen (dirección de corriente por vértice — descenso del lecho, lagos quietos —, onda de vértice y rizado analítico de normal advectados aguas abajo, espuma de rápidos/cascadas desde `whitewater` que ya exportaba la hidrología) · W4 mar direccional (normal analítica por píxel de 3 trenes de ola alrededor de la dirección de viaje de la rosa de vientos, abanico ∝ 1−focus; olas de vértice reorientadas; glitter/fresnel por píxel) · W2 espuma de rompiente (franja donde el fondo roza superficie × energía de OLEAJE REAL × pulso animado). Regla de oro respetada: todo anclado a campos simulados (calado, D8, whitewater, wave_energy, rosa). **Riesgo declarado**: el GLSL está auditado a mano pero no compilado por el driver — si algo peta al arrancar, el log del Shader lo dirá; los knobs de tuning (k_abs, amplitudes de ola, umbrales de espuma) están comentados en `kWaterFrag`.
- Paleta: ✅ **primera pasada 2026-07-11** (feedback "montañas muy uniformes"): roca con gradiente de altitud (parda-cálida abajo → gris-azulada oscura arriba, contraste real contra la nieve), matiz por clima y campo de formación ~600 m (dos paredes separadas por km ya no comparten gris); nieve sucia junto al límite → blanca en lo alto; lecho marino oscurece con la profundidad. **Pendiente el juicio in-game de Rodrigo.**
- Regla de oro: cada efecto visual se ancla a un campo físico ya simulado — nada decorativo desacoplado del proceso.
- **Plan montañas más naturales (decidido 2026-07-11, Rodrigo)**: paleta (✅ arriba) → **ruido alineado al flujo** (pendiente #1 de `investigacion-lem.md`, Grenier 2024) → **MFD** (pendiente #2, Anand 2020; toca solver + hash). Investigado 2026-07-11: no existe "generador mejor" que sustituya al LEM — el stream power law ES el estado del arte (Cordonnier 2016, Schott 2023, Tzathas 2024); lo que hay son técnicas para injertar.

## B.2 · FASE B — Auditoría de vegetación (cierre real del Hito 5)

La infraestructura ya existe (`veg/models` con 6 modelos, `veg_renderer` con instancing + culling). Esto es auditoría y retoque, no construcción:

1. Añadir al panel ImGui un contador de instancias por tipo (pino, frondoso, roca, mata, arbusto, tronco).
2. Verificar en vuelo: los 6 tipos aparecen; si alguno no se usa (p. ej. `make_log`), integrarlo en la colocación con su regla de bioma (troncos solo en bosque).
3. Revisar reglas de densidad contra biomas: nada de árboles en arena/roca/nieve/lecho; gradiente en el borde del bosque (transición, no línea binaria); matas y arbustos en pradera.
4. Variación por instancia (escala/rotación/tinte) si se ve repetición evidente en las capturas.
5. Verificación visual A.3 con capturas de: borde de bosque, pradera, orilla, alta montaña.

- Commit: `feat: auditoria de vegetacion — densidades por bioma y los 6 modelos en uso`.

## B.3 · FASE C — Hito 6: pulido

### C1 — Presets JSON

1. Añadir `nlohmann-json` al manifest de vcpkg (HP-4 default).
2. Serializar/deserializar `terrain_config.h` completo (incluida la seed) ↔ `presets/<nombre>.json`.
3. UI en `debug_ui`: campo de nombre + botones Guardar / Cargar / lista de presets del directorio.
4. Crear 3–4 presets de demo con carácter distinto (archipiélago bajo, macizo alpino, isla volcánica...).
5. Test: cargar preset → regenerar → hash del heightfield == hash guardado en el propio JSON al crearlo.

### C2 — Minimapas de campos intermedios

1. Utilidad campo→textura GL (normalización + rampa de color simple), en `ui/` o `render/`.
2. Mostrar con `ImGui::Image` en pestaña "Campos": altura, flow accumulation, humedad, biomas (mínimo; energía de oleaje si A1 está hecho).
3. Refrescar al regenerar. Coste cero cuando la pestaña está cerrada.

### C3 — Rendimiento (>60 fps Release)

1. Instrumentar primero: fps y ms/frame del `frame_clock` en ImGui + cronómetro de generación en el log de progreso. **Medir antes de optimizar.**
2. Vuelo a 100 m/s alrededor de la isla: anotar mínimos. Si ≥60 fps, C3 termina aquí.
3. Si no: sospechosos por orden — rebuild de chunks LOD (¿se reconstruyen de más?), draw calls de vegetación (¿culling efectivo?), tamaño de malla de agua. Optimizar solo el cuello medido.
4. Generación: si >30 s en Release, perfilar etapas (LEM, erosión, hidrología ya son O(n) — el sospechoso sería riverscape).

### C4 — Pulido visual final

1. Revisar niebla + cielo degradado + sol en las 4 direcciones y a 3 alturas (suelo, 200 m, 2 km).
2. Skirts de chunks: barrido visual buscando grietas entre niveles de LOD.
3. Ajuste final de paleta con capturas lado a lado.

- Commits: uno por sub-tarea (`feat: presets json`, `feat: minimapas de campos`, `perf: ...`, `fix: ...`).

## B.4 · FASE D — Fase 2: planeta cube-sphere — ❌ DESCARTADA (2026-07-08)

Decisión del refocus 2026-07-08: el proyecto se cierra como isla (`v1.0-isla`), sin fase de planeta. El detalle completo de la fase (D0 spec bloqueante, D1 cube-sphere+LOD, D2 campos 3D, D3 LEM por parches, D4 hidrología, D5 player esférico, D6 atmósfera) queda en el historial de git de este fichero (estado a commit `74a63fc`), por si algún día se retomara como proyecto aparte — esa decisión no está tomada.

## B.5 · FASE E — Release

1. Build Release limpia; comprobar que el exe corre fuera del entorno de desarrollo (DLLs junto al exe o estáticas).
2. README: estado real (tabla §4 de este plan como base), controles, build, 3+ capturas buenas, GIF corto si es fácil.
3. Presets de demo incluidos en `presets/`.
4. Tag: `v1.0-isla` — el tag de cierre del proyecto.

---
---

# APÉNDICE C — Track TFG: amplificación de DEMs — 📦 ARCHIVADO (2026-07-08)

> **Descartado como TFG por decisión de Rodrigo (2026-07-08).** El TFG saldrá de un problema que Rodrigo encuentre e investigue **él mismo**, en un proyecto futuro aparte de este repo. Regla asociada (Protocolo Socrático): la IA podrá señalar problemas de dominio, **nunca la solución**.

Lo que queda archivado (se conserva en el repo, no se trabaja):

- `tfg/` — proyecto uv con **E0** (instrumentación + números de referencia: `tfg/e0/resultados-e0.md`) y **T1a/T1b** (amplificador v0 validado en sintético: F1@10m 0.6038 > 0.5985 bicúbica con RMSE intacto; `tfg/t1b/resultados-t1b.md`).
- `docs/investigacion-amplificacion-dem.md` — informe de viabilidad completo (estado del arte, gap vs Schott 2024, datasets, métricas).
- El detalle operativo del track (C.1–C.6: método v0, kill-criteria, calendario integrado) está en el historial de git de este fichero (estado a commit `74a63fc`).

Si un proyecto futuro retomara esta línea, este material es un punto de partida posible — pero esa decisión no está tomada y no pertenece a este plan.

---

> *Hiper Plan — artefacto vivo. Al cerrar cada fase, actualizar la tabla §4 (estado) y marcar los criterios §7. Si una decisión cambia (open questions), editar aquí, no en la memoria de un modelo.*
