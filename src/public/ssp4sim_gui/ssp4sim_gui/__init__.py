"""Separate local web GUI for the ssp4sim engine.

The GUI owns no simulation logic. It talks to an :class:`EngineBackend` for
control and to :class:`ResultSource` implementations for time-series data read
straight from the CSV/SQLite result artifacts.
"""

from importlib.metadata import PackageNotFoundError, version

try:
    __version__ = version("ssp4sim-gui")
except PackageNotFoundError:  # source tree / sys.path without an installed distribution
    __version__ = "0+unknown"
