# Presentar por Vulkan en el Switch — plan de implementación

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** en el Switch, los frames del juego van de la GPU a la pantalla por un swapchain Vulkan, sin la copia del frame
a la CPU ni la pasada OpenGL de SDL, con la misma imagen.

**Architecture:** una capa `vcs::vkplat` para el Switch (`VK_NN_vi_surface`) deja que el backend cree su swapchain
sobre la ventana que SDL suelta tras el logo. Cada frame del juego adquiere una imagen del swapchain, dibuja en ella su
imagen final en la misma grabación y se presenta justo después del envío. Los videos, la pantalla de carga y los frames
en RAM pasan por `ge_gpu_backend_present_rgba()` desde el hilo principal.

**Tech Stack:** C++20, Vulkan 1.1 (mesa-switch NVK, `VK_NN_vi_surface`, `VK_KHR_swapchain`), libnx, SDL2 (solo el
logo y la vuelta atrás), CMake, pruebas `tests/platform` con `vcsnx_test`.

**Spec:** `docs/superpowers/specs/2026-10-15-native-present-design.md`

## Global Constraints

- Rama `perf/60fps`. Commits Conventional Commits que terminan con `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- Antes de cada commit: `ctest` (build/mac) y `pytest tools` en verde, y `git diff` sin IPs de la LAN, rutas locales ni secretos.
- Cada cambio en `vendor/` lleva su fila en `UPSTREAM.md` (español, como las anteriores).
- Nada del juego en el repo (código generado, texturas, logs, .nro).
- La imagen no cambia: mismo frame final, mismo encuadre (`AspectRatio=Stretch` llena la pantalla), mismo recorte de menús.
- El Mac no cambia de camino.
- `VCSNX_NATIVE_PRESENT=0` en `vcsnx_env.txt` vuelve al camino actual sin otra build.
- Cambios del backend bajo `#if defined(VCSNX)`.

## Review Focus

1. Dock y portátil mientras Vulkan presenta: la ventana queda en 1280x720 y la consola escala; la imagen llena la
   pantalla en ambos (prueba en el Switch, tarea 9).
2. Menú de pausa y de inicio: el recorte 480x272 debe verse igual que hoy (prueba `uv_rect` en tarea 1 y en el Switch).
3. Videos y pantallas en RAM: tras los últimos frames de la GPU, el margen de 4 vblanks y luego el video; un frame de
   la GPU viejo no debe tapar el video (prueba `gpu_frame_shown` en tarea 2).
4. Menú HOME y volver: `VK_ERROR_OUT_OF_DATE_KHR` o `VK_SUBOPTIMAL_KHR` recrean el swapchain sin colgarse (Switch).
5. Entrar y salir de la pantalla de carga de VCSNX: sin destello de un frame viejo del juego (pausa de presentaciones,
   prueba de la barra en tarea 3 y en el Switch).

---

### Task 1: rectángulo de recorte a UV

**Files:**
- Create: `platform/switch/present_source.hpp`
- Test: `tests/platform/test_present_source.cpp`
- Modify: `cmake/vcsnx_tests.cmake`

**Interfaces:**
- Produces: `struct vcsnx::UvRect { float u, v, scale_u, scale_v; }` y
  `[[nodiscard]] constexpr vcsnx::UvRect vcsnx::uv_rect(const vcsnx::Rect &part, std::uint32_t frame_w, std::uint32_t frame_h) noexcept`
  (`Rect` de `present_math.hpp`; rectángulo vacío o frame vacío → `{0, 0, 1, 1}`).

- [ ] **Step 1: la prueba**

```cpp
// The part of the GPU frame the screen shows, as the present pass's UV offset and scale (platform/switch/present_source.hpp).
#include "present_source.hpp"
#include "test_support.hpp"

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"the whole frame when no part is chosen", [] {
             const vcsnx::UvRect whole = vcsnx::uv_rect({}, 1280u, 720u);
             require(whole.u == 0.0f && whole.v == 0.0f && whole.scale_u == 1.0f && whole.scale_v == 1.0f, "whole");
         }},
        {"the menu's 480 x 272 part of a 512 x 320 logical frame", [] {
             // present_math.hpp menu_source: 1280 x 720 -> 1200 x 612 at the top left.
             const vcsnx::Rect part = vcsnx::menu_source(1280u, 720u, 512.0f, 320.0f);
             const vcsnx::UvRect uv = vcsnx::uv_rect(part, 1280u, 720u);
             require(uv.u == 0.0f && uv.v == 0.0f, "top left");
             require(uv.scale_u == 1200.0f / 1280.0f && uv.scale_v == 612.0f / 720.0f, "its share of the frame");
         }},
        {"a frame of no size shows everything", [] {
             const vcsnx::UvRect uv = vcsnx::uv_rect({0, 0, 10, 10}, 0u, 0u);
             require(uv.scale_u == 1.0f && uv.scale_v == 1.0f, "whole");
         }},
    });
}
```

Añadir a `cmake/vcsnx_tests.cmake`: `vcsnx_add_test(test_present_source tests/platform/test_present_source.cpp)`.

- [ ] **Step 2: verla fallar**

Run: `cmake --build build/mac --target test_present_source`
Expected: error de compilación, `present_source.hpp` no existe.

