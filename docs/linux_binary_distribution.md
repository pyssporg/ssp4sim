# Linux Binary Distribution
<!-- Layer: 05-operation -->


This repository provides a Linux-only release pipeline for distributing
prebuilt binaries and a Python wheel to other developers.

## Stage 1: Distribution target

Release artifact format (same tag/SHA):
- `ssp4sim-linux-x86_64-<version>.tar.gz`
- `pyssp4sim-<version>-cp39-abi3-linux_x86_64.whl`
- `ssp4sim_gui-<version>-py3-none-any.whl`
- `ssp4sim-linux-x86_64-latest.tar.gz` (alias)
- `pyssp4sim-0.0.0.dev0-cp39-abi3-linux_x86_64.whl` (alias)

Tarball contents are installed from CMake into:
- `bin/`
- `lib/`
- `include/`
- `python/`
- metadata files ([`README.md`](../README.md), [`LICENSE`](../LICENSE), `RELEASE.txt`)

The example configs and `resources/` are not part of the staging tree; they
remain in a source checkout.

## Stage 2: CI build and test

Workflow: [`.github/workflows/linux-release.yml`](../.github/workflows/linux-release.yml)
Template inputs for generated release files:
- [`resources/scripts/release/setup_release.py.template`](../resources/scripts/release/setup_release.py.template)
- [`resources/scripts/release/RELEASE.txt.template`](../resources/scripts/release/RELEASE.txt.template)

Runs on `ubuntu-22.04` and performs:

- Builds the reusable Ubuntu 22.04 + GCC 13 container image from
  [`resources/containers/ubuntu22-gcc13/Containerfile`](../resources/containers/ubuntu22-gcc13/Containerfile)
  . The image includes the Python packaging modules needed to build the wheel
  without reaching out to PyPI during the release job.
- Runs configure, build, test, install, and packaging commands inside that
  container
- Uses the same configure/build/test commands documented in
  [Build From Source](build_from_source.md) and [Tests](../tests/README.md)

## Stage 3: Install to staging directory

The workflow stages install output with:
```bash
cmake --install build --prefix dist/ssp4sim
```

Install rules are defined in:
- [`CMakeLists.txt`](../CMakeLists.txt)
- [`src/lib/CMakeLists.txt`](../src/lib/CMakeLists.txt)
- [`src/public/ssp4sim_app/CMakeLists.txt`](../src/public/ssp4sim_app/CMakeLists.txt)
- [`src/public/ssp4sim_server/CMakeLists.txt`](../src/public/ssp4sim_server/CMakeLists.txt)
- [`src/public/python_api/CMakeLists.txt`](../src/public/python_api/CMakeLists.txt)

## Stage 4: Package artifacts

The workflow creates:
- `dist/ssp4sim-linux-x86_64-<version>.tar.gz`
- `dist/pyssp4sim-<version>-cp39-abi3-linux_x86_64.whl`
- `dist/ssp4sim_gui-<version>-py3-none-any.whl` (release tags only)
- `dist/ssp4sim-linux-x86_64-latest.tar.gz`
- `dist/pyssp4sim-0.0.0.dev0-cp39-abi3-linux_x86_64.whl`
- `dist/SHA256SUMS`

`RELEASE.txt` is generated before packaging and includes:
- version
- commit SHA
- UTC build timestamp

## Stage 5: Publish artifacts

On push tags matching `v*`, the workflow publishes the versioned tarball and both wheels, the tarball and wheel aliases, and the checksum file to GitHub Releases; there is no PyPI publication.

For manual runs (`workflow_dispatch`), artifacts are uploaded to the workflow run as build artifacts.

## Stage 6: Developer consumption

Use the release tarball and wheels the same way described in
[Installation](installation.md) and [Usage](usage.md). The tarball exposes
`bin/sim_app`, `bin/ssp4simd`, and `pyssp4sim`; the main wheel also installs
`ssp4simd` on `PATH`, and the GUI wheel depends on that exact main wheel.
Direct-URL installs need network access; offline or air-gapped users use the
tarball or install both downloaded wheels locally.

## Local Release Parity

Use the same container scripts locally when investigating release failures.
The command sequence is the same as the build and test workflow described in
[Build From Source](build_from_source.md) and [Tests](../tests/README.md).
