# cmake/flash_resident_complex_math.cmake — link the complex-number
# library code from flash instead of RAM.
#
# The Pico SDK's default linker script keeps libgcc and libm out of the
# flash .text/.rodata rules, so the .data catch-all copies them into RAM.
# For MMBasic that is ~9.6 KB of RAM spent on complex arithmetic used only
# by the complex MATH functions: libgcc's _divdc3/_muldc3/_divsc3/_mulsc3
# (~5.8 KB) and libm's c* functions (~4 KB). On the RP2040 VGA build that
# RAM is the difference between fitting and overflowing.
#
# picomite_link_complex_math_from_flash(<target>) derives a linker script
# from the SDK's own memmap_default.ld (the SDK tree is never modified)
# with two edits:
#   - libm is no longer excluded from the flash .text and .rodata rules;
#   - libgcc's four complex-arithmetic objects are claimed for flash ahead
#     of the rule that keeps the rest of libgcc (shifts, switch helpers,
#     small and hot) in RAM.
# Neither is called from an interrupt handler or while flash is being
# written, so they do not need to be RAM-resident.
#
# The edits match the SDK script text exactly. If an SDK update changes
# that text, configuration stops with an error naming the line instead of
# silently linking the libraries back into RAM.
#
# Targets that already chose their own linker script (SDBOOT) are left
# alone; the scripts under cmake/linker/ carry the same two edits.

function(picomite_link_complex_math_from_flash target)
    get_target_property(_existing ${target} PICO_TARGET_LINKER_SCRIPT)
    if(_existing)
        return()
    endif()

    set(_sdk_script "${PICO_LINKER_SCRIPT_PATH}/memmap_default.ld")
    if(NOT EXISTS "${_sdk_script}")
        message(FATAL_ERROR
            "flash_resident_complex_math: no SDK linker script at ${_sdk_script}")
    endif()
    file(READ "${_sdk_script}" _ld)

    set(_text_rule "*(EXCLUDE_FILE(*libgcc.a: *libc.a:*lib_a-mem*.o *libm.a:) .text*)")
    set(_rodata_rule "*(EXCLUDE_FILE(*libgcc.a: *libc.a:*lib_a-mem*.o *libm.a:) .rodata*)")
    foreach(_rule IN ITEMS "${_text_rule}" "${_rodata_rule}")
        string(FIND "${_ld}" "${_rule}" _pos)
        if(_pos EQUAL -1)
            message(FATAL_ERROR
                "flash_resident_complex_math: ${_sdk_script} no longer contains\n"
                "    ${_rule}\n"
                "Update cmake/flash_resident_complex_math.cmake for this SDK.")
        endif()
    endforeach()

    string(REPLACE "${_text_rule}"
        "*libgcc.a:_divdc3.o(.text*)
        *libgcc.a:_muldc3.o(.text*)
        *libgcc.a:_divsc3.o(.text*)
        *libgcc.a:_mulsc3.o(.text*)
        *(EXCLUDE_FILE(*libgcc.a: *libc.a:*lib_a-mem*.o) .text*)"
        _ld "${_ld}")
    string(REPLACE "${_rodata_rule}"
        "*(EXCLUDE_FILE(*libgcc.a: *libc.a:*lib_a-mem*.o) .rodata*)"
        _ld "${_ld}")

    # Written next to the SDK-generated pico_flash_region.ld that the
    # script INCLUDEs; the SDK already puts that directory on the linker
    # search path.
    set(_out "${CMAKE_BINARY_DIR}/memmap_picomite.ld")
    file(WRITE "${_out}.tmp" "${_ld}")
    configure_file("${_out}.tmp" "${_out}" COPYONLY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_sdk_script}")

    pico_set_linker_script(${target} "${_out}")
endfunction()