- [ ] **Step 3: la implementación**

```cpp
#pragma once
// The part of the GPU frame the screen shows (spec 2026-10-15 §2.5), as the UV offset and scale present.frag reads:
// the whole frame, or the pause and start menus' part (present_math.hpp menu_source).
#include "present_math.hpp"

#include <cstdint>

namespace vcsnx {

struct UvRect {
    float u{0.0f}, v{0.0f}, scale_u{1.0f}, scale_v{1.0f};
};

[[nodiscard]] constexpr UvRect uv_rect(const Rect &part, std::uint32_t frame_w, std::uint32_t frame_h) noexcept {
    if (part.w <= 0 || part.h <= 0 || frame_w == 0u || frame_h == 0u) return {};
    const float w = static_cast<float>(frame_w);
    const float h = static_cast<float>(frame_h);
    return {static_cast<float>(part.x) / w, static_cast<float>(part.y) / h, static_cast<float>(part.w) / w,
            static_cast<float>(part.h) / h};
}

} // namespace vcsnx
```

- [ ] **Step 4: verla pasar**

Run: `cmake --build build/mac --target test_present_source && ./build/mac/bin/test_present_source`
Expected: 3 `ok`.

- [ ] **Step 5: commit**

```bash
git add platform/switch/present_source.hpp tests/platform/test_present_source.cpp cmake/vcsnx_tests.cmake
git commit -m "feat(platform): the shown part of the GPU frame as UV offset and scale"
```

### Task 2: decisiones de la presentación nativa

**Files:**
- Create: `platform/switch/native_present.hpp`
- Test: `tests/platform/test_native_present.cpp`
- Modify: `cmake/vcsnx_tests.cmake`

**Interfaces:**
- Produces: `[[nodiscard]] bool vcsnx::native_present_wanted(const char *setting) noexcept` (nulo, vacío o cualquier
  cosa salvo `"0"` → verdadero) y `[[nodiscard]] constexpr bool vcsnx::gpu_frame_shown(bool owns_window, bool
  gpu_frame_ready, bool holding) noexcept` (`owns_window && (gpu_frame_ready || holding)`).

- [ ] **Step 1: la prueba**

```cpp
// Presenting through Vulkan on the Switch (platform/switch/native_present.hpp): on unless VCSNX_NATIVE_PRESENT=0, and a
// vblank keeps the GPU's last frame on screen while the backend owns the window and a frame is new or held.
#include "native_present.hpp"
#include "test_support.hpp"

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"on unless the setting is 0", [] {
             require(vcsnx::native_present_wanted(nullptr), "unset");
             require(vcsnx::native_present_wanted(""), "empty");
             require(vcsnx::native_present_wanted("1"), "1");
             require(!vcsnx::native_present_wanted("0"), "0 turns it off");
         }},
        {"the GPU frame stays on screen while new or held and the backend owns the window", [] {
             require(vcsnx::gpu_frame_shown(true, true, false), "a new frame");
             require(vcsnx::gpu_frame_shown(true, false, true), "held: the vblank after it");
             // Review focus 3: after the hold the window shows the guest's frames (videos), not an old GPU one.
             require(!vcsnx::gpu_frame_shown(true, false, false), "nothing new and the hold is over: the video");
             require(!vcsnx::gpu_frame_shown(false, true, true), "SDL owns the window: the readback path decides");
         }},
    });
}
```

Añadir: `vcsnx_add_test(test_native_present tests/platform/test_native_present.cpp)`.

- [ ] **Step 2: verla fallar** — `cmake --build build/mac --target test_native_present` → no existe `native_present.hpp`.

- [ ] **Step 3: la implementación**

```cpp
#pragma once
// Presenting through Vulkan on the Switch (spec 2026-10-15): the GPU's frames go straight to the screen instead of a
// copy to the CPU and SDL's OpenGL pass (~4 ms of GPU per heavy frame, sessions H-K).
#include <cstring>

namespace vcsnx {

// VCSNX_NATIVE_PRESENT: anything but "0" keeps it on.
[[nodiscard]] inline bool native_present_wanted(const char *setting) noexcept {
    return setting == nullptr || std::strcmp(setting, "0") != 0;
}

// Whether this vblank's screen is the GPU's frame: the backend owns the window and a frame is new or still held
// (platform/switch/gpu_frame_hold.hpp). Otherwise the guest's own frame (videos, screens drawn in RAM) is shown.
[[nodiscard]] constexpr bool gpu_frame_shown(bool owns_window, bool gpu_frame_ready, bool holding) noexcept {
    return owns_window && (gpu_frame_ready || holding);
}

} // namespace vcsnx
```

- [ ] **Step 4: verla pasar** — `./build/mac/bin/test_native_present` → 2 `ok`.

- [ ] **Step 5: commit** — `feat(platform): when the Switch presents through Vulkan and keeps the GPU frame on screen`.

### Task 3: la pantalla de carga en un búfer RGBA

**Files:**
- Create: `platform/switch/loading_frame.hpp`, `platform/switch/loading_frame.cpp`
- Test: `tests/platform/test_loading_frame.cpp`
- Modify: `cmake/vcsnx_tests.cmake`, `cmake/vcsnx_game.cmake` (fuente nueva junto a `loading_screen.cpp`),
  `platform/switch/display_window_sdl.cpp` (SDL usa `loading_bar()`)

