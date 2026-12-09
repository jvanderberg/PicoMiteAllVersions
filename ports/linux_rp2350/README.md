# linux_rp2350 — MMBasic as a program on native RP2350 Linux

MMBasic for [rp2350-native-linux](https://github.com/jvanderberg/rp2350-native-linux),
Linux running directly on the RP2350. It is an ordinary Linux program, and
its console is whatever terminal it runs in: the serial console, ssh or
telnet. The pins go through Linux's own drivers, the GPIO character
device, PWM sysfs and the IIO ADC, so MMBasic shares the board with
everything else that runs on it.

## Build

```
cd ports/linux_rp2350
./build.sh
```

The program is built with the board project's musl toolchain
(`arm-atrans-linux-musleabi-gcc`) as a static ATRANS program. If the
toolchain is on `PATH`, `build.sh` runs `make` directly. Otherwise it runs
`make` in the board project's Docker image, `rp2350-native-build`, with its
`rp2350-native-work` volume (built by the board project's
`atrans/run-build.sh`). `RP2350_BUILD_IMAGE` and `RP2350_WORK_VOLUME`
override the names.

The result is `ports/linux_rp2350/mmbasic`, stripped and about 800 KB. The
unstripped `build/mmbasic` is the one for gdb and objdump, and for the
board project's `atrans/check-atrans.py`.

## Install

`/home` on the board holds only 1 MB, so put the program on the SD card:

```
ssh root@ADDRESS 'cat > /mnt/sd/mmbasic && chmod +x /mnt/sd/mmbasic' < mmbasic
```

## Run

```
mmbasic                    # the MMBasic prompt
mmbasic program.bas        # run a program with the bytecode VM, then exit
mmbasic --interp prog.bas  # run it with the interpreter
mmbasic --x11 prog.bas     # graphics in an X window even on the HDMI display
```

`QUIT` or Ctrl-D at the prompt returns to the shell. The exit status of a
program run is 1 when it ended on an error.

The current directory is drive `A:`. Saved `OPTION`s go to
`$MMBASIC_OPTIONS` if it is set, otherwise to `~/.mmbasic.ini`.

The console follows the terminal's size, including resizes. `CLS` and
`COLOUR` are sent to the terminal as escape sequences, and `EDIT` works
in any terminal that sends the usual escape sequences for arrow and
function keys. A program run from a terminal reads its keys too
(`INKEY$`), and Ctrl-C breaks it.

## Graphics

The drawing commands (`PIXEL`, `LINE`, `BOX`, `RBOX`, `CIRCLE`,
`TRIANGLE`, `POLYGON`, `TEXT`, `CLS`, `FRAMEBUFFER`, `FASTGFX` and the
rest) take the screen on the first of them. A program that only prints
never does. Where they draw depends on where MMBasic runs:

- On one of the board's HDMI consoles (a `/dev/ttyN` or a glassterm, or
  with `$GLASS_VT` set), straight into the HDMI display, with no X server
  (`drivers/glass_display`), when `$DISPLAY` is unset or is that
  console's own display (`:N`, which a glassterm login gets).
- Anywhere else, with `$DISPLAY` naming another display, with `--x11`, or
  when the display can't show 640x480 in 16 colours (an older boot stub,
  or a smaller mode: MMBasic says why at start), in an X window
  (`drivers/x11_display`): on `$DISPLAY`, for example a Mac's XQuartz or
  crystalx over `ssh -Y`, or on the console's `crystalx`, which x11.h
  (with no `DISPLAY`) or glassterm (`:N`) starts.

`--x11` on the HDMI display is slower: crystalx draws on the same core as
MMBasic, and the display is 16 colours either way.

### On the HDMI display

`MODE 1` (the default) is 640x480 in the PicoMite's 16 colours (RGB121),
`MODE 2` 320x240 in 256 (RGB332), doubled to fill the screen. Every
colour is drawn as the one the mode has for it, as on a PicoMite VGA.

