"""A clipboard that is not the desktop's: the process moves to a window station of its own before anything opens one."""
from __future__ import annotations

import ctypes
import threading
import time
from ctypes import wintypes

UOI_NAME, CF_UNICODETEXT, GMEM_MOVEABLE = 2, 13, 2
P = ctypes.c_void_p
u, k = ctypes.WinDLL('user32'), ctypes.WinDLL('kernel32')
for dll, name, result, arguments in (
        (u, 'CreateWindowStationW', P, [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, P]),
        (u, 'CreateDesktopW', P, [wintypes.LPCWSTR, P, P, wintypes.DWORD, wintypes.DWORD, P]),
        (u, 'GetProcessWindowStation', P, []), (u, 'SetProcessWindowStation', wintypes.BOOL, [P]),
        (u, 'GetUserObjectInformationW', wintypes.BOOL, [P, ctypes.c_int, P, wintypes.DWORD, P]),
        (u, 'OpenClipboard', wintypes.BOOL, [P]), (u, 'GetClipboardData', P, [wintypes.UINT]),
        (u, 'SetClipboardData', P, [wintypes.UINT, P]),
        (u, 'CreateWindowExW', P, [wintypes.DWORD, wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.DWORD] + [ctypes.c_int] * 4 + [P] * 4),
        (u, 'DestroyWindow', wintypes.BOOL, [P]),
        (k, 'GlobalAlloc', P, [wintypes.UINT, ctypes.c_size_t]), (k, 'GlobalLock', P, [P]), (k, 'GlobalUnlock', wintypes.BOOL, [P])):
    function = getattr(dll, name)
    function.restype, function.argtypes = result, arguments


def station() -> str:
    out = ctypes.create_unicode_buffer(256)
    u.GetUserObjectInformationW(u.GetProcessWindowStation(), UOI_NAME, out, 512, None)
    return out.value


def leave_the_desktop() -> None:
    own = u.CreateWindowStationW(None, 0, 0x37F, None)
    if not own or not u.SetProcessWindowStation(own) or not u.CreateDesktopW('ilc-test', None, None, 0, 0x1FF, None):
        raise OSError('no window station of its own')
    check()


def check() -> None:
    if station().lower() == 'winsta0':
        raise AssertionError("this is the desktop's clipboard")


def _in_a_thread(work):
    """The first USER call fixes a thread's desktop, so each use gets a new thread."""
    check()
    out: list = []

    def run():
        for _ in range(100):
            window = u.CreateWindowExW(0, 'STATIC', '', 0, 0, 0, 0, 0, P(-3), None, None, None)
            if u.OpenClipboard(window):
                try:
                    out.append(work())
                finally:
                    u.CloseClipboard()
                    u.DestroyWindow(window)
                return
            u.DestroyWindow(window)
            time.sleep(0.02)
    thread = threading.Thread(target=run)
    thread.start()
    thread.join()
    return out[0]


def write(text: str | None) -> None:
    def work():
        u.EmptyClipboard()
        if text is not None:
            data = text.encode('utf-16-le') + b'\0\0'
            handle = k.GlobalAlloc(GMEM_MOVEABLE, len(data))
            ctypes.memmove(k.GlobalLock(handle), data, len(data))
            k.GlobalUnlock(handle)
            u.SetClipboardData(CF_UNICODETEXT, handle)
        return True
    _in_a_thread(work)


def read() -> str | None:
    def work():
        handle = u.GetClipboardData(CF_UNICODETEXT)
        if not handle:
            return None
        text = ctypes.wstring_at(k.GlobalLock(handle))
        k.GlobalUnlock(handle)
        return text
    return _in_a_thread(work)


def hold(seconds: float) -> None:
    """Another program keeps the clipboard open for a while. Returns once it has it."""
    held = threading.Event()

    def work():
        held.set()
        time.sleep(seconds)
    threading.Thread(target=_in_a_thread, args=(work,), daemon=True).start()
    if not held.wait(5):
        raise AssertionError('the clipboard could not be held')
