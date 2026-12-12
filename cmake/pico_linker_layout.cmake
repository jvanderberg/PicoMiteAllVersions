# cmake/pico_linker_layout.cmake — PicoMite's changes to the Pico SDK's
# default memory layout.
#
# The SDK assembles its linker script from fragments under
# script_include/; a fragment of the same name in a directory registered
# with pico_add_linker_script_override_path() takes its place. Each
# override here is generated at configure time from the SDK's own
# fragment, so the SDK tree is never modified. Every edit is matched
# against the SDK text exactly, and configuration stops with an error if
# an SDK update has changed it.
#
# picomite_linker_layout(<target>) always applies:
#
#   Complex maths from flash. The SDK keeps libgcc and libm out of the
#   flash .text/.rodata rules, so the .data catch-all copies them into
#   RAM. For MMBasic that is ~9.6 KB of RAM spent on complex arithmetic
#   used only by the complex MATH functions: libgcc's
#   _divdc3/_muldc3/_divsc3/_mulsc3 (~5.8 KB) and libm's c* functions
#   (~4 KB). libm now links from flash, and the four libgcc objects are
#   claimed for flash ahead of the rule that keeps the rest of libgcc
#   (shifts, switch helpers: small and hot) in RAM. None of them is
#   called from an interrupt handler or while flash is being written.
#
# With PICOMITE_SD_BOOTLOADER_LAYOUT set (a port's port_sources.cmake
# sets it under SDBOOT=true), it also applies:
#
#   SD-card bootloader layout. The bootloader owns the first 256 KB of
#   flash and jumps to the application's vector table, so FLASH starts
#   256 KB in, and on the RP2040 the image carries no boot2.

set(_PICOMITE_SDK_SCRIPT_INCLUDE
    "${PICO_SDK_PATH}/src/rp2_common/pico_standard_link/script_include")

# Write <out_dir>/<name>: the SDK fragment <name> with each OLD/NEW pair
# in the remaining arguments replaced.
function(_picomite_derive_fragment out_dir name)
    set(_src "${_PICOMITE_SDK_SCRIPT_INCLUDE}/${name}")
    if(NOT EXISTS "${_src}")
        message(FATAL_ERROR "pico_linker_layout: no SDK linker fragment ${_src}")
    endif()
    file(READ "${_src}" _text)
    set(_pairs ${ARGN})
    list(LENGTH _pairs _n)
    math(EXPR _last "${_n} - 1")
    foreach(_i RANGE 0 ${_last} 2)
        math(EXPR _j "${_i} + 1")
        list(GET _pairs ${_i} _old)
        list(GET _pairs ${_j} _new)
        string(FIND "${_text}" "${_old}" _pos)
        if(_pos EQUAL -1)
            message(FATAL_ERROR
                "pico_linker_layout: ${_src} no longer contains\n"
                "    ${_old}\n"
                "Update cmake/pico_linker_layout.cmake for this SDK.")
        endif()
        string(REPLACE "${_old}" "${_new}" _text "${_text}")
    endforeach()
    _picomite_write_fragment("${out_dir}" "${name}" "${_text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_src}")
endfunction()

# Write <out_dir>/<name> with <text>, touching it only when it changes so
# reconfiguring does not force a relink.
function(_picomite_write_fragment out_dir name text)
    file(WRITE "${out_dir}/${name}.tmp" "${text}")
    configure_file("${out_dir}/${name}.tmp" "${out_dir}/${name}" COPYONLY)
    file(REMOVE "${out_dir}/${name}.tmp")
endfunction()

function(picomite_linker_layout target)
    set(_dir "${CMAKE_BINARY_DIR}/picomite_linker")
    file(MAKE_DIRECTORY "${_dir}")

    _picomite_derive_fragment("${_dir}" default_text_excludes.incl
        "*(EXCLUDE_FILE(*libgcc.a: *libm.a:) .text*)"
        "*libgcc.a:_divdc3.o(.text*)
*libgcc.a:_muldc3.o(.text*)
*libgcc.a:_divsc3.o(.text*)
*libgcc.a:_mulsc3.o(.text*)
*(EXCLUDE_FILE(*libgcc.a:) .text*)")
    _picomite_derive_fragment("${_dir}" default_rodata_excludes.incl
        "*(EXCLUDE_FILE(*libgcc.a: *libm.a:) .rodata*)"
        "*(EXCLUDE_FILE(*libgcc.a:) .rodata*)")

    if(PICOMITE_SD_BOOTLOADER_LAYOUT)
        # Same flash size the SDK would use for pico_flash_region.ld.
        if(PICO_FLASH_SIZE_BYTES)
            set(_flash "${PICO_FLASH_SIZE_BYTES}")
        elseif(PICO_DEFAULT_FLASH_SIZE_BYTES)
            set(_flash "${PICO_DEFAULT_FLASH_SIZE_BYTES}")
        else()
            set(_flash "2 * 1024 * 1024")
        endif()
        _picomite_write_fragment("${_dir}" pico_flash_region.ld
            "FLASH(rx) : ORIGIN = 0x10000000 + 256k, LENGTH = (${_flash}) - 256k\n")
        if(PICO_PLATFORM STREQUAL "rp2040")
            _picomite_write_fragment("${_dir}" section_boot2.incl
                "SECTIONS\n{\n    /DISCARD/ : { *(.boot2) }\n}\n")
        endif()
    endif()

    pico_add_linker_script_override_path(${target} "${_dir}" GLOB_FILES)
endfunction()
