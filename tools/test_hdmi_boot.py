#!/usr/bin/env python3
"""Exercise the linked HDMI firmware without a board (pip install unicorn pyelftools)."""
from itertools import product
from pathlib import Path
import sys

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_SP

path = Path(sys.argv[1] if len(sys.argv) > 1 else "build_all/rp2350HDMI/rp2350HDMI.elf")
with path.open("rb") as file:
    elf = ELFFile(file)
    symbols = {s.name: s for s in elf.get_section_by_name(".symtab").iter_symbols()}
    image = [(s["p_vaddr"], s.data()) for s in elf.iter_segments() if s["p_type"] == "PT_LOAD"]


def addr(name):
    sym = symbols[name]
    return sym["st_value"] & ~1 if sym["st_info"]["type"] == "STT_FUNC" else sym["st_value"]


def word(name):
    return int.from_bytes(cpu.mem_read(addr(name), 4), "little")


def put(name, value):
    cpu.mem_write(addr(name), value.to_bytes(4, "little"))


def call(name, arg=0):
    cpu.reg_write(UC_ARM_REG_SP, 0x20081ff0)
    cpu.reg_write(UC_ARM_REG_LR, 0x10000001)
    cpu.reg_write(UC_ARM_REG_R0, arg)
    try:
        cpu.emu_start(addr(name) | 1, 0x10000000, count=2000000)
    except UcError:
        print(name, "at", hex(cpu.reg_read(UC_ARM_REG_PC)))
        raise
    assert cpu.reg_read(UC_ARM_REG_PC) == 0x10000000, name
    return cpu.reg_read(UC_ARM_REG_R0)


def boot():
    global cpu
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    cpu.mem_map(0x10000000, 0x200000)
    cpu.mem_map(0x20000000, 0x82000)
    for base, data in image:
        if data:
            cpu.mem_write(base, data)
    call("port_set_default_options")


# The flash ABI uses offsets 104/105 for USB host and radio enable,
# and 243 for PSRAM CS. Cover all framebuffer sizes in hdmi_scanout.c.
for cdc, wifi, psram, video in product((0, 1), (0, 1), (0, 1), (153600, 240000, 203520, 192000)):
    boot()
    assert cpu.mem_read(addr("Option") + 104, 2) == b"\0\0"
    cpu.mem_write(addr("Option") + 104, bytes([1 - cdc, wifi]))
    cpu.mem_write(addr("Option") + 243, bytes([psram]))
    put("heap_memory_size", word("heap_memory_size") + 153600 - video)
    call("port_configure_boot_memory")
    assert call("port_program_capacity") == 120 * 1024
    assert call("port_radio_enabled") == wifi
    assert call("hdmi_usb_console") == cdc
    start = addr("AllMemory") if wifi else addr("__hdmi_wifi_start")
    end = addr("__hdmi_hid_end") if cdc else addr("__hdmi_hid_start")
    if psram:
        assert word("psmap_size_bytes") == 14 * 1024
        assert word("psmap") == start
        start += word("psmap_size_bytes")
    size = word("heap_memory_size")
    assert start == word("MMHeap") and start % 256 == size % 256 == 0
    assert size <= symbols["mmap"]["st_size"] * 1024
    assert word("FRAMEBUFFER") == start + size + 256
    assert 0 <= end - word("FRAMEBUFFER") - video < 256
    guard = start - (word("psmap_size_bytes") if psram else 0) - 4
    cpu.mem_write(guard, b"left")
    cpu.mem_write(word("FRAMEBUFFER"), b"vide")
    if psram:
        put("PSRAMsize", 6 * 1024 * 1024)
        cpu.mem_write(word("psmap"), b"test")
    call("InitHeap", 1)
    if psram:
        assert word("psmap") + word("psmap_size_bytes") == start
        assert cpu.mem_read(word("psmap"), 4) == bytes(4)
        put("PSRAMsize", 0)  # exercise the full on-chip allocator below
    ptr = call("TryGetMemory", size - 256)
    assert start <= ptr <= start + 256
    call("FreeMemory", ptr)
    assert cpu.mem_read(guard, 4) == b"left"
    assert cpu.mem_read(word("FRAMEBUFFER"), 4) == b"vide"
print("32 HDMI boot layouts passed")

# Run the real tokenizer and OPTION dispatcher. Stop at flash writes,
# reset and error handling, which would otherwise require RP2350 hardware.
def intercept(cpu, address, size, name):
    if name == "uSec":
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))
        return
    events.append(name)
    cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR) if name == "SaveOptions" else 0x10000001)


