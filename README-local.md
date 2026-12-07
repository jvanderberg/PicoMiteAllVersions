# Local build notes

## Firmware gate — `./buildall.sh`

Builds every device variant from clean directories, then runs the flash-layout and RAM gates. CI (`.github/workflows/firmware.yml`) runs the same script.

- **One Pico SDK.** The version is pinned in `tools/pico_sdk_version.txt`. `cmake/pico_sdk_pin.cmake` selects it for every configure (buildall, `build_picocalc_firmware.sh`, `tools/flash.sh`, a bare `cmake -DPORT=…`). It uses `~/.cache/picomite/pico-sdk-<version>`, fetched with `tools/setup_pico_sdk.sh` on first use, and ignores a `PICO_SDK_PATH` environment variable. `-DPICO_SDK_PATH=` or `$PICOMITE_PICO_SDK_DIR` overrides the location, and `tools/setup_pico_sdk.sh --check` rejects other versions, modified files and moved submodules (`-DPICOMITE_ALLOW_OTHER_PICO_SDK=ON` to experiment). picotool is pinned the same way: the matching release is built once into `~/.cache/picomite/picotool-<version>`. CI calls the same script.
- **The SDK is never modified.** `cmake/pico_linker_layout.cmake` adjusts the memory layout by generating replacements for the SDK's own linker-script fragments: complex maths links from flash, and `SDBOOT=true` moves the image 256 KB in for the SD-card bootloader.
- `./build_picocalc_firmware.sh [rp2040|rp2040-wifi|rp2350|rp2350-wifi]` builds just the PicoCalc variants into `build_picocalc_<port>/PicoMite.uf2`.

Flashing: with the device in BOOTSEL mode, copy the `.uf2` to `/Volumes/RPI-RP2/` (macOS). The board auto-reboots once the copy completes.

## Local helper scripts
- `./tools/validate_all.sh` — full local pre-commit gate.
- `./tools/flash.sh` — build and flash the default RP2350 firmware with `picotool`.
- `./tools/bisect_tilemap.sh` — helper for bisecting the WASM tilemap regression.

## Host oracle / VM harness
- `make -C ports/host_native`
- `./ports/host_native/run_tests.sh` — primary gate, runs every test through both interpreter and VM and compares output.
- `./ports/host_native/run_pixel_tests.sh`
- `./ports/host_native/run_host_shim_tests.sh`
- `./ports/host_native/run_frontend_tests.sh`
- `./ports/host_native/run_optimizer_tests.sh`
- `bash ports/host_native/run_unsupported_tests.sh`
- `./ports/host_native/run_missing_syscall_tests.sh` (intentionally red syscall TODO inventory)

Host binary: `ports/host_native/build/mmbasic_test`. If the host build links against stale command-table objects after header changes, use `make -B -C ports/host_native`.

## Web build
- `./ports/host_wasm/build.sh` → `ports/host_wasm/web/picomite.{mjs,wasm}`.
- `./ports/host_wasm/web/serve.sh` and open `http://localhost:8000/` to smoke test.

## RAM budget
- Each port's `port_sources.cmake` sets `PICO_HEAP_SIZE`, the C heap that newlib `malloc` serves (`DIR$`, regex `INSTR`, printf). The SDK places it after `.bss`, and it must fit below the end of main RAM.
- `tools/check_ram_baseline.sh` (run by `buildall.sh`) fails when it doesn't, and when `.bss` grows more than 64 bytes past `tools/ram_baseline_<target>.txt`. Refresh those baselines with `--capture` only for deliberate changes.
