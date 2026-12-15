# hamachi-engine

The C engine of [Hamachi](https://github.com/ushiushim0/Hamachi-emu), which runs macOS (Apple silicon builds) as an app on ARM64 Android phones and tablets: an ARM64-to-ARM64 JIT, the vmapple machine's devices and the installer (restore) stack.

Hamachi's work is on the **`hamachi`** branch; the Android port lives mostly in `android/`, with engine changes in `core/`, `host/` and `devices/`. Build steps: [Hamachi's docs/BUILDING.md](https://github.com/ushiushim0/Hamachi-emu/blob/main/docs/BUILDING.md).

## Origin and license

hamachi-engine is a fork of **[Henge](https://github.com/Leviidev/Henge)** by Leviidev, which runs macOS on iPhone and iPad. It was forked on 2026-11-09 (`17e9ed9`). Most of the engine is Henge's code, and its authors keep their copyright. Hamachi's changes are listed in the commit history after that commit. Henge's own README is kept at [docs/README-upstream-henge.md](docs/README-upstream-henge.md).

License: GPL-2.0-or-later, as upstream (see [LICENSE](LICENSE) and [docs/licensing.md](docs/licensing.md)). Hamachi's app, built with this engine, is distributed under GPL-3.0-or-later.

This repository is not affiliated with or endorsed by the Henge project. Please report problems with Hamachi to [Hamachi's issues](https://github.com/ushiushim0/Hamachi-emu/issues), not to Henge.