**Interfaces:**
- Consumes: `vcsnx::HdImage` (`hd_preload.hpp`).
- Produces:
  - `struct vcsnx::LoadingBar { int x, y, w, h, fill_x, fill_w; }`
  - `[[nodiscard]] vcsnx::LoadingBar vcsnx::loading_bar(int box_w, int box_h, float fraction, long long now_ms) noexcept`
    (las cuentas de hoy de `present_loading_screen`: x = 5.1%, w = 23.8%, y = 88.2%, h = max(6, 4.4%); con fracción
    ≥ 0 el relleno es esa fracción; con fracción < 0 un tramo de un cuarto va y viene en 1600 ms).
  - `void vcsnx::compose_loading_frame(const vcsnx::HdImage *art, float fraction, long long now_ms, std::vector<std::uint8_t> &rgba, std::uint32_t &width, std::uint32_t &height)`
    (el arte con la barra encima en su propio tamaño; sin arte, 480x272 negro con la barra; pista blanca con alfa
    235 sobre el arte, relleno rosa 255,130,230 opaco).

- [ ] **Step 1: la prueba**

```cpp
// VCSNX's loading screen as one RGBA picture (platform/switch/loading_frame.hpp): the artwork and the bar the game
// draws at its bottom left, for presenting through Vulkan; SDL draws the same bar from loading_bar().
#include "loading_frame.hpp"
#include "test_support.hpp"

#include <vector>

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"the bar where the game draws its own", [] {
             const vcsnx::LoadingBar bar = vcsnx::loading_bar(1000, 1000, 0.5f, 0);
             require(bar.x == 51 && bar.w == 238 && bar.y == 882 && bar.h == 44, "track");
             require(bar.fill_x == 51 && bar.fill_w == 119, "half filled");
         }},
        {"with no wait to follow a quarter goes back and forth", [] {
             const vcsnx::LoadingBar start = vcsnx::loading_bar(1000, 1000, -1.0f, 0);
             const vcsnx::LoadingBar middle = vcsnx::loading_bar(1000, 1000, -1.0f, 1600);
             require(start.fill_w == 59 && start.fill_x == 51, "a quarter at the left");
             require(middle.fill_x == 51 + (238 - 59), "at the right after 1600 ms");
         }},
        {"the bar is at least 6 pixels tall", [] {
             require(vcsnx::loading_bar(480, 100, 0.0f, 0).h == 6, "small boxes");
         }},
        {"the artwork with the bar over it, at the artwork's size", [] {
             vcsnx::HdImage art;
             art.width = 100u;
             art.height = 100u;
             art.rgba.assign(100u * 100u * 4u, 0u);  // black
             std::vector<std::uint8_t> out;
             std::uint32_t w = 0, h = 0;
             vcsnx::compose_loading_frame(&art, 1.0f, 0, out, w, h);
             require(w == 100u && h == 100u && out.size() == 100u * 100u * 4u, "same size");
             const auto at = [&](int x, int y) { return &out[(static_cast<std::size_t>(y) * 100u + x) * 4u]; };
             require(at(0, 0)[0] == 0u && at(0, 0)[3] == 255u, "the artwork outside the bar");
             require(at(10, 90)[0] == 255u && at(10, 90)[1] == 130u && at(10, 90)[2] == 230u, "the pink fill");
         }},
        {"no artwork: a black PSP-sized picture with the bar", [] {
             std::vector<std::uint8_t> out;
             std::uint32_t w = 0, h = 0;
             vcsnx::compose_loading_frame(nullptr, -1.0f, 0, out, w, h);
             require(w == 480u && h == 272u && out.size() == 480u * 272u * 4u, "480 x 272");
         }},
    });
}
```

Añadir: `vcsnx_add_test(test_loading_frame tests/platform/test_loading_frame.cpp platform/switch/loading_frame.cpp)`.

- [ ] **Step 2: verla fallar** — compilar `test_loading_frame` → falta `loading_frame.hpp`.

- [ ] **Step 3: la implementación**

`platform/switch/loading_frame.hpp`:

```cpp
#pragma once
// VCSNX's loading screen as one RGBA picture (spec 2026-10-15 §2.4): the artwork and the bar the game draws at its
// bottom left, for presenting through Vulkan (ge_gpu_backend_present_rgba). SDL draws the same bar from loading_bar().
#include "hd_preload.hpp"

#include <cstdint>
#include <vector>

namespace vcsnx {

struct LoadingBar {
    int x{}, y{}, w{}, h{};
    int fill_x{}, fill_w{};
};

// The track and its fill in a box_w x box_h picture. fraction >= 0: that much filled; below 0 (no wait to follow) a
// quarter of the track goes back and forth every 1600 ms so it never looks stuck.
[[nodiscard]] LoadingBar loading_bar(int box_w, int box_h, float fraction, long long now_ms) noexcept;

// The artwork (or, without one, 480 x 272 black) with the bar over it: a white track at alpha 235 and an opaque pink
// fill (the author's screenshot, 2026-10-14), at the artwork's own size.
void compose_loading_frame(const HdImage *art, float fraction, long long now_ms, std::vector<std::uint8_t> &rgba,
                           std::uint32_t &width, std::uint32_t &height);

} // namespace vcsnx
```

