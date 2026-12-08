# Nintendo Switch (devkitA64 + libnx) target wiring for Secret of Evermore.
#
# Configure with devkitPro's toolchain wrapper:
#   /opt/devkitpro/portlibs/switch/bin/aarch64-none-elf-cmake -S . -B build-switch -G Ninja -DCMAKE_BUILD_TYPE=Release
# or simply run switch/build.sh.

set(SOE_SWITCH_APP_TITLE "Secret of Evermore Recompiled" CACHE STRING "NRO title")
set(SOE_SWITCH_APP_AUTHOR "Thorhax" CACHE STRING "NRO author" FORCE)
set(SOE_SWITCH_APP_VERSION "1.1.0" CACHE STRING "NRO version" FORCE)
option(SOE_SWITCH_LAUNCHER "Include the Dear ImGui launcher (Mods, Controls, Settings)" ON)
set(SOE_SWITCH_ICON "${CMAKE_CURRENT_LIST_DIR}/icon.jpg" CACHE FILEPATH "NRO icon (256x256 JPEG)")

include("${CMAKE_CURRENT_LIST_DIR}/thorhax_intro/thorhax_intro.cmake")

function(soe_switch_target target)
    target_sources(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/switch/switch_main.c)
    thorhax_intro_add(${target})
    target_compile_definitions(${target} PRIVATE SOE_DESKTOP_ENTRY=soe_desktop_main)
    target_include_directories(${target} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/switch/compat)
    if(SOE_SWITCH_LAUNCHER)
        # The shared Dear ImGui launcher over GLES2.
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/recomp/launcher/boxart.tga")
            recomp_target_launcher_ui(${target} CONSOLE snes
                BOXART ${CMAKE_CURRENT_SOURCE_DIR}/recomp/launcher/boxart.tga)
        else()
            recomp_target_launcher_ui(${target} CONSOLE snes)
        endif()
        target_compile_definitions(${target} PRIVATE SOE_SWITCH_LAUNCHER=1
            SOE_QUICK_MENU_SDLRENDERER2=1
            IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS)
        recomp_target_runtime_ui_sdlrenderer2(${target})
        set_source_files_properties(${RECOMP_UI_ROOT}/src/third_party/tinyfiledialogs.c
            PROPERTIES HEADER_FILE_ONLY ON)
        target_sources(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/switch/tinyfd_switch.c)
    else()
        target_include_directories(${target} PRIVATE ${RECOMP_UI_ROOT}/src)
    endif()
    target_link_libraries(${target} PRIVATE nx m)
    # Apply -O3 + LTO across the hottest console code paths (65816 interpreter,
    # memory bus, PPU, SPC700/DSP, and per-frame hooks) so hot helpers inline
    # across translation units on ARM64 without bloating the huge AOT banks.
    set(_soe_hot_sources
        ${SNESRECOMP_RUNNER_ROOT}/src/snes/interp816.c
        ${SNESRECOMP_RUNNER_ROOT}/src/snes/interp_bridge.c
        ${SNESRECOMP_RUNNER_ROOT}/src/snes/ppu.c
        ${SNESRECOMP_RUNNER_ROOT}/src/snes/dsp.c
        ${SNESRECOMP_RUNNER_ROOT}/src/snes/spc.c
        ${SNESRECOMP_RUNNER_ROOT}/src/snes/apu.c
        ${SNESRECOMP_RUNNER_ROOT}/src/snes/snes.c
        ${SNESRECOMP_RUNNER_ROOT}/src/snes/cart.c
        ${SNESRECOMP_RUNNER_ROOT}/src/snes/dma.c
        ${SNESRECOMP_RUNNER_ROOT}/src/common_cpu_infra.c
        ${SNESRECOMP_RUNNER_ROOT}/src/common_rtl.c
        ${SNESRECOMP_RUNNER_ROOT}/src/beam_frame_driver.c
        ${SNESRECOMP_RUNNER_ROOT}/src/cpu_state.c
        ${SNESRECOMP_RUNNER_ROOT}/src/recomp_hw.c
        ${SNESRECOMP_RUNNER_ROOT}/src/widescreen.c
        src/game_rtl.c
        src/soe_widescreen.c
        src/soe_cheats.c
        src/soe_qol.c)
    set_source_files_properties(${_soe_hot_sources} PROPERTIES
        COMPILE_OPTIONS "-O3;-flto")
    file(GLOB _soe_gen_sources "${CMAKE_CURRENT_SOURCE_DIR}/src/gen/*.c")
    if(_soe_gen_sources)
        set_source_files_properties(${_soe_gen_sources} PROPERTIES
            COMPILE_OPTIONS "-O3")
    endif()
    target_link_options(${target} PRIVATE -flto=4 -O3)
    set_target_properties(${target} PROPERTIES OUTPUT_NAME "SecretOfEvermore" SUFFIX ".elf")

    nx_generate_nacp(${target}.nacp
        NAME "${SOE_SWITCH_APP_TITLE}"
        AUTHOR "${SOE_SWITCH_APP_AUTHOR}"
        VERSION "${SOE_SWITCH_APP_VERSION}")
    if(EXISTS "${SOE_SWITCH_ICON}")
        nx_create_nro(${target} OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/SecretOfEvermore.nro
            NACP ${target}.nacp ICON "${SOE_SWITCH_ICON}")
    else()
        nx_create_nro(${target} OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/SecretOfEvermore.nro
            NACP ${target}.nacp)
    endif()
endfunction()
