# Presentar por Vulkan en el Switch (etapa 1 del plan de fps)

Spec aprobado en conversación el 2026-10-15. Primera etapa del plan por etapas que eligió el usuario para subir los
fps sin cambiar la imagen: (1) la GPU sin cambiar la imagen, (2) caché de geometría, (3) generador de código nuevo.
Rama `perf/60fps`.

## 1. Objetivo

- En el Switch, los frames del juego van de la GPU a la pantalla por un swapchain Vulkan sobre la ventana del
  sistema, sin la copia del frame a la CPU (~3.9 ms de GPU por frame pesado) ni la pasada OpenGL de SDL.
- La misma imagen: el mismo frame final (escena, bloom, SMAA, gradación y nitidez), el mismo encuadre, el mismo
  recorte de los menús.
- Esperado: ~+10% de fps en escenas pesadas en portátil y menos trabajo en el hilo principal (núcleo 0).

### Lo que pidió el usuario
- "subir al maximo esos frames ... sin overclock" (2026-10-14); "los efectos dejalos como estan"; "Solo cambios
  invisibles" para la GPU.
- 2026-10-15: plan por etapas; esta es la etapa 1.

### Datos que lo justifican
- Sesiones H a K (2026-10-14): la GPU ocupada 98-99% en escenas pesadas, ~42-50 ms por frame: escena 27-35, bloom
  ~6, SMAA ~3, gradación ~2, copia ~3.9 (lectura del frame más la fuente de los reflejos).
- Sonda C (`tools/vkpresent`, 2026-10-15, PASS): SDL suelta la ventana, Vulkan presenta por `VK_NN_vi_surface`
  (`nwindowGetDefault()`, 1280x720, 3 imágenes, FIFO) a 60.5 frames/s con adquirir 0.11 ms y presentar 0.13 ms,
  y SDL vuelve a tomarla.
- Relojes de la consola del autor en portátil: GPU 460.8 MHz (el máximo oficial), CPU 1224, memoria 1331.2.

## 2. Diseño

### 2.1 Superficie Vulkan del Switch
- Nuevo `platform/switch/vulkan_platform_switch.cpp` (la capa `vcs::vkplat` que ya usan macOS y Windows):
  extensiones de instancia `VK_KHR_surface` y `VK_NN_vi_surface`; `create_surface()` con `vkCreateViSurfaceNN`
  sobre el `NWindow*` que le pasan; `swapchain_default_enabled()` verdadero salvo `VCSNX_NATIVE_PRESENT=0`;
  `surface_extent_can_change()` falso (la ventana queda en 1280x720; en el dock la consola la escala, como hoy).
- CMake compila este archivo en el Switch en lugar de `platform/generic/vulkan_platform_stub.cpp`.

### 2.2 Traspaso de la ventana
- `display_window_start()` (hilo principal) abre SDL y pasa el logo como hoy.
- Después, en el Switch con presentación nativa: destruye el renderer y la ventana de SDL, cierra el subsistema de
  video y llama `ge_gpu_backend_set_native_window(nwindowGetDefault())`. El backend ya está creado (main.cpp lo
  inicia antes de la ventana); esa función crea la superficie, el swapchain y la pasada de presentación.
- Si el backend no queda dueño de la ventana (`ge_gpu_backend_owns_window()` falso), la ventana vuelve a abrir SDL
  y todo sigue como hoy. La sonda C mostró que SDL la recupera.
- Sin SDL de video, la salida (HOME y cerrar) se detecta con `appletMainLoop()` en `display_window_pump_events()`.

### 2.3 Los frames del juego
- La presentación va dentro del trabajo del propio frame (`record_and_submit_frame`): antes de grabar, se adquiere
  una imagen del swapchain con un semáforo del slot del frame; al final, una pasada dibuja la imagen final en la del
  swapchain con el encuadre y el recorte (2.5); el envío espera ese semáforo en la etapa de salida de color y señala
  otro de la imagen; justo después del envío, `vkQueuePresentKHR`. La CPU no espera a la GPU para presentar, y el
  frame se ve en cuanto la GPU lo termina (con el solapamiento, la presentación aparte al recoger lo mostraría un
  frame después).
