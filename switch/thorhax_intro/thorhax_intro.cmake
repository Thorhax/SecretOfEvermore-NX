# Thorhax startup intro player (Nintendo Switch)
#   include(thorhax_intro/thorhax_intro.cmake)
#   thorhax_intro_add(<target>)
function(thorhax_intro_add target)
    set(_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    target_sources(${target} PRIVATE
        "${_dir}/thorhax_intro.cpp"
        "${_dir}/pl_mpeg_impl.cpp")
    target_include_directories(${target} PRIVATE "${_dir}")
    # Embed .mpg and .pcm via .incbin without LTO so assembler symbols reach the linker.
    set_source_files_properties("${_dir}/thorhax_intro.cpp" PROPERTIES
        COMPILE_DEFINITIONS "THORHAX_INTRO_DIR=\"${_dir}\""
        OBJECT_DEPENDS "${_dir}/thorhax_intro.mpg;${_dir}/thorhax_intro.pcm"
        COMPILE_OPTIONS "-O2;-fno-lto")
    set_source_files_properties("${_dir}/pl_mpeg_impl.cpp" PROPERTIES
        COMPILE_OPTIONS "-O3;-fno-lto")
endfunction()
