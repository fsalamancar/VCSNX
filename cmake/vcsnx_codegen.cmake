# vcsnx_codegen (fps stage 3, docs/superpowers/specs/2026-10-15-fast-codegen-design.md): the VCS translated code
# from the player's EBOOT. Mac build; the Builder's Windows copy comes with plan 2.
add_library(vcsnx_codegen_core STATIC
    tools/vcsnx_codegen/auto_generate.cpp
    tools/vcsnx_codegen/instruction_text.cpp
    tools/vcsnx_codegen/instruction_text_vfpu.cpp
    tools/vcsnx_codegen/instruction_text_vfpu_math.cpp
    tools/vcsnx_codegen/lowering.cpp
    tools/vcsnx_codegen/patches.cpp
    tools/vcsnx_codegen/register_flow.cpp
    tools/vcsnx_codegen/render_classic.cpp
    tools/vcsnx_codegen/render_fast.cpp
    tools/vcsnx_codegen/unit_ir.cpp
    tools/vcsnx_codegen/upstream_patches.cpp)
target_include_directories(vcsnx_codegen_core PUBLIC "${CMAKE_SOURCE_DIR}/tools/vcsnx_codegen")
target_link_libraries(vcsnx_codegen_core PUBLIC psprecomp_core)
add_executable(vcsnx_codegen tools/vcsnx_codegen/main.cpp)
target_link_libraries(vcsnx_codegen PRIVATE vcsnx_codegen_core)
