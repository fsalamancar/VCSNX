# Generador de código nuevo (etapa 3 del plan de fps)

Spec aprobado en conversación el 2026-10-15. Tercera etapa del plan por etapas: (1) la GPU sin cambiar la imagen
(hecha, sesión M), (2) caché de geometría (descartada con datos: no ayudaba), (3) generador de código nuevo. Rama
`perf/60fps`. Sale en el Builder 0.4.0, junto con la etapa 1.

## 1. Objetivo

- El Builder genera el código del juego desde el EBOOT del jugador con un emisor nuevo que deja los registros de la
  CPU del PSP en variables locales, y el código del juego corre más rápido en el hilo del juego.
- El juego hace exactamente lo mismo que con el código de hoy.
- El código de hoy (la descarga del corpus publicado) queda como vuelta atrás en el mismo Builder.

### Lo que pidió el usuario
- 2026-10-14: "subir al maximo esos frames ... sin overclock ... asi sea reescribiendo el codigo completo"; los efectos
  quedan como están.
- 2026-10-15: "Saltar a la etapa 3 (generador)"; "No, diseña el generador nuevo" (en lugar de aplicar las pasadas de
  optimización del original).
- Despliegue: "Nuevo por defecto + vuelta atrás", en una versión nueva del Builder.
- Tiempo del Builder: "Hasta el doble" del de hoy.
- Éxito: "Más rápido y sin fallos" (sección 4).

### Datos que lo justifican
- Sesión M (2026-10-15, etapa 1 puesta): hilo del juego 60.5% en código del juego (L→V), 19.6% esperando al GE, 11%
  esperando sitio en la cola de render. 42.0 vblank/s de mediana; GPU 94-97% ocupada en escenas pesadas (45-57 ms).
- En las escenas pesadas manda la GPU: el generador no sube allí los fps por sí solo. Ayuda donde manda la CPU y deja
  margen de CPU.
- El código de hoy guarda los registros en `ctx.gpr[]`/`ctx.fpr[]` (1.23 millones y 197 mil accesos en el corpus).
  La RAM del juego se escribe por un `uint8_t*`, que para GCC puede tocar cualquier cosa, así que tras cada escritura
  vuelve a leer los registros de memoria.
- Cada multiplicación float lleva `if ((std::isinf(fs) && ft == 0.0f) || ...) = 0x7FC00000u`. En AArch64 `FMUL` de
  infinito por cero ya da `0x7FC00000` (el NaN por defecto).
- El kit compila el código del juego sin `PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH` ni
  `PSPRECOMP_AOT_PRODUCTION_FASTPATHS` (`build/builder/kit-0.3.0/compile.json`): cada escritura comprueba el
  vigilante de escrituras y cada llamada encadenada mira contadores de diagnóstico.

### Sonda E (2026-10-15, copia en el scratchpad, borrada después)
- El generador del perfil del original (`profiles/vcs/tools/vcs_codegen_main.cpp`, f6e7d41) se atascaba en la unidad
  0001 (`docs/regen-report.md`). Causa: en `jal` a una importación del sistema hace `continue` (línea 1133) en vez de
  `break`, y repite la misma instrucción sin fin.
- Con `break`: termina en 96 s con 244 MB sobre el EBOOT 85c5e172…; tras cambiar `2048u` por `256u`, 224 de 237
  archivos son idénticos byte a byte al corpus publicado. Los 13 restantes:
  - 6 unidades (0043, 0091, 0129, 0222, 0225 y 0231): solo la forma de la suma y resta con desbordamiento
    (`{ const bool signed_ok = ...` frente a `if (!ctx.execute_signed_add(...))`).
  - 0219 y 0232: 5 llamadas directas a unidades que no existen (`recomp_unit_7433`, `6370`, `0239`, `0238`, `0234`);
    el publicado usa `ctx.pc = ...; rt.invoke_chained_call(...)`. Sin arreglo no enlaza.
  - 0076, 0092, 0098 y 0102: parches escritos a mano por el original (relación de aspecto, analógico en coche y a pie,
    tope de la cámara al mirar arriba).
  - `auto_codegen_report.json`: dos contadores.
- Las instrucciones `break` no aparecen en el corpus publicado, así que el cambio del fork en `break` no cambia la
  salida.

## 2. Diseño

### 2.1 `vcsnx_codegen`
- Programa de línea de comandos en C++ en `tools/vcsnx_codegen/`, copiado del generador del perfil del original
  (`profiles/vcs/tools/vcs_codegen_main.cpp` de f6e7d41, el que dio la sonda E; no la copia de `vendor/`, que traduce
  `break` como no-op) y dividido en archivos de una responsabilidad: semántica por instrucción (`emit_regular`,
  `branch_condition`), pasadas de texto (`lower_*`), emisor de unidad clásico, emisor de unidad rápido, generación
  automática (`generate_auto`) y parches.
