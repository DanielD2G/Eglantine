# Tools

Tools for Eglantine and its subprojects. When adding new scripts please use `#!/bin/sh -e` or `#!/usr/bin/env <interpreter>` (for `.py`, `.rb`, or `.perl`). Keep scripts POSIX compliant (i.e not require hard `bash` to run, just plain old `sh`).

## Switch 2

- [`nx2`](./nx2): Python tools for the Switch 2 work (standard library only):
  - `run_scenario.py`: Runs `eden-cli` (the removed desktop CLI frontend) through a scripted scenario (see [`nx2/scenarios`](./nx2/scenarios)) and reports what the emulator did wrong.
  - `thread_cpu.py`: Per-thread CPU time of a running emulator, by thread name (Windows only; kept for reference).
  - `pokopia_fps_mod.py`: Writes a frame-rate mod (exefs IPS patch) for Pokémon Pokopia, like the ones in [`mods`](../mods).
  - `frames.py`: Turns `EDEN_NX2_FRAME_CAPTURE` output into PNGs and a contact sheet.
  - `image_decode.py`: Decodes a texture dumped by `EDEN_NX2_TRACE_DUMP` to a PNG.
  - `volume_check.py`: Checks how a dumped 3D texture (`EDEN_NX2_DUMP_3D`) should be un-tiled.
  - `nso_syms.py`, `nso_dis.py`, `npdm_info.py`, `a64_coverage.py`: Symbol lookup, disassembly, `main.npdm` dump, and the AArch64 encodings dynarmic doesn't decode, for a title's NSOs.
  - `gdbrsp.py`: Minimal GDB remote-serial-protocol client for the gdbstub.

## Third-Party

- [CPMUtil Scripts](./cpm), run through `cpmutil.sh`.

## Binaries

Built when `ENABLE_DEBUG_TOOLS` is on.

- `maxwell-spirv`: Converts Maxwell shaders (dumped from `.ash` files) into SPIR-V code (emitted into STDOUT).
- `maxwell-disas`: Dumb raw Maxwell disassembler.
- `maxwell-ir`: Dump generated IR of Maxwell shaders.

## Scripts

- `generate_converters.py`: Generates converters for given formats of textures (C++ helper).
- `svc_generator.py`: Generates the files `src/core/hle/kernel/svc.cpp` and `src/core/hle/kernel/svc.h` based off prototypes.
- `gendynarm.cpp`: Generates dynarmic's decoder tables (`arm.inc`, `asimd.inc`, `a64.inc`): `gendynarm -arm|-asimd|-a64`.
- `shellcheck.sh`: Ensure POSIX compliance (and syntax sanity) for all tools in this directory and subdirectories.
- `optimize-assets.sh`: Optimizes PNG assets with OptiPng.
- `update-icons.sh`: Rebuild the Android launcher and splash icons from the master SVG file (`dist/icon_variations/base.svg`).
    * Requires: ImageMagick, `optipng`
- `cpp-lint.sh`: Homemade dumb C++ linter.
- `fuzzsettings.cpp`, `fuzzsettings.sh`: Fuzz settings files.

## Android

It's recommended to run these scripts after almost any Android change, as they are relatively fast and keep the APK from bloating.

- `unused-strings.sh`: Finds unused strings in `strings.xml` files.
- `stale-translations.sh`: Finds translated strings that aren't present in the source `strings.xml` file.

## Translations

- [Translation Scripts](./translations)
