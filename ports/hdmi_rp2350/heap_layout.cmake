# Give just this target a private override of the SDK data section.
# Keep these buffers inside the SDK's normal zero-initialised .bss, with
# inactive WiFi pools below the heap and inactive HID storage above video.
set(_sdk_data "${PICO_SDK_PATH}/src/rp2_common/pico_standard_link/script_include/section_default_data.incl")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_sdk_data}")
file(READ "${_sdk_data}" _data)
set(_bss "*(SORT_BY_ALIGNMENT(SORT_BY_NAME(.bss*)))")
string(REPLACE "${_bss}" "
        . = ALIGN(256);
        __hdmi_wifi_start = .;
        *(.bss.memp_memory_*_base)
        . = ALIGN(256);
        __hdmi_heap_start = .;
        *(.bss.AllMemory)
        __hdmi_hid_start = .;
        *(.bss._hidh_epbuf)
        *(.bss.hid_pads)
        . = ALIGN(256);
        __hdmi_hid_end = .;
        ASSERT(AllMemory == __hdmi_heap_start, \"Unexpected HDMI heap layout\");
        ASSERT(__hdmi_heap_start > __hdmi_wifi_start && __hdmi_hid_end > __hdmi_hid_start, \"Missing HDMI pools\");
        ASSERT(__hdmi_heap_start - __hdmi_wifi_start + __hdmi_hid_end - __hdmi_hid_start <= 65536, \"HDMI heap map too small\");
        ${_bss}" _layout "${_data}")
if(_layout STREQUAL _data)
    message(FATAL_ERROR "Cannot locate the Pico SDK .bss section for HDMI")
endif()
set(_hdmi_ld "${CMAKE_CURRENT_BINARY_DIR}/hdmi_ld")
file(MAKE_DIRECTORY "${_hdmi_ld}")
file(GENERATE OUTPUT "${_hdmi_ld}/section_default_data.incl" CONTENT "${_layout}")
target_link_options(PicoMite BEFORE PRIVATE "-Wl,-L${_hdmi_ld}")
set_property(TARGET PicoMite APPEND PROPERTY LINK_DEPENDS "${_hdmi_ld}/section_default_data.incl")
