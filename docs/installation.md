# Installation
<!-- Layer: 05-operation -->


This guide covers ways to install or consume `ssp4sim` without developing the
library itself. For source builds, use [Build From Source](build_from_source.md).

## Install Linux Release Binaries

Tagged releases (`v*`) publish:

- Linux bundle: `ssp4sim-linux-x86_64-vX.Y.Z.tar.gz`
- Python wheel: `pyssp4sim-X.Y.Z-cp39-abi3-linux_x86_64.whl`
- GUI wheel: `ssp4sim_gui-X.Y.Z-py3-none-any.whl`
- Linux alias: `ssp4sim-linux-x86_64-latest.tar.gz`
- Wheel alias: `pyssp4sim-0.0.0.dev0-cp39-abi3-linux_x86_64.whl`

Artifacts are published on GitHub Releases only; there is no PyPI package. The
Linux tarball is produced by `cmake --install`. The install rules contribute:

- `bin/sim_app`
- `bin/ssp4simd` (local control daemon)
- `python/pyssp4sim` (Python API package with native extension)
- `lib/` and `include/` from the bundled third-party libraries
- [`LICENSE`](../LICENSE) and generated `RELEASE.txt`

The tarball does not install the example configs or `resources/`; those stay in
a source checkout.

Download and verify the latest release:

https://github.com/pyssporg/ssp4sim/releases/latest

```bash
curl -fLO \
  https://github.com/pyssporg/ssp4sim/releases/latest/download/ssp4sim-linux-x86_64-latest.tar.gz

curl -fLO \
  https://github.com/pyssporg/ssp4sim/releases/latest/download/SHA256SUMS

sha256sum -c SHA256SUMS

mkdir -p $HOME/.local/opt/ssp4sim
tar -xzf ssp4sim-linux-x86_64-latest.tar.gz -C $HOME/.local/opt
```

Add the CLI app to `PATH`:

```bash
export PATH="$HOME/.local/opt/ssp4sim/bin:$PATH"
```

Verify the installed CLI version:

```bash
sim_app --version
```

Run a simulation with a config that points at your own SSP. The example configs
live in a source checkout, not in the tarball:

```bash
sim_app /path/to/ssp4sim/resources/embrace/embrace.json
```

Usage details are in [Usage](usage.md). The same tarball installs `ssp4simd`;
its CLI is in [Control Daemon](usage.md#control-daemon) and its protocol
contract is in [Daemon Interface](daemon-interface.md).

Runtime notes:

- Releases are currently built on Ubuntu 22.04.
- The binary links `libstdc++` statically, but system compatibility can still
  depend on `glibc` and other runtime components.

## Install Python API From Release Wheel

```bash
pip install \
  https://github.com/pyssporg/ssp4sim/releases/latest/download/pyssp4sim-0.0.0.dev0-cp39-abi3-linux_x86_64.whl
```

The wheel bundles the control daemon and installs `ssp4simd` on `PATH`; a
headless install needs only this wheel. The `0.0.0.dev0` alias uses a constant
version and can be cached by `pip`. For upgrades, use:

```bash
pip install --upgrade --force-reinstall --no-cache-dir \
  https://github.com/pyssporg/ssp4sim/releases/latest/download/pyssp4sim-0.0.0.dev0-cp39-abi3-linux_x86_64.whl
```

Verify the package imports:

```bash
python -c "import pyssp4sim; print(pyssp4sim)"
```

## Install GUI From Release Wheel

```bash
pip install \
  https://github.com/pyssporg/ssp4sim/releases/download/vX.Y.Z/ssp4sim_gui-X.Y.Z-py3-none-any.whl
```

This installs the GUI, `pyssp4sim`, and `ssp4simd`. The GUI wheel hard-depends
on the exact main wheel for its tag through a direct GitHub release URL, e.g.
`pyssp4sim @ https://github.com/pyssporg/ssp4sim/releases/download/vX.Y.Z/pyssp4sim-X.Y.Z-cp39-abi3-linux_x86_64.whl ; sys_platform == "linux" and platform_machine == "x86_64"`.
The dependency needs network access, or install both downloaded wheels locally. The GUI release
version matches the engine tag and the GUI still does not import `pyssp4sim` at
runtime; it talks to `ssp4simd` and reads CSV/SQLite results. See [GUI](gui.md).

Python usage details are in [Usage](usage.md). For source development setup and
build commands, continue with [Development Guide](development.md).
