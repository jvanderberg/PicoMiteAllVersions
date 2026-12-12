# cmake/pico_sdk_pin.cmake — select the one Pico SDK this tree builds with.
#
# The version is pinned in tools/pico_sdk_version.txt and the checkout is
# made by tools/setup_pico_sdk.sh: a stock clone of that tag with the
# submodule commits it records. Include this before pico_sdk_import.cmake.
#
# SDK location, in order:
#   -DPICO_SDK_PATH=<dir>                 explicit, for this build tree
#   $PICOMITE_PICO_SDK_DIR                environment override
#   tools/setup_pico_sdk.sh --default-path, cloned there if missing
# A PICO_SDK_PATH environment variable is ignored: it usually points at a
# general-purpose SDK that other projects share.
#
# Whichever SDK is chosen must pass tools/setup_pico_sdk.sh --check (pinned
# version, unmodified, submodules at the recorded commits), unless the
# build is configured with -DPICOMITE_ALLOW_OTHER_PICO_SDK=ON.

set(_pin_tool "${CMAKE_CURRENT_LIST_DIR}/../tools/setup_pico_sdk.sh")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${_pin_tool}" "${CMAKE_CURRENT_LIST_DIR}/../tools/pico_sdk_commit.txt"
    "${CMAKE_CURRENT_LIST_DIR}/../tools/pico_sdk_version.txt")
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../tools/pico_sdk_version.txt"
    PICOMITE_PICO_SDK_VERSION LIMIT_COUNT 1)

if(NOT PICO_SDK_PATH)
    # Honours $PICOMITE_PICO_SDK_DIR.
    execute_process(COMMAND bash "${_pin_tool}" --default-path
        OUTPUT_VARIABLE PICO_SDK_PATH OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT EXISTS "${PICO_SDK_PATH}")
        message(STATUS "Fetching Pico SDK ${PICOMITE_PICO_SDK_VERSION} into ${PICO_SDK_PATH}")
        execute_process(COMMAND bash "${_pin_tool}" "${PICO_SDK_PATH}"
            RESULT_VARIABLE _rc OUTPUT_QUIET)
        if(_rc)
            message(FATAL_ERROR "Could not fetch the pinned Pico SDK (tools/setup_pico_sdk.sh)")
        endif()
    endif()
endif()

if(NOT PICOMITE_ALLOW_OTHER_PICO_SDK)
    execute_process(COMMAND bash "${_pin_tool}" --check "${PICO_SDK_PATH}"
        RESULT_VARIABLE _rc ERROR_VARIABLE _err)
    if(_rc)
        message(FATAL_ERROR "${_err}"
            "(configure with -DPICOMITE_ALLOW_OTHER_PICO_SDK=ON to build with it anyway)")
    endif()
endif()
message(STATUS "Pico SDK ${PICOMITE_PICO_SDK_VERSION}: ${PICO_SDK_PATH}")

# picotool goes with the SDK: each SDK release requires the picotool
# release of the same number. Build it once from that tag into a directory
# next to the SDK checkout and reuse it, so whatever picotool is installed
# on the machine (Homebrew, apt) never decides the build.
get_filename_component(_pin_cache "${PICO_SDK_PATH}" DIRECTORY)
set(PICOTOOL_FETCH_FROM_GIT_PATH "${_pin_cache}/picotool-${PICOMITE_PICO_SDK_VERSION}")
if(NOT EXISTS "${PICOTOOL_FETCH_FROM_GIT_PATH}/picotool/picotoolConfig.cmake")
    set(PICOTOOL_FORCE_FETCH_FROM_GIT ON)
endif()
