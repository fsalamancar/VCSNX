# vkpresent.nro (2026-10-15): checks that NVK presents straight to the screen (VK_NN_vi_surface) after SDL has had the
# window and let it go, and that SDL can take it back. Linked like the game: SDL2 with the isolated legacy EGL, then
# mesa-switch's Vulkan.
add_executable(vkpresent "${CMAKE_SOURCE_DIR}/tools/vkpresent/vkpresent.cpp" "${VCSNX_PLATFORM_DIR}/legacy_c11_shim.c")
target_include_directories(vkpresent PRIVATE ${VCSNX_SDL2_INCLUDE_DIRS})
target_compile_options(vkpresent PRIVATE ${VCSNX_SDL2_CFLAGS_OTHER})
target_link_libraries(vkpresent PRIVATE ${VCSNX_SDL2_SWITCH_LDFLAGS})
vcsnx_link_mesa_vulkan(vkpresent)
nx_generate_nacp(vkpresent.nacp NAME "VCSNX present probe" AUTHOR "VCSNX" VERSION "${PROJECT_VERSION}")
nx_create_nro(vkpresent NACP vkpresent.nacp)