The screen is the display's own framebuffer, so it costs MMBasic no
memory; MMBasic draws in it as a PicoMite does in its VGA framebuffer.
`FRAMEBUFFER` F and L and `FASTGFX`'s back buffer are buffers of the same
kind in MMBasic's memory (150 KB each in `MODE 1`, 75 KB in `MODE 2`), and
`FRAMEBUFFER COPY` and `MERGE` and `FASTGFX SWAP` copy them to the
display.

While MMBasic has the display, the console is shown on it, and keys come
from the board's keyboard. Alt-F1 to Alt-F4 switch consoles as usual:
MMBasic keeps drawing while another console is on view, and its picture
is back when you switch back. When MMBasic ends (or is killed) the
console's terminal is back as it was.

### In an X window

The screen is 640x480 (`MODE 1`, the default), or the size in `$GLASS`
(`WxH`, as crystalx takes it). `MODE 2` switches to 320x240, pixel-doubled
2x into the same 640x480 window. On the HDMI display that is 16 colours
(`GLASS=640x480x4`, the default) or 4 greys (`320x200x2`), and every colour
is drawn as the nearest one it has. On a desktop X server the colours are
exact.

The drawing is done in the X server, not in MMBasic's memory:

- Lines, rectangles, circles and triangles are X requests.
- Text is drawn from glyphs cached in the server.
- `FRAMEBUFFER` F and L and `FASTGFX`'s back buffer are pixmaps.
- `FRAMEBUFFER MERGE` copies through a mask of where the layer isn't its
  transparent colour. `BLIT FRAMEBUFFER` with a colour to leave out works
  the same way.
- `BLIT` copies are X copies. `BLIT WRITE`, `LOAD IMAGE`, `SPRITE` and
  `BLIT MEMORY` send their pixels as images, leaving out the transparent
  ones.

So a frame costs a few hundred bytes of requests, and the program's memory
doesn't grow with the screen.

While the window is open, the console is shown in it as well as in the
terminal, as on a PicoMite with a screen (`OPTION CONSOLE SERIAL` turns
that off until the next error). Keys typed in the window reach the
program and the prompt as the terminal's would.

The window's close button hides it, and breaks the program as Ctrl-C
would. The next drawing command shows it again.

### Either way

`SPRITE` works while drawing goes to a framebuffer (`FRAMEBUFFER WRITE F`
or `L`), as on a PicoMite with an LCD. On the screen itself it gives "Not
available on physical display".

When a program run as `mmbasic program.bas` ends with the screen taken,
the picture stays until a key is pressed (on the display's keyboard, in
the window, or in the terminal) or the window is closed. `QUIT` ends at
once.

## Pins

Pins are numbered as on an RP2350B Pico board: `GP0` to `GP47`, or the
physical pin numbers of the `pico_rp2350` layout.

| What | How | Notes |
|---|---|---|
| `SETPIN n, DIN` / `DOUT`, `PIN(n)` | `/dev/gpiochip0`, the GPIO v2 uAPI | `DIN` takes `PULLUP` or `PULLDOWN` |
| `SETPIN n, PWMxx`, `PWM` | `/sys/class/pwm/pwmchip0` | GP0 to GP39 |
| `SETPIN n, ARAW`, `PIN(n)` | IIO device `rp2350-adc` | GP40 to GP47 (channels 0 to 7), 0 to 4095 |

- Pins that core 1 uses (GP0, GP8 to GP11, GP23 to GP25 and GP29) show as
  `RSVD` and can't be set.
- A pin a kernel driver holds, for example I2C, SPI or the SD card on some
  boards, gives "Pin in use". The check is made at `RUN`, `NEW` and start-up.
- The other `SETPIN` modes (`AIN`, `OC`, `INTH` and the rest) give
  "Unsupported SETPIN mode", as on the other desktop ports.