`platform/switch/loading_frame.cpp`:

```cpp
#include "loading_frame.hpp"

#include <algorithm>

namespace vcsnx {

LoadingBar loading_bar(int box_w, int box_h, float fraction, long long now_ms) noexcept {
    LoadingBar bar;
    bar.x = box_w * 51 / 1000;
    bar.w = box_w * 238 / 1000;
    bar.y = box_h * 882 / 1000;
    bar.h = std::max(6, box_h * 44 / 1000);
    bar.fill_x = bar.x;
    if (fraction >= 0.0f) {
        bar.fill_w = static_cast<int>(static_cast<float>(bar.w) * std::min(fraction, 1.0f));
    } else {
        constexpr long long kSweepMs = 1600;
        const float phase = static_cast<float>(now_ms % (2 * kSweepMs)) / static_cast<float>(kSweepMs);
        const float at = phase <= 1.0f ? phase : 2.0f - phase;
        bar.fill_w = bar.w / 4;
        bar.fill_x = bar.x + static_cast<int>(at * static_cast<float>(bar.w - bar.fill_w));
    }
    return bar;
}

void compose_loading_frame(const HdImage *art, float fraction, long long now_ms, std::vector<std::uint8_t> &rgba,
                           std::uint32_t &width, std::uint32_t &height) {
    const bool has_art = art != nullptr && art->width > 0u && art->height > 0u &&
                         art->rgba.size() >= static_cast<std::size_t>(art->width) * art->height * 4u;
    width = has_art ? art->width : 480u;
    height = has_art ? art->height : 272u;
    const std::size_t bytes = static_cast<std::size_t>(width) * height * 4u;
    if (has_art) {
        rgba.assign(art->rgba.begin(), art->rgba.begin() + static_cast<std::ptrdiff_t>(bytes));
    } else {
        rgba.assign(bytes, 0u);
        for (std::size_t i = 3; i < bytes; i += 4) rgba[i] = 255u;
    }
    const LoadingBar bar = loading_bar(static_cast<int>(width), static_cast<int>(height), fraction, now_ms);
    const auto fill = [&](int x0, int w, const auto &paint) {
        for (int y = std::max(0, bar.y); y < std::min(static_cast<int>(height), bar.y + bar.h); ++y)
            for (int x = std::max(0, x0); x < std::min(static_cast<int>(width), x0 + w); ++x)
                paint(&rgba[(static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)) * 4u]);
    };
    fill(bar.x, bar.w, [](std::uint8_t *p) {
        for (int c = 0; c < 3; ++c) p[c] = static_cast<std::uint8_t>((p[c] * 20 + 255 * 235) / 255);
        p[3] = 255u;
    });
    fill(bar.fill_x, bar.fill_w, [](std::uint8_t *p) {
        p[0] = 255u;
        p[1] = 130u;
        p[2] = 230u;
        p[3] = 255u;
    });
}

} // namespace vcsnx
```

Añadir `"${VCSNX_PLATFORM_DIR}/loading_frame.cpp"` a la lista de `cmake/vcsnx_game.cmake`. En
`display_window_sdl.cpp`, `present_loading_screen` calcula `track` y `fill` con `vcsnx::loading_bar(box.w, box.h,
vcsnx::loading_screen().fraction(now), now)` desplazando por `box.x`/`box.y` (mismas cuentas, ahora en un lugar).

- [ ] **Step 4: verla pasar** — `./build/mac/bin/test_loading_frame` → 5 `ok`; `ctest` completo en verde.

- [ ] **Step 5: commit** — `feat(platform): VCSNX's loading screen as one RGBA picture`.

### Task 4: la pasada de presentación con recorte, y las llamadas nuevas del backend

**Files:**
- Modify: `vendor/vcs-recomp/profiles/vcs/host/shaders/present.frag`
- Modify: `vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend.hpp` (declaraciones `VCSNX`)
- Modify: `vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp` (`create_present_swapchain`: rango de push
  constants, sin apagar el bloom con `VCSNX`; los dos `vkCmdDraw` de presentación existentes empujan la UV; las dos
  funciones nuevas)
- Modify: `platform/switch/ge_gpu_backend_null.cpp`, `tests/` fake backend si declara la interfaz (buscar
  `ge_gpu_backend_present_rgba` en `tests/`)
- Modify: `UPSTREAM.md`

**Interfaces:**
- Consumes: `vcsnx::UvRect` (tarea 1).
- Produces:
  - `void ge_gpu_backend_set_present_source(vcsnx::UvRect source) noexcept;` (lo que se ve del frame en la próxima
    presentación; `{0,0,1,1}` = todo)
  - `void ge_gpu_backend_set_present_paused(bool paused) noexcept;` (mientras es verdadero, los frames del juego no
    se presentan)
  - en el backend: `struct PresentPush { float u, v, scale_u, scale_v; }` y `PresentPush present_push() noexcept`

- [ ] **Step 1: `present.frag`**

