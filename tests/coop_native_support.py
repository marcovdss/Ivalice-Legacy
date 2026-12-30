from __future__ import annotations

import atexit
import contextlib
import ctypes
import faulthandler
import hashlib
import itertools
import json
import msvcrt
import os
import shutil
import struct
import sys
import tempfile
import time
import unittest
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
COOP = ROOT / 'native' / 'coop'
sys.path.insert(0, str(COOP))
sys.path.insert(0, str(COOP / 'schema'))

import build as coop_build  # noqa: E402
from codec import Schema  # noqa: E402

COMPILER = Path(os.environ.get('IVALICE_LEGACY_CXX', 'C:/msys64/ucrt64/bin/g++.exe'))
CAN_BUILD = os.name == 'nt' and struct.calcsize('P') == 8 and COMPILER.is_file()
REQUIRE_NATIVE = os.environ.get('ILC_REQUIRE_NATIVE') == '1'
CANARY = 0xA5
PAGE = 4096

_built: dict = {}
_copies = itertools.count()
SCRATCH_MAX_AGE = 3600
BUILD_CACHE = COOP / 'build' / 'test-cache'
BUILD_CACHE_KEEP = 3


def scratch_dir(prefix: str) -> Path:
    # Loaded DLLs stay locked until exit, so leftovers are swept by a later run.
    cutoff = time.time() - SCRATCH_MAX_AGE
    for old in Path(tempfile.gettempdir()).glob(prefix + '*'):
        try:
            if old.is_dir() and old.stat().st_mtime < cutoff:
                shutil.rmtree(old, ignore_errors=True)
        except OSError:
            pass
    temp = Path(tempfile.mkdtemp(prefix=prefix))
    atexit.register(shutil.rmtree, temp, ignore_errors=True)
    return temp


def _build_key() -> str:
    h = hashlib.sha256()
    for path in sorted(COOP.rglob('*')):
        rel = path.relative_to(COOP)
        if path.is_file() and rel.parts[0] != 'build' and '__pycache__' not in rel.parts:
            h.update(f'{rel.as_posix()}\0{path.stat().st_size}\0'.encode())
            h.update(path.read_bytes())
    h.update((COOP / coop_build.NET_HEADER).read_bytes())
    for tool in (COMPILER, COMPILER.parent / 'ld.exe', COMPILER.parent / 'as.exe'):
        h.update(tool.read_bytes() if tool.is_file() else b'-')
    for library in (coop_build.SDL2_DIR / coop_build.build_sdl2.LIB_NAME,
                    coop_build.MINHOOK_DIR / coop_build.build_minhook.LIB_NAME):
        h.update(library.read_bytes() if library.is_file() else b'-')
    return h.hexdigest()[:32]


@contextlib.contextmanager
def _locked(path: Path):
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, 'a+b') as f:
        while True:
            try:
                f.seek(0)
                msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
                break
            except OSError:
                time.sleep(0.2)
        try:
            yield
        finally:
            f.seek(0)
            msvcrt.locking(f.fileno(), msvcrt.LK_UNLCK, 1)


def shared_build(kind: str, out: Path) -> dict:
    """One compile per source state, shared by every test process. kind: 'shipped' or 'test'."""
    key = f'{kind}-{_build_key()}'
    entry = BUILD_CACHE / key
    with _locked(BUILD_CACHE / f'{kind}.lock'):
        if not (entry / 'done').is_file():
            shutil.rmtree(entry, ignore_errors=True)
            if kind == 'shipped':
                coop_build.build(COMPILER.resolve(), entry)
            else:
                coop_build.build_test_dll(COMPILER.resolve(), entry)
            (entry / 'done').write_text('', encoding='utf-8')
        old = sorted((p for p in BUILD_CACHE.glob(kind + '-*') if p != entry), key=lambda p: p.stat().st_mtime)
        for p in old[:max(0, len(old) - BUILD_CACHE_KEEP + 1)]:
            shutil.rmtree(p, ignore_errors=True)
        shutil.copytree(entry, out, dirs_exist_ok=True)
    manifest_file = out / 'manifest.json'
    return json.loads(manifest_file.read_text(encoding='utf-8')) if kind == 'shipped' else {}


def native_test(cls):
    if CAN_BUILD or REQUIRE_NATIVE:
        return cls
    return unittest.skip('requires 64-bit Windows Python and the pinned MSYS2 g++ (set ILC_REQUIRE_NATIVE=1 to '
                         'make this a failure)')(cls)