def option(text, expected, saved=None, pins=None, locked=None):
    boot()
    if locked:
        cpu.mem_write(addr(locked), b"\1")
    if saved:
        cpu.mem_write(addr("Option") + 104, saved)
    if pins:
        for offset, data in pins.items():
            cpu.mem_write(addr("Option") + offset, data)
    call("port_configure_boot_memory")
    original = cpu.mem_read(addr("Option") + 104, 2)
    events.clear()
    for name in ("SaveOptions", "SoftReset", "error", "hal_net_init", "tuh_rhport_init", "tud_rhport_init", "uSec"):
        cpu.hook_add(UC_HOOK_CODE, intercept, name, addr(name), addr(name))
    put("CommandTableSize", symbols["commandtbl"]["st_size"] // 12)
    put("TokenTableSize", symbols["tokentbl"]["st_size"] // 12)
    cpu.mem_write(addr("inpbuf"), ("OPTION " + text).encode() + b"\0")
    call("tokenise", 1)
    put("cmdline", addr("tknbuf") + 2)
    call("cmd_option")
    assert events == (["SaveOptions", "SoftReset"] if expected else ["error"]), (text, events)
    assert cpu.mem_read(addr("Option") + 104, 2) == (expected or original)
    assert call("hdmi_usb_console") == 1 - original[0]
    assert call("port_radio_enabled") == original[1]
    events.clear()
    call("port_repl_wifi_arch_init_and_connect")
    assert events == ([] if not original[1] else ["hal_net_init"])
    events.clear()
    call("hal_console_usb_cdc_boot_init")
    call("hal_keyboard_init")
    assert events == (["tud_rhport_init"] if not original[0] else ["tuh_rhport_init"]), events


events = []
option("USB KEYBOARD", b"\1\0")
option("USB CONSOLE", b"\0\1", b"\1\1")
option("USB CDC", b"\0\0", b"\1\0")
option("WIFI ON", b"\0\1")
option("WIFI OFF", b"\1\0", b"\1\1")
option("WIFI DISABLE", b"\0\0", b"\0\1")
option("USB KEYBOARD junk", None)
option("WIFI UNKNOWN", None)
print("HDMI option handling passed")

# Saved option offsets are part of the CFunction ABI. Exercise both SD
# buses, PWM, I2S (including the implied clock pin), SPI and VS1053.
for driver, config in [
    ("SDCARD", {110: bytes([29]), 142: bytes([31, 32, 34])}),
    ("SDCARD", {110: bytes([29, 10, 6, 9])}),
    ("AUDIO", {118: bytes([14, 15, 5])}),
    ("AUDIO", {120: bytes([11]), 128: bytes([29, 14])}),
    ("AUDIO", {120: bytes([3]), 154: bytes([9, 10]), 157: bytes([29])}),
    ("AUDIO", {120: bytes([3]), 154: bytes([9, 10]), 157: bytes([29]), 250: bytes([6, 7, 14, 15])}),
]:
    option(driver + " OFF", b"\0\0", pins=config)
    record = bytes(cpu.mem_read(addr("Option") + 814, 96))
    assert cpu.mem_read(addr("Option") + (110 if driver == "SDCARD" else 120), 1)[0] == (0 if driver == "SDCARD" else 98)
    option(driver + " ON", b"\0\0", pins={814: record})
    for offset, data in config.items():
        assert cpu.mem_read(addr("Option") + offset, len(data)) == data
option("AUDIO ON", None)
option("SDCARD ON", None)
option("SDCARD ON", None, b"\0\1", {814: bytes([44, 31, 32, 34])})
print("SD and audio restore and pin conflict checks passed")


# USB fixtures from rp2350-native-linux boot/usbhost/src/hid.rs. Exercise
# the linked TinyUSB callbacks, replacing only USB bus lookups.
from struct import unpack_from
from unicorn.arm_const import UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3

dragonrise = bytes.fromhex("""
    05 01 09 04 a1 01 a1 02 75 08 95 05 15 00 26 ff
    00 35 00 46 ff 00 09 30 09 31 09 32 09 32 09 35
    81 02 75 04 95 01 25 07 46 3b 01 65 14 09 39 81
    42 65 00 75 01 95 0c 25 01 45 01 05 09 19 01 29
    0c 81 02 06 00 ff 75 01 95 08 25 01 45 01 09 01
    81 02 c0 a1 02 75 08 95 04 46 ff 00 26 ff 00 09
    02 91 02 c0 c0
""")
dual = bytes.fromhex("""
    05 01 09 05 a1 01 85 01 09 30 09 31 09 32 09 35
    15 00 26 ff 00 75 08 95 04 81 02 09 39 15 00 25
    07 35 00 46 3b 01 65 14 75 04 95 01 81 42 65 00
    05 09 19 01 29 0e 15 00 25 01 75 01 95 0e 81 02
    06 00 ff 09 20 75 06 95 01 81 02 05 01 09 33 09
    34 15 00 26 ff 00 75 08 95 02 81 02 c0
""")
triggers = bytes.fromhex("""
    05 01 09 05 a1 01 05 02 09 c4 09 c5 15 00 25 ff
    75 08 95 02 81 02 05 01 09 90 09 91 09 92 09 93
    15 00 25 01 75 01 95 04 81 02 75 04 95 01 81 03
    c0
""")


def bus(cpu, address, size, name):
    if name == "tuh_vid_pid_get":
        cpu.mem_write(cpu.reg_read(UC_ARM_REG_R1), vid.to_bytes(2, "little"))
        cpu.mem_write(cpu.reg_read(UC_ARM_REG_R2), pid.to_bytes(2, "little"))
    cpu.reg_write(UC_ARM_REG_R0, int(name == "tuh_vid_pid_get"))
    cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))