```glsl
#version 450

// Plain passthrough blit: samples the already-finished game frame
// (s.color_image, internal resolution) and writes it into the swapchain
// image (real display drawable resolution), letting the sampler's own
// filtering do the upscale -- linear or nearest chosen by which sampler the
// present descriptor set was built with (see UpscaleFilter in the .ini).
// VCSNX: the part of the frame shown (offset and scale in UV); (0, 0, 1, 1) is all of it, as before.
layout(push_constant) uniform PresentPush {
    vec2 uv_offset;
    vec2 uv_scale;
} pc;

layout(set = 0, binding = 0) uniform sampler2D scene_color;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
    out_color = vec4(texture(scene_color, pc.uv_offset + v_uv * pc.uv_scale).rgb, 1.0);
}
```

- [ ] **Step 2: rango de push constants y el bloom**

En `create_present_swapchain`, antes de `vkCreatePipelineLayout`:

```cpp
    const VkPushConstantRange present_push_range{VK_SHADER_STAGE_FRAGMENT_BIT, 0u, sizeof(float) * 4u};
    present_pipeline_layout_info.pushConstantRangeCount = 1u;
    present_pipeline_layout_info.pPushConstantRanges = &present_push_range;
```

y envolver el bloque que apaga el bloom en `#if !defined(VCSNX)` (en VCSNX el bloom se suma en la GPU,
`bloom_add_render_pass`, y no depende de la lectura).

- [ ] **Step 3: estado y llamadas nuevas** (junto a `present_phases_enabled()`, bloque global `VCSNX`)

```cpp
// VCSNX: what the next presentation shows of the frame (present_source.hpp) and whether game frames are paused (the
// loading screen is up). Written by the main thread, read when a frame is recorded.
std::mutex &present_source_mutex() noexcept {
    static std::mutex mutex;
    return mutex;
}
vcsnx::UvRect &present_source_state() noexcept {
    static vcsnx::UvRect source;
    return source;
}
std::atomic<bool> &present_paused_state() noexcept {
    static std::atomic<bool> paused{false};
    return paused;
}
struct PresentPush {
    float u, v, scale_u, scale_v;
};
PresentPush present_push() noexcept {
    std::lock_guard lock(present_source_mutex());
    const vcsnx::UvRect &s = present_source_state();
    return {s.u, s.v, s.scale_u, s.scale_v};
}
```

y, públicas:

```cpp
void ge_gpu_backend_set_present_source(vcsnx::UvRect source) noexcept {
    std::lock_guard lock(present_source_mutex());
    present_source_state() = source;
}
void ge_gpu_backend_set_present_paused(bool paused) noexcept {
    present_paused_state().store(paused, std::memory_order_release);
}
```

Declararlas en `ge_gpu_backend.hpp` bajo `#if defined(VCSNX)` con `#include "present_source.hpp"`, y en
`ge_gpu_backend_null.cpp` como funciones vacías.

- [ ] **Step 4: empujar la UV en las presentaciones existentes**

Antes de cada `vkCmdDraw(..., 3u, 1u, 0u, 0u)` de la pasada de presentación (la del frame al recoger y la de
`present_software_frame`):

```cpp
#if defined(VCSNX)
        const PresentPush push = present_push();  // software frames use PresentPush{0, 0, 1, 1}
        vkCmdPushConstants(cmd, s.present_pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0u, sizeof(push), &push);
#endif
```

(en `present_software_frame` con `const PresentPush push{0.0f, 0.0f, 1.0f, 1.0f};`, porque esos frames se ven
enteros).

- [ ] **Step 5: compilar y probar** — `cmake --build build/mac` sin errores; `ctest` en verde; banco del Mac 45 s con
  `INI=<ini de la sesión H>`: sin errores de validación y `[gpu-phases]` igual que antes (el Mac no usa este camino).

- [ ] **Step 6: commit** — fila en `UPSTREAM.md`; `feat(vendor): the present pass shows a part of the frame and can pause`.

### Task 5: la superficie Vulkan del Switch

**Files:**
- Create: `platform/switch/vulkan_platform_switch.cpp`
- Modify: `cmake/vcsnx_vulkan.cmake` (en el Switch, este archivo en lugar de `platform/generic/vulkan_platform_stub.cpp`)

**Interfaces:**
- Consumes: `vcsnx::native_present_wanted` (tarea 2).
- Produces: `vcs::vkplat` para el Switch: `platform_name()` = `"switch"`, `surface_instance_extensions()` =
  `{VK_KHR_SURFACE_EXTENSION_NAME, VK_NN_VI_SURFACE_EXTENSION_NAME}`, `create_surface(instance, NWindow*, surface)`,
  `swapchain_default_enabled()` = `native_present_wanted(getenv("VCSNX_NATIVE_PRESENT"))`,
  `surface_extent_can_change()` = falso.

- [ ] **Step 1: el archivo**

