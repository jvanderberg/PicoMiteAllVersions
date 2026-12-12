# RP2350 HDMI firmware

Build `rp2350HDMI.uf2` with the same target name used by the release workflow.

```sh
cmake -S . -B build_all/rp2350HDMI -DCOMPILE=rp2350HDMI
cmake --build build_all/rp2350HDMI -j8
```

One UF2 includes USB host and device support, PS/2, CYW43 WiFi, SD,
audio and PSRAM. Fresh settings give you 640×480 video at 252 MHz and
a USB serial console. WiFi, PS/2, SD, audio and PSRAM start off.

**Back up the board externally before upgrading.** The old HDMI and
HDMIUSB flash layout overlaps the new firmware. Save the current
program, library, flash slots, saved variables, drive A: and a copy of
`OPTION LIST`. The new layout allows 120 KiB per program, down from
184 KiB on the old HDMI builds. Restore files individually. Old raw
flash images are for rolling the whole board back. The demo filesystem
builder assumes 16 MiB of flash, no MOD buffer and a filesystem offset
of `0x1dd000`.

## Configure at the BASIC prompt

Enter one change at a time. Each switch saves the setting and restarts
the board automatically. Reconnect after reboot and check `OPTION LIST`.

| Command | Effect |
| --- | --- |
| `OPTION USB KEYBOARD` | Run the USB port as a host. The USB serial connection disappears. |
| `OPTION USB CONSOLE` | Return to USB serial from the keyboard or a configured UART console. |
| `OPTION WIFI ON` | Start CYW43 and reserve GP23, GP24, GP25 and GP29. Requires a compatible radio. |
| `OPTION WIFI OFF` | Release the radio pins and network pools. Keep the credentials. |
| `OPTION SDCARD OFF` / `ON` | Save the current card wiring and disable it, or restore it. |
| `OPTION AUDIO OFF` / `ON` | Save the current audio wiring and disable it, or restore it. |
| `OPTION PSRAM PIN GP0` | Enable external RAM on a board with PSRAM chip select on GP0. |
| `OPTION PSRAM PIN DISABLE` | Release the PSRAM page map. |

Use a host-capable, powered USB connection for a keyboard. Disable any
configured PS/2 devices first with `OPTION KEYBOARD DISABLE` and
`OPTION MOUSE DISABLE`. In console mode you can use a wired PS/2
keyboard with `OPTION KEYBOARD US`. Use `UPDATE FIRMWARE` or physical
BOOTSEL to enter the ROM bootloader.

After enabling WiFi, use `OPTION WIFI ssid,password` to set credentials.
Configure SD and audio pins once before using their ON switches. For
example, on a board wired for a dedicated SD bus and PWM stereo, enter
each line after the previous reboot.

```basic
OPTION SDCARD GP22,GP26,GP27,GP28
OPTION AUDIO GP10,GP11
```

OFF remembers the pins. DISABLE clears the configuration. Restoring a
device fails if another function now owns a required pin. For an SD card
on SYSTEM SPI, OFF also disables that bus. Avoid I2S pins above GP31
with WiFi enabled because this combination can hard-fault.

## Verify memory

`MEMORY` reports the on-chip BASIC heap. Use `? MM.INFO(HEAP)` to
inspect free space. With this build at 640×480 the heap starts at
154 KiB with WiFi, USB host and PSRAM active.

| Boot selection | Additional on-chip heap |
| --- | ---: |
| WiFi off | 50.75 KiB |
| USB console instead of host | 4 KiB |
| PSRAM disabled | 14 KiB |
| All three defaults | 68.75 KiB |

The bitmap covers up to 14 MiB of usable PSRAM and is reserved in full
when a PSRAM pin is configured, even on smaller chips. The default
total is 222.75 KiB. Video modes with larger framebuffers leave less space.
SD and audio release pins and avoid driver activity.
They have no comparable permanent buffer to reclaim. Playback buffers
are allocated on demand.

With Python packages `unicorn` and `pyelftools` installed, run
`python3 tools/test_hdmi_boot.py build_all/rp2350HDMI/rp2350HDMI.elf` from the
repository root. This exercises the ARM option parser and allocator
with hardware calls intercepted. On a board, compare `MEMORY` after
each switch, then check keyboard input, network access, card reads and
audio playback with the corresponding hardware attached.

## USB gamepads

In USB keyboard mode, connect a keyboard and pad through a powered hub.
Select the SD drive before saving [padtest.bas](../../demos/apps/padtest.bas)
or running it. An explicit `B:/` path can resolve to internal flash while
A: is selected. With the tester in the SD card's root directory, enter

```basic
DRIVE "B:"
CHDIR "/"
FRUN "padtest.bas"
```

Move a stick or press a button to activate the display. Press Q to exit.
Gamepads prefer channels 3 and 4.

Existing device mappings take priority. The HDMI fallback reads the first
usable absolute joystick, gamepad or multi-axis HID input report (up to
64 bytes). It maps two sticks, triggers, a hat or digital D-pad and up
to 12 physical buttons into the 16-bit BASIC mask. The DragonRise
0079:0006 uses its own face button order. Controllers using proprietary
protocols or splitting controls across report IDs may need a custom driver.