- When MMBasic exits, it stops the PWM and gives every pin back as an input
  with no pull. This also happens if it's killed, or the ssh session hangs
  up.

The device names are set in `port_config.h`.

## Audio

Audio goes to `/dev/sound`, the board's core-1 I2S synthesizer and mixer
(32 kHz 16-bit stereo on PIO2 + DMA). `/dev/sound` is opened lazily on the
first sound-producing `PLAY` command (`PLAY VOLUME` and `PLAY PAUSE` do not
open it) and closed when playback finishes (tone end, file end, last slot
turned off), on `PLAY STOP` / `PLAY CLOSE`, or on exit (including fatal
signals).

- `PLAY TONE` — stereo sine tones (clamped at 15,999 Hz for the 32 kHz
  synth), finite or indefinite, pause/resume, phase-continuous frequency
  updates, and completion interrupts.
- `PLAY SOUND` and `PLAY NOTE` — four independent stereo slots mapped to
  core 1's eight voices (`S`, `Q`, `T`, `W`, `P`, `N`) plus custom
  wavetables (`U` via `PLAY LOAD SOUND`, where frequency updates reload
  and restart the looped sample).
- `PLAY WAV`, `PLAY MP3`, `PLAY FLAC`, and `PLAY MODFILE` — decoded in
  MMBasic and streamed through `/dev/sound`'s resampling PCM ring buffer
  (up to 65,535 Hz input sample rate; MOD files are capped at 1 MB for
  ATRANS memory; requires matching boot firmware and kernel with PCM
  streaming support).
- `PLAY VOLUME left, right` — scales MMBasic's voices and streams without
  overwriting the board's master mixer volume.

If I2S is not enabled in the board's boot setup (no `/dev/sound`) or another
process holds `/dev/sound`, `PLAY TONE` and `PLAY SOUND` degrade silently
so games still run, while file playback reports "Cannot play file".

## What doesn't work yet

- I2C, SPI, serial ports, and interrupts on pins.
- The mouse, and `KEYDOWN` (keys come as characters, as from a terminal).
- `PEEK(VARADDR ...)` under the bytecode VM, so a program that builds
  `BLIT MEMORY` data with `POKE` needs `--interp`.

## Layout

- `linux_main.c` — the entry point: the console, `QUIT`, and running a
  program or the prompt.
- `linux_audio.c` / `rp2350_sound.h` — `hal_audio_control.h` and
  `hal_audio_stream.h` over `/dev/sound`.
- `linux_display.c` — the port's `host_fb.h` and `hal_display_accel.h`
  bridge to `drivers/glass_display/` or `drivers/x11_display/`, console
  mirroring, and X keysym translation.
- `linux_terminal.c` — the terminal's size, and releasing the pins (and
  the HDMI display) on exit or a fatal signal.
- `linux_io.c` — `PIN(n) = x`, resetting the pins at `RUN` and `NEW`, and
  emergency signal teardown.
- `pin_tables.c` — the pin table for this board.
- `../../drivers/linux_gpio/` — `hal_pin.h` over the GPIO character device
  and the IIO ADC.
- `../../drivers/linux_pwm/` — `hal_pwm.h` over PWM sysfs.
- `../../drivers/x11_display/` — the display: `x11_display.c` turns
  MMBasic's drawing and `hal/hal_display_accel.h` hooks into X requests,
  and `x11_link.c` makes them with `../../third_party/x11/x11.h`.
- `../../drivers/glass_display/` — the display without X:
  `glass_display.c` draws in the HDMI display's framebuffer and reads its
  keyboard, and `glass_link.c` reaches `/dev/glass` with
  `../../third_party/glass/glass.h` (a copy of rp2350-native-linux's
  `extras/lib/glass.h`).

Everything else (the core, the VM, files and the console code) comes from
`ports/host_native/` and the shared sources, as for the other desktop
ports.