```cpp
// The Switch's surface for the Vulkan backend (spec 2026-10-15 §2.1): VK_NN_vi_surface on the window SDL let go of
// (nwindowGetDefault()). Probe C (tools/vkpresent, 2026-10-15): 1280x720, 3 images, FIFO at 60 frames/s.
#define VK_USE_PLATFORM_VI_NN
#include "vulkan_platform.hpp"

#include "native_present.hpp"

#include <vulkan/vulkan_vi.h>

#include <cstdlib>

namespace vcs::vkplat {

const char *platform_name() noexcept { return "switch"; }

std::vector<const char *> surface_instance_extensions() {
    return {VK_KHR_SURFACE_EXTENSION_NAME, VK_NN_VI_SURFACE_EXTENSION_NAME};
}

VkResult create_surface(VkInstance instance, void *native_window, VkSurfaceKHR &surface) {
    const auto create =
        reinterpret_cast<PFN_vkCreateViSurfaceNN>(vkGetInstanceProcAddr(instance, "vkCreateViSurfaceNN"));
    if (create == nullptr) return VK_ERROR_EXTENSION_NOT_PRESENT;
    VkViSurfaceCreateInfoNN info{VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN};
    info.window = native_window;
    return create(instance, &info, nullptr, &surface);
}

bool swapchain_default_enabled() noexcept { return vcsnx::native_present_wanted(std::getenv("VCSNX_NATIVE_PRESENT")); }

// The window stays 1280x720; docked, the console scales it, as it does SDL's.
bool surface_extent_can_change() noexcept { return false; }

} // namespace vcs::vkplat
```

- [ ] **Step 2: CMake** — en `cmake/vcsnx_vulkan.cmake`, `VCSNX_GPU_BACKEND_SOURCES` usa
  `"${VCSNX_PLATFORM_DIR}/vulkan_platform_switch.cpp"` si `VCSNX_TARGET_SWITCH`, y el stub genérico si no.

- [ ] **Step 3: comprobar las extensiones de instancia** — buscar dónde el backend añade
  `vkplat::surface_instance_extensions()` al crear la instancia (`grep -n surface_instance_extensions`) y confirmar
  que también pide `VK_KHR_swapchain` como extensión de dispositivo (línea "VK_KHR_swapchain is a DEVICE extension").

- [ ] **Step 4: compilar** — `cmake --build build/switch` sin errores (con `DEVKITPRO`); `cmake --build build/mac`.

- [ ] **Step 5: commit** — `feat(platform): the Switch's Vulkan surface (VK_NN_vi_surface)`.

### Task 6: el frame del juego se presenta en su propia grabación

**Files:**
- Modify: `vendor/vcs-recomp/profiles/vcs/host/ge_gpu_backend_vulkan.cpp`
- Modify: `UPSTREAM.md`

**Interfaces:**
- Consumes: `PresentPush present_push()`, `present_paused_state()` (tarea 4); `FrameSlot`, `swap_frame_slot`,
  `record_and_submit_frame`, `collect_in_flight_frame` (existentes).
- Produces: en `VulkanGeState`: `VkSemaphore present_acquired` y `bool pending_presented` (también en `FrameSlot` y en
  `swap_frame_slot`), `std::vector<VkSemaphore> present_frame_done` (una por imagen del swapchain);
  `ge_gpu_backend_owns_window()` sin cambios.

- [ ] **Step 1: semáforos**
  - `present_frame_done`: crearlos en `create_swapchain_targets` (uno por imagen) y destruirlos en
    `destroy_swapchain_targets`.
  - `present_acquired` del slot actual y del aparcado: crearlos al final de `ge_gpu_backend_set_native_window`
    cuando `create_present_swapchain` tuvo éxito; recrearlos en `recreate_present_swapchain` junto a los otros
    (tras `vkDeviceWaitIdle`); destruirlos en `destroy_backend`.

- [ ] **Step 2: adquirir y dibujar** — funciones nuevas antes de `record_and_submit_frame`:

```cpp
#if defined(VCSNX)
// VCSNX: whether this frame is presented in its own recording (spec 2026-10-15 §2.3).
static bool presents_in_frame(const VulkanGeState &s) noexcept {
    return s.swapchain_migration_enabled && s.swapchain != VK_NULL_HANDLE && s.present_acquired != VK_NULL_HANDLE &&
           !present_paused_state().load(std::memory_order_acquire);
}
// An image of the swapchain without waiting, or UINT32_MAX (none free, or the swapchain needs rebuilding): the screen
// keeps the previous frame.
static std::uint32_t acquire_present_image(VulkanGeState &s) noexcept {
    if (s.swapchain_needs_recreate && !recreate_present_swapchain(s)) return UINT32_MAX;
    std::uint32_t index = 0u;
    const VkResult acquired =
        vkAcquireNextImageKHR(s.device, s.swapchain, 0u, s.present_acquired, VK_NULL_HANDLE, &index);
    if (acquired == VK_ERROR_OUT_OF_DATE_KHR) s.swapchain_needs_recreate = true;
    if (acquired == VK_SUBOPTIMAL_KHR) s.swapchain_needs_recreate = true;
    return acquired == VK_SUCCESS || acquired == VK_SUBOPTIMAL_KHR ? index : UINT32_MAX;
}
// The final image (in TRANSFER_SRC after the reflection copy) drawn into swapchain image `image`, framed as the
// readback path did, then back to TRANSFER_SRC for the next frame.
static void record_present_pass(VulkanGeState &s, VkImage final_source, std::uint32_t image) noexcept {
    transition_image(s.command_buffer, final_source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    VkClearValue clear{};
    clear.color = VkClearColorValue{{0.0f, 0.0f, 0.0f, 1.0f}};
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = s.present_render_pass;
    begin.framebuffer = s.swapchain_framebuffers[image];
    begin.renderArea.extent = s.swapchain_extent;
    begin.clearValueCount = 1u;
    begin.pClearValues = &clear;
    vkCmdBeginRenderPass(s.command_buffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
    const DisplayConfiguration &display = vcs_configuration().display;
    const PresentationRectangle rect = calculate_presentation_rectangle(
        s.swapchain_extent.width, s.swapchain_extent.height, s.width, s.height, display.aspect_mode,
        display.integer_scale);
    VkViewport viewport{};
    viewport.x = static_cast<float>(rect.x);
    viewport.y = static_cast<float>(rect.y);
    viewport.width = static_cast<float>(std::max(1, rect.width));
    viewport.height = static_cast<float>(std::max(1, rect.height));
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(s.command_buffer, 0, 1, &viewport);
    const VkRect2D scissor{{0, 0}, s.swapchain_extent};
    vkCmdSetScissor(s.command_buffer, 0, 1, &scissor);
    vkCmdBindPipeline(s.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, s.present_pipeline);
    vkCmdBindDescriptorSets(s.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, s.present_pipeline_layout, 0, 1,
                            &s.present_descriptor_set, 0, nullptr);
    const PresentPush push = present_push();
    vkCmdPushConstants(s.command_buffer, s.present_pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0u, sizeof(push),
                       &push);
    vkCmdDraw(s.command_buffer, 3u, 1u, 0u, 0u);
    vkCmdEndRenderPass(s.command_buffer);
    transition_image(s.command_buffer, final_source, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
}
#endif
```

- [ ] **Step 3: en `record_and_submit_frame`**
  - Donde hoy se graba la copia de lectura (`vkCmdCopyImageToBuffer(... readback_target ...)` y
    `record_reflection_source`): con `owns = s.swapchain_migration_enabled && s.swapchain != VK_NULL_HANDLE`, no
    grabar la copia completa (`s.readback_recorded = -1`), sí `record_reflection_source(s, final_source)`; después,
    si `presents_in_frame(s)`, `present_image = acquire_present_image(s)` y, si no es `UINT32_MAX`,
    `record_present_pass(s, final_source, present_image)`.
  - El envío espera `s.present_acquired` en `VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT` y señala
    `s.present_frame_done[present_image]` (además del semáforo existente de `present_just_ran` si lo hay: arrays de
    dos).
  - Tras `vkQueueSubmit` con éxito: `vkQueuePresentKHR` esperando `s.present_frame_done[present_image]`;
    `VK_ERROR_OUT_OF_DATE_KHR` o `VK_SUBOPTIMAL_KHR` → `s.swapchain_needs_recreate = true`;
    `s.pending_presented = true`. Si el envío falla con una imagen adquirida: `s.swapchain_needs_recreate = true` (la
    recreación espera a la GPU y renueva los semáforos).

- [ ] **Step 4: en `collect_in_flight_frame`** — con `VCSNX`, la rama vieja que presenta al recoger
  (`if (s.swapchain_migration_enabled && s.swapchain != VK_NULL_HANDLE) { ... present_command_buffer ... }`) no
  corre; en su lugar, si el backend es dueño de la ventana: `collect_reflection_source(s)`, las fases de la GPU,
  `++s.report.game_frames`, `s.report.game_frame_vblank = s.pending_vblank`, `produced_frame = true`,
  `s.swapchain_presented_this_call = s.pending_presented`, `s.pending_presented = false`; sin tocar el anillo de
  lectura.

- [ ] **Step 5: compilar y probar** — Mac (`cmake --build build/mac`, `ctest`, banco 45 s: el Mac no cambia de
  camino) y Switch (`cmake --build build/switch`).

- [ ] **Step 6: commit** — fila en `UPSTREAM.md`; `perf(vendor): the Switch presents each frame in its own recording`.

### Task 7: mantener el frame de la GPU mientras el backend es dueño de la ventana

**Files:**
- Modify: `vendor/vcs-recomp/profiles/vcs/host/vcs_profile.cpp` (archivo con CRLF: editar conservando los finales de
  línea)
- Modify: `UPSTREAM.md`

**Interfaces:**
- Consumes: `vcsnx::gpu_frame_shown` (tarea 2), `ge_gpu_backend_owns_window()`.

- [ ] **Step 1: el cambio** — en el bloque de presentación tras `step_gpu_frame_hold(...)`:

```cpp
        bool presented_gpu_frame = false;
#if defined(VCSNX)
        // VCSNX: the backend presents its own frames (native present, spec 2026-10-15); a vblank without a new one
        // keeps it on screen while it is held, then the guest's own frame (videos) is shown.
        if (vcsnx::gpu_frame_shown(ge_gpu_backend_owns_window(), gpu_frame_ready, holding_gpu_frame)) {
            presented_gpu_frame = true;
        } else
#endif
        if (ge_gpu_backend_presents_directly()) {
```

