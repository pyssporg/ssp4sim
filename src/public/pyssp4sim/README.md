# pyssp4sim

The abi3 Python API for the SSP4SIM engine. It wraps the compiled `py_ssp4sim`
extension, exposes `Simulator` at package top level, and provides a `pyssp4sim`
CLI. CMake builds the extension and assembles the installable package under the
build tree:

```bash
cmake --preset=vcpkg
cmake --build build
pip install -e ./build/src/public/pyssp4sim
```

```python
import pyssp4sim

simulator = pyssp4sim.Simulator("config.json")
```

See [docs/usage.md](../../../docs/usage.md) for the Python API and CLI, and
[docs/build_from_source.md](../../../docs/build_from_source.md) for the build.