- Usa el decodificador, el lector de ELF y el análisis de programa de `vendor/vcs-recomp/src/` tal como están. El
  decodificador de `vendor/` conoce `break`; el generador lo vuelve a tratar como el original (instrucción no soportada
  `"special?"`), que es lo que hace el corpus publicado.
- Uso: `vcsnx_codegen <EBOOT> --classic|--fast <carpeta de salida>`; base de carga `0x08804000` y unidades de
  16384 bytes, como hoy. Misma entrada, misma salida byte a byte (sin depender del orden de contenedores sin orden).
- Licencia MIT del original: su aviso viaja en `builder/licenses/`.

### 2.2 Modo clásico
- Saca el corpus publicado: los 236 archivos de código y cabecera idénticos, y `auto_codegen_report.json` igual salvo
  `rewritten_translation_units` y `registry_rewritten`, que cuentan lo que ya había en la carpeta de salida.
- Cambios sobre el generador del original:
  - `break` en lugar de `continue` en `jal` a una importación.
  - Una llamada directa a una unidad fuera de las generadas usa la llamada genérica, como el publicado.
  - `if (++local_transfers < 256u)`.
  - La suma y resta con desbordamiento en la forma del publicado.
- Los 4 parches del original pasan a archivos propios en el repo, anclados a la dirección de la instrucción del
  juego (insertar antes, insertar después o reemplazar el código de esa instrucción). Solo llevan el código que
  escribió el original; nada traducido del juego.

### 2.3 Emisor rápido (`--fast`, por defecto)
- Mismas unidades, mismo registro de funciones y misma interfaz con el runtime (`recomp_unit_XXXX_entry`,
  `invoke_chained_direct`, envoltorios de importaciones).
- Cada función de unidad declara `g1`…`g31`, `f0`…`f31`, `hi` y `lo`; `g0` es 0. El texto de cada instrucción es el
  de `emit_regular` y las pasadas de texto, con `ctx.gpr[N]` → `gN`, `ctx.fpr[N]` → `fN`, `ctx.hi`/`ctx.lo` →
  `hi`/`lo`. La suma y resta con desbordamiento se escriben en línea sobre las variables locales.
- La VFPU y el estado de la FPU (`fcr31`, la condición de los saltos float) siguen en `ctx`.
- Análisis sobre los saltos de la unidad (las etiquetas y los `goto` que el emisor ya conoce):
  - Vivos: qué registros se pueden leer antes de escribirse desde cada punto.
  - Sucios: qué registros pueden haber cambiado desde la última sincronización.
- Lectura de `ctx`:
  - En cada caso del despachador de entrada, los registros vivos de esa etiqueta.
  - Tras una llamada que vuelve a nuestra dirección de retorno, los vivos en el retorno.
- Escritura en `ctx` de los sucios, antes de:
  - volver al despachador (incluido el límite de saltos locales y la salida por `ctx.pc`);
  - llamar a otra unidad (`invoke_chained_direct`, `invoke_chained_unit`, `invoke_chained_call`) o a una importación;
  - `rt.unsupported` y `rt.arithmetic_overflow`;
  Un parche que pasara `ctx` entero a una función para el generador (los 4 del original no lo hacen).
- Si una llamada encadenada falla, la unidad vuelve enseguida sin escribir nada: `ctx` ya estaba al día antes de la
  llamada (la misma regla de hoy ante un cambio de hilo).
- Un solo despachador, el de siempre: cada caso lee de `ctx` los vivos de su etiqueta. Un `jr` dentro de la unidad
  escribe antes los sucios y pasa por él. (Corregido al escribir el plan: con un despachador interno que no lee, un
  `jr` puede volver a cualquier etiqueta y tras cada llamada habría que releer casi todos los registros.)
- Sin la comprobación de infinito por cero en `mul.s` (solo AArch64: Switch y Mac).
- Los parches se aplican igual que en el modo clásico, con el mismo cambio de nombres.

### 2.4 Kit y `vcsnx.nro`
- El nro y el kit (`compile.json`) se compilan con `PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH=1` y
  `PSPRECOMP_AOT_PRODUCTION_FASTPATHS=1`. Así el código clásico también gana. Antes de encenderlas se comprueba que no
  cambian la disposición de ninguna estructura compartida con el módulo y qué diagnóstico se pierde.
- La interfaz del módulo no cambia.

### 2.5 Builder 0.4.0
1. Comprueba el EBOOT por hash (como hoy).
2. Ejecuta `vcsnx_codegen.exe <EBOOT> --fast <trabajo>` (~1,5 min, ~250 MB).
3. Compara cada archivo con `builder/hashes/fast.sha256` (solo números, como `generated.sha256`).
4. Compila y enlaza como hoy (la caché de objetos por hash de fuente sigue valiendo).
- Opción "Código clásico" en la ventana y en la línea de comandos: salta los pasos 2 y 3 y descarga el corpus
  publicado, como el 0.3.0.
