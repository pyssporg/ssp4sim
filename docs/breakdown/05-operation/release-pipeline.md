---
id: INFO-036
type: info
title: Release Pipeline
summary: Six-stage GitHub Actions release pipeline producing tarball, engine wheel, and GUI wheel, publishing on version tags
date: 2026-11-11
status: current
---

# Release Pipeline

The release pipeline builds, packages, and publishes the Linux tarball and two Python wheels; defined in `.github/workflows/linux-release.yml`.

- **Artifacts** (same tag and SHA):
  - `ssp4sim-linux-x86_64-<version>.tar.gz` plus a `latest` alias.
  - `pyssp4sim-<version>-cp39-abi3-linux_x86_64.whl` plus a `0.0.0.dev0` alias; it bundles `ssp4simd` and installs it on `PATH`.
  - `ssp4sim_gui-<version>-py3-none-any.whl` on release tags; it depends on the exact engine wheel URL and its version matches the tag.
  - Tarball contents: bin/, lib/, include/, python/, resources/, README.md, LICENSE, RELEASE.txt.
- **CI build and test:** the workflow runs on ubuntu-22.04, builds the Ubuntu 22.04 + GCC 13 container from `containers/ubuntu22-gcc13/Containerfile`, and runs configure, build, test, install, and packaging inside it with the same commands as the build-from-source and test docs.
- **Pre-release validation:** `.github/workflows/tests.yml` runs the same container build plus `ctest` and the Python API suite on every push to `main` and on pull requests; it publishes nothing and never triggers on tags.
- **Staging:** CMake install rules copy build artifacts to a staging tree under `dist/`.
- **Packaging:** creates tarball, engine and GUI wheels, aliases, and SHA256SUMS in `dist/`; RELEASE.txt records version, commit SHA, and UTC build timestamp.
- **Publish:** on a push of a tag matching `v*`, publishes to GitHub Releases; on workflow_dispatch, uploads as build artifacts.
- **Consumption:** consumers use the tarball or wheels as described in the installation and usage docs; installing the GUI wheel pulls the exact engine wheel and `ssp4simd`.
- **Local parity:** use the same container scripts locally when investigating release failures.
