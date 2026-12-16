"""The engine's shared library through ctypes (host/oasynth.h): an instance with its mixer, tracks that take a patch,
settings by name, notes, and the render."""
import ctypes
import json
import os

import numpy as np

from . import paths

TRACK, BUS, MASTER = 0, 1, 2
ABI = 2
_lib = None


class EngineError(Exception):
    pass


def lib():
    global _lib
    if _lib is None:
        L = ctypes.CDLL(str(paths.library()))
        c, i, f, p = ctypes.c_char_p, ctypes.c_int, ctypes.c_float, ctypes.c_void_p
        fp = ctypes.POINTER(ctypes.c_float)
        for name, res, args in (("oa_abi", i, []), ("oa_tracks", i, []), ("oa_buses", i, []), ("oa_effects", c, []),
                                ("oa_kit_dir", None, [c]), ("oa_new", p, [f]), ("oa_free", None, [p]),
                                ("oa_error", c, [p]), ("oa_warnings", c, [p]), ("oa_track_patch", i, [p, i, c]),
                                ("oa_track_macro", c, [p, i, i]), ("oa_note", i, [p, i, c]),
                                ("oa_set", i, [p, i, i, c, c]), ("oa_midi", None, [p, i, i, i, i, i]),
                                ("oa_render", None, [p, fp, fp, i]), ("oa_reset", i, [p, i, i]),
                                ("oa_live", None, [p, i]), ("oa_ahead", i, [p])):
            fn = getattr(L, name)
            fn.restype, fn.argtypes = res, args
        if L.oa_abi() != ABI:
            raise EngineError(f"the engine's library is version {L.oa_abi()}, this package needs {ABI}: rebuild it")
        kits = paths.kits_dir()
        if kits:
            L.oa_kit_dir(str(kits).encode())
        _lib = L
        for d in os.environ.get("OASYNTH_KITS", "").split(os.pathsep):  # added to the bundled kits, not instead
            if d:
                add_kit_dir(d)
    return _lib


_kit_dirs = set()


def add_kit_dir(path):
    """Adds a folder where kits are looked for (NAME.oidk, or a folder of WAV files), after those already known.
    A kit is known by its name for the whole process: the first found under a name is the one played."""
    p = os.path.realpath(str(path))
    if p not in _kit_dirs:
        _kit_dirs.add(p)
        lib().oa_kit_dir(p.encode())


def tracks():
    return lib().oa_tracks()


def buses():
    return lib().oa_buses()


def effects():
    """The effects of a rack, in their usual order: [{"id", "prefix", "enable", "on", ...}]."""
    return json.loads(lib().oa_effects().decode())


class Engine:
    def __init__(self, sample_rate=48000.0):
        self.L = lib()
        self.sr = float(sample_rate)
        self.h = self.L.oa_new(self.sr)
        if not self.h:
            raise EngineError("out of memory for the engine")
        self.warnings = []

    def close(self):
        if self.h:
            self.L.oa_free(self.h)
            self.h = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def _check(self, code, where):
        w = self.L.oa_warnings(self.h).decode()
        self.warnings += [f"{where}: {line}" for line in w.splitlines() if line.strip()]
        if code != 0:
            raise EngineError(f"{where}: {self.L.oa_error(self.h).decode()}")

    def track_patch(self, track, patch, where):
        self._check(self.L.oa_track_patch(self.h, track, json.dumps(patch).encode()), where)

    def macros(self, track):
        return [self.L.oa_track_macro(self.h, track, k).decode() for k in range(8)]

    def note(self, track, name):
        return self.L.oa_note(self.h, track, str(name).encode())

    def set(self, scope, index, name, value, where):
        if isinstance(value, bool):
            value = "on" if value else "off"
        text = value if isinstance(value, str) else repr(float(value))
        code = self.L.oa_set(self.h, scope, index, name.encode(), text.encode())
        if code != 0 and isinstance(value, str) and value in ("on", "off"):  # a switch written as a number elsewhere
            code = self.L.oa_set(self.h, scope, index, name.encode(), b"1" if value == "on" else b"0")
        self._check(code, where)

    def midi(self, track, status, d1, d2, offset=0):
        self.L.oa_midi(self.h, track, status, d1, d2, offset)

    def reset(self, scope, index, where):
        self._check(self.L.oa_reset(self.h, scope, index), where)

    def live(self, on):
        self.L.oa_live(self.h, 1 if on else 0)

    def ahead(self):
        return self.L.oa_ahead(self.h)

    def render(self, frames):
        left = np.zeros(frames, dtype=np.float32)
        right = np.zeros(frames, dtype=np.float32)
        fp = ctypes.POINTER(ctypes.c_float)
        self.L.oa_render(self.h, left.ctypes.data_as(fp), right.ctypes.data_as(fp), frames)
        return left, right