- `vcsnx_codegen.exe` se compila en el Mac con `mingw-w64` (Homebrew) y viaja en el kit; en el Mac, el mismo
  programa nativo para las pruebas.

## 3. Verificación

### 3.1 El generador
- `--classic` sobre el EBOOT: 237 de 237 iguales al publicado con la regla del informe de 2.2
  (`tools/compare_codegen.py`).
- Pruebas unitarias del análisis de vivos y sucios, y de dónde se escribe y se lee `ctx`, con secuencias MIPS
  pequeñas inventadas en la prueba.
- `--fast` dos veces: misma salida. Compila y enlaza las 235 unidades.

### 3.2 Mismo comportamiento: comparación en el Mac
- Una build del Mac con los dos códigos (clásico y rápido, en espacios de nombres distintos).
- Con el juego corriendo en el banco del Mac, en las entradas desde el despachador (cada dirección de entrada hasta 20
  veces, y como mucho 20 comparaciones por segundo): se copian `ctx`, la RAM
  (32 MB) y la VRAM, se ejecuta la versión clásica en una copia y la rápida en la otra (cada una encadena a sus
  propias unidades, hasta volver al despachador) y se comparan registros, `pc`, RAM y VRAM. El juego sigue con el
  resultado clásico.
- Cada diferencia deja una línea con la unidad, la dirección de entrada y el registro o la dirección de memoria.
- Se aprueba con 0 diferencias en una sesión del banco (arranque, conducir, una misión); el informe dice cuántas
  direcciones de entrada distintas se compararon.

### 3.3 Más rápido
- Mac: tiempo del código del juego por frame en la misma escena, clásico frente a rápido; tiempo de compilar todo el
  corpus con el GCC del kit, clásico frente a rápido.
- Switch: build de prueba por FTP; ruta de la sesión M; parte del código del juego en el hilo del juego y fps.

### 3.4 Consola (el usuario)
- Misiones, conducir, menús, guardar y cargar.
- Lo que tocan los 4 parches: tope de la cámara al mirar arriba, pantalla ancha, analógico en coche y a pie.

### 3.5 Builder
- `Builder.Core.Tests`: generador bien → se usa su código; sale con error → clásico; hash distinto → clásico;
  "Código clásico" → no se ejecuta el generador.
- En Windows (el usuario): el hash coincide; tiempo del Builder 0.3.0 frente al 0.4.0.

## 4. Criterio de éxito (para salir en el Builder)
- El tiempo del código del juego por frame baja al menos un 30% en la ruta de la sesión M.
- La comparación del Mac da 0 diferencias.
- La prueba en la consola no muestra fallos nuevos.
- El Builder tarda como mucho el doble que el 0.3.0.
- La subida de fps se mide y se reporta, sea la que sea.

## 5. Errores y vuelta atrás
- El generador se cae o pasa de 10 minutos → el Builder usa el código clásico y lo dice en el log.
- Un hash no coincide → código clásico, y el log dice qué archivo.
- Un fallo al compilar el código rápido se reporta como hoy.

## 6. Orden de trabajo y puntos de control

Plan 1 (`docs/superpowers/plans/2026-10-15-fast-codegen.md`): pasos 1 a 4. Plan 2: paso 5, escrito con las medidas del
paso 4 a la vista.

1. Modo clásico: 237 de 237 iguales (regla de 2.2). El generador vive en `tools/vcsnx_codegen/`; `vendor/` solo
   cambia para la comparación del Mac (paso 2), con sus filas en `UPSTREAM.md`.
2. Emisor rápido, análisis y sus pruebas; build del Mac con los dos códigos. Control: compila y 0 diferencias.
3. Medida en el Mac. Control: el código del juego baja al menos un 30% y la compilación tarda como mucho el doble. Si
   no, se para y se decide con el usuario (plan B: una función de C++ por cada función del juego, o dejarlo).
4. Build de prueba en la Switch, sesión y prueba del usuario. Control: sección 4.
5. Builder 0.4.0 (exe con `mingw-w64`, kit, hashes, paso nuevo, vuelta atrás, opción "Código clásico", pruebas) y
   prueba en Windows. Publicar solo con la confirmación del usuario.

## 7. Fuera de alcance
- La VFPU y `fcr31` en variables locales.
- Partir las unidades en funciones (solo como plan B, si la medida lo pide).
- `-O3` y LTO.
- Cambios en la GPU.
- El código generado no entra en el repo ni en las releases: solo sus hashes.
