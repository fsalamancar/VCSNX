# Generador de código nuevo (etapa 3), plan 1: generador, comparación y medidas — plan de implementación

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** `vcsnx_codegen` saca desde el EBOOT del jugador el corpus publicado byte a byte (`--classic`) y una versión con
los registros del PSP en variables locales (`--fast`). Se comprueba en el Mac que hace lo mismo, y se mide en el Mac y
en la Switch.

**Architecture:** el generador del perfil de VCS del original (f6e7d41, MIT) se copia a `tools/vcsnx_codegen/` y se
parte en archivos. La emisión pasa a un IR de bloques y piezas (`unit_ir`). El texto clásico sale de él byte a byte.
El emisor rápido (`render_fast`) lee las mismas piezas y un análisis de registros vivos y sucios (`register_flow`) para
saber qué leer de `ctx` al entrar y qué escribir al salir. Una build del Mac con los dos códigos compara cada tanto un
despacho entero.

**Tech Stack:** C++20 (Apple clang en el Mac, GCC de devkitA64 para la Switch), CMake + Ninja, pruebas
`tests/codegen` y `tests/platform` con `tests/test_support.hpp`, herramientas Python de la stdlib con pruebas
`unittest` en `tools/tests`.

**Spec:** `docs/superpowers/specs/2026-10-15-fast-codegen-design.md`

**Alcance de este plan:** los pasos 1 a 4 del §6 del spec (modo clásico, emisor rápido y comparación, medida en el Mac,
build de prueba en la Switch). El paso 5 (kit con las opciones de producción, `.exe` con `mingw-w64`, Builder 0.4.0)
es el plan 2. Se escribe cuando el punto de control del paso 4 esté pasado y con sus medidas a la vista.

## Global Constraints

- Rama `perf/60fps`. Commits Conventional Commits que terminan con `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- Antes de cada commit:
  - `ctest --test-dir build/mac` en verde;
  - `for t in tools/tests/test_*.py; do python3 -I "$t" || exit 1; done` en verde;
  - `git diff --cached` sin IPs de la LAN, rutas locales ni secretos.
- Nada del juego en el repo ni en commits: código generado, mapas de líneas, EBOOT y logs van solo a `.cache/` (está en
  `.gitignore`) o a `local/`. Nunca hacer `git add` de `.cache/` ni de `generated*`.
- EBOOT de las pruebas: `<your PSP_DATA>/EBOOT.BIN` (sha256 `85c5e172…`).
- Corpus publicado de referencia: `.cache/upstream/profiles/vcs/generated` (`tools/fetch_upstream.sh`, f6e7d41).
- Base de carga `0x08804000`, unidades de 16384 bytes.
- El generador nuevo vive en `tools/vcsnx_codegen/`, copiado del original con su licencia MIT. Parte de
  `.cache/upstream/profiles/vcs/tools/vcs_codegen_main.cpp`, no de la copia de `vendor/`: la de `vendor/` traduce
  `break` como no-op y el corpus publicado no.
- Cada cambio en `vendor/` lleva su fila en `UPSTREAM.md` (en español, como las anteriores) y un comentario `VCSNX`.
- El emisor rápido es solo para AArch64 (Switch y Mac): quita la comprobación de infinito por cero porque `FMUL` ya da
  `0x7FC00000`.
- La VFPU y `fcr31` se quedan en `ctx` (spec §7).
- Subir a la consola solo cuando el usuario diga "dbi listo", y verificar tamaño y contenido de lo subido.
- Las herramientas Python se ejecutan con `python3 -I`.

## Review Focus

1. **Una llamada encadenada que vuelve después de un cambio de hilo del PSP** (`chain_context_invalidated_`): el llamante
   rápido tiene que volver sin escribir sus registros, porque `ctx` ya no es el suyo. La prueba "la llamada que no
   vuelve sale sin escribir nada" de la tarea 5 lo fija.
2. **Entrar por `invoke_chained_direct` con un id de entrada, o por un `jr` dentro de la misma unidad**: los dos pasan
   por el despachador, que lee los registros vivos de esa etiqueta, y el `jr` escribe antes los sucios. Lo fija la
   prueba "el despachador lee y el jr escribe" de la tarea 5.
3. **Dos ejecuciones con el mismo EBOOT**: la misma salida byte a byte. El análisis no puede depender del orden de
   contenedores sin orden. Lo fija el paso de determinismo de la tarea 5.
4. **Un parche que salta (`goto L_x`) o que lee registros**: el análisis tiene que seguir ese salto. Lo fija la prueba "un
   goto dentro de un parche cuenta como salto" de la tarea 4.
5. **Las unidades más grandes con GCC**: memoria de compilación por encima de los 2 GB por trabajo que supone el
   Builder (`JobPlanner`). Se mide en la tarea 5 y el valor pasa al plan 2.

---

## Mapa de archivos

| Archivo | Responsabilidad |
|---|---|
| `tools/vcsnx_codegen/LICENSE.upstream` | Licencia MIT del original |
| `tools/vcsnx_codegen/instruction_text.{hpp,cpp}` | `reg`, `cpp_escape`, `decode_as_upstream`, `emit_regular` (enteros y FPU), saltos y condiciones |
| `tools/vcsnx_codegen/instruction_text_vfpu.cpp` | `emit_regular`: VFPU, prefijos, conversiones y matrices |
| `tools/vcsnx_codegen/instruction_text_vfpu_math.cpp` | `emit_regular`: VFPU, operaciones vectoriales y cargas |
| `tools/vcsnx_codegen/lowering.{hpp,cpp}` | Las cuatro pasadas de texto del original |
| `tools/vcsnx_codegen/emit_unit.{hpp,cpp}` | `emit_function_source` del original (solo tarea 1; la tarea 2 lo borra) |
| `tools/vcsnx_codegen/unit_ir.{hpp,cpp}` | El IR: bloques y piezas de una unidad |
| `tools/vcsnx_codegen/render_classic.{hpp,cpp}` | Texto clásico del IR, byte a byte, y dueño de cada línea |
| `tools/vcsnx_codegen/patches.{hpp,cpp}` | Aplicar los parches del original al IR |
| `tools/vcsnx_codegen/upstream_patches.cpp` | Los parches (lo escribe `tools/extract_codegen_patches.py`) |
| `tools/vcsnx_codegen/register_flow.{hpp,cpp}` | Lecturas y escrituras de registros por pieza; vivos y sucios |
| `tools/vcsnx_codegen/render_fast.{hpp,cpp}` | Texto rápido: registros en locales y sincronización |
| `tools/vcsnx_codegen/auto_generate.{hpp,cpp}` | Unidades, cabecera, registro, informe, opciones |
| `tools/vcsnx_codegen/main.cpp` | Línea de comandos |
| `cmake/vcsnx_codegen.cmake` | `vcsnx_codegen_core` y `vcsnx_codegen` (Mac) |
| `cmake/vcsnx_compare.cmake` | `vcsnx_compare`: build del Mac con los dos códigos |
| `tests/codegen/test_unit_ir.cpp`, `test_patches.cpp`, `test_register_flow.cpp`, `test_render_fast.cpp` | Pruebas del generador |
| `platform/switch/codegen_compare.{hpp,cpp}` | Muestreo y primera diferencia (puros) |
| `platform/switch/codegen_compare_hook.cpp` | El gancho de comparación (solo `vcsnx_compare`) |
| `tests/platform/test_codegen_compare.cpp` | Pruebas del muestreo, la diferencia y copiar/restaurar la memoria |
| `tools/compare_codegen.py` | Clásico frente a publicado |
| `tools/extract_codegen_patches.py` | Parches del publicado a `upstream_patches.cpp` |
| `tools/ninja_unit_times.py` | Tiempos de compilación por unidad de dos `.ninja_log` |
| `tools/timeline_gaps.py` | Tiempo del código del juego por frame de las ventanas `[ge-tl]` |
| `tools/bench/route_newgame.pad` | Ruta del banco del Mac |
| `vendor/vcs-recomp/include/psprecomp/{runtime,guest_memory}.hpp`, `src/{runtime,guest_memory}.cpp`, `profiles/vcs/host/main.cpp` | Lo que necesita la comparación (tarea 6) |

En los pasos, `$U` es `.cache/upstream/profiles/vcs/tools/vcs_codegen_main.cpp` y `$EBOOT` es
`<your PSP_DATA>/EBOOT.BIN`.

---

### Task 1: el generador clásico en `tools/vcsnx_codegen`

**Files:**
- Create: `tools/compare_codegen.py`, `tools/tests/test_compare_codegen.py`
- Create: `tools/vcsnx_codegen/{LICENSE.upstream,instruction_text.hpp,instruction_text.cpp,instruction_text_vfpu.cpp,instruction_text_vfpu_math.cpp,lowering.hpp,lowering.cpp,emit_unit.hpp,emit_unit.cpp,auto_generate.hpp,auto_generate.cpp,main.cpp}`
- Create: `cmake/vcsnx_codegen.cmake`
- Modify: `cmake/vcsnx_host_tools.cmake` (incluir el nuevo archivo)

**Interfaces:**
- Produces:
  - `vcsnx::codegen::Mode { Classic, Fast }`, `Options { Mode mode; }`, `kLoadBase`, `kUnitSpanBytes`;
  - `int generate_auto(const std::filesystem::path &elf, const std::filesystem::path &out, const Options &)`;
  - `std::string reg(std::uint32_t)`, `std::string cpp_escape(const std::string &)`;
  - `psprecomp::DecodedInstruction decode_as_upstream(std::uint32_t word)`;
  - `std::string emit_regular(const psprecomp::DecodedInstruction &, std::uint32_t pc)`;
  - `bool is_branch/is_likely_branch/is_link_branch(psprecomp::OpcodeKind)`;
  - `std::string branch_condition(const psprecomp::DecodedInstruction &)`;
  - `std::string lower_unit_text(std::string)`;
  - Python: `compare_codegen(published: Path, classic: Path) -> TreeDiff`;
  - CMake: `vcsnx_codegen_core` (estática, con `tools/vcsnx_codegen` como include PUBLIC) y `vcsnx_codegen`.

- [ ] **Step 1: prueba de `compare_codegen.py`**

`tools/tests/test_compare_codegen.py`:

```python
"""Tests for tools/compare_codegen.py (stdlib unittest). Run: python3 -I tools/tests/test_compare_codegen.py"""
import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from compare_codegen import compare_codegen, main  # noqa: E402


def write(root: Path, name: str, data: str) -> None:
    path = root / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(data)


def report(rewritten: int, registry: bool, units: int = 234) -> str:
    return json.dumps({"translation_units": units, "rewritten_translation_units": rewritten,
                       "registry_rewritten": registry}, indent=2)


class CompareCodegenTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        base = Path(self._tmp.name)
        self.pub, self.gen = base / "pub", base / "gen"
        for root in (self.pub, self.gen):
            write(root, "generated_unit_0000.cpp", "unit\n")
        write(self.pub, "auto_codegen_report.json", report(1, False))

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def test_report_counters_of_the_run_are_left_out(self) -> None:
        write(self.gen, "auto_codegen_report.json", report(234, True))
        result = compare_codegen(self.pub, self.gen)
        self.assertTrue(result.matches)
        self.assertIn("auto_codegen_report.json", result.identical)

    def test_any_other_report_difference_counts(self) -> None:
        write(self.gen, "auto_codegen_report.json", report(234, True, units=233))
        self.assertEqual(compare_codegen(self.pub, self.gen).different, ("auto_codegen_report.json",))

    def test_a_unit_byte_difference_counts(self) -> None:
        write(self.gen, "auto_codegen_report.json", report(1, False))
        write(self.gen, "generated_unit_0000.cpp", "unit \n")
        self.assertEqual(compare_codegen(self.pub, self.gen).different, ("generated_unit_0000.cpp",))

    def test_line_maps_are_not_extra_files(self) -> None:
        write(self.gen, "auto_codegen_report.json", report(1, False))
        write(self.gen, "generated_unit_0000.lines", "-\n")
        self.assertTrue(compare_codegen(self.pub, self.gen).matches)

    def test_main_prints_counts_and_exit_status(self) -> None:
        write(self.gen, "auto_codegen_report.json", report(1, False))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            status = main([str(self.pub), str(self.gen)])
        self.assertEqual(status, 0)
        self.assertIn("identical=2 different=0 missing=0 extra=0", out.getvalue())


if __name__ == "__main__":
    unittest.main()
```

- [ ] **Step 2: que falle**

Run: `python3 -I tools/tests/test_compare_codegen.py`
Expected: `ModuleNotFoundError: No module named 'compare_codegen'`.

- [ ] **Step 3: `tools/compare_codegen.py`**

```python
"""Compare vcsnx_codegen's --classic output with PSPRecomp's published corpus (fps stage 3, stdlib only).

Usage: python3 -I tools/compare_codegen.py <published dir> <classic dir>
Every file must be byte-identical, except auto_codegen_report.json: its rewritten_translation_units and
registry_rewritten count what the output folder already held, so they are left out. Line maps
(generated_unit_XXXX.lines, from --line-map) in the classic folder are not extra files.
Exit status: 0 when they match, 1 when not, 2 when an argument is not a directory.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from compare_trees import TreeDiff, compare_trees  # noqa: E402

REPORT = "auto_codegen_report.json"
RUN_DEPENDENT = ("rewritten_translation_units", "registry_rewritten")


def _report_matches(reference: Path, candidate: Path) -> bool:
    try:
        ref = json.loads(reference.read_text())
        cand = json.loads(candidate.read_text())
    except (OSError, json.JSONDecodeError):
        return False
    for key in RUN_DEPENDENT:
        ref.pop(key, None)
        cand.pop(key, None)
    return ref == cand


def compare_codegen(published: Path, classic: Path) -> TreeDiff:
    """compare_trees(), with the report's run-dependent counters and the line maps left out."""
    result = compare_trees(published, classic)
    identical = list(result.identical)
    different: list[str] = []
    for name in result.different:
        if name == REPORT and _report_matches(published / name, classic / name):
            identical.append(name)
        else:
            different.append(name)
    extra = tuple(name for name in result.extra if not name.endswith(".lines"))
    return TreeDiff(identical=tuple(sorted(identical)), different=tuple(different),
                    missing=result.missing, extra=extra)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Compare vcsnx_codegen --classic output with the published corpus.")
    parser.add_argument("published", type=Path)
    parser.add_argument("classic", type=Path)
    args = parser.parse_args(argv)
    for directory in (args.published, args.classic):
        if not directory.is_dir():
            print(f"not a directory: {directory}", file=sys.stderr)
            return 2
    result = compare_codegen(args.published, args.classic)
    print(f"identical={len(result.identical)} different={len(result.different)} "
          f"missing={len(result.missing)} extra={len(result.extra)}")
    for label, names in (("different", result.different), ("missing", result.missing), ("extra", result.extra)):
        for name in names:
            print(f"{label}: {name}")
    return 0 if result.matches else 1


if __name__ == "__main__":
    sys.exit(main())
```

- [ ] **Step 4: que pase**

Run: `python3 -I tools/tests/test_compare_codegen.py`
Expected: `Ran 5 tests` … `OK`.

- [ ] **Step 5: licencia y semántica de instrucciones**

```bash
U=.cache/upstream/profiles/vcs/tools/vcs_codegen_main.cpp
mkdir -p tools/vcsnx_codegen && cp .cache/upstream/LICENSE tools/vcsnx_codegen/LICENSE.upstream
```

`tools/vcsnx_codegen/instruction_text.hpp`:

```cpp
#pragma once
// What each Allegrex instruction does, as C++ statements over AllegrexContext (2026-10-15, fps stage 3). The text
// is PSPRecomp's profiles/vcs/tools/vcs_codegen_main.cpp (f6e7d41, MIT: LICENSE.upstream) unchanged, except that
// add and sub use the one-line form of the published corpus, so --classic reproduces it byte for byte.

#include "psprecomp/decoder.hpp"

#include <cstdint>
#include <sstream>
#include <string>