def built_dll() -> Path:
    if not CAN_BUILD:
        raise AssertionError(f'native toolchain unavailable: {COMPILER} (ILC_REQUIRE_NATIVE=1)')
    if 'dll' not in _built:
        temp = scratch_dir('ilc-bridge-test-')
        _built['manifest'] = shared_build('shipped', temp)
        _built['dll'] = temp / coop_build.DLL_NAME
    return _built['dll']


def manifest() -> dict:
    built_dll()
    return _built['manifest']


def fresh_dll() -> ctypes.WinDLL:
    source = built_dll()
    copy = source.parent / f'ilc-copy-{next(_copies)}.dll'
    shutil.copyfile(source, copy)
    return ctypes.WinDLL(str(copy))


@contextlib.contextmanager
def quiet_faulthandler():
    enabled = faulthandler.is_enabled()
    if enabled:
        faulthandler.disable()
    try:
        yield
    finally:
        if enabled:
            faulthandler.enable()


class Bridge:

    def __init__(self, dll):
        self.dll = dll
        self.fn = dll.ILC_Bridge
        self.fn.argtypes = [ctypes.c_uint64, ctypes.c_void_p, ctypes.c_uint64, ctypes.c_void_p, ctypes.c_uint64]
        self.fn.restype = ctypes.c_int32
        self.address = ctypes.cast(self.fn, ctypes.c_void_p).value

    def raw(self, op, in_ptr, in_len, out_ptr, out_cap) -> int:
        return self.fn(op, in_ptr, in_len, out_ptr, out_cap)

    def call(self, op: int, data: bytes | None = None, out_cap: int = 4096, in_len: int | None = None,
             tail: int = 32) -> tuple[int, bytes]:
        out = (ctypes.c_ubyte * (out_cap + tail))()
        ctypes.memset(out, CANARY, len(out))
        in_buf = ctypes.create_string_buffer(bytes(data), len(data)) if data else None
        length = in_len if in_len is not None else (len(data) if data else 0)
        status = self.fn(op, in_buf, length, out, out_cap)
        raw = bytes(out)
        written = status if status >= 0 else 0
        if status > out_cap:
            raise AssertionError(f'op {op}: returned {status} bytes with outCap {out_cap}')
        if raw[written:] != bytes([CANARY]) * (len(raw) - written):
            raise AssertionError(f'op {op}: status {status} but bytes changed past offset {written}')
        return status, raw[:written]


class GuardedBuffer:

    _k32 = None

    def __init__(self, size: int, lead: bool = False):
        k32 = self._kernel32()
        if size > PAGE:
            raise ValueError('guarded buffers hold at most one page')
        self.base = k32.VirtualAlloc(None, 3 * PAGE, 0x3000, 0x04)  # MEM_COMMIT|MEM_RESERVE, READWRITE
        if not self.base:
            raise OSError('VirtualAlloc failed')
        old = wintypes.DWORD()
        for page in (0, 2):
            if not k32.VirtualProtect(self.base + page * PAGE, PAGE, 0x01, ctypes.byref(old)):  # NOACCESS
                raise OSError('VirtualProtect failed')
        self.size = size
        self.address = self.base + PAGE if lead else self.base + 2 * PAGE - size

    @classmethod
    def _kernel32(cls):
        if cls._k32 is None:
            k32 = ctypes.WinDLL('kernel32', use_last_error=True)
            k32.VirtualAlloc.restype = ctypes.c_void_p
            k32.VirtualAlloc.argtypes = [ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD, wintypes.DWORD]
            k32.VirtualProtect.argtypes = [ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD,
                                           ctypes.POINTER(wintypes.DWORD)]
            k32.VirtualFree.argtypes = [ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD]
            cls._k32 = k32
        return cls._k32

    def write(self, data: bytes):
        ctypes.memmove(self.address, data, len(data))

    def read(self, count: int | None = None) -> bytes:
        return ctypes.string_at(self.address, self.size if count is None else count)

    def protect_all(self, protection: int):
        old = wintypes.DWORD()
        self._kernel32().VirtualProtect(self.base + PAGE, PAGE, protection, ctypes.byref(old))

    def close(self):
        if self.base:
            self._kernel32().VirtualFree(self.base, 0, 0x8000)  # MEM_RELEASE
            self.base = 0


SCHEMA = Schema()