- Si no hay imagen libre al instante (adquirir con espera 0 falla), ese frame no se presenta y la pantalla mantiene
  el anterior.
- Sin la copia completa del frame a la CPU: solo queda la copia pequeña de los reflejos de los carros
  (`record_reflection_source`). `ge_gpu_backend_game_frame_rgba()` queda vacío en este modo; el volcado de
  diagnóstico `PSPRECOMP_GE_GPU_DUMP_*` no funciona con la presentación nativa (se apaga con
  `VCSNX_NATIVE_PRESENT=0`).
- `vcs_profile.cpp`: mientras el backend es dueño de la ventana, un vblank sin frame nuevo mantiene el último en
  pantalla durante el mismo margen de hoy (4 vblanks) en vez de presentar el framebuffer del PSP.

### 2.4 Lo que no dibuja la GPU
- Los videos (también los HD), las pantallas que el juego dibuja en RAM y la pantalla de carga de VCSNX van por
  `ge_gpu_backend_present_rgba()`, que ya existe: el hilo principal sigue armando los píxeles como hoy y los
  presenta por Vulkan en lugar de SDL.
- La pantalla de carga de VCSNX (arte más barra) se compone en la CPU en un búfer RGBA a 20 frames/s (la barra
  blanca y rosa con las mismas proporciones que hoy dibuja SDL).
- Mientras la pantalla de carga está arriba, el backend no presenta los frames del juego
  (`ge_gpu_backend_set_present_paused(bool)`), como hoy la ventana dibuja la carga en vez de ellos.

### 2.5 Encuadre y recorte de los menús
- `present.frag` lee un desplazamiento y una escala de UV por push constants; (0,0,1,1) es la imagen entera, como
  hoy. El recorte de los menús (`vcsnx::menu_source`) se pasa al backend con `ge_gpu_backend_set_present_source()`
  cada vez que la ventana lo calcula.
- El encuadre usa el cálculo actual del backend (`calculate_presentation_rectangle`); con 1280x720 de frame y de
  ventana, la imagen llena la pantalla como hoy.

### 2.6 Diagnóstico
- `[gpu-phases]`: la fase `copy` pasa a ser la copia de los reflejos más la pasada de presentación.
- `[swapchain]` en el log al crear la superficie y el swapchain, y si se vuelve a SDL.

## 3. Unidades nuevas y su prueba

- `platform/switch/loading_frame.{hpp,cpp}`: compone el arte de la pantalla de carga y la barra en un búfer RGBA
  (prueba: tamaños, posición y color de la barra, barra que va y viene sin fracción).
- `platform/switch/present_source.{hpp,cpp}`: rectángulo de recorte en píxeles a desplazamiento y escala de UV
  (prueba: imagen entera, recorte del menú).
- `platform/switch/native_present.{hpp,cpp}`: decisiones puras (si usar la presentación nativa según la variable;
  si un vblank sin frame nuevo mantiene la imagen) con pruebas.
- El resto (superficie, traspaso, pasada en el frame) se prueba en el Switch: juego, menús, carga, videos, dock y
  portátil, salir con HOME; `[gpu-phases]` y fps contra la sesión J.

## 4. Errores y vuelta atrás

- Cualquier fallo al crear la superficie, el swapchain o la pasada deja el camino actual (SDL) con un `[swapchain]`
  en el log.
- `VK_ERROR_OUT_OF_DATE_KHR` o `VK_SUBOPTIMAL_KHR` al presentar: el backend recrea el swapchain (ya lo hace en la ruta existente).
- `VCSNX_NATIVE_PRESENT=0` en `vcsnx_env.txt` vuelve al camino actual sin otra build.

## 5. Fuera de alcance

- El Mac sigue con su camino actual.
- El posprocesado no cambia en esta etapa.
- Resolución del swapchain distinta de 1280x720 en el dock.
