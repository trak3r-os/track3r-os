#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A native stand-in for the .ptfx host (OS-GENPACK2 G0): compile a plugin source for the build machine, load it through ctypes with a
PtfxHostApi table of libm and libc, and call plugin_init / plugin_set_param / plugin_process_block the way app/include/o3os/app/ptfx_job.h does.

Shared by tests/ptfx_pack_test.py (the smoke test), tests/ptfx_sound_test.py (the sound checks) and tools/ptfx_render.py (the render tool), so the
harness exists once. It checks the C of a plugin, not the Cortex-M4 machine code (that one runs on QEMU and on the unit). Standard library only
(numpy is for the callers that analyse sound).
"""
import ctypes
import os
import re
import shutil
import subprocess
import sys

SAMPLE_RATE = 44100
BLOCK_FRAMES = 8192        # kPtfxBlockFrames: at most this many frames a process_block call
GENERATOR_FRAMES = 88200   # kPtfxGeneratorFrames: a generator's result is at most this long
GUARD = 65536              # bytes of a known value placed after the scratch region
GUARD_BYTE = 0xA5


class Host(ctypes.Structure):
    """PtfxHostApi of modules/ptfx/sdk/tracker_plugin.h, field for field."""
    _fields_ = [("sample_rate", ctypes.c_uint32)] + [(n, ctypes.c_void_p) for n in (
        "sinf", "cosf", "tanf", "tanhf", "powf", "expf", "sqrtf", "logf", "log10f", "fminf", "fmaxf", "fabsf",
        "memcpy", "memset", "rand", "set_extra_samples")]


EXTRA_T = ctypes.CFUNCTYPE(None, ctypes.c_uint32, ctypes.c_uint32)


def tag(text, name):
    """The value of a `// PTFX_<name>:` line of a plugin source, or None."""
    m = re.search(r"^// PTFX_%s:[ \t]*(.*?)[ \t]*$" % name, text, re.M)
    return m.group(1) if m else None


def find_cc():
    """The native C compiler, or None (a host that is not Linux has none we trust)."""
    cc = os.environ.get("CC") or shutil.which("cc") or shutil.which("gcc")
    if not cc or not sys.platform.startswith("linux"):
        return None
    return cc


def compile_native(src, sdk_dir, so, cc=None, opt="-O1", extra=()):
    """Compile one plugin source into a shared object. Returns None, or the compiler's output when it failed."""
    cc = cc or find_cc()
    res = subprocess.run([cc, "-shared", "-fPIC", opt, "-w", "-I", sdk_dir, "-o", so, src, "-lm"] + list(extra),
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    return None if res.returncode == 0 else res.stdout


class Plugin:
    """One loaded plugin with a scratch region and the host table. A plugin keeps its state in statics, which dlopen shares per file:
    a second run from a clean state needs a second copy of the .so (see `reload`)."""

    def __init__(self, so, scratch_size, sample_rate=SAMPLE_RATE):
        self.lib = ctypes.CDLL(so)
        libm = ctypes.CDLL("libm.so.6")
        libc = ctypes.CDLL("libc.so.6")
        libc.srand(1)  # the host rand() is the C library's: the same seed for every run
        self.calls = []  # what set_extra_samples was asked, as (prepend, append)
        self._cb = EXTRA_T(lambda pre, app: self.calls.append((pre, app)))
        self.host = Host()
        self.host.sample_rate = sample_rate
        for n in ("sinf", "cosf", "tanf", "tanhf", "powf", "expf", "sqrtf", "logf", "log10f", "fminf", "fmaxf", "fabsf"):
            setattr(self.host, n, ctypes.cast(getattr(libm, n), ctypes.c_void_p).value)
        for n in ("memcpy", "memset", "rand"):
            setattr(self.host, n, ctypes.cast(getattr(libc, n), ctypes.c_void_p).value)
        self.host.set_extra_samples = ctypes.cast(self._cb, ctypes.c_void_p).value
        self.scratch_size = scratch_size
        # GUARD bytes of a known value follow the scratch: a plugin that writes past what it declared is caught by `guard_ok`
        self.scratch = ctypes.create_string_buffer(max(scratch_size, 16) + GUARD)
        ctypes.memset(self.scratch, 0, len(self.scratch))
        ctypes.memset(ctypes.addressof(self.scratch) + max(scratch_size, 16), GUARD_BYTE, GUARD)
        lib = self.lib
        lib.plugin_init.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_void_p]
        lib.plugin_set_param.argtypes = [ctypes.c_uint8, ctypes.c_float]
        lib.plugin_process_block.restype = ctypes.c_int32
        lib.plugin_process_block.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint8]
        lib.plugin_init(ctypes.cast(self.scratch, ctypes.c_void_p), scratch_size, ctypes.byref(self.host))

    def guard_ok(self):
        """True while the bytes after the scratch region are untouched."""
        return self.scratch.raw[max(self.scratch_size, 16):] == bytes([GUARD_BYTE]) * GUARD

    def set_params(self, values):
        for i, v in enumerate(values):
            self.lib.plugin_set_param(i, v)

    def process(self, ins, frames, nch):
        """One plugin_process_block call. `ins` is a list of `nch` int16 sequences of `frames` frames, or None (a generator gets in = NULL, as
        the host does). Returns (the output of each channel as lists of int16, the return value)."""
        out_bufs = [(ctypes.c_int16 * frames)() for _ in range(nch)]
        out_arr = (ctypes.c_void_p * nch)(*[ctypes.addressof(x) for x in out_bufs])
        if ins is None:
            in_ptr = None
        else:
            in_bufs = [(ctypes.c_int16 * frames)(*ins[c]) for c in range(nch)]
            in_arr = (ctypes.c_void_p * nch)(*[ctypes.addressof(x) for x in in_bufs])
            in_ptr = ctypes.addressof(in_arr)
        ret = self.lib.plugin_process_block(in_ptr, ctypes.addressof(out_arr), frames, nch)
        return [x[:] for x in out_bufs], ret

    def generate(self, max_frames=GENERATOR_FRAMES, block=BLOCK_FRAMES):
        """The run of a mono generator as the host makes it: calls of at most `block` frames until a return of 0 or `max_frames`.
        Returns (the int16 samples as a list, the list of returns). A return above the frames offered is an error."""
        out, rets = [], []
        while len(out) < max_frames:
            want = min(block, max_frames - len(out))
            chans, ret = self.process(None, want, 1)
            rets.append(ret)
            if ret < 0:
                raise RuntimeError("process_block returned %d" % ret)
            if ret > want:
                raise RuntimeError("process_block returned %d frames, offered %d" % (ret, want))
            if ret == 0:
                break
            out.extend(chans[0][:ret])
        return out, rets
