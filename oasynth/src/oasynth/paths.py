"""Where the engine's library and its sounds are: bundled in the package (an installed wheel), or in the source
tree the package sits in (a checkout: the library is the one built by `just build`)."""
import os
import sys
from pathlib import Path

_LIB = {"darwin": "liboasynth.dylib", "win32": "oasynth.dll"}.get(sys.platform, "liboasynth.so")


def _roots():
    env = os.environ.get("OASYNTH_HOME")
    if env:
        yield Path(env)
    here = Path(__file__).resolve().parent
    yield here / "_data"
    for up in here.parents:
        if (up / "patches").is_dir() and (up / "dsp" / "synth.h").is_file():
            yield up
            break


def _find(*candidates):
    for root in _roots():
        for rel in candidates:
            p = root / rel
            if p.exists():
                return p
    return None


def _build():
    """The build tree named by OASYNTH_BUILD (the tests of another preset than host), or None."""
    env = os.environ.get("OASYNTH_BUILD")
    return Path(env) if env else None


def library():
    b = _build()
    if b and (b / "oasynth" / _LIB).exists():
        return b / "oasynth" / _LIB
    p = _find(Path("lib") / _LIB, Path("build-host") / "oasynth" / _LIB)
    if not p:
        raise FileNotFoundError(f"the engine's library ({_LIB}) was not found: build it with `just build` in the "
                                "synth checkout, or set OASYNTH_HOME to a folder holding lib/, patches/, kits/")
    return p


def patches_dir():
    return _find("patches")


def kits_dir():
    b = _build()
    if b and (b / "kits").is_dir():
        return b / "kits"
    return _find("kits", Path("build-host") / "kits")


def catalog_file():
    return _find("catalog.json", Path("docs") / "catalog.json")