con `#include "native_present.hpp"` en el bloque de includes `VCSNX` del archivo.

- [ ] **Step 2: compilar** — Mac y Switch; `ctest` en verde.

- [ ] **Step 3: commit** — fila en `UPSTREAM.md`; `fix(vendor): the GPU frame stays on screen while the backend owns the window`.

### Task 8: la ventana pasa a Vulkan tras el logo

**Files:**
- Modify: `platform/switch/display_window_sdl.cpp`

**Interfaces:**
- Consumes: `native_present_wanted`, `uv_rect`, `compose_loading_frame`, `ge_gpu_backend_set_native_window`,
  `ge_gpu_backend_owns_window`, `ge_gpu_backend_present_rgba`, `ge_gpu_backend_set_present_source`,
  `ge_gpu_backend_set_present_paused`.
- Produces: `WindowState::native` (verdadero mientras Vulkan presenta).

- [ ] **Step 1: separar la creación de la ventana SDL** — `create_window(state)` deja de llamar
  `vcsnx::pad_source_start()`; `display_window_start()` lo llama una vez después de crear la ventana.

- [ ] **Step 2: el traspaso** (solo `__SWITCH__`), al final de `display_window_start()` tras el logo:

```cpp
#if defined(__SWITCH__)
// Spec 2026-10-15 §2.2: SDL lets the window go and the Vulkan backend presents on it; if it cannot, SDL takes it back.
void hand_window_to_vulkan(WindowState &state) {
    if (state.renderer != nullptr) SDL_DestroyRenderer(state.renderer);
    if (state.window != nullptr) SDL_DestroyWindow(state.window);
    state.renderer = nullptr;
    state.window = nullptr;
    state.texture = nullptr;
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    ge_gpu_backend_set_native_window(nwindowGetDefault());
    if (ge_gpu_backend_owns_window()) {
        state.native = true;
        std::cerr << "[vcsnx-display] t=" << trace_ms() << "ms the GPU presents straight to the screen\n";
        return;
    }
    std::cerr << "[vcsnx-display] t=" << trace_ms() << "ms Vulkan could not take the window; SDL presents\n";
    (void)create_window(state);
}
#endif
```

  y en `display_window_start()`:
  `if (vcsnx::native_present_wanted(std::getenv("VCSNX_NATIVE_PRESENT"))) hand_window_to_vulkan(state);`

- [ ] **Step 3: el hilo principal con `state.native`** — en `display_window_pump_events()`:
  - sin `SDL_PollEvent` ni `SDL_SetWindowTitle`; `if (!appletMainLoop()) state.close_requested = true;`
  - carga: `ge_gpu_backend_set_present_paused(true)`; a 20 frames/s, `compose_loading_frame(image.get(),
    loading_screen().fraction(now), now, rgba, w, h)` y `ge_gpu_backend_present_rgba(rgba, w, h, false)`;
    `vcsnx::note_main_present(trace_ms())`.
  - fuera de la carga: `ge_gpu_backend_set_present_paused(false)`; el recorte:
    `ge_gpu_backend_set_present_source(menu ? vcsnx::uv_rect(vcsnx::menu_source(fw, fh, lw, lh), fw, fh) :
    vcsnx::UvRect{})` con `fw/fh` de `ge_gpu_backend_report().offscreen_width/height` y `lw/lh` de
    `hw_verify_frame_extent()`; los píxeles pendientes (videos, frames en RAM) por
    `ge_gpu_backend_present_rgba(..., true)`: RGB888 (`0x00RRGGBB`) pasado a bytes RGBA en un búfer del hilo, ABGR8888
    tal cual; `vcsnx::note_main_present(trace_ms())`.
  - `destroy_window` no toca SDL de video si `state.native`.

- [ ] **Step 4: compilar** — Switch y Mac (el Mac no compila este camino: todo bajo `__SWITCH__`); `ctest`.

- [ ] **Step 5: commit** — `feat(platform): the Switch window goes to Vulkan after the logo`.

### Task 9: build, consola y medición

**Files:**
- Modify: `local/notes/perf/notes_60fps.md`, `local/notes/perf/task_plan_60fps.md` (no versionados)

- [ ] **Step 1: verificar** — `ctest` (build/mac), `pytest tools`, `git diff main...HEAD` sin IPs ni rutas locales.
- [ ] **Step 2: build del Switch** — `cmake --build build/switch`; copia en `local/notes/perf/switch-builds/<sha>/`.
- [ ] **Step 3: subir** — `vcsnx.nro` por FTP (con "dbi listo") y verificar tamaño y contenido.
- [ ] **Step 4: sesión en la consola (el usuario)** — logo, menú inicial, video, cargar partida (pantalla de carga),
  conducir y explotar 5 min, menú de pausa (recorte), dock y portátil, HOME y volver, salir. Esperado en el log:
  `[vcsnx-display] ... the GPU presents straight to the screen`, `[gpu-phases]` con `copy` ≈ 0.3-0.5 ms, fps de la
  última sesión de `perf.log` mayores que los de la sesión J (41.4 vblank/s de mediana).
- [ ] **Step 5: notas** — resultados en `notes_60fps.md`; si algo falla, `VCSNX_NATIVE_PRESENT=0` y la causa.
