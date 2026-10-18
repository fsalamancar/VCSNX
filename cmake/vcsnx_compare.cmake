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