namespace vcsnx::codegen {

[[nodiscard]] std::string reg(std::uint32_t index);
[[nodiscard]] std::string cpp_escape(const std::string &text);

// vendor/'s decoder knows `break` (OpcodeKind::Break); the decoder that made the published corpus did not and called
// it an unsupported "special?". This keeps the published behavior: the runtime stops there.
[[nodiscard]] psprecomp::DecodedInstruction decode_as_upstream(std::uint32_t word);

[[nodiscard]] std::string emit_regular(const psprecomp::DecodedInstruction &d, std::uint32_t pc);

// emit_regular's three parts: each writes the instruction's statements and returns true, or returns false when the
// instruction belongs to another part.
bool emit_integer_fpu(const psprecomp::DecodedInstruction &d, std::uint32_t pc, std::ostringstream &out);
bool emit_vfpu_setup(const psprecomp::DecodedInstruction &d, std::uint32_t pc, std::ostringstream &out);
bool emit_vfpu_math(const psprecomp::DecodedInstruction &d, std::uint32_t pc, std::ostringstream &out);

[[nodiscard]] bool is_branch(psprecomp::OpcodeKind kind);
[[nodiscard]] bool is_likely_branch(psprecomp::OpcodeKind kind);
[[nodiscard]] bool is_link_branch(psprecomp::OpcodeKind kind);
[[nodiscard]] std::string branch_condition(const psprecomp::DecodedInstruction &d);

}  // namespace vcsnx::codegen
```

Los tres `.cpp` se arman con las líneas del original sin cambios (las cabeceras y los cierres son los únicos textos
nuevos):

```bash
U=.cache/upstream/profiles/vcs/tools/vcs_codegen_main.cpp
D=tools/vcsnx_codegen
{ cat <<'EOF'
// emit_regular's integer and FPU part, cpp_escape, reg and the branch helpers. Lines 69-85, 92-311 and 777-827 of
// PSPRecomp's profiles/vcs/tools/vcs_codegen_main.cpp (f6e7d41, MIT: LICENSE.upstream).
#include "instruction_text.hpp"

#include "psprecomp/codegen_policy.hpp"
#include "psprecomp/common.hpp"

#include <cstdint>
#include <sstream>
#include <string>

namespace vcsnx::codegen {

EOF
sed -n '69,85p' "$U"
cat <<'EOF'

psprecomp::DecodedInstruction decode_as_upstream(std::uint32_t word) {
    psprecomp::DecodedInstruction d = psprecomp::decode_allegrex(word);
    if (d.kind == psprecomp::OpcodeKind::Break) {
        d.kind = psprecomp::OpcodeKind::Unsupported;
        d.mnemonic = "special?";
    }
    return d;
}

std::string emit_regular(const psprecomp::DecodedInstruction &d, std::uint32_t pc) {
    std::ostringstream out;
    if (emit_integer_fpu(d, pc, out) || emit_vfpu_setup(d, pc, out) || emit_vfpu_math(d, pc, out)) return out.str();
    out << "    rt.unsupported(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(d.word)
        << "u, \"" << cpp_escape(d.mnemonic) << " not lowered yet\"); return;\n";
    return out.str();
}

bool emit_integer_fpu(const psprecomp::DecodedInstruction &d, std::uint32_t pc, std::ostringstream &out) {
    [[maybe_unused]] const auto imm = static_cast<std::int32_t>(d.immediate);
    [[maybe_unused]] const auto uimm = static_cast<std::uint16_t>(d.immediate);
    switch (d.kind) {
EOF
sed -n '92,311p' "$U"
cat <<'EOF'
    default:
        return false;
    }
    return true;
}

EOF
sed -n '777,827p' "$U"
printf '\n}  // namespace vcsnx::codegen\n'
} > "$D/instruction_text.cpp"

for part in vfpu:emit_vfpu_setup:312:518 vfpu_math:emit_vfpu_math:519:768; do
  IFS=: read name fn first last <<<"$part"
  { cat <<EOF
// emit_regular's VFPU part ($fn). Lines $first-$last of PSPRecomp's profiles/vcs/tools/vcs_codegen_main.cpp
// (f6e7d41, MIT: LICENSE.upstream).
#include "instruction_text.hpp"

#include "psprecomp/common.hpp"

#include <cstdint>
#include <sstream>
#include <string>

namespace vcsnx::codegen {

bool $fn(const psprecomp::DecodedInstruction &d, std::uint32_t pc, std::ostringstream &out) {
    [[maybe_unused]] const auto imm = static_cast<std::int32_t>(d.immediate);
    [[maybe_unused]] const auto uimm = static_cast<std::uint16_t>(d.immediate);
    switch (d.kind) {
EOF
  sed -n "${first},${last}p" "$U"
  cat <<'EOF'
    default:
        return false;
    }
    return true;
}

}  // namespace vcsnx::codegen
EOF
  } > "$D/instruction_text_${name}.cpp"
done
grep -c "" "$D"/instruction_text*.cpp
```

Expected: tres archivos, de unas 320, 225 y 270 líneas.

Después, en `instruction_text.cpp`, se cambian las dos formas de suma y resta por la forma del corpus publicado (con
Edit, una por una):

```cpp
        out << "    { const bool signed_ok = ctx.execute_signed_add(" << d.rd << "u, " << d.rs << "u, " << d.rt
            << "u);\n"
            << "      if (!signed_ok) { rt.arithmetic_overflow(" << psprecomp::hex32(pc) << "u, "
            << psprecomp::hex32(d.word) << "u); return; } }\n";
```
→
```cpp
        out << "    if (!ctx.execute_signed_add(" << d.rd << "u, " << d.rs << "u, " << d.rt
            << "u)) { rt.arithmetic_overflow(" << psprecomp::hex32(pc) << "u, "
            << psprecomp::hex32(d.word) << "u); return; }\n";
```
y lo mismo con `execute_signed_sub`.

- [ ] **Step 6: pasadas de texto y emisor de unidad del original**

`tools/vcsnx_codegen/lowering.hpp`:

```cpp
#pragma once
// The original generator's four text passes over a unit's text (f6e7d41, MIT: LICENSE.upstream), in its order:
// constant GPR writes, FPR accesses, AOT memory accesses, VFPU templates.

#include <string>

namespace vcsnx::codegen {

[[nodiscard]] std::string lower_constant_gpr_writes(std::string text);
[[nodiscard]] std::string lower_aot_memory_accesses(std::string text);
[[nodiscard]] std::string lower_constant_fpr_accesses(std::string text);
[[nodiscard]] std::string lower_constant_vfpu_accesses(std::string text);

// All four, in the original generator's order.
[[nodiscard]] std::string lower_unit_text(std::string text);

}  // namespace vcsnx::codegen
```

```bash
U=.cache/upstream/profiles/vcs/tools/vcs_codegen_main.cpp
D=tools/vcsnx_codegen
{ cat <<'EOF'
// Lines 1313-1506 of PSPRecomp's profiles/vcs/tools/vcs_codegen_main.cpp (f6e7d41, MIT: LICENSE.upstream).
#include "lowering.hpp"

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <regex>
#include <string>
#include <string_view>

namespace vcsnx::codegen {

EOF
sed -n '1313,1506p' "$U"
cat <<'EOF'

std::string lower_unit_text(std::string text) {
    text = lower_constant_gpr_writes(std::move(text));
    text = lower_constant_fpr_accesses(std::move(text));
    text = lower_aot_memory_accesses(std::move(text));
    return lower_constant_vfpu_accesses(std::move(text));
}

}  // namespace vcsnx::codegen
EOF
} > "$D/lowering.cpp"
```

`tools/vcsnx_codegen/emit_unit.hpp` (solo para esta tarea; la tarea 2 lo reemplaza):

```cpp
#pragma once
// The original generator's unit emitter (emit_function_source, f6e7d41, MIT: LICENSE.upstream), with its two
// fixes for the published corpus: a jal into an import ends the block (it repeated the same instruction forever),
// and the local-transfer limit is 256. Replaced by unit_ir + render_classic in plan Task 2.

#include "psprecomp/elf32.hpp"
#include "psprecomp/guest_memory.hpp"

#include <cstdint>
#include <map>
#include <ostream>
#include <set>
#include <string>
#include <vector>

namespace vcsnx::codegen {

struct GeneratedFunctionInput {
    std::string name;
    std::uint32_t address{};
    std::set<std::uint32_t> instructions;
    std::set<std::uint32_t> entry_labels;
    std::uint32_t executable_base{};
    std::uint32_t unit_span_bytes{};
    const std::map<std::uint32_t, std::uint16_t> *direct_entry_ids{};
    const std::set<std::uint32_t> *import_stubs{};
};

[[nodiscard]] std::string generated_unit_cpp_name(std::uint32_t unit);
[[nodiscard]] std::string generated_unit_cpp_entry_name(std::uint32_t unit);
[[nodiscard]] std::string emit_function_source(const GeneratedFunctionInput &function,
                                               const psprecomp::GuestMemory &memory, const std::string &cpp_name);
void write_import_wrappers(std::ostream &out, const std::vector<psprecomp::PspImport> &imports);

}  // namespace vcsnx::codegen
```

```bash
U=.cache/upstream/profiles/vcs/tools/vcs_codegen_main.cpp
D=tools/vcsnx_codegen
{ cat <<'EOF'
// Lines 829-1246 of PSPRecomp's profiles/vcs/tools/vcs_codegen_main.cpp (f6e7d41, MIT: LICENSE.upstream), without
// the GeneratedFunctionInput struct (emit_unit.hpp). Temporary: plan Task 2 replaces it.
#include "emit_unit.hpp"

#include "instruction_text.hpp"

#include "psprecomp/common.hpp"
#include "psprecomp/decoder.hpp"

#include <iomanip>
#include <sstream>

namespace vcsnx::codegen {

EOF
sed -n '829,1246p' "$U"
printf '\n}  // namespace vcsnx::codegen\n'
} > "$D/emit_unit.cpp"
grep -n "^struct GeneratedFunctionInput" "$D/emit_unit.cpp"
```

En `emit_unit.cpp`:
- se borra el `struct GeneratedFunctionInput { ... };` que trae la copia (ahora está en la cabecera);
- se cambia `psprecomp::decode_allegrex(memory.load32(` por `decode_as_upstream(memory.load32(` (las dos veces):
  `sed -i '' 's/psprecomp::decode_allegrex(memory\.load32(/decode_as_upstream(memory.load32(/g' "$D/emit_unit.cpp"`;
- se hacen los dos arreglos con Edit:

```cpp
                            body << "    ctx.pc = " << psprecomp::hex32(target) << "u;\n"
                                 << "    return;\n";
                            continue;
```
→
```cpp
                            body << "    ctx.pc = " << psprecomp::hex32(target) << "u;\n"
                                 << "    return;\n";
                            break;  // VCSNX: `continue` repeated this instruction forever (docs/regen-report.md)
```
y `if (++local_transfers < 2048u)` → `if (++local_transfers < 256u)` (la constante del corpus publicado).

- [ ] **Step 7: `auto_generate`, `main` y CMake**

`tools/vcsnx_codegen/auto_generate.hpp`:

```cpp
#pragma once
// The automatic corpus from the player's EBOOT (2026-10-15, fps stage 3): units, generated_units.hpp, the registry
// and the report, as PSPRecomp's generate_auto() writes them (f6e7d41, MIT: LICENSE.upstream).

#include <cstdint>
#include <filesystem>

namespace vcsnx::codegen {

inline constexpr std::uint32_t kLoadBase = 0x08804000u;
inline constexpr std::uint32_t kUnitSpanBytes = 16384u;

enum class Mode { Classic, Fast };

struct Options {
    Mode mode{Mode::Classic};
};

// Writes the corpus into `output_dir`; returns the process exit status. Throws psprecomp::Error on a bad EBOOT.
int generate_auto(const std::filesystem::path &elf_path, const std::filesystem::path &output_dir, const Options &options);

}  // namespace vcsnx::codegen
```

`tools/vcsnx_codegen/auto_generate.cpp` (el `generate_auto` del original, líneas 1523-1710; los cambios llevan
`VCSNX`):

```cpp
// PSPRecomp's generate_auto() (profiles/vcs/tools/vcs_codegen_main.cpp lines 1508-1710, f6e7d41, MIT:
// LICENSE.upstream). Changes are marked VCSNX.
#include "auto_generate.hpp"

#include "emit_unit.hpp"
#include "instruction_text.hpp"
#include "lowering.hpp"

#include "psprecomp/common.hpp"
#include "psprecomp/elf32.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/program_analysis.hpp"

#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace vcsnx::codegen {
namespace {

bool write_text_if_changed(const std::filesystem::path &path, const std::string &text) {
    if (std::ifstream existing(path, std::ios::binary); existing) {
        const std::string old((std::istreambuf_iterator<char>(existing)), std::istreambuf_iterator<char>());
        if (old == text) return false;
    }
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) throw psprecomp::Error("Cannot create generated file: " + path.string());
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
    }
    std::filesystem::rename(temporary, path);
    return true;
}

struct Unit {
    std::uint32_t bucket{};
    std::set<std::uint32_t> instructions;
    std::set<std::uint32_t> entries;
};

std::string unit_suffix(std::uint32_t bucket) {
    std::ostringstream suffix;
    suffix << std::setfill('0') << std::setw(4) << bucket;
    return suffix.str();
}

// One generated_unit_XXXX.cpp: includes, the unit's function after the text passes, its registration.
std::string unit_file(const GeneratedFunctionInput &input, const psprecomp::GuestMemory &memory,
                      std::uint32_t bucket, std::size_t &registered_entries) {
    std::ostringstream out;
    out << "#include \"psprecomp/runtime.hpp\"\n#include \"generated_units.hpp\"\n#include <bit>\n#include <cmath>\n"
           "#include <cstdint>\n#include <limits>\n\nnamespace psprecomp {\n";
    out << lower_unit_text(emit_function_source(input, memory, input.name));
    out << "void register_generated_unit_" << bucket << "(Runtime &runtime) {\n";
    out << "    runtime.register_generated_unit(" << bucket << "u, " << psprecomp::hex32(input.address) << "u, "
        << input.unit_span_bytes << "u, &" << input.name << ", &" << generated_unit_cpp_entry_name(bucket) << ");\n";
    for (const auto label : input.entry_labels) {
        out << "    runtime.register_function(" << psprecomp::hex32(label) << "u, &" << input.name << ", \""
            << input.name << "\");\n";
        ++registered_entries;
    }
    out << "}\n} // namespace psprecomp\n";
    return out.str();
}

}  // namespace

int generate_auto(const std::filesystem::path &elf_path, const std::filesystem::path &output_dir, const Options &options) {
    (void)options;
    const std::uint32_t load_base = kLoadBase;
    const std::uint32_t unit_span_bytes = kUnitSpanBytes;
    const auto elf = psprecomp::Elf32Image::from_file(elf_path);
    psprecomp::GuestMemory memory;
    (void)elf.load_and_relocate(memory, load_base);
    std::vector<psprecomp::PspImport> imports;
    if (const auto module = elf.find_module_info(memory, load_base)) imports = elf.scan_imports(memory, *module);
    std::set<std::uint32_t> import_stubs;
    for (const auto &import : imports) import_stubs.insert(import.stub_address);
    const auto program = psprecomp::analyze_program(elf, memory, load_base);
    if (program.executable_ranges.empty()) throw psprecomp::Error("ELF has no executable ranges");

    std::filesystem::create_directories(output_dir);
    const std::uint32_t executable_base = program.executable_ranges.front().start;

    std::set<std::uint32_t> global_entries = program.covered_entry_labels;
    for (const auto &[seed, source] : program.seeds) {
        (void)source;
        if (program.covered_labels.contains(seed)) global_entries.insert(seed);
    }
    for (const auto pc : program.covered_labels) {
        const std::uint32_t bucket_start = executable_base + ((pc - executable_base) / unit_span_bytes) * unit_span_bytes;
        if (pc == bucket_start || !program.covered_labels.contains(pc - 4u)) global_entries.insert(pc);
    }

    std::map<std::uint32_t, Unit> units_by_bucket;
    for (const auto pc : program.covered_labels) {
        const std::uint32_t bucket = (pc - executable_base) / unit_span_bytes;
        auto &unit = units_by_bucket[bucket];
        unit.bucket = bucket;
        unit.instructions.insert(pc);
    }
    for (const auto entry : global_entries) {
        const std::uint32_t bucket = (entry - executable_base) / unit_span_bytes;
        auto it = units_by_bucket.find(bucket);
        if (it != units_by_bucket.end() && it->second.instructions.contains(entry)) it->second.entries.insert(entry);
    }

    std::vector<Unit> units;
    units.reserve(units_by_bucket.size());
    for (auto &[bucket, unit] : units_by_bucket) {
        (void)bucket;
        if (!unit.entries.empty()) units.push_back(std::move(unit));
    }

    std::map<std::uint32_t, std::uint16_t> direct_entry_ids;
    for (const auto &unit : units) {
        std::uint16_t id = 1u;
        for (const auto label : unit.entries) direct_entry_ids[label] = id++;
    }

    const auto units_header_path = output_dir / "generated_units.hpp";
    std::ostringstream units_header;
    units_header << "#pragma once\n\n#include <cstdint>\n#include \"psprecomp/guest_memory.hpp\"\n\nnamespace psprecomp {\n"
                    "class Runtime;\nstruct AllegrexContext;\n";
    for (const auto &unit : units) {
        units_header << "void " << generated_unit_cpp_name(unit.bucket) << "(Runtime &, AllegrexContext &);\n";
        units_header << "void " << generated_unit_cpp_entry_name(unit.bucket)
                     << "(Runtime &, AllegrexContext &, std::uint16_t, GuestMemory::AotFastView &);\n";
    }
    units_header << "} // namespace psprecomp\n";
    (void)write_text_if_changed(units_header_path, units_header.str());

    std::set<std::filesystem::path> expected_cpp;
    std::size_t rewritten_units = 0u;
    std::size_t registered_entries = 0u;
    for (const auto &unit : units) {
        const std::string suffix_text = unit_suffix(unit.bucket);
        const auto path = output_dir / ("generated_unit_" + suffix_text + ".cpp");
        expected_cpp.insert(path.filename());
        const GeneratedFunctionInput input{
            "recomp_unit_" + suffix_text, executable_base + unit.bucket * unit_span_bytes, unit.instructions,
            unit.entries, executable_base, unit_span_bytes, &direct_entry_ids, &import_stubs};
        // VCSNX: one progress line per unit instead of the original's per-pass timing.
        const auto start = std::chrono::steady_clock::now();
        rewritten_units += write_text_if_changed(path, unit_file(input, memory, unit.bucket, registered_entries)) ? 1u : 0u;
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        std::cerr << "[vcsnx_codegen] unit " << suffix_text << " " << ms << " ms\n" << std::flush;
    }

    const auto registry_path = output_dir / "generated_registry.cpp";
    expected_cpp.insert(registry_path.filename());
    std::ostringstream registry;
    registry << "#include \"psprecomp/runtime.hpp\"\n#include <cstdint>\n\nnamespace psprecomp {\n";
    for (const auto &unit : units) registry << "void register_generated_unit_" << unit.bucket << "(Runtime &runtime);\n";
    registry << "\n";
    write_import_wrappers(registry, imports);
    registry << "void register_generated_functions(Runtime &runtime) {\n";
    for (const auto &unit : units) registry << "    register_generated_unit_" << unit.bucket << "(runtime);\n";
    for (std::size_t i = 0; i < imports.size(); ++i) {
        registry << "    runtime.register_function(" << psprecomp::hex32(imports[i].stub_address)
                 << "u, &import_" << i << ", \"" << cpp_escape(imports[i].library)
                 << "::" << psprecomp::hex32(imports[i].nid) << "\");\n";
    }
    registry << "}\n} // namespace psprecomp\n";
    const bool registry_rewritten = write_text_if_changed(registry_path, registry.str());

    for (const auto &entry : std::filesystem::directory_iterator(output_dir)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".cpp" ||
            !entry.path().filename().string().starts_with("generated_")) continue;
        if (!expected_cpp.contains(entry.path().filename())) std::filesystem::remove(entry.path());
    }

    std::ostringstream report;
    report << "{\n"
           << "  \"mode\": \"automatic_global_cfg\",\n"
           << "  \"emission\": \"single_copy_basic_blocks\",\n"
           << "  \"partitioning\": \"fixed_executable_address_span\",\n"
           << "  \"discovered_function_seeds\": " << program.seeds.size() << ",\n"
           << "  \"unique_emitted_instructions\": " << program.covered_labels.size() << ",\n"
           << "  \"unique_registered_block_entries\": " << registered_entries << ",\n"
           << "  \"translation_units\": " << units.size() << ",\n"
           << "  \"rewritten_translation_units\": " << rewritten_units << ",\n"
           << "  \"registry_rewritten\": " << (registry_rewritten ? "true" : "false") << ",\n"
           << "  \"import_wrappers\": " << imports.size() << ",\n"
           << "  \"unit_span_bytes\": " << unit_span_bytes << "\n"
           << "}\n";
    write_text_if_changed(output_dir / "auto_codegen_report.json", report.str());

    std::cout << "Automatic global codegen completed\n"
              << "  function seeds:    " << program.seeds.size() << "\n"
              << "  emitted code PCs:  " << program.covered_labels.size() << "\n"
              << "  registered blocks: " << registered_entries << "\n"
              << "  source units:      " << units.size() << "\n"
              << "  rewritten units:   " << rewritten_units << "\n"
              << "  import wrappers:   " << imports.size() << "\n"
              << "  output:            " << output_dir.string() << "\n";
    return 0;
}

}  // namespace vcsnx::codegen
```

`write_import_wrappers` usa `cpp_escape`: `emit_unit.cpp` incluye `instruction_text.hpp` ✓.

`tools/vcsnx_codegen/main.cpp`:

```cpp
// vcsnx_codegen: the VCS translated code from the player's own EBOOT (2026-10-15, fps stage 3).
//   vcsnx_codegen <EBOOT> --classic <output dir>    PSPRecomp's published corpus, byte for byte
#include "auto_generate.hpp"

#include <exception>
#include <iostream>
#include <string_view>

namespace {

int usage() {
    std::cerr << "usage: vcsnx_codegen <EBOOT> --classic <output dir>\n";
    return 2;
}

}  // namespace

int main(int argc, char **argv) {
    try {
        if (argc != 4) return usage();
        vcsnx::codegen::Options options;
        if (std::string_view(argv[2]) == "--classic") options.mode = vcsnx::codegen::Mode::Classic;
        else return usage();
        return vcsnx::codegen::generate_auto(argv[1], argv[3], options);
    } catch (const std::exception &error) {
        std::cerr << "vcsnx_codegen error: " << error.what() << "\n";
        return 1;
    }
}
```

`cmake/vcsnx_codegen.cmake`:

```cmake
# vcsnx_codegen (fps stage 3, docs/superpowers/specs/2026-10-15-fast-codegen-design.md): the VCS translated code
# from the player's EBOOT. Mac build; the Builder's Windows copy comes with plan 2.
add_library(vcsnx_codegen_core STATIC
    tools/vcsnx_codegen/auto_generate.cpp
    tools/vcsnx_codegen/emit_unit.cpp
    tools/vcsnx_codegen/instruction_text.cpp
    tools/vcsnx_codegen/instruction_text_vfpu.cpp
    tools/vcsnx_codegen/instruction_text_vfpu_math.cpp
    tools/vcsnx_codegen/lowering.cpp)
target_include_directories(vcsnx_codegen_core PUBLIC "${CMAKE_SOURCE_DIR}/tools/vcsnx_codegen")
target_link_libraries(vcsnx_codegen_core PUBLIC psprecomp_core)
add_executable(vcsnx_codegen tools/vcsnx_codegen/main.cpp)
target_link_libraries(vcsnx_codegen PRIVATE vcsnx_codegen_core)
```

Al final de `cmake/vcsnx_host_tools.cmake`: `include("${CMAKE_CURRENT_LIST_DIR}/vcsnx_codegen.cmake")`.

- [ ] **Step 8: compilar y comparar con el corpus publicado**

```bash
cmake --preset mac && cmake --build --preset mac --target vcsnx_codegen 2>&1 | tail -3
rm -rf .cache/codegen/classic-t1
/usr/bin/time -l build/mac/bin/vcsnx_codegen "$EBOOT" --classic .cache/codegen/classic-t1 2> .cache/codegen/t1.err | tail -3
grep -E "real|maximum resident" .cache/codegen/t1.err
python3 -I tools/compare_codegen.py .cache/upstream/profiles/vcs/generated .cache/codegen/classic-t1
```

Expected:
- exit 0, unos 100 s, unos 250 MB;
- `identical=230 different=7 missing=0 extra=0`;
- different: `0076 0092 0098 0102` (parches del original, tarea 3) y `0219 0231 0232` (llamadas a unidades que no
  existen, tarea 2).

Si sale otra lista, no se sigue: se mira el diff de la unidad (`diff .cache/upstream/profiles/vcs/generated/<f> .cache/codegen/classic-t1/<f>`) y se dicta una regla en el ledger.

- [ ] **Step 9: commit**

```bash
ctest --test-dir build/mac 2>&1 | tail -3
for t in tools/tests/test_*.py; do python3 -I "$t" || exit 1; done
git add tools/compare_codegen.py tools/tests/test_compare_codegen.py tools/vcsnx_codegen cmake/vcsnx_codegen.cmake cmake/vcsnx_host_tools.cmake
git commit -m "feat(codegen): classic generator from the player's EBOOT

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 2: el IR de la unidad y el texto clásico

**Files:**
- Create: `tools/vcsnx_codegen/unit_ir.hpp`, `unit_ir.cpp`, `render_classic.hpp`, `render_classic.cpp`
- Create: `tests/codegen/test_unit_ir.cpp`
- Delete: `tools/vcsnx_codegen/emit_unit.hpp`, `emit_unit.cpp`
- Modify: `tools/vcsnx_codegen/auto_generate.cpp`, `cmake/vcsnx_codegen.cmake`, `cmake/vcsnx_tests.cmake`

**Interfaces:**
- Consumes: `decode_as_upstream`, `emit_regular`, `reg`, `cpp_escape`, `is_branch`, `is_likely_branch`,
  `is_link_branch`, `branch_condition`, `lower_unit_text` (tarea 1).
- Produces:
  - `PieceKind`, `Piece`, `Block`, `UnitIr`, `UnitInput` (con `generated_units`);
  - `UnitIr build_unit_ir(const UnitInput &, const psprecomp::GuestMemory &)`;
  - `std::string generated_unit_cpp_name(std::uint32_t)`, `generated_unit_cpp_entry_name(std::uint32_t)`,
    `label_name(std::uint32_t)`;
  - `LineOwner { std::uint32_t block; int piece; std::uint32_t pc; }`;
  - `std::string render_classic(const UnitIr &, std::vector<LineOwner> *owners = nullptr)`;
  - `entry_head(const UnitIr &)`, `dispatch_open(const UnitIr &)`, `dispatch_close()`,
    `std::map<std::uint32_t, std::uint32_t> entry_ids(const UnitIr &)`, `unit_wrapper(const UnitIr &)`.

- [ ] **Step 1: la prueba**

`tests/codegen/test_unit_ir.cpp`:

```cpp
// The unit IR and its classic text (tools/vcsnx_codegen/unit_ir.hpp, render_classic.hpp), on a made-up unit:
// addiu, a beq with its delay slot, jr $ra, a jal into the next unit, and add / mul.s for the fast text.
#include "render_classic.hpp"
#include "unit_ir.hpp"
#include "test_support.hpp"

#include "psprecomp/guest_memory.hpp"

#include <iterator>
#include <map>
#include <set>

namespace {

using namespace vcsnx::codegen;
using vcsnx_test::require;

constexpr std::uint32_t kBase = 0x08804000u;

struct TinyUnit {
    psprecomp::GuestMemory memory;
    std::map<std::uint32_t, std::uint16_t> ids{{0x08808000u, 1u}};
    std::set<std::uint32_t> imports;
    std::set<std::uint32_t> units{0u, 1u};
    UnitInput input;

    explicit TinyUnit(std::initializer_list<std::uint32_t> words, std::set<std::uint32_t> labels) {
        std::uint32_t pc = kBase;
        for (const std::uint32_t word : words) {
            memory.store32(pc, word);
            input.instructions.insert(pc);
            pc += 4u;
        }
        input.name = "recomp_unit_0000";
        input.address = kBase;
        input.entry_labels = std::move(labels);
        input.executable_base = kBase;
        input.unit_span_bytes = 16384u;
        input.direct_entry_ids = &ids;
        input.import_stubs = &imports;
        input.generated_units = &units;
    }
};

// 08804000 addiu a0,a0,1 / beq a0,a1,08804014 / (addiu v0,zero,7) / 0880400C jr ra / (nop) /
// 08804014 jal 08808000 / (nop) / 0880401C jr ra / (nop)
TinyUnit branchy() {
    return TinyUnit({0x24840001u, 0x10850003u, 0x24020007u, 0x03E00008u, 0x00000000u, 0x0E202000u, 0x00000000u,
                     0x03E00008u, 0x00000000u},
                    {0x08804000u, 0x0880400Cu, 0x08804014u, 0x0880401Cu});
}

const char *const kBranchyClassic =
    "static const std::uint16_t kEntryIds_recomp_unit_0000[8] = {\n"
    "    1, 0, 0, 2, 0, 3, 0, 4,\n"
    "};\n"
    "void recomp_unit_0000_entry(Runtime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, GuestMemory::AotFastView &aot_mem) {\n"
    "    std::uint32_t jump_target = 0u;\n"
    "    std::uint32_t local_transfers = 0u;\n"
    "    std::uint32_t local_pc = ctx.pc;\n"
    "    std::uint32_t entry_id = direct_entry_id;\n"
    "LOCAL_DISPATCH:\n"
    "    {\n"
    "    if (entry_id == 0u) {\n"
    "        const std::uint32_t entry_delta = local_pc - 0x08804000u;\n"
    "        entry_id = (entry_delta < 32u && (entry_delta & 3u) == 0u) ? kEntryIds_recomp_unit_0000[entry_delta >> 2u] : 0u;\n"
    "    }\n"
    "    switch (entry_id) {\n"
    "    case 1u: goto L_08804000;\n"
    "    case 2u: goto L_0880400C;\n"
    "    case 3u: goto L_08804014;\n"
    "    case 4u: goto L_0880401C;\n"
    "    default:\n"
    "        if (local_transfers == 0u) rt.unsupported(ctx.pc, 0u, \"invalid internal function entry\");\n"
    "        else ctx.pc = local_pc;\n"
    "        return;\n"
    "    }\n"
    "    }\n"
    "L_08804000:\n"
    "    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(1));\n"
    "    { const bool branch_taken = ctx.gpr[4] == ctx.gpr[5];\n"
    "    ctx.set_gpr(2, 0u + static_cast<std::uint32_t>(7));\n"
    "      if (branch_taken) {\n"
    "          goto L_08804014;\n"
    "      }\n"
    "      goto L_0880400C;\n"
    "    }\n"
    "L_0880400C:\n"
    "    jump_target = ctx.gpr[31];\n"
    "    // nop\n"
    "    local_pc = jump_target;\n"
    "    if (++local_transfers < 256u) { entry_id = 0u; goto LOCAL_DISPATCH; }\n"
    "    ctx.pc = jump_target;\n"
    "    return;\n"
    "L_08804014:\n"
    "    ctx.set_gpr(31, 0x0880401Cu);\n"
    "    // nop\n"
    "    if (rt.invoke_chained_direct<&recomp_unit_0001_entry, 1u, 1u, 0x08808000u>(ctx, &aot_mem) && ctx.pc == 0x0880401Cu) goto L_0880401C;\n"
    "    return;\n"
    "L_0880401C:\n"
    "    jump_target = ctx.gpr[31];\n"
    "    // nop\n"
    "    local_pc = jump_target;\n"
    "    if (++local_transfers < 256u) { entry_id = 0u; goto LOCAL_DISPATCH; }\n"
    "    ctx.pc = jump_target;\n"
    "    return;\n"
    "}\n"
    "\n"
    "void recomp_unit_0000(Runtime &rt, AllegrexContext &ctx) {\n"
    "    auto aot_mem = rt.memory().aot_fast_view();\n"
    "    recomp_unit_0000_entry(rt, ctx, 0u, aot_mem);\n"
    "}\n"
    "\n";

}  // namespace

int main() {
    return vcsnx_test::run({
        {"the classic text is the original generator's", [] {
             TinyUnit tiny = branchy();
             require(render_classic(build_unit_ir(tiny.input, tiny.memory)) == kBranchyClassic, "text");
         }},
        {"one block per entry label, in address order", [] {
             TinyUnit tiny = branchy();
             const UnitIr ir = build_unit_ir(tiny.input, tiny.memory);
             require(ir.blocks.size() == 4u && ir.blocks[0].label == 0x08804000u && ir.blocks[3].label == 0x0880401Cu,
                     "blocks");
         }},
        {"a beq is a scaffold, its delay slot and two edges", [] {
             TinyUnit tiny = branchy();
             const auto &p = build_unit_ir(tiny.input, tiny.memory).blocks[0].pieces;
             require(p.size() == 8u, "eight pieces");
             require(p[0].kind == PieceKind::Code && p[0].instruction && p[0].pc == 0x08804000u, "addiu");
             require(p[1].kind == PieceKind::Scaffold && p[1].pc == 0x08804004u, "condition");
             require(p[2].kind == PieceKind::Code && p[2].pc == 0x08804008u && !p[2].conditional, "delay slot");
             require(p[4].kind == PieceKind::Goto && p[4].conditional && p[4].target == 0x08804014u, "taken");
             require(p[6].kind == PieceKind::Goto && !p[6].conditional && p[6].target == 0x0880400Cu, "fallthrough");
         }},
        {"a jr goes back through the dispatcher", [] {
             TinyUnit tiny = branchy();
             const auto &p = build_unit_ir(tiny.input, tiny.memory).blocks[1].pieces;
             require(p.size() == 3u && p[0].kind == PieceKind::Scaffold && p[2].kind == PieceKind::Dispatch, "jr");
         }},
        {"a jal into another unit resumes at its return address", [] {
             TinyUnit tiny = branchy();
             const auto &p = build_unit_ir(tiny.input, tiny.memory).blocks[2].pieces;
             require(p[0].kind == PieceKind::Code && !p[0].instruction, "$ra write");
             require(p[2].kind == PieceKind::CallReturn && p[2].target == 0x0880401Cu, "call");
         }},
        {"a call into a unit that was not generated takes the generic chain", [] {
             TinyUnit tiny = branchy();
             tiny.units = {0u};
             const auto &call = build_unit_ir(tiny.input, tiny.memory).blocks[2].pieces[2];
             require(call.text == "    ctx.pc = 0x08808000u;\n"
                                  "    if (rt.invoke_chained_call(ctx, &aot_mem) && ctx.pc == 0x0880401Cu) goto L_0880401C;\n"
                                  "    return;\n",
                     "generic chain");
         }},
        {"mul.s and add carry their fast text", [] {
             // 08804000 mul.s f2,f4,f6 / add v0,a0,a1 / jr ra / (nop)
             TinyUnit tiny({0x46062082u, 0x00851020u, 0x03E00008u, 0x00000000u}, {0x08804000u});
             const auto &p = build_unit_ir(tiny.input, tiny.memory).blocks[0].pieces;
             require(p[0].fast_text == "    ctx.fpr[2] = ctx.fpr[4] * ctx.fpr[6];\n", "mul.s");
             require(p[1].text == "    if (!ctx.execute_signed_add(2u, 4u, 5u)) { rt.arithmetic_overflow(0x08804004u, 0x00851020u); return; }\n",
                     "add, classic");
             require(p[1].fast_text.find("@@EXIT_STORE@@ rt.arithmetic_overflow(0x08804004u, 0x00851020u); return; }") !=
                         std::string::npos,
                     "add, fast");
         }},
        {"each line of the classic text has its owner", [] {
             TinyUnit tiny = branchy();
             std::vector<LineOwner> owners;
             const std::string text = render_classic(build_unit_ir(tiny.input, tiny.memory), &owners);
             require(owners.size() == static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')), "one per line");
             require(owners[25].piece == -1 && owners[26].piece == 0 && owners[26].pc == 0x08804000u, "addiu line");
         }},
    });
}
```

(La línea 25 del texto, contando desde 0, es `L_08804000:` y la 26 es el `addiu`.)

En `cmake/vcsnx_tests.cmake`, al final:

```cmake
# vcsnx_codegen's pieces (tools/vcsnx_codegen, fps stage 3).
function(vcsnx_add_codegen_test name)
    vcsnx_add_test(${name} tests/codegen/${name}.cpp)
    target_link_libraries(${name} PRIVATE vcsnx_codegen_core)
endfunction()
vcsnx_add_codegen_test(test_unit_ir)
```

- [ ] **Step 2: que falle**

Run: `cmake --build --preset mac --target test_unit_ir 2>&1 | grep -m1 error`
Expected: `fatal error: 'render_classic.hpp' file not found`.

- [ ] **Step 3: `unit_ir.hpp`**

```cpp
#pragma once
// A translated unit as blocks of pieces (2026-10-15, fps stage 3). The original generator's emit_function_source
// wrote the text in one pass; build_unit_ir() makes the same decisions but keeps each instruction, branch arm and
// exit as a piece, so render_classic() writes the original text byte for byte and render_fast() knows where control
// leaves the unit.

#include "psprecomp/guest_memory.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace vcsnx::codegen {

enum class PieceKind {
    Code,        // a guest instruction's statements (emit_regular), a link-register write, a profile hook or patch
    Scaffold,    // braces, branch conditions and "jump_target = ..." around a delay slot: reads, never writes
    Goto,        // "goto L_x;" to a label of this unit
    Exit,        // leaves the unit without a call: "ctx.pc = X; return;" or rt.unsupported(...)
    TailCall,    // a chained or native call whose result is ignored, then "return;"
    CallReturn,  // a call that resumes at `target` when it comes back there, otherwise "return;"
    Dispatch,    // jr: back through LOCAL_DISPATCH, or out once the local-transfer limit is reached
};

struct Piece {
    PieceKind kind{};
    std::uint32_t pc{};        // the guest instruction the piece comes from
    std::string text;          // the original generator's text, before the text passes
    bool conditional{};        // inside a branch arm: may not run when the block runs
    bool instruction{};        // Code written by emit_regular for the instruction at `pc`
    bool patched{};            // inserted or rewritten by a patch (patches.hpp)
    std::uint32_t target{};    // Goto, CallReturn: the label
    std::string fast_text;     // Code: what --fast writes instead (mul.s, add, sub); empty: the same text
};

struct Block {
    std::uint32_t label{};
    std::vector<Piece> pieces;
};

struct UnitIr {
    std::string name;                      // recomp_unit_XXXX
    std::set<std::uint32_t> entry_labels;
    std::vector<Block> blocks;             // one per entry label, in address order
};

// emit_function_source's input in the original generator, plus the units that exist: a fixed call into a unit that
// was not generated goes through the generic chain, as in the published corpus.
struct UnitInput {
    std::string name;
    std::uint32_t address{};
    std::set<std::uint32_t> instructions;
    std::set<std::uint32_t> entry_labels;
    std::uint32_t executable_base{};
    std::uint32_t unit_span_bytes{};
    const std::map<std::uint32_t, std::uint16_t> *direct_entry_ids{};
    const std::set<std::uint32_t> *import_stubs{};
    const std::set<std::uint32_t> *generated_units{};
};

[[nodiscard]] UnitIr build_unit_ir(const UnitInput &input, const psprecomp::GuestMemory &memory);

[[nodiscard]] std::string generated_unit_cpp_name(std::uint32_t unit);
[[nodiscard]] std::string generated_unit_cpp_entry_name(std::uint32_t unit);
[[nodiscard]] std::string label_name(std::uint32_t pc);   // "L_088CCAF0"

}  // namespace vcsnx::codegen
```

- [ ] **Step 4: `unit_ir.cpp`**

```cpp
// build_unit_ir(): the decisions of PSPRecomp's emit_function_source / emit_target (profiles/vcs/tools/
// vcs_codegen_main.cpp lines 829-1238, f6e7d41, MIT: LICENSE.upstream), kept as pieces. Same texts, same order.
#include "unit_ir.hpp"

#include "instruction_text.hpp"

#include "psprecomp/common.hpp"
#include "psprecomp/decoder.hpp"

#include <iomanip>
#include <sstream>
#include <utility>

namespace vcsnx::codegen {
namespace {

using psprecomp::hex32;
using Kind = psprecomp::OpcodeKind;

// VCS sites the original generator handles by address; its comments explain each one.
constexpr std::uint32_t kDeflateHotLoop = 0x08B64AD8u;
constexpr std::uint32_t kDeflateHotLoopExit = 0x08B64A90u;
constexpr std::uint32_t kCollisionReturn = 0x08931438u;
constexpr std::uint32_t kDeflateEntry = 0x08B648B0u;
constexpr std::uint32_t kNativeCollision = 0x088B1554u;
constexpr std::uint32_t kNativeVfpu = 0x088B1780u;
constexpr std::uint32_t kNativeVfpuIndirect = 0x0886269Cu;

// The original generator's text for the raw-DEFLATE hot loop, without its final "goto L_08B64A90;".
constexpr const char *kDeflateHookText =
    "    ctx.set_gpr(10, ctx.gpr[14] < ctx.gpr[20] ? 1u : 0u);\n"
    "    if (ctx.gpr[10] == 0u) {\n"
    "        ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(1));\n"
    "        goto L_08B64E58;\n"
    "    }\n"
    "    { const std::uint32_t lz_destination = ctx.gpr[4];\n"
    "      const std::uint32_t lz_source_cursor = ctx.gpr[20];\n"
    "      const std::uint32_t lz_source = lz_source_cursor - static_cast<std::uint32_t>(1);\n"
    "      const std::uint32_t lz_length = ctx.gpr[1] - lz_destination;\n"
    "      rt.memory().aot_copy_lz_match(lz_destination, lz_source, lz_length);\n"
    "      ctx.set_gpr(4, ctx.gpr[1]);\n"
    "      ctx.set_gpr(20, lz_source_cursor + lz_length); }\n";

// The original generator's ped-vs-building collision fix, written before the instruction at kCollisionReturn.
constexpr const char *kCollisionHookText =
    "    if (ctx.gpr[2] != 0u &&\n"
    "        (rt.memory().aot_load32(ctx.gpr[16] + 72u) & 14u) == 6u &&\n"
    "        (rt.memory().aot_load32(ctx.gpr[18] + 72u) & 14u) == 2u) {\n"
    "        const float ped_vz = std::bit_cast<float>(rt.memory().aot_load32(ctx.gpr[16] + 328u));\n"
    "        if (ped_vz <= 0.0f) {\n"
    "            const std::uint32_t count = ctx.gpr[2] > 32u ? 32u : ctx.gpr[2];\n"
    "            for (std::uint32_t i = 0; i < count; ++i) {\n"
    "                const std::uint32_t point = ctx.gpr[17] + i * 32u;\n"
    "                const float nz = std::bit_cast<float>(rt.memory().aot_load32(point + 24u));\n"
    "                if (nz < -0.5f) {\n"
    "                    for (std::uint32_t component = 16u; component <= 24u; component += 4u) {\n"
    "                        const std::uint32_t bits = rt.memory().aot_load32(point + component);\n"
    "                        rt.memory().aot_store32(point + component, bits ^ 0x80000000u);\n"
    "                    }\n"
    "                }\n"
    "            }\n"
    "        }\n"
    "    }\n";

Piece make(PieceKind kind, std::uint32_t pc, std::string text, bool conditional = false) {
    Piece piece;
    piece.kind = kind;
    piece.pc = pc;
    piece.text = std::move(text);
    piece.conditional = conditional;
    return piece;
}

Piece goto_piece(std::uint32_t pc, std::uint32_t target, const std::string &indent, bool conditional) {
    Piece piece = make(PieceKind::Goto, pc, indent + "goto " + label_name(target) + ";\n", conditional);
    piece.target = target;
    return piece;
}

// --fast leaves out the infinity-times-zero test: AArch64 FMUL already returns the default NaN 0x7FC00000 there.
std::string fast_mul_s(const psprecomp::DecodedInstruction &d) {
    return "    ctx.fpr[" + std::to_string(d.sa) + "] = ctx.fpr[" + std::to_string(d.rd) + "] * ctx.fpr[" +
           std::to_string(d.rt) + "];\n";
}

// --fast writes add / sub over the locals. @@EXIT_STORE@@ is where render_fast() writes the dirty registers back
// before the overflow is reported (the destination is not written then, as in execute_signed_add).
std::string fast_signed(const psprecomp::DecodedInstruction &d, std::uint32_t pc, bool subtract) {
    return std::string("    { const std::int64_t signed_result = static_cast<std::int64_t>(static_cast<std::int32_t>(") +
           reg(d.rs) + ")) " + (subtract ? "-" : "+") + " static_cast<std::int64_t>(static_cast<std::int32_t>(" +
           reg(d.rt) + "));\n"
           "      if (signed_result < -2147483648LL || signed_result > 2147483647LL) { @@EXIT_STORE@@ rt.arithmetic_overflow(" +
           hex32(pc) + "u, " + hex32(d.word) + "u); return; }\n"
           "      ctx.set_gpr(" + std::to_string(d.rd) +
           ", static_cast<std::uint32_t>(static_cast<std::int32_t>(signed_result))); }\n";
}

Piece instruction_piece(const psprecomp::DecodedInstruction &d, std::uint32_t pc, bool conditional) {
    Piece piece = make(PieceKind::Code, pc, emit_regular(d, pc), conditional);
    piece.instruction = true;
    if (d.kind == Kind::MulS) piece.fast_text = fast_mul_s(d);
    else if (d.kind == Kind::Add) piece.fast_text = fast_signed(d, pc, false);
    else if (d.kind == Kind::Sub) piece.fast_text = fast_signed(d, pc, true);
    return piece;
}

class Builder {
public:
    Builder(const UnitInput &input, const psprecomp::GuestMemory &memory) : input_(input), memory_(memory) {}
    [[nodiscard]] Block block(std::uint32_t start) const;

private:
    [[nodiscard]] bool direct_unit(std::uint32_t target) const;
    [[nodiscard]] std::string chain_expression(std::uint32_t target) const;
    void edge(std::vector<Piece> &out, std::uint32_t pc, std::uint32_t target, const std::string &indent,
              bool conditional) const;
    void branch(std::vector<Piece> &out, std::uint32_t pc, const psprecomp::DecodedInstruction &d,
                const psprecomp::DecodedInstruction &slot) const;
    void jump(std::vector<Piece> &out, std::uint32_t pc, const psprecomp::DecodedInstruction &d,
              const psprecomp::DecodedInstruction &slot) const;
    void register_jump(std::vector<Piece> &out, std::uint32_t pc, const psprecomp::DecodedInstruction &d,
                       const psprecomp::DecodedInstruction &slot) const;
    void native_call(std::vector<Piece> &out, std::uint32_t pc, std::uint32_t address, const std::string &pc_text) const;

    const UnitInput &input_;
    const psprecomp::GuestMemory &memory_;
};

bool Builder::direct_unit(std::uint32_t target) const {
    if (input_.unit_span_bytes == 0u || target < input_.executable_base) return false;
    const std::uint32_t unit = (target - input_.executable_base) / input_.unit_span_bytes;
    return input_.generated_units == nullptr || input_.generated_units->contains(unit);
}

std::string Builder::chain_expression(std::uint32_t target) const {
    const std::uint32_t unit = (target - input_.executable_base) / input_.unit_span_bytes;
    if (input_.direct_entry_ids != nullptr) {
        const auto found = input_.direct_entry_ids->find(target);
        if (found != input_.direct_entry_ids->end() && found->second != 0u)
            return "rt.invoke_chained_direct<&" + generated_unit_cpp_entry_name(unit) + ", " + std::to_string(unit) +
                   "u, " + std::to_string(found->second) + "u, " + hex32(target) + "u>(ctx, &aot_mem)";
    }
    return "rt.invoke_chained_direct<&" + generated_unit_cpp_name(unit) + ", " + std::to_string(unit) +
           "u>(ctx, &aot_mem)";
}

// emit_target.
void Builder::edge(std::vector<Piece> &out, std::uint32_t pc, std::uint32_t target, const std::string &indent,
                   bool conditional) const {
    if (input_.entry_labels.contains(target)) {
        out.push_back(goto_piece(pc, target, indent, conditional));
        return;
    }
    if (input_.import_stubs != nullptr && input_.import_stubs->contains(target)) {
        out.push_back(make(PieceKind::Exit, pc, indent + "ctx.pc = " + hex32(target) + "u; return;\n", conditional));
        return;
    }
    if (direct_unit(target))
        out.push_back(make(PieceKind::TailCall, pc, indent + "(void)" + chain_expression(target) + "; return;\n",
                           conditional));
    else
        out.push_back(make(PieceKind::TailCall, pc,
                           indent + "ctx.pc = " + hex32(target) +
                               "u; (void)rt.invoke_chained_call(ctx, &aot_mem); return;\n",
                           conditional));
}

void Builder::branch(std::vector<Piece> &out, std::uint32_t pc, const psprecomp::DecodedInstruction &d,
                     const psprecomp::DecodedInstruction &slot) const {
    const std::uint32_t target = pc + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(d.immediate) * 4);
    const std::uint32_t fallthrough = pc + 8u;
    const std::string condition = branch_condition(d);
    if (is_link_branch(d.kind)) out.push_back(make(PieceKind::Code, pc, "    ctx.set_gpr(31, " + hex32(pc + 8u) + "u);\n"));
    if (is_likely_branch(d.kind)) {
        out.push_back(make(PieceKind::Scaffold, pc, "    if (" + condition + ") {\n"));
        out.push_back(instruction_piece(slot, pc + 4u, true));
        edge(out, pc, target, "        ", true);
        out.push_back(make(PieceKind::Scaffold, pc, "    }\n"));
        edge(out, pc, fallthrough, "    ", false);
    } else {
        out.push_back(make(PieceKind::Scaffold, pc, "    { const bool branch_taken = " + condition + ";\n"));
        out.push_back(instruction_piece(slot, pc + 4u, false));
        out.push_back(make(PieceKind::Scaffold, pc, "      if (branch_taken) {\n"));
        edge(out, pc, target, "          ", true);
        out.push_back(make(PieceKind::Scaffold, pc, "      }\n"));
        edge(out, pc, fallthrough, "      ", false);
        out.push_back(make(PieceKind::Scaffold, pc, "    }\n"));
    }
}

void Builder::native_call(std::vector<Piece> &out, std::uint32_t pc, std::uint32_t address,
                          const std::string &pc_text) const {
    const std::uint32_t return_pc = pc + 8u;
    const std::string text = pc_text + "    rt.invoke_native_fast_path(" + hex32(address) + "u, ctx);\n";
    if (input_.entry_labels.contains(return_pc)) {
        Piece piece = make(PieceKind::CallReturn, pc,
                           text + "    if (ctx.pc == " + hex32(return_pc) + "u) goto " + label_name(return_pc) +
                               ";\n    return;\n");
        piece.target = return_pc;
        out.push_back(std::move(piece));
    } else {
        out.push_back(make(PieceKind::TailCall, pc, text + "    return;\n"));
    }
}

void Builder::jump(std::vector<Piece> &out, std::uint32_t pc, const psprecomp::DecodedInstruction &d,
                   const psprecomp::DecodedInstruction &slot) const {
    const std::uint32_t target = ((pc + 4u) & 0xF0000000u) | (d.target << 2u);
    const std::uint32_t return_pc = pc + 8u;
    const bool link = d.kind == Kind::Jal;
    if (link) out.push_back(make(PieceKind::Code, pc, "    ctx.set_gpr(31, " + hex32(pc + 8u) + "u);\n"));
    out.push_back(instruction_piece(slot, pc + 4u, false));
    if (!link) {
        edge(out, pc, target, "    ", false);
    } else if (target == kDeflateEntry) {
        out.push_back(make(PieceKind::Exit, pc, "    ctx.pc = 0x08B648B0u;\n    return;\n"));
    } else if (target == kNativeCollision) {
        native_call(out, pc, kNativeCollision, "    ctx.pc = 0x088B1554u;\n");
    } else if (input_.entry_labels.contains(target)) {
        out.push_back(goto_piece(pc, target, "    ", false));
    } else if (target == kNativeVfpu) {
        native_call(out, pc, kNativeVfpu, "    ctx.pc = " + hex32(target) + "u;\n");
    } else if (input_.import_stubs != nullptr && input_.import_stubs->contains(target)) {
        out.push_back(make(PieceKind::Exit, pc, "    ctx.pc = " + hex32(target) + "u;\n    return;\n"));
    } else {
        const bool direct = direct_unit(target);
        const std::string call = direct ? chain_expression(target) : "rt.invoke_chained_call(ctx, &aot_mem)";
        std::string text = direct ? "" : "    ctx.pc = " + hex32(target) + "u;\n";
        if (input_.entry_labels.contains(return_pc)) {
            Piece piece = make(PieceKind::CallReturn, pc,
                               text + "    if (" + call + " && ctx.pc == " + hex32(return_pc) + "u) goto " +
                                   label_name(return_pc) + ";\n    return;\n");
            piece.target = return_pc;
            out.push_back(std::move(piece));
        } else {
            out.push_back(make(PieceKind::TailCall, pc, text + "    (void)" + call + ";\n    return;\n"));
        }
    }
}

void Builder::register_jump(std::vector<Piece> &out, std::uint32_t pc, const psprecomp::DecodedInstruction &d,
                            const psprecomp::DecodedInstruction &slot) const {
    const std::uint32_t link = d.rd == 0u ? 31u : d.rd;
    const bool jalr = d.kind == Kind::Jalr;
    out.push_back(make(PieceKind::Scaffold, pc, "    jump_target = " + reg(d.rs) + ";\n"));
    if (jalr)
        out.push_back(make(PieceKind::Code, pc, "    ctx.set_gpr(" + std::to_string(link) + ", " + hex32(pc + 8u) + "u);\n"));
    out.push_back(instruction_piece(slot, pc + 4u, false));
    if (jalr && pc == kNativeVfpuIndirect) {
        native_call(out, pc, kNativeVfpu, "    ctx.pc = jump_target;\n");
    } else if (jalr) {
        const std::uint32_t return_pc = pc + 8u;
        const std::string text = "    ctx.pc = jump_target;\n";
        if (input_.entry_labels.contains(return_pc)) {
            Piece piece = make(PieceKind::CallReturn, pc,
                               text + "    if (rt.invoke_chained_call(ctx, &aot_mem) && ctx.pc == " + hex32(return_pc) +
                                   "u) goto " + label_name(return_pc) + ";\n    return;\n");
            piece.target = return_pc;
            out.push_back(std::move(piece));
        } else {
            out.push_back(make(PieceKind::TailCall, pc, text + "    (void)rt.invoke_chained_call(ctx, &aot_mem);\n    return;\n"));
        }
    } else {
        out.push_back(make(PieceKind::Dispatch, pc,
                           "    local_pc = jump_target;\n"
                           "    if (++local_transfers < 256u) { entry_id = 0u; goto LOCAL_DISPATCH; }\n"
                           "    ctx.pc = jump_target;\n"
                           "    return;\n"));
    }
}

Block Builder::block(std::uint32_t start) const {
    Block block;
    block.label = start;
    auto &out = block.pieces;
    std::uint32_t pc = start;
    while (input_.instructions.contains(pc)) {
        if (pc != start && input_.entry_labels.contains(pc)) {
            out.push_back(goto_piece(pc, pc, "    ", false));
            break;
        }
        if (pc == kDeflateHotLoop) {
            out.push_back(make(PieceKind::Code, pc, kDeflateHookText));
            out.push_back(goto_piece(pc, kDeflateHotLoopExit, "    ", false));
            break;
        }
        if (pc == kCollisionReturn) out.push_back(make(PieceKind::Code, pc, kCollisionHookText));

        const auto decoded = decode_as_upstream(memory_.load32(pc));
        if (decoded.has_delay_slot()) {
            const auto slot = decode_as_upstream(memory_.load32(pc + 4u));
            if (slot.is_control_flow()) {
                out.push_back(make(PieceKind::Exit, pc,
                                   "    rt.unsupported(" + hex32(pc + 4u) + "u, " + hex32(slot.word) +
                                       "u, \"control flow in delay slot\"); return;\n"));
            } else if (is_branch(decoded.kind)) {
                branch(out, pc, decoded, slot);
            } else if (decoded.kind == Kind::J || decoded.kind == Kind::Jal) {
                jump(out, pc, decoded, slot);
            } else {
                register_jump(out, pc, decoded, slot);
            }
            break;
        }
        if (decoded.kind == Kind::Syscall || decoded.kind == Kind::Vfpu || decoded.kind == Kind::Unsupported) {
            out.push_back(make(PieceKind::Exit, pc,
                               "    rt.unsupported(" + hex32(pc) + "u, " + hex32(decoded.word) + "u, \"" +
                                   cpp_escape(decoded.mnemonic) + " not lowered yet\"); return;\n"));
            break;
        }
        out.push_back(instruction_piece(decoded, pc, false));
        const std::uint32_t next = pc + 4u;
        if (!input_.instructions.contains(next)) {
            out.push_back(make(PieceKind::Exit, pc, "    ctx.pc = " + hex32(next) + "u; return;\n"));
            break;
        }
        if (input_.entry_labels.contains(next)) {
            out.push_back(goto_piece(pc, next, "    ", false));
            break;
        }
        pc = next;
    }
    return block;
}

}  // namespace

UnitIr build_unit_ir(const UnitInput &input, const psprecomp::GuestMemory &memory) {
    UnitIr unit;
    unit.name = input.name;
    unit.entry_labels = input.entry_labels;
    const Builder builder(input, memory);
    for (const std::uint32_t label : input.entry_labels) unit.blocks.push_back(builder.block(label));
    return unit;
}

std::string generated_unit_cpp_name(std::uint32_t unit) {
    std::ostringstream name;
    name << "recomp_unit_" << std::setfill('0') << std::setw(4) << unit;
    return name.str();
}

std::string generated_unit_cpp_entry_name(std::uint32_t unit) { return generated_unit_cpp_name(unit) + "_entry"; }

std::string label_name(std::uint32_t pc) { return "L_" + hex32(pc).substr(2); }

}  // namespace vcsnx::codegen
```

- [ ] **Step 5: `render_classic.{hpp,cpp}`**

```cpp
#pragma once
// The original generator's text for a unit, byte for byte, before the text passes (2026-10-15, fps stage 3).

#include "unit_ir.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace vcsnx::codegen {

// Who wrote one line of render_classic()'s text: a piece (its block's label and index), or nobody (piece -1).
struct LineOwner {
    std::uint32_t block{};
    int piece{-1};
    std::uint32_t pc{};
};

// The entry table, the entry function's head and dispatcher, each block, the plain wrapper. `owners`, when given,
// gets one entry per line of the text.
[[nodiscard]] std::string render_classic(const UnitIr &unit, std::vector<LineOwner> *owners = nullptr);

// The parts render_fast() shares.
[[nodiscard]] std::map<std::uint32_t, std::uint32_t> entry_ids(const UnitIr &unit);   // label -> case id (1..N)
[[nodiscard]] std::string entry_head(const UnitIr &unit);       // table, signature, the four locals
[[nodiscard]] std::string dispatch_open(const UnitIr &unit);    // LOCAL_DISPATCH up to "switch (entry_id) {"
[[nodiscard]] std::string dispatch_close();                     // the default arm and the closing braces
[[nodiscard]] std::string unit_wrapper(const UnitIr &unit);     // recomp_unit_XXXX(Runtime &, AllegrexContext &)

}  // namespace vcsnx::codegen
```

```cpp
#include "render_classic.hpp"

#include "psprecomp/common.hpp"

#include <algorithm>
#include <sstream>

namespace vcsnx::codegen {
namespace {

// The original generator's dense-dispatch bound. 16 KiB units need at most 4096 slots.
constexpr std::uint64_t kMaximumDenseSlots = 8192u;

std::uint32_t dense_base(const UnitIr &unit) { return *unit.entry_labels.begin(); }
std::uint32_t dense_span(const UnitIr &unit) { return *unit.entry_labels.rbegin() - dense_base(unit) + 4u; }

void note_lines(std::vector<LineOwner> *owners, const std::string &text, const LineOwner &owner) {
    if (owners == nullptr) return;
    owners->insert(owners->end(), static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')), owner);
}

}  // namespace

std::map<std::uint32_t, std::uint32_t> entry_ids(const UnitIr &unit) {
    std::map<std::uint32_t, std::uint32_t> ids;
    std::uint32_t next = 1u;
    for (const auto label : unit.entry_labels) ids[label] = next++;
    return ids;
}

std::string entry_head(const UnitIr &unit) {
    if (unit.entry_labels.empty() || static_cast<std::uint64_t>(dense_span(unit)) / 4u > kMaximumDenseSlots)
        throw psprecomp::Error(unit.name + ": its entries do not fit the dense dispatcher");
    const std::uint32_t base = dense_base(unit);
    const std::uint32_t span = dense_span(unit);
    const auto ids = entry_ids(unit);
    std::ostringstream body;
    body << "static const std::uint16_t kEntryIds_" << unit.name << "[" << (span / 4u) << "] = {";
    for (std::uint32_t offset = 0u; offset < span; offset += 4u) {
        const auto found = ids.find(base + offset);
        if ((offset / 4u) % 32u == 0u) body << "\n   ";
        body << ' ' << (found != ids.end() ? found->second : 0u) << ',';
    }
    body << "\n};\n";
    body << "void " << unit.name
         << "_entry(Runtime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, GuestMemory::AotFastView &aot_mem) {\n"
         << "    std::uint32_t jump_target = 0u;\n"
         << "    std::uint32_t local_transfers = 0u;\n"
         << "    std::uint32_t local_pc = ctx.pc;\n"
         << "    std::uint32_t entry_id = direct_entry_id;\n";
    return body.str();
}

std::string dispatch_open(const UnitIr &unit) {
    std::ostringstream body;
    body << "LOCAL_DISPATCH:\n"
         << "    {\n"
         << "    if (entry_id == 0u) {\n"
         << "        const std::uint32_t entry_delta = local_pc - " << psprecomp::hex32(dense_base(unit)) << "u;\n"
         << "        entry_id = (entry_delta < " << dense_span(unit) << "u && (entry_delta & 3u) == 0u) ? kEntryIds_"
         << unit.name << "[entry_delta >> 2u] : 0u;\n"
         << "    }\n"
         << "    switch (entry_id) {\n";
    return body.str();
}

std::string dispatch_close() {
    return "    default:\n"
           "        if (local_transfers == 0u) rt.unsupported(ctx.pc, 0u, \"invalid internal function entry\");\n"
           "        else ctx.pc = local_pc;\n"
           "        return;\n"
           "    }\n"
           "    }\n";
}

std::string unit_wrapper(const UnitIr &unit) {
    return "void " + unit.name + "(Runtime &rt, AllegrexContext &ctx) {\n"
           "    auto aot_mem = rt.memory().aot_fast_view();\n"
           "    " + unit.name + "_entry(rt, ctx, 0u, aot_mem);\n}\n\n";
}

std::string render_classic(const UnitIr &unit, std::vector<LineOwner> *owners) {
    std::string text = entry_head(unit) + dispatch_open(unit);
    for (const auto &[label, id] : entry_ids(unit))
        text += "    case " + std::to_string(id) + "u: goto " + label_name(label) + ";\n";
    text += dispatch_close();
    note_lines(owners, text, {});
    for (const Block &block : unit.blocks) {
        const std::string label_line = label_name(block.label) + ":\n";
        text += label_line;
        note_lines(owners, label_line, {});
        for (std::size_t i = 0; i < block.pieces.size(); ++i) {
            const Piece &piece = block.pieces[i];
            text += piece.text;
            note_lines(owners, piece.text, LineOwner{block.label, static_cast<int>(i), piece.pc});
        }
    }
    const std::string tail = "}\n\n" + unit_wrapper(unit);
    text += tail;
    note_lines(owners, tail, {});
    return text;
}

}  // namespace vcsnx::codegen
```

- [ ] **Step 6: que pase**

En `cmake/vcsnx_codegen.cmake`, en la lista de `vcsnx_codegen_core`: fuera `emit_unit.cpp`, dentro `unit_ir.cpp` y
`render_classic.cpp`. `git rm tools/vcsnx_codegen/emit_unit.hpp tools/vcsnx_codegen/emit_unit.cpp`.

En `auto_generate.cpp`:
- `#include "emit_unit.hpp"` → `#include "render_classic.hpp"` y `#include "unit_ir.hpp"`;
- `#include "instruction_text.hpp"` se queda (lo usa el registro para `cpp_escape`);
- `write_import_wrappers` (líneas 1234-1246 del original) se copia a su espacio de nombres anónimo:
  `sed -n '1234,1246p' "$U"` pegado tras `unit_suffix`;
- antes del bucle de unidades:

```cpp
    // VCSNX: a fixed call into a unit that was not generated takes the generic chain (spec §2.2).
    std::set<std::uint32_t> generated_units;
    for (const auto &unit : units) generated_units.insert(unit.bucket);
```

- `unit_file` recibe `const UnitInput &` y su línea de texto pasa a ser
  `out << lower_unit_text(render_classic(build_unit_ir(input, memory)));`;
- el `GeneratedFunctionInput input{...}` del bucle pasa a `const UnitInput input{..., &direct_entry_ids, &import_stubs, &generated_units};`.

Run:
```bash
cmake --build --preset mac --target test_unit_ir vcsnx_codegen 2>&1 | grep -E "error|warning: unused" | head
build/mac/bin/test_unit_ir
```
Expected: 8 líneas `ok`.

- [ ] **Step 7: mismo corpus que la tarea 1, salvo el arreglo de unidades**

```bash
rm -rf .cache/codegen/classic && build/mac/bin/vcsnx_codegen "$EBOOT" --classic .cache/codegen/classic 2>/dev/null | tail -1
python3 -I tools/compare_trees.py .cache/codegen/classic-t1 .cache/codegen/classic
python3 -I tools/compare_codegen.py .cache/upstream/profiles/vcs/generated .cache/codegen/classic
```
Expected:
- frente a la tarea 1: `identical=234 different=3`, con different `0219 0231 0232`;
- frente al publicado: `identical=233 different=4`, con `0076 0092 0098 0102`.

- [ ] **Step 8: commit**

Verificación previa (Global Constraints), y luego:
```bash
git add -A tools/vcsnx_codegen tests/codegen cmake/vcsnx_codegen.cmake cmake/vcsnx_tests.cmake
git commit -m "refactor(codegen): emit units through blocks of pieces

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 3: los parches del original

**Files:**
- Create: `tools/vcsnx_codegen/patches.hpp`, `patches.cpp`, `upstream_patches.cpp`
- Create: `tests/codegen/test_patches.cpp`
- Create: `tools/extract_codegen_patches.py`, `tools/tests/test_extract_codegen_patches.py`
- Modify: `tools/vcsnx_codegen/auto_generate.{hpp,cpp}`, `main.cpp`, `cmake/vcsnx_codegen.cmake`, `cmake/vcsnx_tests.cmake`

**Interfaces:**
- Consumes: `UnitIr`, `Piece`, `LineOwner`, `render_classic(unit, &owners)` (tarea 2).
- Produces:
  - `PatchOp { Include, Prelude, Before, After, Replace }`;
  - `Patch { std::uint32_t unit, PatchOp op, std::uint32_t block, std::uint32_t index, std::uint32_t pc, const char *text }`;
  - `const std::vector<Patch> &upstream_patches()`;
  - `void apply_patches(UnitIr &, std::uint32_t bucket, const std::vector<Patch> &)`;
  - `std::string patch_lines(std::uint32_t bucket, PatchOp, const std::vector<Patch> &)`;
  - `Options::patches` (por defecto `true`) y `Options::line_map`;
  - en la línea de comandos, `--no-patches` y `--line-map`;
  - el formato de `.lines`: una línea por línea del `.cpp`, `-` o `<block %08X> <piece> <pc %08X>`.

- [ ] **Step 1: prueba de `apply_patches`**

`tests/codegen/test_patches.cpp`:

```cpp
// Upstream's hand edits applied to a unit's pieces (tools/vcsnx_codegen/patches.hpp).
#include "patches.hpp"
#include "test_support.hpp"

#include "psprecomp/common.hpp"

namespace {

using namespace vcsnx::codegen;
using vcsnx_test::require;

Piece code(std::uint32_t pc, const char *text, bool conditional = false) {
    Piece piece;
    piece.kind = PieceKind::Code;
    piece.pc = pc;
    piece.text = text;
    piece.conditional = conditional;
    piece.instruction = true;
    return piece;
}

UnitIr unit() {
    UnitIr ir;
    ir.name = "recomp_unit_0007";
    ir.entry_labels = {0x08900000u};
    Block block;
    block.label = 0x08900000u;
    block.pieces = {code(0x08900000u, "    a;\n"), code(0x08900004u, "    b;\n", true), code(0x08900008u, "    c;\n")};
    block.pieces[1].fast_text = "    fast b;\n";
    ir.blocks.push_back(block);
    return ir;
}

std::string texts(const UnitIr &ir) {
    std::string out;
    for (const Piece &piece : ir.blocks[0].pieces) out += piece.text;
    return out;
}

bool throws(const std::vector<Patch> &patches) {
    UnitIr ir = unit();
    try {
        apply_patches(ir, 7u, patches);
    } catch (const psprecomp::Error &) {
        return true;
    }
    return false;
}

}  // namespace

int main() {
    return vcsnx_test::run({
        {"before, after and replace land where they say, in order", [] {
             UnitIr ir = unit();
             apply_patches(ir, 7u,
                           {{7u, PatchOp::Before, 0x08900000u, 1u, 0x08900004u, "    p1;\n"},
                            {7u, PatchOp::Before, 0x08900000u, 1u, 0x08900004u, "    p2;\n"},
                            {7u, PatchOp::After, 0x08900000u, 1u, 0x08900004u, "    p3;\n"},
                            {7u, PatchOp::After, 0x08900000u, 1u, 0x08900004u, "    p4;\n"},
                            {7u, PatchOp::Replace, 0x08900000u, 2u, 0x08900008u, "    C;\n"}});
             require(texts(ir) == "    a;\n    p1;\n    p2;\n    b;\n    p3;\n    p4;\n    C;\n", texts(ir));
         }},
        {"an inserted piece takes its anchor's pc and condition", [] {
             UnitIr ir = unit();
             apply_patches(ir, 7u, {{7u, PatchOp::Before, 0x08900000u, 1u, 0x08900004u, "    p;\n"}});
             const Piece &p = ir.blocks[0].pieces[1];
             require(p.kind == PieceKind::Code && p.pc == 0x08900004u && p.conditional && p.patched && !p.instruction, "piece");
         }},
        {"a replaced piece drops its fast text", [] {
             UnitIr ir = unit();
             apply_patches(ir, 7u, {{7u, PatchOp::Replace, 0x08900000u, 1u, 0x08900004u, "    B;\n"}});
             require(ir.blocks[0].pieces[1].fast_text.empty() && ir.blocks[0].pieces[1].patched, "fast text");
         }},
        {"other units' patches are left alone", [] {
             UnitIr ir = unit();
             apply_patches(ir, 7u, {{8u, PatchOp::Before, 0x08900000u, 0u, 0x08900000u, "    p;\n"}});
             require(ir.blocks[0].pieces.size() == 3u, "untouched");
         }},
        {"a moved anchor stops the generator", [] {
             require(throws({{7u, PatchOp::Before, 0x08900000u, 1u, 0x08900008u, "    p;\n"}}), "wrong pc");
             require(throws({{7u, PatchOp::After, 0x08900000u, 9u, 0x08900004u, "    p;\n"}}), "no such piece");
             require(throws({{7u, PatchOp::Before, 0x08A00000u, 0u, 0x08900000u, "    p;\n"}}), "no such block");
         }},
        {"file lines come out in order", [] {
             const std::vector<Patch> patches{{7u, PatchOp::Include, 0u, 0u, 0u, "#include \"a.hpp\"\n"},
                                              {7u, PatchOp::Prelude, 0u, 0u, 0u, "static int x;\n"},
                                              {7u, PatchOp::Include, 0u, 0u, 0u, "#include \"b.hpp\"\n"}};
             require(patch_lines(7u, PatchOp::Include, patches) == "#include \"a.hpp\"\n#include \"b.hpp\"\n", "include");
             require(patch_lines(7u, PatchOp::Prelude, patches) == "static int x;\n", "prelude");
         }},
    });
}
```

`cmake/vcsnx_tests.cmake`: `vcsnx_add_codegen_test(test_patches)`.

- [ ] **Step 2: que falle**

Run: `cmake --build --preset mac --target test_patches 2>&1 | grep -m1 error`
Expected: `'patches.hpp' file not found`.

- [ ] **Step 3: `patches.{hpp,cpp}` y un `upstream_patches.cpp` vacío**

```cpp
#pragma once
// Upstream's hand edits to its published corpus, re-applied by vcsnx_codegen in both modes (2026-10-15, fps stage
// 3). upstream_patches.cpp holds them; tools/extract_codegen_patches.py writes it from the published corpus.

#include "unit_ir.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vcsnx::codegen {

enum class PatchOp {
    Include,   // file lines after #include "generated_units.hpp"
    Prelude,   // file lines after "namespace psprecomp {"
    Before,    // a Code piece before piece `index` of block `block`
    After,     // a Code piece after it
    Replace,   // new text for that Code piece
};

struct Patch {
    std::uint32_t unit{};      // generated_unit_XXXX
    PatchOp op{};
    std::uint32_t block{};     // the block's label (Before, After, Replace)
    std::uint32_t index{};     // the piece, as build_unit_ir() made the block
    std::uint32_t pc{};        // that piece's pc; checked, so an anchor that moved stops the generator
    const char *text{};        // whole lines, each ending in '\n'
};

[[nodiscard]] const std::vector<Patch> &upstream_patches();

// Applies `bucket`'s Before, After and Replace patches. Throws psprecomp::Error when an anchor is not where the
// patch says or a Replace targets a piece that is not Code.
void apply_patches(UnitIr &unit, std::uint32_t bucket, const std::vector<Patch> &patches);

// `bucket`'s Include or Prelude lines, in order.
[[nodiscard]] std::string patch_lines(std::uint32_t bucket, PatchOp op, const std::vector<Patch> &patches);

}  // namespace vcsnx::codegen
```

```cpp
#include "patches.hpp"

#include "psprecomp/common.hpp"

#include <algorithm>
#include <map>

namespace vcsnx::codegen {
namespace {

Piece patch_piece(const Piece &anchor, const char *text) {
    Piece piece;
    piece.kind = PieceKind::Code;
    piece.pc = anchor.pc;
    piece.text = text;
    piece.conditional = anchor.conditional;
    piece.patched = true;
    return piece;
}

std::string where(std::uint32_t bucket, const Patch &patch) {
    return "patch for unit " + std::to_string(bucket) + " at " + label_name(patch.block) + " piece " +
           std::to_string(patch.index);
}

bool piece_patch(const Patch &patch) {
    return patch.op == PatchOp::Before || patch.op == PatchOp::After || patch.op == PatchOp::Replace;
}

}  // namespace

void apply_patches(UnitIr &unit, std::uint32_t bucket, const std::vector<Patch> &patches) {
    std::map<std::uint32_t, std::vector<const Patch *>> by_block;
    for (const Patch &patch : patches)
        if (patch.unit == bucket && piece_patch(patch)) by_block[patch.block].push_back(&patch);
    for (const auto &[label, list] : by_block) {
        const auto block = std::find_if(unit.blocks.begin(), unit.blocks.end(),
                                        [label = label](const Block &b) { return b.label == label; });
        if (block == unit.blocks.end()) throw psprecomp::Error(where(bucket, *list.front()) + ": no such block");
        const std::vector<Piece> &old = block->pieces;
        for (const Patch *patch : list) {
            if (patch->index >= old.size() || old[patch->index].pc != patch->pc)
                throw psprecomp::Error(where(bucket, *patch) + ": the anchor is not at " + psprecomp::hex32(patch->pc));
            if (patch->op == PatchOp::Replace && old[patch->index].kind != PieceKind::Code)
                throw psprecomp::Error(where(bucket, *patch) + ": only Code pieces can be replaced");
        }
        std::vector<Piece> pieces;
        for (std::size_t i = 0; i < old.size(); ++i) {
            for (const Patch *patch : list)
                if (patch->op == PatchOp::Before && patch->index == i) pieces.push_back(patch_piece(old[i], patch->text));
            Piece current = old[i];
            for (const Patch *patch : list) {
                if (patch->op != PatchOp::Replace || patch->index != i) continue;
                current.text = patch->text;
                current.fast_text.clear();
                current.patched = true;
            }
            pieces.push_back(std::move(current));
            for (const Patch *patch : list)
                if (patch->op == PatchOp::After && patch->index == i) pieces.push_back(patch_piece(old[i], patch->text));
        }
        block->pieces = std::move(pieces);
    }
}

std::string patch_lines(std::uint32_t bucket, PatchOp op, const std::vector<Patch> &patches) {
    std::string text;
    for (const Patch &patch : patches)
        if (patch.unit == bucket && patch.op == op) text += patch.text;
    return text;
}

}  // namespace vcsnx::codegen
```

`upstream_patches.cpp` provisional (el paso 9 lo reescribe):

```cpp
#include "patches.hpp"

namespace vcsnx::codegen {

const std::vector<Patch> &upstream_patches() {
    static const std::vector<Patch> patches;
    return patches;
}

}  // namespace vcsnx::codegen
```

En `cmake/vcsnx_codegen.cmake`, añadir `patches.cpp` y `upstream_patches.cpp` a `vcsnx_codegen_core`.

- [ ] **Step 4: que pase**

Run: `cmake --build --preset mac --target test_patches && build/mac/bin/test_patches`
Expected: 6 líneas `ok`.

- [ ] **Step 5: prueba de la herramienta de extracción**

`tools/tests/test_extract_codegen_patches.py`:

```python
"""Tests for tools/extract_codegen_patches.py (stdlib unittest). Run: python3 -I tools/tests/test_extract_codegen_patches.py"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from extract_codegen_patches import ExtractError, Owner, Patch, cpp_source, unit_patches  # noqa: E402

GEN = [
    '#include "psprecomp/runtime.hpp"',      # 0
    '#include "generated_units.hpp"',        # 1
    "namespace psprecomp {",                 # 2
    "L_08900000:",                           # 3
    "    a;",                                # 4  piece 0
    "    b1;",                               # 5  piece 1
    "    b2;",                               # 6  piece 1
    "    c;",                                # 7  piece 2
    "}",                                     # 8
]
B = 0x08900000
OWNERS = [None, None, None, None, Owner(B, 0, B), Owner(B, 1, B + 4), Owner(B, 1, B + 4), Owner(B, 2, B + 8), None]


class ExtractTest(unittest.TestCase):
    def test_file_lines_after_the_include_and_the_namespace(self) -> None:
        pub = GEN[:2] + ['#include "vcs_config.hpp"'] + GEN[2:3] + ["static int x;"] + GEN[3:]
        self.assertEqual(unit_patches(7, GEN, OWNERS, pub), [
            Patch(7, "Include", 0, 0, 0, '#include "vcs_config.hpp"\n'),
            Patch(7, "Prelude", 0, 0, 0, "static int x;\n"),
        ])

    def test_an_insertion_before_a_piece(self) -> None:
        pub = GEN[:5] + ["    p;"] + GEN[5:]
        self.assertEqual(unit_patches(7, GEN, OWNERS, pub), [Patch(7, "Before", B, 1, B + 4, "    p;\n")])

    def test_an_insertion_after_the_last_piece_of_a_block(self) -> None:
        pub = GEN[:8] + ["    p;"] + GEN[8:]
        self.assertEqual(unit_patches(7, GEN, OWNERS, pub), [Patch(7, "After", B, 2, B + 8, "    p;\n")])

    def test_a_whole_piece_replaced(self) -> None:
        pub = GEN[:5] + ["    B;"] + GEN[7:]
        self.assertEqual(unit_patches(7, GEN, OWNERS, pub), [Patch(7, "Replace", B, 1, B + 4, "    B;\n")])

    def test_half_a_piece_replaced_is_refused(self) -> None:
        pub = GEN[:5] + ["    B1;"] + GEN[6:]
        with self.assertRaises(ExtractError):
            unit_patches(7, GEN, OWNERS, pub)

    def test_the_source_holds_raw_strings(self) -> None:
        source = cpp_source([Patch(7, "Before", B, 1, B + 4, '    f("x");\n')])
        self.assertIn('{7u, PatchOp::Before, 0x08900000u, 1u, 0x08900004u, R"VCSNX(    f("x");\n)VCSNX"},', source)


if __name__ == "__main__":
    unittest.main()
```

Run: `python3 -I tools/tests/test_extract_codegen_patches.py`
Expected: `ModuleNotFoundError: No module named 'extract_codegen_patches'`.

- [ ] **Step 6: `tools/extract_codegen_patches.py`**

```python
"""Upstream's hand edits to its published corpus, as vcsnx_codegen patches (fps stage 3, stdlib only).

Usage: python3 -I tools/extract_codegen_patches.py <published dir> <unpatched dir> <output .cpp>
<unpatched dir> is `vcsnx_codegen <EBOOT> --classic <dir> --no-patches --line-map`: beside each
generated_unit_XXXX.cpp, generated_unit_XXXX.lines names the piece that wrote every line ("-" for none, else
"<block hex> <piece> <pc hex>"). Each difference must be an insertion after the file's generated_units include or
its namespace line, an insertion between pieces, or the replacement of whole pieces' lines by one patch; anything
else stops the tool with the line numbers, to be handled by hand.
"""
from __future__ import annotations

import argparse
import difflib
import sys
from dataclasses import dataclass
from pathlib import Path

INCLUDE_ANCHOR = '#include "generated_units.hpp"'
PRELUDE_ANCHOR = "namespace psprecomp {"
DELIMITER = "VCSNX"


class ExtractError(Exception):
    """A difference that is not one of the patch shapes vcsnx_codegen applies."""


@dataclass(frozen=True)
class Owner:
    block: int
    index: int
    pc: int


@dataclass(frozen=True)
class Patch:
    unit: int
    op: str
    block: int
    index: int
    pc: int
    text: str


def read_owners(path: Path) -> list[Owner | None]:
    owners: list[Owner | None] = []
    for line in path.read_text().splitlines():
        if line == "-":
            owners.append(None)
            continue
        block, index, pc = line.split()
        owners.append(Owner(int(block, 16), int(index), int(pc, 16)))
    return owners


def _starts_piece(owners: list[Owner | None], i: int) -> bool:
    return i < len(owners) and owners[i] is not None and (i == 0 or owners[i - 1] != owners[i])


def _ends_piece(owners: list[Owner | None], i: int) -> bool:
    return 0 <= i < len(owners) and owners[i] is not None and (i + 1 == len(owners) or owners[i + 1] != owners[i])


def unit_patches(unit: int, generated: list[str], owners: list[Owner | None], published: list[str]) -> list[Patch]:
    """The patches that turn `generated` (with its line owners) into `published`."""
    if len(generated) != len(owners):
        raise ExtractError(f"unit {unit:04d}: {len(generated)} lines but {len(owners)} owners")
    patches: list[Patch] = []
    matcher = difflib.SequenceMatcher(None, generated, published, autojunk=False)
    for tag, i1, i2, j1, j2 in matcher.get_opcodes():
        if tag == "equal":
            continue
        text = "".join(line + "\n" for line in published[j1:j2])
        where = f"unit {unit:04d} lines {i1 + 1}-{i2} (published {j1 + 1}-{j2})"
        if tag == "insert":
            previous = generated[i1 - 1] if i1 > 0 else ""
            if previous == INCLUDE_ANCHOR:
                patches.append(Patch(unit, "Include", 0, 0, 0, text))
            elif previous == PRELUDE_ANCHOR:
                patches.append(Patch(unit, "Prelude", 0, 0, 0, text))
            elif _starts_piece(owners, i1):
                owner = owners[i1]
                patches.append(Patch(unit, "Before", owner.block, owner.index, owner.pc, text))
            elif _ends_piece(owners, i1 - 1):
                owner = owners[i1 - 1]
                patches.append(Patch(unit, "After", owner.block, owner.index, owner.pc, text))
            else:
                raise ExtractError(f"{where}: an insertion inside a piece")
            continue
        # replace / delete: whole lines of exactly one piece
        span = owners[i1:i2]
        first = span[0]
        if first is None or any(owner != first for owner in span) or not _starts_piece(owners, i1) \
                or not _ends_piece(owners, i2 - 1):
            raise ExtractError(f"{where}: a {tag} that is not one whole piece")
        patches.append(Patch(unit, "Replace", first.block, first.index, first.pc, text))
    return patches


def cpp_source(patches: list[Patch]) -> str:
    """upstream_patches.cpp for `patches`."""
    lines = [
        "// Upstream's hand edits to its published generated corpus (PSPRecomp f6e7d41, MIT: LICENSE.upstream),",
        "// written by tools/extract_codegen_patches.py. vcsnx_codegen applies them in both modes. Do not edit by hand.",
        '#include "patches.hpp"',
        "",
        "namespace vcsnx::codegen {",
        "",
        "const std::vector<Patch> &upstream_patches() {",
        "    static const std::vector<Patch> patches = {",
    ]
    for p in patches:
        if f"){DELIMITER}\"" in p.text:
            raise ExtractError(f"unit {p.unit:04d}: the patch text holds the raw-string delimiter")
        lines.append(f'        {{{p.unit}u, PatchOp::{p.op}, 0x{p.block:08X}u, {p.index}u, 0x{p.pc:08X}u, '
                     f'R"{DELIMITER}({p.text}){DELIMITER}"}},')
    lines += ["    };", "    return patches;", "}", "", "}  // namespace vcsnx::codegen", ""]
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Extract upstream's hand edits as vcsnx_codegen patches.")
    parser.add_argument("published", type=Path)
    parser.add_argument("unpatched", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args(argv)
    patches: list[Patch] = []
    try:
        for published in sorted(args.published.glob("generated_unit_*.cpp")):
            generated = args.unpatched / published.name
            unit = int(published.stem.rsplit("_", 1)[1])
            gen_lines = generated.read_text().splitlines()
            pub_lines = published.read_text().splitlines()
            if gen_lines == pub_lines:
                continue
            found = unit_patches(unit, gen_lines, read_owners(generated.with_suffix(".lines")), pub_lines)
            print(f"unit {unit:04d}: {len(found)} patches")
            patches += found
    except ExtractError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    args.output.write_text(cpp_source(patches))
    print(f"wrote {len(patches)} patches to {args.output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
```

Run: `python3 -I tools/tests/test_extract_codegen_patches.py`
Expected: `Ran 6 tests` … `OK`.

- [ ] **Step 7: parches y mapa de líneas en el generador**

`auto_generate.hpp`, en `Options`:

```cpp
    bool patches{true};     // upstream's hand edits (patches.hpp); --no-patches only to extract them again
    bool line_map{false};   // --line-map: generated_unit_XXXX.lines for tools/extract_codegen_patches.py
```

`auto_generate.cpp`: `#include "patches.hpp"` y `#include <cstdio>`, y `unit_file` pasa a ser:

```cpp
// One generated_unit_XXXX.cpp: includes, the unit's function after the text passes, its registration. With
// options.line_map, `owners` gets the owner of every line of the file.
std::string unit_file(const UnitInput &input, const psprecomp::GuestMemory &memory, std::uint32_t bucket,
                      const Options &options, std::size_t &registered_entries, std::vector<LineOwner> &owners) {
    const std::vector<Patch> none;
    const std::vector<Patch> &patches = options.patches ? upstream_patches() : none;
    UnitIr ir = build_unit_ir(input, memory);
    apply_patches(ir, bucket, patches);

    std::ostringstream head;
    head << "#include \"psprecomp/runtime.hpp\"\n#include \"generated_units.hpp\"\n"
         << patch_lines(bucket, PatchOp::Include, patches)
         << "#include <bit>\n#include <cmath>\n#include <cstdint>\n#include <limits>\n\nnamespace psprecomp {\n"
         << patch_lines(bucket, PatchOp::Prelude, patches);
    std::vector<LineOwner> unit_owners;
    const std::string classic = render_classic(ir, options.line_map ? &unit_owners : nullptr);
    const std::string lowered = lower_unit_text(classic);
    std::ostringstream tail;
    tail << "void register_generated_unit_" << bucket << "(Runtime &runtime) {\n";
    tail << "    runtime.register_generated_unit(" << bucket << "u, " << psprecomp::hex32(input.address) << "u, "
         << input.unit_span_bytes << "u, &" << input.name << ", &" << generated_unit_cpp_entry_name(bucket) << ");\n";
    for (const auto label : input.entry_labels) {
        tail << "    runtime.register_function(" << psprecomp::hex32(label) << "u, &" << input.name << ", \""
             << input.name << "\");\n";
        ++registered_entries;
    }
    tail << "}\n} // namespace psprecomp\n";

    if (options.line_map) {
        const auto lines = [](const std::string &text) {
            return static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
        };
        if (lines(classic) != lines(lowered)) throw psprecomp::Error(input.name + ": the text passes changed the line count");
        owners.assign(lines(head.str()), LineOwner{});
        owners.insert(owners.end(), unit_owners.begin(), unit_owners.end());
        owners.insert(owners.end(), lines(tail.str()), LineOwner{});
    }
    return head.str() + lowered + tail.str();
}

void write_line_map(const std::filesystem::path &path, const std::vector<LineOwner> &owners) {
    std::string text;
    char line[48];
    for (const LineOwner &owner : owners) {
        if (owner.piece < 0) {
            text += "-\n";
            continue;
        }
        std::snprintf(line, sizeof(line), "%08X %d %08X\n", owner.block, owner.piece, owner.pc);
        text += line;
    }
    (void)write_text_if_changed(path, text);
}
```

En el bucle de unidades:

```cpp
        std::vector<LineOwner> owners;
        rewritten_units += write_text_if_changed(path, unit_file(input, memory, unit.bucket, options, registered_entries, owners)) ? 1u : 0u;
        if (options.line_map) write_line_map(output_dir / ("generated_unit_" + suffix_text + ".lines"), owners);
```

Se borra el `(void)options;` del principio de `generate_auto` y se añade `#include <algorithm>`.

`main.cpp`: acepta opciones después de la carpeta.

```cpp
// vcsnx_codegen: the VCS translated code from the player's own EBOOT (2026-10-15, fps stage 3).
//   vcsnx_codegen <EBOOT> --classic <output dir> [--no-patches] [--line-map]
#include "auto_generate.hpp"

#include <exception>
#include <iostream>
#include <string_view>

namespace {

int usage() {
    std::cerr << "usage: vcsnx_codegen <EBOOT> --classic <output dir> [--no-patches] [--line-map]\n";
    return 2;
}

}  // namespace

int main(int argc, char **argv) {
    try {
        if (argc < 4) return usage();
        vcsnx::codegen::Options options;
        if (std::string_view(argv[2]) == "--classic") options.mode = vcsnx::codegen::Mode::Classic;
        else return usage();
        for (int i = 4; i < argc; ++i) {
            const std::string_view flag = argv[i];
            if (flag == "--no-patches") options.patches = false;
            else if (flag == "--line-map") options.line_map = true;
            else return usage();
        }
        return vcsnx::codegen::generate_auto(argv[1], argv[3], options);
    } catch (const std::exception &error) {
        std::cerr << "vcsnx_codegen error: " << error.what() << "\n";
        return 1;
    }
}
```

- [ ] **Step 8: extraer los parches**

```bash
cmake --build --preset mac --target vcsnx_codegen 2>&1 | grep -E "error" | head
rm -rf .cache/codegen/unpatched
build/mac/bin/vcsnx_codegen "$EBOOT" --classic .cache/codegen/unpatched --no-patches --line-map 2>/dev/null | tail -1
python3 -I tools/extract_codegen_patches.py .cache/upstream/profiles/vcs/generated .cache/codegen/unpatched tools/vcsnx_codegen/upstream_patches.cpp
```

Expected: líneas `unit 0076: N patches`, `unit 0092: …`, `unit 0098: …` y `unit 0102: …`; luego
`wrote N patches`; ningún `error:`. Si sale `error:`, se revisa ese trozo a mano y la decisión va al ledger. Puede
pasar, por ejemplo, con una sustitución que difflib agrupa con la línea vecina. En ese caso se escribe el parche a mano
en el mismo formato.

Se revisa `upstream_patches.cpp`: solo código del original (llamadas a `vcs::`, `get_effective_aspect_ratio`,
comentarios), nada que no esté en el diff del publicado.

- [ ] **Step 9: el modo clásico saca el corpus publicado entero**

```bash
cmake --build --preset mac --target vcsnx_codegen 2>&1 | grep -E "error" | head
rm -rf .cache/codegen/classic && build/mac/bin/vcsnx_codegen "$EBOOT" --classic .cache/codegen/classic 2>/dev/null | tail -1
python3 -I tools/compare_codegen.py .cache/upstream/profiles/vcs/generated .cache/codegen/classic
```
Expected: `identical=237 different=0 missing=0 extra=0`.

- [ ] **Step 10: commit**

Verificación previa, y:
```bash
git add tools/vcsnx_codegen tools/extract_codegen_patches.py tools/tests/test_extract_codegen_patches.py tests/codegen/test_patches.cpp cmake/vcsnx_codegen.cmake cmake/vcsnx_tests.cmake
git commit -m "feat(codegen): re-apply upstream's hand edits; classic matches the published corpus

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 4: lecturas, escrituras y registros vivos y sucios

**Files:**
- Create: `tools/vcsnx_codegen/register_flow.hpp`, `register_flow.cpp`, `tests/codegen/test_register_flow.cpp`
- Modify: `cmake/vcsnx_codegen.cmake`, `cmake/vcsnx_tests.cmake`

**Interfaces:**
- Consumes: `UnitIr`, `Block`, `Piece`, `PieceKind`, `label_name` (tarea 2).
- Produces:
  - `RegSet = std::bitset<66>` (0-31 GPR, 32-63 FPR, 64 HI, 65 LO), `kFprBase = 32`, `kHi = 64`, `kLo = 65`;
  - `PieceFlow { RegSet uses, kills, writes; std::vector<std::uint32_t> gotos; bool exits; }`;
  - `PieceFlow piece_flow(const Piece &)`;
  - `UnitFlow { std::map<std::uint32_t, RegSet> live_in; std::vector<std::vector<RegSet>> dirty_before; }`;
  - `UnitFlow analyze_unit(const UnitIr &)`.

Reglas del análisis (las mismas que el spec §2.3, fijadas aquí):
- **Vivos:** los que se pueden leer antes de escribirse.
- **Sucios:** los que pueden haber cambiado desde la última escritura en `ctx`.
- **Se mata un registro** solo con una pieza Code no condicional de una sola sentencia, que empiece por
  `ctx.set_gpr(N, `, `ctx.gpr[N] = `, `ctx.set_fpr_bits(N, `, `ctx.fpr[N] = `, `ctx.hi = ` o `ctx.lo = `.
- **En cada punto donde se escribe en `ctx`** (Exit, TailCall, CallReturn, Dispatch, Code con `return;`), los sucios
  cuentan como leídos. Tienen que tener su valor real en las variables locales.
- **Un despachador, o una llamada que vuelve,** entra en la etiqueta sin nada sucio.
- **Un `goto L_x` dentro del texto de una pieza** (hook o parche) es un salto más.

- [ ] **Step 1: la prueba**

`tests/codegen/test_register_flow.cpp`:

```cpp
// What each piece reads and writes, and the unit's live and dirty registers (tools/vcsnx_codegen/register_flow.hpp).
#include "register_flow.hpp"
#include "test_support.hpp"

#include "psprecomp/common.hpp"

#include <initializer_list>
#include <string>

namespace {

using namespace vcsnx::codegen;
using vcsnx_test::require;

Piece piece(PieceKind kind, std::string text, bool conditional = false, std::uint32_t target = 0u) {
    Piece p;
    p.kind = kind;
    p.pc = 0x08900000u;
    p.text = std::move(text);
    p.conditional = conditional;
    p.target = target;
    return p;
}
Piece code(std::string text, bool conditional = false) { return piece(PieceKind::Code, std::move(text), conditional); }
Piece go(std::uint32_t target, bool conditional = false) {
    return piece(PieceKind::Goto, "    goto " + label_name(target) + ";\n", conditional, target);
}
Piece out() { return piece(PieceKind::Exit, "    ctx.pc = 0x08A00000u; return;\n"); }
Piece call_back(std::uint32_t target) {
    return piece(PieceKind::CallReturn,
                 "    if (rt.invoke_chained_call(ctx, &aot_mem) && ctx.pc == " + psprecomp::hex32(target) + "u) goto " +
                     label_name(target) + ";\n    return;\n",
                 false, target);
}

RegSet regs(std::initializer_list<std::size_t> list) {
    RegSet set;
    for (const std::size_t r : list) set.set(r);
    return set;
}

UnitIr unit_of(std::vector<Block> blocks) {
    UnitIr unit;
    unit.name = "recomp_unit_0000";
    for (const Block &block : blocks) unit.entry_labels.insert(block.label);
    unit.blocks = std::move(blocks);
    return unit;
}

bool throws(const Piece &p) {
    try {
        (void)piece_flow(p);
    } catch (const psprecomp::Error &) {
        return true;
    }
    return false;
}

constexpr std::uint32_t A = 0x08900000u, B = 0x08900010u, C = 0x08900020u;

}  // namespace

int main() {
    return vcsnx_test::run({
        {"a single assignment kills its register and reads its sources", [] {
             const PieceFlow f = piece_flow(code("    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(1));\n"));
             require(f.uses == regs({4}) && f.kills == regs({4}) && f.writes == regs({4}), "addiu");
         }},
        {"a conditional delay slot kills nothing", [] {
             const PieceFlow f = piece_flow(code("    ctx.set_gpr(2, 0u + static_cast<std::uint32_t>(7));\n", true));
             require(f.kills.none() && f.writes == regs({2}), "likely delay slot");
         }},
        {"a block statement kills nothing but says what it may write", [] {
             const PieceFlow f = piece_flow(code(
                 "    { const float fs = ctx.fpr[4]; const float ft = ctx.fpr[6]; if (std::isinf(fs)) ctx.set_fpr_bits(2, "
                 "0x7FC00000u); else ctx.fpr[2] = fs * ft; }\n"));
             require(f.uses == regs({kFprBase + 4, kFprBase + 6}) && f.kills.none() &&
                         f.writes == regs({kFprBase + 2}),
                     "mul.s");
         }},
        {"hi and lo, compound assignments and comparisons", [] {
             const PieceFlow f = piece_flow(code("    { ctx.hi += ctx.gpr[5]; if (ctx.lo == 0u) ctx.gpr[6] = 1u; }\n"));
             require(f.uses == regs({kHi, 5, kLo}) && f.writes == regs({kHi, 6}), "hi/lo");
         }},
        {"fpr_bits reads, set_fpr_bits writes", [] {
             const PieceFlow f = piece_flow(code("    ctx.set_gpr(3, ctx.fpr_bits(7));\n"));
             require(f.uses == regs({kFprBase + 7}) && f.kills == regs({3}), "mfc1");
         }},
        {"$zero is never tracked", [] {
             require(piece_flow(code("    ctx.set_gpr(0, ctx.gpr[0] + 1u);\n")).writes.none(), "zero");
         }},
        {"a goto inside a patch counts as a jump", [] {
             const PieceFlow f = piece_flow(code("    if (vcs::vcs_camera_hook_enabled()) goto L_0898E1BC;\n"));
             require(f.gotos == std::vector<std::uint32_t>{0x0898E1BCu}, "goto");
         }},
        {"what the analysis cannot account for stops the generator", [] {
             require(throws(code("    ctx.cpu_magic = 1u;\n")), "unknown member");
             require(throws(code("    helper(ctx);\n")), "ctx passed whole");
             require(throws(code("    ctx.pc = 0x08900000u;\n")), "ctx.pc in code");
             require(throws(code("    rt.invoke_native_fast_path(0x088B1554u, ctx);\n")), "runtime call in code");
             require(throws(code("    int *p = &ctx.gpr[3];\n")), "address taken");
             require(throws(code("    ctx.set_gpr(3, 1u); return;\n")), "writes and returns");
             require(!throws(code("    ctx.set_fpu_condition(ctx.fpr[1] < ctx.fpr[2]);\n")), "fpu condition is fine");
         }},
        {"a register written before an exit is stored and needs no load", [] {
             const UnitFlow flow = analyze_unit(unit_of({{A, {code("    ctx.set_gpr(4, 1u);\n"), go(B)}}, {B, {out()}}}));
             require(flow.dirty_before[1][0] == regs({4}), "stored at B's exit");
             require(flow.live_in.at(B) == regs({4}) && flow.live_in.at(A).none(), "live");
         }},
        {"a register stored on a path that did not write it must have been loaded", [] {
             // A: branch on $5 to C, else to B. C writes $4 and goes to B. B exits and stores $4.
             const UnitFlow flow = analyze_unit(unit_of({
                 {A, {piece(PieceKind::Scaffold, "    { const bool branch_taken = ctx.gpr[5] == 0u;\n"), go(C, true), go(B)}},
                 {B, {out()}},
                 {C, {code("    ctx.set_gpr(4, 2u);\n"), go(B)}},
             }));
             require(flow.dirty_before[1][0] == regs({4}), "B stores $4");
             require(flow.live_in.at(C).none(), "C writes $4 first");
             require(flow.live_in.at(A) == regs({4, 5}), "A must load $4 for the path that skips C");
         }},
        {"a call stores what is dirty and its return loads what is read next", [] {
             const UnitFlow flow = analyze_unit(unit_of({
                 {A, {code("    ctx.set_gpr(2, 5u);\n"), call_back(B)}},
                 {B, {code("    ctx.set_gpr(3, ctx.gpr[2]);\n"), out()}},
             }));
             require(flow.dirty_before[0][1] == regs({2}), "stored before the call");
             require(flow.live_in.at(B) == regs({2}), "reloaded after it");
             require(flow.live_in.at(A).none(), "nothing loaded at A");
             require(flow.dirty_before[1][1] == regs({3}), "B stores only what it wrote");
         }},
        {"a jump to a label outside the unit stops the generator", [] {
             bool threw = false;
             try {
                 (void)analyze_unit(unit_of({{A, {go(C)}}}));
             } catch (const psprecomp::Error &) {
                 threw = true;
             }
             require(threw, "missing label");
         }},
    });
}
```

`cmake/vcsnx_tests.cmake`: `vcsnx_add_codegen_test(test_register_flow)`.

- [ ] **Step 2: que falle**

Run: `cmake --build --preset mac --target test_register_flow 2>&1 | grep -m1 error`
Expected: `'register_flow.hpp' file not found`.

- [ ] **Step 3: `register_flow.hpp`**

```cpp
#pragma once
// Which PSP registers each piece of a unit reads and writes, and what --fast must read from ctx and write back
// (2026-10-15, fps stage 3). Registers: 0-31 GPR ($zero never tracked), 32-63 FPR, 64 HI, 65 LO. The VFPU and
// fcr31 stay in ctx and are not tracked.

#include "unit_ir.hpp"

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

namespace vcsnx::codegen {

using RegSet = std::bitset<66>;
inline constexpr std::size_t kFprBase = 32u;
inline constexpr std::size_t kHi = 64u;
inline constexpr std::size_t kLo = 65u;

struct PieceFlow {
    RegSet uses;                         // read (or may be read) by the piece
    RegSet kills;                        // always written first: a single unconditional assignment
    RegSet writes;                       // may be written
    std::vector<std::uint32_t> gotos;    // "goto L_x;" inside the text (hooks and patches)
    bool exits{};                        // "return;" inside a Code piece's text
};

// From the piece's text (its fast_text when it has one). Throws psprecomp::Error on what it cannot account for: an
// unknown ctx member, ctx passed whole or its address taken outside a call piece, ctx.pc outside a transfer piece,
// a Runtime call other than memory(), unsupported() and arithmetic_overflow() in Code or Scaffold, a Scaffold that
// writes a register, or a Code piece that writes registers and returns without an @@EXIT_STORE@@ mark.
[[nodiscard]] PieceFlow piece_flow(const Piece &piece);

struct UnitFlow {
    std::map<std::uint32_t, RegSet> live_in;          // per label: read from ctx when a dispatcher or a call enters it
    std::vector<std::vector<RegSet>> dirty_before;    // [block][piece]: written back to ctx at that piece if it leaves
};

// Throws psprecomp::Error when a jump names a label that is not in the unit.
[[nodiscard]] UnitFlow analyze_unit(const UnitIr &unit);

}  // namespace vcsnx::codegen
```

- [ ] **Step 4: `register_flow.cpp`**

```cpp
#include "register_flow.hpp"

#include "psprecomp/common.hpp"

#include <cctype>
#include <initializer_list>
#include <string>
#include <string_view>

namespace vcsnx::codegen {
namespace {

struct Mention {
    std::size_t reg{};
    bool read{};
    bool write{};
    std::size_t at{};
};

bool identifier_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

bool starts_with_any(std::string_view name, std::initializer_list<std::string_view> prefixes) {
    for (const std::string_view prefix : prefixes)
        if (name.starts_with(prefix)) return true;
    return false;
}

// ctx members the translated code may use that hold no GPR, FPR, HI or LO.
bool other_state(std::string_view name) {
    return name == "fcr31" || name == "vfpu" || name == "vfpu_ctrl" || name == "fpu_condition" ||
           name == "set_fpu_condition" ||
           starts_with_any(name, {"read_vfpu", "write_vfpu", "apply_vfpu", "execute_vfpu", "eat_vfpu",
                                  "vfpu_scalar_bits", "set_vfpu_scalar_bits", "fpu_float_to_word"});
}

bool transfer(PieceKind kind) {
    return kind == PieceKind::Goto || kind == PieceKind::Exit || kind == PieceKind::TailCall ||
           kind == PieceKind::CallReturn || kind == PieceKind::Dispatch;
}

bool calls(PieceKind kind) { return kind == PieceKind::TailCall || kind == PieceKind::CallReturn; }

[[noreturn]] void fail(const Piece &piece, const std::string &why) {
    throw psprecomp::Error("register flow at " + psprecomp::hex32(piece.pc) + ": " + why);
}

bool parse_index(std::string_view text, std::size_t &i, std::uint32_t &value) {
    const std::size_t start = i;
    value = 0u;
    while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])) != 0) {
        value = value * 10u + static_cast<std::uint32_t>(text[i] - '0');
        ++i;
    }
    return i > start;
}

// After "ctx.<field>" ends at `i`: assigned ("="), updated ("+=", "<<=", "++"...) or only read.
void access_kind(std::string_view text, std::size_t i, bool &read, bool &write) {
    while (i < text.size() && text[i] == ' ') ++i;
    read = true;
    write = false;
    const auto at = [&](std::size_t k) { return i + k < text.size() ? text[i + k] : '\0'; };
    if ((at(0) == '+' && at(1) == '+') || (at(0) == '-' && at(1) == '-')) {
        write = true;
    } else if (at(0) == '=' && at(1) != '=') {
        read = false;
        write = true;
    } else if (at(1) == '=' && std::string_view("+-*/%&|^").find(at(0)) != std::string_view::npos && at(0) != '\0') {
        write = true;
    } else if (at(2) == '=' && ((at(0) == '<' && at(1) == '<') || (at(0) == '>' && at(1) == '>'))) {
        write = true;
    }
}

std::vector<Mention> scan(const Piece &piece, std::string_view text) {
    std::vector<Mention> out;
    for (std::size_t at = text.find("ctx"); at != std::string_view::npos; at = text.find("ctx", at + 3u)) {
        if (at > 0u && identifier_char(text[at - 1u])) continue;
        const std::size_t after = at + 3u;
        if (after < text.size() && identifier_char(text[after])) continue;
        if (at > 0u && text[at - 1u] == '&' && (at < 2u || text[at - 2u] != '&')) fail(piece, "the address of ctx is taken");
        if (after >= text.size() || text[after] != '.') {
            if (!calls(piece.kind)) fail(piece, "ctx is passed whole");
            continue;
        }
        std::size_t i = after + 1u;
        const std::size_t name_start = i;
        while (i < text.size() && identifier_char(text[i])) ++i;
        const std::string_view name = text.substr(name_start, i - name_start);
        std::uint32_t index = 0u;
        bool read = false, write = false;
        if (name == "gpr" || name == "fpr") {
            if (i >= text.size() || text[i] != '[') fail(piece, "ctx." + std::string(name) + " without an index");
            ++i;
            if (!parse_index(text, i, index) || i >= text.size() || text[i] != ']' || index >= 32u)
                fail(piece, "ctx." + std::string(name) + " without a constant index");
            ++i;
            if (at > 0u && text[at - 1u] == '&') fail(piece, "a register's address is taken");
            access_kind(text, i, read, write);
            if (name == "gpr" && index == 0u) continue;
            out.push_back({name == "gpr" ? index : kFprBase + index, read, write, at});
        } else if (name == "hi" || name == "lo") {
            access_kind(text, i, read, write);
            out.push_back({name == "hi" ? kHi : kLo, read, write, at});
        } else if (name == "set_gpr" || name == "set_fpr_bits" || name == "fpr_bits") {
            if (i >= text.size() || text[i] != '(') fail(piece, "ctx." + std::string(name) + " without arguments");
            ++i;
            if (!parse_index(text, i, index) || index >= 32u) fail(piece, "ctx." + std::string(name) + " without a constant index");
            if (name == "set_gpr") {
                if (index != 0u) out.push_back({index, false, true, at});
            } else if (name == "set_fpr_bits") {
                out.push_back({kFprBase + index, false, true, at});
            } else {
                out.push_back({kFprBase + index, true, false, at});
            }
        } else if (name == "execute_signed_add" || name == "execute_signed_sub") {
            // (destination u, source_a u, source_b u)
            std::uint32_t d = 0u, a = 0u, b = 0u;
            ++i;
            if (!parse_index(text, i, d) || text.substr(i, 3u) != "u, ") fail(piece, "execute_signed_*");
            i += 3u;
            if (!parse_index(text, i, a) || text.substr(i, 3u) != "u, ") fail(piece, "execute_signed_*");
            i += 3u;
            if (!parse_index(text, i, b)) fail(piece, "execute_signed_*");
            if (a != 0u) out.push_back({a, true, false, at});
            if (b != 0u) out.push_back({b, true, false, at});
            if (d != 0u) out.push_back({d, false, true, at});
        } else if (name == "pc") {
            if (!transfer(piece.kind)) fail(piece, "ctx.pc outside a transfer piece");
        } else if (!other_state(name)) {
            fail(piece, "unknown ctx member ctx." + std::string(name));
        }
    }
    return out;
}

void check_runtime_calls(const Piece &piece, std::string_view text) {
    if (piece.kind != PieceKind::Code && piece.kind != PieceKind::Scaffold) return;
    for (std::size_t at = text.find("rt."); at != std::string_view::npos; at = text.find("rt.", at + 3u)) {
        if (at > 0u && identifier_char(text[at - 1u])) continue;
        const std::string_view rest = text.substr(at + 3u);
        if (!rest.starts_with("memory()") && !rest.starts_with("unsupported(") && !rest.starts_with("arithmetic_overflow("))
            fail(piece, "a Runtime call the analysis does not know");
    }
}

bool single_statement(std::string_view text) {
    std::size_t semicolons = 0u, newlines = 0u;
    for (const char c : text) {
        semicolons += c == ';' ? 1u : 0u;
        newlines += c == '\n' ? 1u : 0u;
    }
    return semicolons == 1u && newlines == 1u && text.ends_with(";\n") && text.starts_with("    ctx.");
}

std::vector<std::uint32_t> gotos_in(std::string_view text) {
    std::vector<std::uint32_t> out;
    for (std::size_t at = text.find("goto L_"); at != std::string_view::npos; at = text.find("goto L_", at + 7u)) {
        const std::string_view digits = text.substr(at + 7u, 8u);
        if (digits.size() != 8u) continue;
        std::uint32_t value = 0u;
        bool hex = true;
        for (const char c : digits) {
            const int v = std::isdigit(static_cast<unsigned char>(c)) != 0 ? c - '0' : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
            if (v < 0) { hex = false; break; }
            value = value * 16u + static_cast<std::uint32_t>(v);
        }
        if (hex) out.push_back(value);
    }
    return out;
}

bool merge(RegSet &into, const RegSet &from) {
    const RegSet before = into;
    into |= from;
    return into != before;
}

}  // namespace

PieceFlow piece_flow(const Piece &piece) {
    const std::string &text = piece.kind == PieceKind::Code && !piece.fast_text.empty() ? piece.fast_text : piece.text;
    check_runtime_calls(piece, text);
    const std::vector<Mention> mentions = scan(piece, text);
    PieceFlow flow;
    const bool simple = piece.kind == PieceKind::Code && !piece.conditional && single_statement(text) &&
                        !mentions.empty() && mentions.front().at == 4u && mentions.front().write && !mentions.front().read;
    for (std::size_t m = 0; m < mentions.size(); ++m) {
        if (mentions[m].read) flow.uses.set(mentions[m].reg);
        if (mentions[m].write) flow.writes.set(mentions[m].reg);
    }
    if (simple) flow.kills.set(mentions.front().reg);
    if (piece.kind == PieceKind::Code || piece.kind == PieceKind::Scaffold) {
        flow.gotos = gotos_in(text);
        flow.exits = text.find("return;") != std::string::npos;
    }
    if (piece.kind == PieceKind::Scaffold && (flow.writes.any() || flow.exits)) fail(piece, "a scaffold piece writes or returns");
    if (piece.kind == PieceKind::Code && flow.exits && flow.writes.any() && text.find("@@EXIT_STORE@@") == std::string::npos)
        fail(piece, "a piece writes registers and returns");
    return flow;
}

UnitFlow analyze_unit(const UnitIr &unit) {
    const std::size_t n = unit.blocks.size();
    std::map<std::uint32_t, std::size_t> index_of;
    for (std::size_t b = 0; b < n; ++b) index_of[unit.blocks[b].label] = b;
    const auto block_of = [&](std::uint32_t label, const Piece &piece) {
        const auto found = index_of.find(label);
        if (found == index_of.end()) fail(piece, "a jump to " + label_name(label) + ", which is not in the unit");
        return found->second;
    };

    std::vector<std::vector<PieceFlow>> flows(n);
    std::vector<std::size_t> ends(n);   // pieces that can run: up to the first unconditional transfer
    for (std::size_t b = 0; b < n; ++b) {
        const auto &pieces = unit.blocks[b].pieces;
        ends[b] = pieces.size();
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            flows[b].push_back(piece_flow(pieces[i]));
            for (const std::uint32_t target : flows[b].back().gotos) (void)block_of(target, pieces[i]);
            if (pieces[i].kind == PieceKind::Goto || pieces[i].kind == PieceKind::CallReturn)
                (void)block_of(pieces[i].target, pieces[i]);
            if (ends[b] == pieces.size() && transfer(pieces[i].kind) && !pieces[i].conditional) ends[b] = i + 1u;
        }
    }

    UnitFlow result;
    // Dirty, forward. A dispatcher or a call coming back enters a label with nothing dirty.
    std::vector<RegSet> dirty_in(n);
    result.dirty_before.assign(n, {});
    for (std::size_t b = 0; b < n; ++b) result.dirty_before[b].assign(unit.blocks[b].pieces.size(), RegSet{});
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t b = 0; b < n; ++b) {
            const auto &pieces = unit.blocks[b].pieces;
            RegSet dirty = dirty_in[b];
            for (std::size_t i = 0; i < ends[b]; ++i) {
                result.dirty_before[b][i] = dirty;
                const Piece &piece = pieces[i];
                if (piece.kind == PieceKind::Code || piece.kind == PieceKind::Scaffold) {
                    dirty |= flows[b][i].writes;
                    for (const std::uint32_t target : flows[b][i].gotos) changed |= merge(dirty_in[index_of[target]], dirty);
                } else if (piece.kind == PieceKind::Goto) {
                    changed |= merge(dirty_in[index_of[piece.target]], dirty);
                }
                // Exit, TailCall, CallReturn, Dispatch: written back here; a path that goes on keeps `dirty`.
            }
        }
    }

    // Live, backward. Every write-back reads what it writes back: those locals must hold the real values.
    std::vector<RegSet> live_in(n);
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t b = n; b-- > 0;) {
            const auto &pieces = unit.blocks[b].pieces;
            RegSet live;
            for (std::size_t i = ends[b]; i-- > 0;) {
                const Piece &piece = pieces[i];
                const PieceFlow &flow = flows[b][i];
                const RegSet &stored = result.dirty_before[b][i];
                RegSet before;
                switch (piece.kind) {
                case PieceKind::Code:
                case PieceKind::Scaffold:
                    before = flow.uses | (live & ~flow.kills);
                    for (const std::uint32_t target : flow.gotos) before |= live_in[index_of[target]];
                    if (flow.exits) before |= stored;
                    break;
                case PieceKind::Goto:
                    before = piece.conditional ? (live | live_in[index_of[piece.target]]) : live_in[index_of[piece.target]];
                    break;
                case PieceKind::Exit:
                case PieceKind::TailCall:
                case PieceKind::CallReturn:
                case PieceKind::Dispatch:
                    before = piece.conditional ? (live | stored) : stored;
                    break;
                }
                live = before;
            }
            if (live != live_in[b]) {
                live_in[b] = live;
                changed = true;
            }
        }
    }
    for (std::size_t b = 0; b < n; ++b) result.live_in[unit.blocks[b].label] = live_in[b];
    return result;
}

}  // namespace vcsnx::codegen
```

En `cmake/vcsnx_codegen.cmake`, `register_flow.cpp` en `vcsnx_codegen_core`.

- [ ] **Step 5: que pase**

Run: `cmake --build --preset mac --target test_register_flow && build/mac/bin/test_register_flow`
Expected: 12 líneas `ok`.

- [ ] **Step 6: commit**

Verificación previa, y:
```bash
git add tools/vcsnx_codegen/register_flow.hpp tools/vcsnx_codegen/register_flow.cpp tests/codegen/test_register_flow.cpp cmake/vcsnx_codegen.cmake cmake/vcsnx_tests.cmake
git commit -m "feat(codegen): live and dirty PSP registers per unit

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 5: el emisor rápido y el tiempo de compilación

**Files:**
- Create: `tools/vcsnx_codegen/render_fast.hpp`, `render_fast.cpp`, `tests/codegen/test_render_fast.cpp`
- Create: `tools/ninja_unit_times.py`, `tools/tests/test_ninja_unit_times.py`
- Modify: `tools/vcsnx_codegen/auto_generate.cpp`, `main.cpp`, `cmake/vcsnx_codegen.cmake`, `cmake/vcsnx_tests.cmake`

**Interfaces:**
- Consumes: `UnitIr`, `Piece`, `render_classic.hpp` (`entry_ids`, `entry_head`, `dispatch_open`, `dispatch_close`,
  `unit_wrapper`), `analyze_unit`, `UnitFlow`, `RegSet`, `kHi`, `kLo`, `lower_unit_text`.
- Produces:
  - `FastText { std::string text; std::vector<std::pair<bool, RegSet>> marks; }`;
  - `FastText render_fast(const UnitIr &, const UnitFlow &)`;
  - `std::string finish_fast_text(const std::string &lowered, const FastText &)`;
  - `--fast` en la línea de comandos;
  - nombres de las variables locales: `g1`…`g31`, `g0` constante, `f0`…`f31`, `hi_reg`, `lo_reg`.

- [ ] **Step 1: la prueba**

`tests/codegen/test_render_fast.cpp`:

```cpp
// --fast text (tools/vcsnx_codegen/render_fast.hpp): registers in locals, read where a dispatcher or a call enters
// a label, written back before control leaves the unit.
#include "lowering.hpp"
#include "register_flow.hpp"
#include "render_fast.hpp"
#include "unit_ir.hpp"
#include "test_support.hpp"

#include "psprecomp/guest_memory.hpp"

#include <set>

namespace {

using namespace vcsnx::codegen;
using vcsnx_test::require;

std::string fast_text(const UnitIr &unit) {
    const UnitFlow flow = analyze_unit(unit);
    const FastText fast = render_fast(unit, flow);
    return finish_fast_text(lower_unit_text(fast.text), fast);
}

Piece piece(PieceKind kind, std::uint32_t pc, std::string text, std::uint32_t target = 0u) {
    Piece p;
    p.kind = kind;
    p.pc = pc;
    p.text = std::move(text);
    p.target = target;
    return p;
}

// A: $4 += 1, then a call that comes back to B. B: $2 = $4, then leave.
UnitIr call_unit() {
    UnitIr unit;
    unit.name = "recomp_unit_0000";
    unit.entry_labels = {0x08804000u, 0x08804010u};
    unit.blocks = {
        {0x08804000u,
         {piece(PieceKind::Code, 0x08804000u, "    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(1));\n"),
          piece(PieceKind::CallReturn, 0x08804004u,
                "    if (rt.invoke_chained_call(ctx, &aot_mem) && ctx.pc == 0x08804010u) goto L_08804010;\n"
                "    return;\n",
                0x08804010u)}},
        {0x08804010u,
         {piece(PieceKind::Code, 0x08804010u, "    ctx.set_gpr(2, ctx.gpr[4]);\n"),
          piece(PieceKind::Exit, 0x08804014u, "    ctx.pc = 0x08900000u; return;\n")}},
    };
    return unit;
}

bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

}  // namespace

int main() {
    return vcsnx_test::run({
        {"the dispatcher reads what each label needs", [] {
             const std::string text = fast_text(call_unit());
             require(has(text, "    case 1u: g4 = ctx.gpr[4];  goto L_08804000;\n"), "entry A");
             require(has(text, "    case 2u: g4 = ctx.gpr[4];  goto L_08804010;\n"), "entry B");
         }},
        {"registers are locals between the moves", [] {
             const std::string text = fast_text(call_unit());
             require(has(text, "    g4 = (g4 + static_cast<std::uint32_t>(1));\n"), "addiu");
             require(has(text, "    g2 = (g4);\n"), "move");
         }},
        {"a call writes back what is dirty and its return reads what comes next", [] {
             const std::string text = fast_text(call_unit());
             require(has(text, "    ctx.gpr[4] = g4; \n"
                               "    if (rt.invoke_chained_call(ctx, &aot_mem) && ctx.pc == 0x08804010u) { g4 = ctx.gpr[4];  goto L_08804010; }\n"),
                     "call");
         }},
        {"the call that does not come back leaves without writing anything", [] {
             require(has(fast_text(call_unit()), "goto L_08804010; }\n    return;\n"), "straight to return");
         }},
        {"an exit writes back first", [] {
             require(has(fast_text(call_unit()), "    ctx.gpr[2] = g2; \n    ctx.pc = 0x08900000u; return;\n"), "exit");
         }},
        {"the dispatcher reads and the jr writes back", [] {
             UnitIr unit = call_unit();
             unit.blocks[1].pieces[1] = piece(PieceKind::Dispatch, 0x08804014u,
                                              "    local_pc = jump_target;\n"
                                              "    if (++local_transfers < 256u) { entry_id = 0u; goto LOCAL_DISPATCH; }\n"
                                              "    ctx.pc = jump_target;\n"
                                              "    return;\n");
             require(has(fast_text(unit), "    ctx.gpr[2] = g2; \n    local_pc = jump_target;\n"), "jr");
         }},
        {"no register is reached through ctx any other way", [] {
             const std::string text = fast_text(call_unit());
             require(!has(text, "ctx.set_gpr(") && !has(text, "ctx.fpr_bits(") && !has(text, "@@"), "forms");
         }},
        {"add writes back before reporting an overflow; mul.s has no infinity test", [] {
             psprecomp::GuestMemory memory;
             // addiu a0,a0,1 / add v0,a0,a1 / mul.s f2,f4,f6 / jr ra / (nop)
             const std::uint32_t words[] = {0x24840001u, 0x00851020u, 0x46062082u, 0x03E00008u, 0x00000000u};
             UnitInput input;
             for (std::uint32_t i = 0; i < 5u; ++i) {
                 memory.store32(0x08804000u + i * 4u, words[i]);
                 input.instructions.insert(0x08804000u + i * 4u);
             }
             input.name = "recomp_unit_0000";
             input.address = 0x08804000u;
             input.entry_labels = {0x08804000u};
             input.executable_base = 0x08804000u;
             input.unit_span_bytes = 16384u;
             const std::string text = fast_text(build_unit_ir(input, memory));
             require(has(text, "{ ctx.gpr[4] = g4;  rt.arithmetic_overflow(0x08804004u, 0x00851020u); return; }"), "add");
             require(has(text, "    f2 = f4 * f6;\n") && !has(text, "isinf"), "mul.s");
         }},
    });
}
```

`cmake/vcsnx_tests.cmake`: `vcsnx_add_codegen_test(test_render_fast)`.

- [ ] **Step 2: que falle**

Run: `cmake --build --preset mac --target test_render_fast 2>&1 | grep -m1 error`
Expected: `'render_fast.hpp' file not found`.

- [ ] **Step 3: `render_fast.{hpp,cpp}`**

```cpp
#pragma once
// --fast (2026-10-15, fps stage 3): the classic unit with the PSP registers in locals g1..g31, f0..f31, hi_reg and
// lo_reg. They are read from ctx where a dispatcher enters a label or a call comes back, and written back before
// control leaves the unit (register_flow.hpp says which ones).

#include "register_flow.hpp"
#include "unit_ir.hpp"

#include <string>
#include <utility>
#include <vector>

namespace vcsnx::codegen {

// The unit's text before the text passes, with @@SYNC<n>@@ where registers move; marks[n] = (write back?, which).
struct FastText {
    std::string text;
    std::vector<std::pair<bool, RegSet>> marks;
};

[[nodiscard]] FastText render_fast(const UnitIr &unit, const UnitFlow &flow);

// After lower_unit_text(): ctx.gpr[N] -> gN, ctx.fpr[N] -> fN, ctx.hi / ctx.lo -> hi_reg / lo_reg, then each
// @@SYNC<n>@@ becomes its moves. Throws psprecomp::Error if a register is still reached through ctx another way.
[[nodiscard]] std::string finish_fast_text(const std::string &lowered, const FastText &fast);

}  // namespace vcsnx::codegen
```

```cpp
#include "render_fast.hpp"

#include "render_classic.hpp"

#include "psprecomp/common.hpp"

#include <cctype>
#include <cstdint>
#include <initializer_list>
#include <string_view>

namespace vcsnx::codegen {
namespace {

constexpr std::string_view kExitStore = "@@EXIT_STORE@@";

std::string mark(FastText &fast, bool store, const RegSet &regs) {
    if (regs.none()) return {};
    fast.marks.emplace_back(store, regs);
    return "@@SYNC" + std::to_string(fast.marks.size() - 1u) + "@@";
}

std::string own_line(const std::string &text) { return text.empty() ? std::string() : "    " + text + "\n"; }

std::string locals() {
    std::string text = "    [[maybe_unused]] const std::uint32_t g0 = 0u;\n    std::uint32_t";
    for (int i = 1; i < 32; ++i) text += (i == 1 ? " g" : ", g") + std::to_string(i) + " = 0u";
    text += ";\n    float";
    for (int i = 0; i < 32; ++i) text += (i == 0 ? " f" : ", f") + std::to_string(i) + " = 0.0f";
    text += ";\n    std::uint32_t hi_reg = 0u, lo_reg = 0u;\n";
    return text;
}

std::string local_name(std::size_t reg) {
    if (reg < kFprBase) return "g" + std::to_string(reg);
    if (reg < kHi) return "f" + std::to_string(reg - kFprBase);
    return reg == kHi ? "hi_reg" : "lo_reg";
}

std::string field_name(std::size_t reg) {
    if (reg < kFprBase) return "ctx.gpr[" + std::to_string(reg) + "]";
    if (reg < kHi) return "ctx.fpr[" + std::to_string(reg - kFprBase) + "]";
    return reg == kHi ? "ctx.hi" : "ctx.lo";
}

std::string moves(const std::pair<bool, RegSet> &mark) {
    std::string out;
    for (std::size_t reg = 1u; reg < mark.second.size(); ++reg) {
        if (!mark.second.test(reg)) continue;
        out += mark.first ? field_name(reg) + " = " + local_name(reg) + "; " : local_name(reg) + " = " + field_name(reg) + "; ";
    }
    return out;
}

bool identifier_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

}  // namespace

FastText render_fast(const UnitIr &unit, const UnitFlow &flow) {
    FastText fast;
    std::string text = entry_head(unit) + locals() + dispatch_open(unit);
    for (const auto &[label, id] : entry_ids(unit))
        text += "    case " + std::to_string(id) + "u: " + mark(fast, false, flow.live_in.at(label)) + " goto " +
                label_name(label) + ";\n";
    text += dispatch_close();
    for (std::size_t b = 0; b < unit.blocks.size(); ++b) {
        const Block &block = unit.blocks[b];
        text += label_name(block.label) + ":\n";
        for (std::size_t i = 0; i < block.pieces.size(); ++i) {
            const Piece &piece = block.pieces[i];
            const RegSet &dirty = flow.dirty_before[b][i];
            switch (piece.kind) {
            case PieceKind::Code: {
                std::string body = piece.fast_text.empty() ? piece.text : piece.fast_text;
                const auto token = body.find(kExitStore);
                if (token != std::string::npos) body.replace(token, kExitStore.size(), mark(fast, true, dirty));
                else if (body.find("return;") != std::string::npos) body = own_line(mark(fast, true, dirty)) + body;
                text += body;
                break;
            }
            case PieceKind::Scaffold:
            case PieceKind::Goto:
                text += piece.text;
                break;
            case PieceKind::Exit:
            case PieceKind::TailCall:
            case PieceKind::Dispatch:
                text += own_line(mark(fast, true, dirty)) + piece.text;
                break;
            case PieceKind::CallReturn: {
                std::string body = piece.text;
                const std::string jump = "goto " + label_name(piece.target) + ";";
                const auto at = body.find(jump);
                if (at == std::string::npos || body.find(jump, at + 1u) != std::string::npos)
                    throw psprecomp::Error(unit.name + ": a call piece without exactly one return jump");
                body.replace(at, jump.size(), "{ " + mark(fast, false, flow.live_in.at(piece.target)) + " " + jump + " }");
                text += own_line(mark(fast, true, dirty)) + body;
                break;
            }
            }
        }
    }
    text += "}\n\n" + unit_wrapper(unit);
    fast.text = std::move(text);
    return fast;
}

std::string finish_fast_text(const std::string &lowered, const FastText &fast) {
    std::string out;
    out.reserve(lowered.size());
    std::size_t i = 0;
    while (i < lowered.size()) {
        const bool boundary = i == 0u || !identifier_char(lowered[i - 1u]);
        if (boundary && (lowered.compare(i, 8u, "ctx.gpr[") == 0 || lowered.compare(i, 8u, "ctx.fpr[") == 0)) {
            std::size_t j = i + 8u;
            std::uint32_t index = 0u;
            while (j < lowered.size() && std::isdigit(static_cast<unsigned char>(lowered[j])) != 0)
                index = index * 10u + static_cast<std::uint32_t>(lowered[j++] - '0');
            if (j == i + 8u || j >= lowered.size() || lowered[j] != ']')
                throw psprecomp::Error("fast text: a register without a constant index");
            out += lowered[i + 4u] == 'g' ? 'g' : 'f';
            out += std::to_string(index);
            i = j + 1u;
            continue;
        }
        if (boundary && (lowered.compare(i, 6u, "ctx.hi") == 0 || lowered.compare(i, 6u, "ctx.lo") == 0) &&
            (i + 6u >= lowered.size() || !identifier_char(lowered[i + 6u]))) {
            out += lowered[i + 4u] == 'h' ? "hi_reg" : "lo_reg";
            i += 6u;
            continue;
        }
        if (lowered.compare(i, 6u, "@@SYNC") == 0) {
            std::size_t j = i + 6u;
            std::size_t n = 0u;
            while (j < lowered.size() && std::isdigit(static_cast<unsigned char>(lowered[j])) != 0)
                n = n * 10u + static_cast<std::size_t>(lowered[j++] - '0');
            if (lowered.compare(j, 2u, "@@") != 0 || n >= fast.marks.size()) throw psprecomp::Error("fast text: a bad mark");
            out += moves(fast.marks[n]);
            i = j + 2u;
            continue;
        }
        out += lowered[i++];
    }
    for (const char *form : {"ctx.set_gpr(", "ctx.fpr_bits(", "ctx.set_fpr_bits(", "ctx.execute_signed_", "@@"})
        if (out.find(form) != std::string::npos) throw psprecomp::Error(std::string("fast text still holds ") + form);
    return out;
}

}  // namespace vcsnx::codegen
```

En `cmake/vcsnx_codegen.cmake`, `render_fast.cpp` en `vcsnx_codegen_core`.

Nota: `ctx.gpr[N]` aparece en el texto final solo dentro de los movimientos (`moves`), que se añaden después del
cambio de nombres y no se vuelven a recorrer.

- [ ] **Step 4: que pase**

Run: `cmake --build --preset mac --target test_render_fast && build/mac/bin/test_render_fast`
Expected: 8 líneas `ok`.

- [ ] **Step 5: `--fast` en el generador**

`auto_generate.cpp`: `#include "register_flow.hpp"` y `#include "render_fast.hpp"`. En `unit_file`, la línea
`const std::string lowered = lower_unit_text(classic);` pasa a:

```cpp
    std::string lowered;
    if (options.mode == Mode::Classic) {
        lowered = lower_unit_text(classic);
    } else {
        const UnitFlow flow = analyze_unit(ir);
        const FastText fast = render_fast(ir, flow);
        lowered = finish_fast_text(lower_unit_text(fast.text), fast);
    }
```

y el `if (options.line_map)` pasa a `if (options.line_map && options.mode == Mode::Classic)`. `main.cpp`: `--fast`
pone `Mode::Fast`, y el texto de uso pasa a `--classic|--fast`.

- [ ] **Step 6: todo el corpus en rápido, dos veces**

```bash
cmake --build --preset mac --target vcsnx_codegen 2>&1 | grep error | head
for run in 1 2; do rm -rf .cache/codegen/fast-$run; /usr/bin/time -l build/mac/bin/vcsnx_codegen "$EBOOT" --fast .cache/codegen/fast-$run 2> .cache/codegen/fast-$run.err | tail -1; grep -E "error|real|maximum resident" .cache/codegen/fast-$run.err; done
python3 -I tools/compare_trees.py .cache/codegen/fast-1 .cache/codegen/fast-2
rm -rf .cache/codegen/fast && mv .cache/codegen/fast-1 .cache/codegen/fast && rm -rf .cache/codegen/fast-2
grep -c "isinf(fs)" .cache/codegen/fast/generated_unit_*.cpp | awk -F: '{s+=$2} END {print "isinf:", s}'
```

Expected:
- las dos salen con `exit 0`, sin `vcsnx_codegen error`, y cada una tarda menos de 5 min;
- `identical=237 different=0`, es decir, la salida es determinista;
- `isinf: 0`.

Un `register flow at … unknown ctx member ctx.X` significa que la lista de `other_state` se queda corta:
- se mira `ctx.X` en `allegrex_context.hpp`;
- si no toca `gpr`, `fpr`, `hi` ni `lo`, se añade a la lista, con una regla en el ledger y una línea en
  `test_register_flow`;
- si los toca, se para y se decide cómo tratarlo.

- [ ] **Step 7: la herramienta de tiempos de Ninja**

`tools/tests/test_ninja_unit_times.py`:

```python
"""Tests for tools/ninja_unit_times.py (stdlib unittest). Run: python3 -I tools/tests/test_ninja_unit_times.py"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ninja_unit_times import summary, unit_times  # noqa: E402

LOG = """# ninja log v5
0\t1000\t0\tCMakeFiles/vcsnx_aot.dir/x/generated_unit_0001.cpp.o\tabc
10\t3010\t0\tCMakeFiles/vcsnx_aot.dir/x/generated_unit_0002.cpp.o\tdef
20\t520\t0\tCMakeFiles/vcsnx.dir/platform/switch/threads.cpp.o\tghi
4000\t4700\t0\tCMakeFiles/vcsnx_aot.dir/x/generated_unit_0001.cpp.o\tabc
"""


class NinjaUnitTimesTest(unittest.TestCase):
    def test_units_only_and_the_last_build_of_each(self) -> None:
        self.assertEqual(unit_times(LOG), {"0001": 700, "0002": 3000})

    def test_summary_has_sums_ratio_and_slowest(self) -> None:
        text = summary({"0001": 1000, "0002": 2000}, {"0001": 1500, "0002": 5000})
        self.assertIn("classic: units=2 sum=3.0 s", text)
        self.assertIn("fast: units=2 sum=6.5 s", text)
        self.assertIn("ratio=2.17", text)
        self.assertIn("0002 fast=5.0 s classic=2.0 s", text)


if __name__ == "__main__":
    unittest.main()
```

`tools/ninja_unit_times.py`:

```python
"""Compile times of the translated units from two Ninja logs (fps stage 3, stdlib only).

Usage: python3 -I tools/ninja_unit_times.py <classic .ninja_log> <fast .ninja_log>
For each generated_unit_XXXX.cpp.o it keeps the last build's duration, then prints both sums, the fast/classic ratio
and the five slowest fast units next to their classic times.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

UNIT = re.compile(r"generated_unit_(\d{4})\.cpp\.o$")


def unit_times(text: str) -> dict[str, int]:
    """Milliseconds per unit, the last build of each."""
    times: dict[str, int] = {}
    for line in text.splitlines():
        if line.startswith("#"):
            continue
        parts = line.split("\t")
        if len(parts) < 4:
            continue
        match = UNIT.search(parts[3])
        if match:
            times[match[1]] = int(parts[1]) - int(parts[0])
    return times


def summary(classic: dict[str, int], fast: dict[str, int]) -> str:
    classic_sum, fast_sum = sum(classic.values()), sum(fast.values())
    lines = [f"classic: units={len(classic)} sum={classic_sum / 1000:.1f} s",
             f"fast: units={len(fast)} sum={fast_sum / 1000:.1f} s",
             f"ratio={fast_sum / classic_sum:.2f}" if classic_sum else "ratio=n/a"]
    for unit, ms in sorted(fast.items(), key=lambda item: -item[1])[:5]:
        lines.append(f"{unit} fast={ms / 1000:.1f} s classic={classic.get(unit, 0) / 1000:.1f} s")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Compare translated-unit compile times of two Ninja logs.")
    parser.add_argument("classic", type=Path)
    parser.add_argument("fast", type=Path)
    args = parser.parse_args(argv)
    print(summary(unit_times(args.classic.read_text()), unit_times(args.fast.read_text())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
```

Run: `python3 -I tools/tests/test_ninja_unit_times.py`. Expected: primero falla con `ModuleNotFoundError`; con el
script escrito, `Ran 2 tests` … `OK`.

- [ ] **Step 8: compilar con el GCC de la Switch, primero la unidad más grande**

```bash
cmake --preset switch -B build/switch-classic -DVCSNX_GENERATED_DIR="$PWD/.cache/codegen/classic" > /dev/null
cmake --preset switch -B build/switch-fast -DVCSNX_GENERATED_DIR="$PWD/.cache/codegen/fast" > /dev/null
biggest=$(ls -S .cache/codegen/fast/generated_unit_*.cpp | head -1 | xargs basename)
for kind in classic fast; do
  target=$(ninja -C build/switch-$kind -t targets all | grep -o "[^ :]*${biggest}.o" | head -1)
  /usr/bin/time -l ninja -C build/switch-$kind "$target" 2> .cache/codegen/one-$kind.err > /dev/null
  echo "$kind $biggest: $(grep -E 'real' .cache/codegen/one-$kind.err) $(grep 'maximum resident' .cache/codegen/one-$kind.err)"
done
```

Expected: dos líneas con segundos y memoria máxima.

**Punto de control (antes de compilar todo):** si la unidad rápida tarda más de 3 veces lo que la clásica, o pasa de
4 GB, se para aquí. Se apuntan los números en `local/notes/perf/notes_60fps.md` y se pregunta al usuario (plan B del
spec §6.3: una función de C++ por cada función del juego).

- [ ] **Step 9: compilar las 234 unidades con 4 trabajos, como el Builder**

```bash
for kind in classic fast; do
  rm -f build/switch-$kind/.ninja_log
  /usr/bin/time -l cmake --build build/switch-$kind --target vcsnx_aot -j 4 2> .cache/codegen/all-$kind.err > /dev/null
  echo "$kind: $(grep real .cache/codegen/all-$kind.err)"
done
python3 -I tools/ninja_unit_times.py build/switch-classic/.ninja_log build/switch-fast/.ninja_log
```

Expected: las dos builds compilan sin errores, y un resumen con `ratio=`.

**Punto de control (spec §4):**
- `ratio` ≤ 2.0 y el tiempo real de `fast` ≤ 2 × el de `classic` → se sigue.
- Si no se cumple → se para, se apunta y se pregunta al usuario.
- En las dos ramas, la memoria de la unidad más grande va a las notas para el `JobPlanner` del plan 2.

- [ ] **Step 10: commit**

Verificación previa, y:
```bash
git add tools/vcsnx_codegen tests/codegen/test_render_fast.cpp tools/ninja_unit_times.py tools/tests/test_ninja_unit_times.py cmake/vcsnx_codegen.cmake cmake/vcsnx_tests.cmake
git commit -m "feat(codegen): --fast keeps the PSP registers in locals

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

Las medidas (tiempos, memoria, ratio) van a `local/notes/perf/notes_60fps.md`.

---

### Task 6: la comparación en el Mac

**Files:**
- Modify: `vendor/vcs-recomp/include/psprecomp/runtime.hpp`, `vendor/vcs-recomp/src/runtime.cpp`
- Modify: `vendor/vcs-recomp/include/psprecomp/guest_memory.hpp`, `vendor/vcs-recomp/src/guest_memory.cpp`
- Modify: `vendor/vcs-recomp/profiles/vcs/host/main.cpp`, `UPSTREAM.md`
- Create: `platform/switch/codegen_compare.hpp`, `codegen_compare.cpp`, `codegen_compare_hook.cpp`
- Create: `tests/platform/test_codegen_compare.cpp`, `cmake/vcsnx_compare.cmake`
- Modify: `cmake/vcsnx_tests.cmake`, `cmake/vcsnx_game.cmake` (incluir `vcsnx_compare.cmake`), `tools/run_mac.sh`
- Modify: `tools/vcsnx_codegen/auto_generate.{hpp,cpp}`, `main.cpp` (`--namespace`)
- Create: `tools/bench/route_newgame.pad`

**Interfaces:**
- Consumes: `vcsnx_codegen --fast` y `--classic` (tareas 3 y 5).
- Produces:
  - `Runtime::ChainState`, `Runtime::chain_state()`, `Runtime::restore_chain_state(const ChainState &)`,
    `Runtime::generated_unit_for(std::uint32_t)`;
  - `GuestMemory::save_contents(std::vector<std::uint8_t> &, std::vector<std::uint8_t> &) const`,
    `restore_contents(const std::vector<std::uint8_t> &, const std::vector<std::uint8_t> &)`,
    `ram_contents()`, `vram_contents()`;
  - `vcsnx::CompareSampler(std::uint32_t per_pc, std::uint32_t per_second)` con `bool take(std::uint32_t pc, long long now_ms)` y `std::size_t distinct_pcs() const`;
  - `std::string vcsnx::first_difference(...)`;
  - `void vcsnx::install_codegen_compare()`;
  - `psprecomp::<ns>::unit_function_for_pc(std::uint32_t) noexcept` (en `generated_unit_table.cpp`);
  - `Options::inner_namespace` (`--namespace <ns>`);
  - el target `vcsnx_compare` (con `VCSNX_COMPARE_FAST_DIR`);
  - `VCSNX_BUILD_DIR` y `VCSNX_MAC_EXE` en `tools/run_mac.sh`.

- [ ] **Step 1: la prueba**

`tests/platform/test_codegen_compare.cpp`:

```cpp
// The Mac comparison build's pure parts (platform/switch/codegen_compare.hpp) and the memory copy it relies on.
#include "codegen_compare.hpp"
#include "test_support.hpp"

#include "psprecomp/guest_memory.hpp"

#include <vector>

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"each pc up to its limit", [] {
             vcsnx::CompareSampler sampler(2u, 100u);
             require(sampler.take(0x08900000u, 0) && sampler.take(0x08900000u, 1), "twice");
             require(!sampler.take(0x08900000u, 2), "not a third time");
             require(sampler.take(0x08900004u, 3) && sampler.distinct_pcs() == 2u, "another pc");
         }},
        {"at most so many a second", [] {
             vcsnx::CompareSampler sampler(100u, 2u);
             require(sampler.take(1u, 0) && sampler.take(2u, 10) && !sampler.take(3u, 20), "two in the first second");
             require(sampler.take(3u, 1000), "the next second");
             require(sampler.distinct_pcs() == 3u, "a refused pc is not counted");
         }},
        {"the same state has no difference", [] {
             psprecomp::AllegrexContext a;
             const std::vector<std::uint8_t> ram(16u, 0u), vram(8u, 0u);
             require(vcsnx::first_difference(a, a, ram, ram, vram, vram).empty(), "same");
         }},
        {"registers first, then RAM, then VRAM", [] {
             psprecomp::AllegrexContext a, b;
             b.gpr[4] = 2u;
             std::vector<std::uint8_t> ram_a(16u, 0u), ram_b(16u, 0u), vram(8u, 0u);
             ram_b[5] = 1u;
             require(vcsnx::first_difference(a, b, ram_a, ram_b, vram, vram) == "gpr[4] classic=0x00000000 fast=0x00000002",
                     vcsnx::first_difference(a, b, ram_a, ram_b, vram, vram));
             require(vcsnx::first_difference(a, a, ram_a, ram_b, vram, vram) == "ram 0x08000004 classic=0x00000000 fast=0x00000100",
                     vcsnx::first_difference(a, a, ram_a, ram_b, vram, vram));
         }},
        {"floats compare by their bits", [] {
             psprecomp::AllegrexContext a, b;
             a.fpr[3] = 0.0f;
             b.fpr[3] = -0.0f;
             const std::vector<std::uint8_t> ram(4u, 0u);
             require(vcsnx::first_difference(a, b, ram, ram, ram, ram) == "fpr[3] classic=0x00000000 fast=0x80000000", "signed zero");
         }},
        {"memory comes back with the same buffers", [] {
             psprecomp::GuestMemory memory;
             memory.store32(0x08800000u, 1u);
             std::vector<std::uint8_t> ram, vram;
             memory.save_contents(ram, vram);
             auto view = memory.aot_fast_view();
             memory.store32(0x08800000u, 2u);
             memory.restore_contents(ram, vram);
             require(memory.load32(0x08800000u) == 1u && view.aot_load32(0x08800000u) == 1u, "restored");
             require(memory.ram_contents().size() == ram.size(), "same size");
         }},
    });
}
```

`cmake/vcsnx_tests.cmake`: `vcsnx_add_test(test_codegen_compare tests/platform/test_codegen_compare.cpp platform/switch/codegen_compare.cpp)`.

- [ ] **Step 2: que falle**

Run: `cmake --build --preset mac --target test_codegen_compare 2>&1 | grep -m1 error`
Expected: `'codegen_compare.hpp' file not found`.

- [ ] **Step 3: copiar y restaurar la memoria y el estado del runtime (vendor)**

`guest_memory.hpp`, en la parte pública después de `vram_size()` (y `#include <span>` arriba):

```cpp
    // VCSNX (fps stage 3): the Mac comparison build runs one dispatch twice from the same state. Restoring writes
    // into the same buffers, so AotFastView's cached pointers stay valid.
    void save_contents(std::vector<std::uint8_t> &ram, std::vector<std::uint8_t> &vram) const;
    void restore_contents(const std::vector<std::uint8_t> &ram, const std::vector<std::uint8_t> &vram);
    [[nodiscard]] std::span<const std::uint8_t> ram_contents() const noexcept { return bytes_; }
    [[nodiscard]] std::span<const std::uint8_t> vram_contents() const noexcept { return vram_; }
```

`guest_memory.cpp`:

```cpp
// VCSNX (fps stage 3): platform/switch/codegen_compare_hook.cpp.
void GuestMemory::save_contents(std::vector<std::uint8_t> &ram, std::vector<std::uint8_t> &vram) const {
    ram.assign(bytes_.begin(), bytes_.end());
    vram.assign(vram_.begin(), vram_.end());
}

void GuestMemory::restore_contents(const std::vector<std::uint8_t> &ram, const std::vector<std::uint8_t> &vram) {
    if (ram.size() != bytes_.size() || vram.size() != vram_.size()) throw Error("restore_contents: size mismatch");
    std::copy(ram.begin(), ram.end(), bytes_.begin());
    std::copy(vram.begin(), vram.end(), vram_.begin());
}
```

`runtime.hpp`, en la parte pública después de `dispatch_work_count()`:

```cpp
    // VCSNX (fps stage 3): the Mac comparison build runs one outer dispatch through the classic and the fast code
    // from the same state. These save and restore what a translated unit can change in Runtime, and find the unit
    // the dispatcher would run (null for a poisoned unit).
    struct ChainState {
        std::uint32_t chain_depth{};
        bool chain_context_invalidated{};
        std::uint64_t dispatches_since_import{};
        std::uint64_t chained_dispatches{};
        std::uint64_t dispatch_work_count{};
        bool stopped{};
        std::string stop_reason;
    };
    [[nodiscard]] ChainState chain_state() const;
    void restore_chain_state(const ChainState &state);
    [[nodiscard]] RecompiledFunction generated_unit_for(std::uint32_t address) const noexcept {
        return lookup_generated_unit(address);
    }
```

`runtime.cpp`:

```cpp
// VCSNX (fps stage 3): platform/switch/codegen_compare_hook.cpp.
Runtime::ChainState Runtime::chain_state() const {
    return ChainState{chain_depth_, chain_context_invalidated_, dispatches_since_import_, chained_dispatches_,
                      dispatch_work_count_, stopped_, stop_reason_};
}

void Runtime::restore_chain_state(const ChainState &state) {
    chain_depth_ = state.chain_depth;
    chain_context_invalidated_ = state.chain_context_invalidated;
    dispatches_since_import_ = state.dispatches_since_import;
    chained_dispatches_ = state.chained_dispatches;
    dispatch_work_count_ = state.dispatch_work_count;
    stopped_ = state.stopped;
    stop_reason_ = state.stop_reason;
}
```

`UPSTREAM.md`: dos filas, una por `runtime.hpp/.cpp` y otra por `guest_memory.hpp/.cpp`. Dicen qué se añade y que es
"para la build de comparación del Mac (etapa 3 de fps); el juego normal no lo llama".

- [ ] **Step 4: `codegen_compare.{hpp,cpp}`**

```cpp
#pragma once
// The Mac comparison build (2026-10-15, fps stage 3): now and then an outer dispatch runs through the classic and the
// fast translated code from the same state, and a difference is logged. These are its pure parts.

#include "psprecomp/allegrex_context.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>

namespace vcsnx {

// Which dispatches to compare: each guest pc at most `per_pc` times, and at most `per_second` a second.
class CompareSampler {
public:
    CompareSampler(std::uint32_t per_pc, std::uint32_t per_second) noexcept : per_pc_(per_pc), per_second_(per_second) {}
    [[nodiscard]] bool take(std::uint32_t pc, long long now_ms);
    [[nodiscard]] std::size_t distinct_pcs() const noexcept { return counts_.size(); }

private:
    std::uint32_t per_pc_;
    std::uint32_t per_second_;
    std::unordered_map<std::uint32_t, std::uint32_t> counts_;
    long long second_start_ms_{-1000000};
    std::uint32_t this_second_{};
};

// "gpr[4] classic=0x... fast=0x..." for the first field that differs (gpr, hi, lo, pc, fpr, fcr31, vfpu, vfpu_ctrl,
// then RAM at 0x08000000 + offset, then VRAM at 0x04000000 + offset, as the aligned word), or empty.
[[nodiscard]] std::string first_difference(const psprecomp::AllegrexContext &classic, const psprecomp::AllegrexContext &fast,
                                           std::span<const std::uint8_t> classic_ram, std::span<const std::uint8_t> fast_ram,
                                           std::span<const std::uint8_t> classic_vram, std::span<const std::uint8_t> fast_vram);

}  // namespace vcsnx
```

```cpp
#include "codegen_compare.hpp"

#include <bit>
#include <cstdio>

namespace vcsnx {
namespace {

std::string field(const char *name, std::size_t index, std::uint32_t classic, std::uint32_t fast) {
    char text[96];
    if (index == static_cast<std::size_t>(-1))
        std::snprintf(text, sizeof(text), "%s classic=0x%08X fast=0x%08X", name, classic, fast);
    else
        std::snprintf(text, sizeof(text), "%s[%zu] classic=0x%08X fast=0x%08X", name, index, classic, fast);
    return text;
}

std::uint32_t word_at(std::span<const std::uint8_t> bytes, std::size_t offset) {
    std::uint32_t value = 0u;
    for (std::size_t k = 0; k < 4u && offset + k < bytes.size(); ++k) value |= static_cast<std::uint32_t>(bytes[offset + k]) << (8u * k);
    return value;
}

std::string memory_difference(const char *name, std::uint32_t base, std::span<const std::uint8_t> a, std::span<const std::uint8_t> b) {
    if (a.size() != b.size()) return std::string(name) + " sizes differ";
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] == b[i]) continue;
        const std::size_t aligned = i & ~static_cast<std::size_t>(3u);
        char text[96];
        std::snprintf(text, sizeof(text), "%s 0x%08X classic=0x%08X fast=0x%08X", name,
                      base + static_cast<std::uint32_t>(aligned), word_at(a, aligned), word_at(b, aligned));
        return text;
    }
    return {};
}

}  // namespace

bool CompareSampler::take(std::uint32_t pc, long long now_ms) {
    if (now_ms - second_start_ms_ >= 1000) {
        second_start_ms_ = now_ms;
        this_second_ = 0u;
    }
    if (this_second_ >= per_second_) return false;
    const auto found = counts_.find(pc);
    if (found != counts_.end() && found->second >= per_pc_) return false;
    ++counts_[pc];
    ++this_second_;
    return true;
}

std::string first_difference(const psprecomp::AllegrexContext &a, const psprecomp::AllegrexContext &b,
                             std::span<const std::uint8_t> ram_a, std::span<const std::uint8_t> ram_b,
                             std::span<const std::uint8_t> vram_a, std::span<const std::uint8_t> vram_b) {
    constexpr auto none = static_cast<std::size_t>(-1);
    for (std::size_t i = 0; i < a.gpr.size(); ++i)
        if (a.gpr[i] != b.gpr[i]) return field("gpr", i, a.gpr[i], b.gpr[i]);
    if (a.hi != b.hi) return field("hi", none, a.hi, b.hi);
    if (a.lo != b.lo) return field("lo", none, a.lo, b.lo);
    if (a.pc != b.pc) return field("pc", none, a.pc, b.pc);
    for (std::size_t i = 0; i < a.fpr.size(); ++i) {
        const auto x = std::bit_cast<std::uint32_t>(a.fpr[i]), y = std::bit_cast<std::uint32_t>(b.fpr[i]);
        if (x != y) return field("fpr", i, x, y);
    }
    if (a.fcr31 != b.fcr31) return field("fcr31", none, a.fcr31, b.fcr31);
    for (std::size_t i = 0; i < a.vfpu.size(); ++i) {
        const auto x = std::bit_cast<std::uint32_t>(a.vfpu[i]), y = std::bit_cast<std::uint32_t>(b.vfpu[i]);
        if (x != y) return field("vfpu", i, x, y);
    }
    for (std::size_t i = 0; i < a.vfpu_ctrl.size(); ++i)
        if (a.vfpu_ctrl[i] != b.vfpu_ctrl[i]) return field("vfpu_ctrl", i, a.vfpu_ctrl[i], b.vfpu_ctrl[i]);
    if (std::string ram = memory_difference("ram", 0x08000000u, ram_a, ram_b); !ram.empty()) return ram;
    return memory_difference("vram", 0x04000000u, vram_a, vram_b);
}

}  // namespace vcsnx
```

Run: `cmake --build --preset mac --target test_codegen_compare && build/mac/bin/test_codegen_compare`
Expected: 6 líneas `ok`.

- [ ] **Step 5: `--namespace` y la tabla de unidades en el generador**

`auto_generate.hpp`, en `Options`: `std::string inner_namespace;   // --namespace <ns>: psprecomp::<ns>, plus generated_unit_table.cpp (the Mac comparison build)`.

`auto_generate.cpp`, en el espacio de nombres anónimo:

```cpp
// psprecomp, or psprecomp::<inner_namespace> for the Mac comparison build's second corpus.
std::string namespace_open(const Options &options) {
    return options.inner_namespace.empty() ? "namespace psprecomp {\n"
                                           : "namespace psprecomp {\nnamespace " + options.inner_namespace + " {\n";
}

std::string namespace_close(const Options &options) {
    return options.inner_namespace.empty()
               ? "} // namespace psprecomp\n"
               : "} // namespace " + options.inner_namespace + "\n} // namespace psprecomp\n";
}
```

- en `unit_file`, en el texto de `generated_units.hpp` y en el del registro, el par
  `"namespace psprecomp {\n"` / `"} // namespace psprecomp\n"` se cambia por esas dos funciones. Sin `--namespace`, el
  texto queda igual byte a byte. El Prelude de los parches va después de `namespace_open`.

Con `inner_namespace`, después del registro:

```cpp
    if (!options.inner_namespace.empty()) {
        const auto table_path = output_dir / "generated_unit_table.cpp";
        expected_cpp.insert(table_path.filename());
        std::ostringstream table;
        table << "#include \"psprecomp/runtime.hpp\"\n#include \"generated_units.hpp\"\n#include <cstdint>\n\n"
              << namespace_open(options)
              << "// The unit the dispatcher would run for `pc`, or null (platform/switch/codegen_compare_hook.cpp).\n"
              << "Runtime::RecompiledFunction unit_function_for_pc(std::uint32_t pc) noexcept {\n"
              << "    const std::uint32_t address = pc & 0x1FFFFFFFu;\n"
              << "    if (address < " << psprecomp::hex32(executable_base) << "u) return nullptr;\n"
              << "    switch ((address - " << psprecomp::hex32(executable_base) << "u) / " << unit_span_bytes << "u) {\n";
        for (const auto &unit : units)
            table << "    case " << unit.bucket << "u: return &" << generated_unit_cpp_name(unit.bucket) << ";\n";
        table << "    default: return nullptr;\n    }\n}\n" << namespace_close(options);
        (void)write_text_if_changed(table_path, table.str());
    }
```

`main.cpp`, en el bucle de opciones (y en el texto de uso, `[--namespace <name>]`):

```cpp
            else if (flag == "--namespace" && i + 1 < argc) {
                const std::string_view name = argv[++i];
                const bool identifier = !name.empty() && std::isdigit(static_cast<unsigned char>(name.front())) == 0 &&
                                        std::all_of(name.begin(), name.end(), [](char c) {
                                            return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
                                        });
                if (!identifier) return usage();
                options.inner_namespace = std::string(name);
            }
```

(con `#include <algorithm>`, `<cctype>` y `<string>`).

Comprobación:
```bash
cmake --build --preset mac --target vcsnx_codegen 2>&1 | grep error | head
rm -rf .cache/codegen/check && build/mac/bin/vcsnx_codegen "$EBOOT" --classic .cache/codegen/check 2>/dev/null | tail -1
python3 -I tools/compare_codegen.py .cache/upstream/profiles/vcs/generated .cache/codegen/check
```
Expected: `identical=237 different=0` (sin `--namespace` no cambia nada).

- [ ] **Step 6: el gancho, `main.cpp` y el target `vcsnx_compare`**

`platform/switch/codegen_compare_hook.cpp`:

```cpp
// VCSNX_CODEGEN_COMPARE=1 in vcsnx_compare (cmake/vcsnx_compare.cmake): before some outer dispatches, run the classic
// unit and the fast one (psprecomp::fast, vcsnx_codegen --fast --namespace fast) from the same state and log the first
// difference (2026-10-15, fps stage 3). The game then goes on as if neither had run. Chained calls run inside each
// copy; the starvation boundary is off during the two runs, so no PSP thread switches inside them.
#include "codegen_compare.hpp"

#include "trace_clock.hpp"

#include "psprecomp/runtime.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <string_view>
#include <vector>

namespace psprecomp::fast {
Runtime::RecompiledFunction unit_function_for_pc(std::uint32_t pc) noexcept;   // generated_unit_table.cpp
}

namespace vcsnx {
namespace {

struct CompareState {
    CompareSampler sampler{20u, 20u};
    std::uint64_t same{};
    std::uint64_t different{};
    std::uint64_t skipped{};
    long long last_report_ms{};
    std::vector<std::uint8_t> ram0, vram0, ram_classic, vram_classic;
};

CompareState &state() {
    static CompareState compare;
    return compare;
}

std::string run_unit(psprecomp::Runtime::RecompiledFunction unit, psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    try {
        unit(rt, ctx);
    } catch (const std::exception &error) {
        return error.what();
    }
    return {};
}

void compare_dispatch(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, std::uint32_t pc, std::int32_t) {
    CompareState &s = state();
    const long long now = trace_ms();
    if (now - s.last_report_ms >= 5000) {
        s.last_report_ms = now;
        std::fprintf(stderr, "[codegen-compare] same=%llu different=%llu skipped=%llu distinct=%zu\n",
                     static_cast<unsigned long long>(s.same), static_cast<unsigned long long>(s.different),
                     static_cast<unsigned long long>(s.skipped), s.sampler.distinct_pcs());
    }
    if (!s.sampler.take(pc, now)) return;
    const auto classic = rt.generated_unit_for(pc);
    const auto fast = psprecomp::fast::unit_function_for_pc(pc);
    if (classic == nullptr || fast == nullptr) {
        ++s.skipped;
        return;
    }
    auto &memory = rt.memory();
    const psprecomp::AllegrexContext ctx0 = ctx;
    const psprecomp::Runtime::ChainState chain0 = rt.chain_state();
    memory.save_contents(s.ram0, s.vram0);
    const std::uint64_t starvation = psprecomp::g_runtime_starvation_interval_fast;
    psprecomp::g_runtime_starvation_interval_fast = 0u;

    const std::string classic_error = run_unit(classic, rt, ctx);
    const psprecomp::AllegrexContext ctx_classic = ctx;
    memory.save_contents(s.ram_classic, s.vram_classic);
    ctx = ctx0;
    rt.restore_chain_state(chain0);
    memory.restore_contents(s.ram0, s.vram0);

    const std::string fast_error = run_unit(fast, rt, ctx);
    const std::string difference =
        classic_error != fast_error
            ? "exception classic=\"" + classic_error + "\" fast=\"" + fast_error + "\""
            : first_difference(ctx_classic, ctx, s.ram_classic, memory.ram_contents(), s.vram_classic, memory.vram_contents());
    ctx = ctx0;
    rt.restore_chain_state(chain0);
    memory.restore_contents(s.ram0, s.vram0);
    psprecomp::g_runtime_starvation_interval_fast = starvation;

    if (difference.empty()) {
        ++s.same;
    } else if (++s.different <= 50u) {
        std::fprintf(stderr, "[codegen-compare] DIFF pc=0x%08X %s\n", pc, difference.c_str());
    }
}

}  // namespace

void install_codegen_compare() {
    const char *setting = std::getenv("VCSNX_CODEGEN_COMPARE");
    if (setting == nullptr || std::string_view(setting) != "1") return;
    psprecomp::set_runtime_pre_dispatch_hook(&compare_dispatch);
    std::fprintf(stderr, "[codegen-compare] on: 20 per pc, 20 a second\n");
}

}  // namespace vcsnx
```

`vendor/vcs-recomp/profiles/vcs/host/main.cpp`. Primero, `file` dice si el archivo usa CRLF; si es así, las líneas
nuevas también van en CRLF.
- Después de los `#include`:

```cpp
#if defined(VCSNX_CODEGEN_COMPARE)
namespace vcsnx { void install_codegen_compare(); }  // VCSNX: platform/switch/codegen_compare_hook.cpp
#endif
```

- Justo después de `vcs::install_profile(runtime, user_arena_start);`. Va después porque `install_profile()` deja el
  gancho de pre-despacho en null cuando no hay diagnósticos:

```cpp
#if defined(VCSNX_CODEGEN_COMPARE)
        vcsnx::install_codegen_compare();
#endif
```

Y su fila en `UPSTREAM.md`.

`cmake/vcsnx_compare.cmake`:

```cmake
# vcsnx_compare (fps stage 3): the Mac build that runs the game on the classic translated code and, now and then, the
# fast code beside it (platform/switch/codegen_compare_hook.cpp). VCSNX_COMPARE_FAST_DIR is
# `vcsnx_codegen <EBOOT> --fast <dir> --namespace fast`. Use a build folder of its own (build/mac-compare).
set(VCSNX_COMPARE_FAST_DIR "" CACHE PATH "vcsnx_codegen --fast --namespace fast output for vcsnx_compare")
if(VCSNX_COMPARE_FAST_DIR)
    file(GLOB VCSNX_COMPARE_FAST_SOURCES CONFIGURE_DEPENDS "${VCSNX_COMPARE_FAST_DIR}/*.cpp")
    add_library(vcsnx_aot_fast OBJECT ${VCSNX_COMPARE_FAST_SOURCES})
    target_include_directories(vcsnx_aot_fast PRIVATE "${VCSNX_COMPARE_FAST_DIR}" "${VCSNX_PROFILE_DIR}/host")
    target_link_libraries(vcsnx_aot_fast PRIVATE psprecomp_core)
    target_compile_options(vcsnx_aot_fast PRIVATE "-O${VCSNX_GENERATED_OPT}" -g0 -w -ffp-contract=off)
    add_executable(vcsnx_compare "${VCSNX_PROFILE_DIR}/host/main.cpp" ${VCSNX_HOST_SOURCES}
        "${VCSNX_PLATFORM_DIR}/codegen_compare.cpp" "${VCSNX_PLATFORM_DIR}/codegen_compare_hook.cpp"
        $<TARGET_OBJECTS:vcsnx_aot> $<TARGET_OBJECTS:vcsnx_aot_fast>)
    target_compile_definitions(vcsnx_compare PRIVATE VCSNX_CODEGEN_COMPARE=1)
    vcsnx_configure_host(vcsnx_compare)
    vcsnx_configure_gpu_backend(vcsnx_compare)
endif()
```

Al final de `cmake/vcsnx_game.cmake`, dentro de `if(NOT VCSNX_TARGET_SWITCH)`:
`include("${CMAKE_CURRENT_LIST_DIR}/vcsnx_compare.cmake")`.

`tools/run_mac.sh`: `BIN="${VCSNX_BUILD_DIR:-$ROOT/build/mac}/bin"` y la última línea
`PSPRECOMP_FRAME_TIME_DIAG=1 exec "$BIN/${VCSNX_MAC_EXE:-vcsnx}"`. Se comprueba también que el ejecutable existe
(`[ -x "$BIN/${VCSNX_MAC_EXE:-vcsnx}" ]`), y el comentario de uso nombra las dos variables.

- [ ] **Step 7: la ruta del banco**

`tools/bench/route_newgame.pad`:

```
# Mac bench route for the fps stage 3 comparisons and measurements (plan 2026-10-15-fast-codegen.md): boot, skip the
# intro, start a new game and let its opening scene run. Tuned on the Mac bench; see the plan's Task 6 step 8.
wait-loading
wait 15000
tap PLUS
wait 4000
tap PLUS
wait 4000
tap A
wait 3000
tap A
wait-loading
wait 150000
quit
```

- [ ] **Step 8: pruebas de la propia comparación, con el mismo código en los dos lados**

```bash
uptime   # load average under 8 before a bench run (the Mac bench stalls under load)
rm -rf .cache/codegen/compare-same && build/mac/bin/vcsnx_codegen "$EBOOT" --classic .cache/codegen/compare-same --namespace fast 2>/dev/null | tail -1
cmake --preset mac -B build/mac-compare -DVCSNX_COMPARE_FAST_DIR="$PWD/.cache/codegen/compare-same" > /dev/null
cmake --build build/mac-compare --target vcsnx_compare 2>&1 | grep -E "error|FAILED" | head
mkdir -p .cache/bench
(sleep 170; screencapture -x .cache/bench/route-check.png) &
VCSNX_BUILD_DIR="$PWD/build/mac-compare" VCSNX_MAC_EXE=vcsnx_compare VCSNX_CODEGEN_COMPARE=1 \
  VCSNX_PAD_SCRIPT="$PWD/tools/bench/route_newgame.pad" tools/run_mac.sh "$(dirname "$EBOOT")" \
  > .cache/bench/compare-same.out 2> .cache/bench/compare-same.err
grep "\[codegen-compare\]" .cache/bench/compare-same.err | tail -3
```

Expected:
- la última línea dice `different=0` y `same` > 1000;
- en `.cache/bench/route-check.png` (se mira con Read) se ve el juego en una escena 3D, no un menú.

Si la captura muestra un menú o la intro, se ajustan los `wait` o los `tap` de la ruta y se repite. Cada cambio va con
una regla en el ledger.

Una diferencia aquí es un fallo del gancho, no del generador: el mismo código no puede dar dos resultados. Se busca
qué estado no se restaura con superpowers:systematic-debugging antes de seguir.

Luego, con el código roto a propósito:
```bash
rm -rf .cache/codegen/compare-broken && cp -R .cache/codegen/compare-same .cache/codegen/compare-broken
sed -i '' 's/+ static_cast<std::uint32_t>(1));/+ static_cast<std::uint32_t>(2));/' .cache/codegen/compare-broken/generated_unit_*.cpp
cmake --preset mac -B build/mac-compare -DVCSNX_COMPARE_FAST_DIR="$PWD/.cache/codegen/compare-broken" > /dev/null
cmake --build build/mac-compare --target vcsnx_compare 2>&1 | grep -E "error|FAILED" | head
VCSNX_BUILD_DIR="$PWD/build/mac-compare" VCSNX_MAC_EXE=vcsnx_compare VCSNX_CODEGEN_COMPARE=1 \
  VCSNX_PAD_SCRIPT="$PWD/tools/bench/route_newgame.pad" tools/run_mac.sh "$(dirname "$EBOOT")" \
  > .cache/bench/compare-broken.out 2> .cache/bench/compare-broken.err
grep -c "DIFF" .cache/bench/compare-broken.err
```
Expected: más de 0 líneas `DIFF`, porque la comparación ve el cambio.

- [ ] **Step 9: la comparación de verdad**

```bash
rm -rf .cache/codegen/compare-fast && build/mac/bin/vcsnx_codegen "$EBOOT" --fast .cache/codegen/compare-fast --namespace fast 2>/dev/null | tail -1
cmake --preset mac -B build/mac-compare -DVCSNX_COMPARE_FAST_DIR="$PWD/.cache/codegen/compare-fast" > /dev/null
cmake --build build/mac-compare --target vcsnx_compare 2>&1 | grep -E "error|FAILED" | head
VCSNX_BUILD_DIR="$PWD/build/mac-compare" VCSNX_MAC_EXE=vcsnx_compare VCSNX_CODEGEN_COMPARE=1 \
  VCSNX_PAD_SCRIPT="$PWD/tools/bench/route_newgame.pad" tools/run_mac.sh "$(dirname "$EBOOT")" \
  > .cache/bench/compare-fast.out 2> .cache/bench/compare-fast.err
grep "\[codegen-compare\]" .cache/bench/compare-fast.err | tail -3
```

**Punto de control (spec §3.2):** la última línea tiene que decir `different=0` y `same` > 1000. Se apunta `distinct`.

Si hay `DIFF`:
- se busca la causa con superpowers:systematic-debugging, mirando la línea `DIFF` (pc, registro o dirección), la
  unidad y su texto rápido;
- el arreglo va con una prueba en `test_register_flow` o en `test_render_fast` que falle antes del arreglo;
- se repite este paso hasta llegar a 0.

- [ ] **Step 10: commit**

Verificación previa (incluida `test_codegen_compare`), y:
```bash
git add vendor/vcs-recomp/include/psprecomp/runtime.hpp vendor/vcs-recomp/src/runtime.cpp vendor/vcs-recomp/include/psprecomp/guest_memory.hpp vendor/vcs-recomp/src/guest_memory.cpp vendor/vcs-recomp/profiles/vcs/host/main.cpp UPSTREAM.md platform/switch/codegen_compare.hpp platform/switch/codegen_compare.cpp platform/switch/codegen_compare_hook.cpp tests/platform/test_codegen_compare.cpp cmake/vcsnx_compare.cmake cmake/vcsnx_game.cmake cmake/vcsnx_tests.cmake tools/run_mac.sh tools/vcsnx_codegen tools/bench/route_newgame.pad
git commit -m "test(codegen): Mac build that compares fast and classic code while the game runs

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

El resultado (`same`, `distinct`, captura comprobada) va a `local/notes/perf/notes_60fps.md`.

---

### Task 7: medida en el Mac

**Files:**
- Create: `tools/timeline_gaps.py`, `tools/tests/test_timeline_gaps.py`

**Interfaces:**
- Consumes: `tools/bench/route_newgame.pad`, `VCSNX_BUILD_DIR` (tarea 6), `.cache/codegen/fast` (tarea 5).
- Produces: `windows(lines) -> list[Window]`, `Window(frames, guest_us, span_us)`, el informe por log.

- [ ] **Step 1: la prueba**

`tools/tests/test_timeline_gaps.py`:

```python
"""Tests for tools/timeline_gaps.py (stdlib unittest). Run: python3 -I tools/tests/test_timeline_gaps.py"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from timeline_gaps import Window, last_session, median_report, windows  # noqa: E402

LINES = [
    "[ge-tl] t=0 V a=1 b=0",
    "[ge-tl] t=1000 f a=1 b=0",
    "[ge-tl] t=2000 L a=0 b=0",
    "[ge-tl] t=12000 V a=2 b=0",
    "[ge-tl] t=13000 L a=0 b=0",
    "[ge-tl] t=33000 V a=3 b=0",
    "noise",
    "[ge-tl] t=0 V a=900 b=0",
    "[ge-tl] t=500 f a=1 b=0",
    "[ge-tl] t=600 f a=0 b=0",
    "[ge-tl] t=1000 L a=0 b=0",
    "[ge-tl] t=9000 V a=901 b=0",
]


class TimelineGapsTest(unittest.TestCase):
    def test_windows_split_where_t_starts_again(self) -> None:
        self.assertEqual(windows(LINES), [Window(frames=1, guest_us=30000, span_us=33000),
                                          Window(frames=1, guest_us=8000, span_us=9000)])

    def test_report_gives_medians(self) -> None:
        text = median_report("run", windows(LINES))
        self.assertIn("windows=2", text)
        self.assertIn("guest_ms_per_frame=19.00", text)
        self.assertIn("frame_ms=21.00", text)

    def test_only_the_last_session(self) -> None:
        self.assertEqual(last_session("a\n--- vcsnx session ---\nb\n--- vcsnx session ---\nc\n"), "\nc\n")


if __name__ == "__main__":
    unittest.main()
```

Run: `python3 -I tools/tests/test_timeline_gaps.py`
Expected: `ModuleNotFoundError: No module named 'timeline_gaps'`.

- [ ] **Step 2: `tools/timeline_gaps.py`**

```python
"""Game-code time per frame from [ge-tl] timeline windows (fps stage 3, stdlib only).

Usage: python3 -I tools/timeline_gaps.py <log> [<log> ...]
A log holds the lines of VCSNX_GE_TIMELINE_EVERY windows ("[ge-tl] t=<us> <kind> a=<n> b=<n>", t counted from each
window's first event; platform/switch/ge_timeline.hpp). Only the text after the last "--- vcsnx session ---" counts.
Per window: frames = 'f' events with a=1 (a new game frame); guest = the time from each 'L' (frame limiter done: the
game's own code runs) to the next 'V' (its next vblank call). Prints, per log, the windows used and the medians of
guest ms per frame, frame ms (window span per frame) and guest share.
"""
from __future__ import annotations

import argparse
import re
import statistics
import sys
from dataclasses import dataclass
from pathlib import Path

LINE = re.compile(r"\[ge-tl\] t=(-?\d+) (\S) a=(\d+) b=(-?\d+)")
SESSION = "--- vcsnx session ---"


@dataclass(frozen=True)
class Window:
    frames: int
    guest_us: int
    span_us: int


def _summarize(events: list[tuple[int, str, int]]) -> Window | None:
    frames = sum(1 for _, kind, a in events if kind == "f" and a == 1)
    guest, pending = 0, None
    for t, kind, _ in events:
        if kind == "L":
            pending = t
        elif kind == "V" and pending is not None:
            guest += t - pending
            pending = None
    span = events[-1][0] - events[0][0]
    return Window(frames, guest, span) if frames > 0 and span > 0 else None


def windows(lines: list[str]) -> list[Window]:
    """The timeline windows in `lines`; a window starts where t goes back."""
    result: list[Window] = []
    events: list[tuple[int, str, int]] = []
    for line in lines:
        match = LINE.search(line)
        if not match:
            continue
        t, kind, a = int(match[1]), match[2], int(match[3])
        if events and t < events[-1][0]:
            window = _summarize(events)
            if window:
                result.append(window)
            events = []
        events.append((t, kind, a))
    if events:
        window = _summarize(events)
        if window:
            result.append(window)
    return result


def last_session(text: str) -> str:
    index = text.rfind(SESSION)
    return text if index < 0 else text[index + len(SESSION):]


def median_report(name: str, found: list[Window]) -> str:
    if not found:
        return f"{name}: windows=0"
    guest = statistics.median(w.guest_us / w.frames / 1000 for w in found)
    frame = statistics.median(w.span_us / w.frames / 1000 for w in found)
    share = statistics.median(w.guest_us / w.span_us for w in found)
    return f"{name}: windows={len(found)} guest_ms_per_frame={guest:.2f} frame_ms={frame:.2f} guest_share={share:.1%}"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Game-code time per frame from [ge-tl] windows.")
    parser.add_argument("logs", type=Path, nargs="+")
    args = parser.parse_args(argv)
    for path in args.logs:
        print(median_report(str(path), windows(last_session(path.read_text(errors="replace")).splitlines())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
```

Run: `python3 -I tools/tests/test_timeline_gaps.py`
Expected: `Ran 3 tests` … `OK`.

- [ ] **Step 3: la build del Mac con el código rápido**

```bash
cmake --preset mac -B build/mac-fast -DVCSNX_GENERATED_DIR="$PWD/.cache/codegen/fast" > /dev/null
cmake --build build/mac-fast --target vcsnx 2>&1 | grep -E "error|FAILED" | head
cmake --build --preset mac --target vcsnx 2>&1 | grep -E "error|FAILED" | head
```
Expected: las dos sin errores. `build/mac` sigue con `generated/`, que es el corpus publicado y es idéntico a
`.cache/codegen/classic`.

- [ ] **Step 4: dos pasadas de cada una por la misma ruta**

```bash
uptime
for run in classic-1 fast-1 classic-2 fast-2; do
  dir=build/mac; [[ $run == fast* ]] && dir=build/mac-fast
  VCSNX_BUILD_DIR="$PWD/$dir" VCSNX_GE_TIMELINE_EVERY=900 VCSNX_PAD_SCRIPT="$PWD/tools/bench/route_newgame.pad" \
    tools/run_mac.sh "$(dirname "$EBOOT")" > .cache/bench/$run.out 2> .cache/bench/$run.err
done
python3 -I tools/timeline_gaps.py .cache/bench/classic-1.err .cache/bench/classic-2.err .cache/bench/fast-1.err .cache/bench/fast-2.err
```

Expected: cuatro líneas con `windows=` > 5 y su `guest_ms_per_frame`.

**Punto de control (spec §6.3):** la media de `guest_ms_per_frame` de las dos pasadas rápidas tiene que ser como mucho
0,70 × la de las dos clásicas.
- Si se cumple, se sigue a la tarea 8.
- Si no, se para: se apuntan los números y se pregunta al usuario (plan B o dejarlo).

Los números van a `local/notes/perf/notes_60fps.md`.

- [ ] **Step 5: commit**

Verificación previa, y:
```bash
git add tools/timeline_gaps.py tools/tests/test_timeline_gaps.py
git commit -m "test(perf): game-code time per frame from timeline windows

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 8: build de prueba en la Switch y sesión del usuario

**Files:** ninguno del repo; builds en `local/notes/perf/switch-builds/`, logs en `local/console-logs/`, notas en
`local/notes/perf/notes_60fps.md`.

**Interfaces:**
- Consumes: `build/switch-fast` (tarea 5), `tools/timeline_gaps.py` (tarea 7), el log de la sesión M
  (`local/console-logs/2026-10-15-session-m/`).

- [ ] **Step 1: la build**

```bash
cmake --build build/switch-fast 2>&1 | grep -E "error|FAILED" | tail -3
sha=$(shasum -a 256 build/switch-fast/vcsnx.nro | cut -c1-16)
mkdir -p local/notes/perf/switch-builds/$sha
cp build/switch-fast/vcsnx.nro build/switch-fast/vcs_game.so build/switch-fast/vcsnx.elf local/notes/perf/switch-builds/$sha/
ls -la local/notes/perf/switch-builds/$sha
```
Expected: `vcsnx.nro` y `vcs_game.so` nuevos. El nro tiene el ABI del módulo que corresponde, porque los dos salen del
mismo árbol.

- [ ] **Step 2: subir**

Se pide al usuario que abra DBI en modo FTP. Con "dbi listo", se suben `vcsnx.nro` y `vcs_game.so` a `/switch/vcsnx/`
con el mismo procedimiento FTP de la etapa 1 (una conexión ftplib) y se verifica el tamaño y el principio del
contenido de cada uno.

- [ ] **Step 3: la sesión del usuario**

Se le pide al usuario:
1. que juegue la misma ruta que en la sesión M (unos 10 minutos, con las mismas zonas);
2. su lista de prueba: misiones, conducir, menús, guardar y cargar; tope de la cámara al mirar arriba; pantalla
   ancha; analógico en coche y a pie;
3. que diga "dbi listo" para bajar los logs.

Los logs van a `local/console-logs/$(date +%F)-session-n/`.

- [ ] **Step 4: comparar con la sesión M**

```bash
python3 -I tools/timeline_gaps.py local/console-logs/2026-10-15-session-m/perf.log local/console-logs/$(date +%F)-session-n/perf.log
```
Expected: dos líneas con `guest_ms_per_frame`.

Se comparan también los vblank/s del latido de 2 s (mediana, como en la sesión M) y se mira el log por si hay
`unsupported`, `Allegrex` o `crash`.

**Punto de control (spec §4):** el código del juego por frame baja al menos un 30% y la lista de prueba del usuario no
encuentra fallos nuevos. Los fps se reportan, salgan los que salgan.

- [ ] **Step 5: cierre del plan 1**

- Se apuntan en `local/notes/perf/notes_60fps.md` y en `local/notes/perf/task_plan_60fps.md` las medidas de las
  tareas 5, 6, 7 y 8, y la respuesta del usuario.
- Se le presenta al usuario el resultado con números.
- Si los puntos de control están pasados, el siguiente paso es escribir el plan 2: el kit con las opciones de
  producción, `vcsnx_codegen.exe` con `mingw-w64`, los hashes de la salida rápida, el paso nuevo del Builder con su
  vuelta atrás y la opción "Código clásico", el `JobPlanner` con la memoria medida, y el Builder 0.4.0 junto con la
  etapa 1. Para eso hace falta el visto bueno del usuario.