def usb(event, data=b"", device=1):
    cpu.mem_write(0x20080000, data)
    cpu.reg_write(UC_ARM_REG_R1, 0)
    cpu.reg_write(UC_ARM_REG_R2, 0x20080000)
    cpu.reg_write(UC_ARM_REG_R3, len(data))
    call("tuh_hid_" + event + "_cb", device)


def state(channel=3):
    offset = addr("nunstruct") + channel * (symbols["nunstruct"]["st_size"] // 6)
    return unpack_from("<6IH", cpu.mem_read(offset + 4, 28)[:8] + cpu.mem_read(offset + 16, 18))


boot()
put("CurrentLinePtr", 1)  # suppress console messages
for name in ("tuh_vid_pid_get", "tuh_hid_interface_protocol"):
    cpu.hook_add(UC_HOOK_CODE, bus, name, addr(name), addr(name))
vid, pid = 0x0079, 0x0006
usb("mount", dragonrise)
usb("report_received", bytes.fromhex("00 ff 80 80 7f 15 80 00"))
assert state() == (0, 255, 128, 127, 0, 0, 0x8520), state()
usb("report_received", bytes(7))
assert state()[-1] == 0x8520
usb("report_received", bytes.fromhex("80 80 80 80 80 0f 00 00"))
assert state() == (128, 128, 128, 128, 0, 0, 0)
vid, pid = 1, 2
usb("mount", dual, 2)
usb("report_received", bytes.fromhex("01 80 80 80 80 00 00 fd 00 ff"), 2)
assert state(4) == (128, 128, 128, 128, 0, 255, 128)
usb("report_received", bytes([17]) + bytes(9), 2)
assert state(4)[-1] == 128
usb("umount", device=2)
assert state(4)[-1] == 0
usb("umount")
for desc in (dragonrise[:-1], bytes.fromhex("05 01 09 02 a1 01 c0"), b""):
    usb("mount", desc)
    usb("umount")
    assert cpu.mem_read(addr("Current_USB_devices"), 1) == bytes(1)
usb("mount", triggers)
usb("report_received", bytes([255, 0, 5]))
assert state() == (128, 128, 128, 128, 0, 255, 192)
usb("umount")
print("USB gamepad mount, reports and disconnect passed")


def check_psram():
    for mib in (6, 14):
        boot()
        cpu.mem_write(addr("Option") + 243, b"\1")
        call("port_configure_boot_memory")
        base = 0x11000000
        cpu.mem_map(base, mib << 20)
        put("PSRAMbase", base)
        put("PSRAMsize", mib << 20)
        call("InitHeap", 1)
        heap, size = word("MMHeap"), word("heap_memory_size")
        before = cpu.mem_read(heap, size)
        ptr = call("GetPSMemory", 256)
        assert ptr == base + (mib << 20) - 256
        assert cpu.mem_read(heap, size) == before, "PSRAM allocation modified on-chip heap"
        call("FreeMemory", ptr)
        assert cpu.mem_read(heap, size) == before


def check_telnet():
    for wifi in (0, 1):
        option("WIFI OFF", b"\1\0", bytes([1, wifi]), {38: b"\xff"*4})
        assert call("wifi_serial_telnet_configured") == 1 - wifi, "UART suppressed with WiFi off"


def check_spi(driver):
    # VS1053 on GP2/3/0, hardware SD on GP6/7/4, both SPI0.
    audio = {120: bytes([3]), 154: bytes([4, 5]), 157: bytes([29]), 250: bytes([1, 7, 14, 15])}
    sd = {110: bytes([12, 10, 6, 9])}
    original, other = (audio, sd) if driver == "AUDIO" else (sd, audio)
    option(driver + " OFF", bytes(2), pins=original)
    other[814] = bytes(cpu.mem_read(addr("Option") + 814, 96))
    option(driver + " ON", None, pins=other, locked="SPI0locked")
    option(driver + " ON", bytes(2), pins=other, locked="SPI1locked")


def check_report_ids():
    vendor = bytes.fromhex("85 02 06 00 ff 75 08 95 40 81 02")
    for desc in (dual[:-1] + vendor + dual[-1:], vendor + dual):
        usb("mount", desc)
        assert cpu.mem_read(addr("Current_USB_devices"), 1) == b"\1"
        usb("report_received", bytes.fromhex("01 80 80 80 80 00 00 fd 00 ff"))
        assert state()[-1] == 128, "unrelated report rejected gamepad"
        usb("umount")
        assert cpu.mem_read(addr("Current_USB_devices"), 1) == b"\0"


assert addr("Current_USB_devices") == symbols["Current_USB_devices"]["st_value"]
check_report_ids()
check_psram()
check_telnet()
check_spi("AUDIO")
check_spi("SDCARD")
print("PSRAM bounds, UART fallback, SPI ownership and HID report IDs passed")
