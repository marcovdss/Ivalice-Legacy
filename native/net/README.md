# Network module

`ivalice-legacy-net.dll` carries bytes between two to four copies of the game for online co-op. It knows nothing about the
game: the co-op module finds it with `GetModuleHandleW` and `GetProcAddress` and decides what the bytes mean.

Loading it does nothing. A socket or a Steam lobby exists only between `iln_host` or `iln_connect` and `iln_close`.

## Interface

`include/iln.h` is a plain C header with every call, event and limit. Check `iln_abi()` first. All calls come from one
thread, and `iln_poll` runs once per frame, also while an area loads. In a frame, call `iln_send` first and `iln_poll` after
it: the poll is what sends.

Reliable messages arrive once and in order within their stream, up to 1 MB. Unreliable ones hold up to 1100 bytes, may be
lost, and never arrive after a newer one of the same stream.

## Routes

- **LAN**: UDP port 41712. A friend searches by broadcast or types an IPv4 address.
- **Local**: the same, bound to 127.0.0.1, for two games on one PC.
- **Steam**: an invisible lobby and P2P messages through the `steam_api64.dll` the game has already loaded and started. The
  module never starts or runs Steam. The only Steam functions it may name are the `steamExports` in `pe-allowlist.json`.

Both sides prove the password with HMAC-SHA256 before anything else, and every later packet is sealed with AES-256-GCM, on
Steam too. The search tag on the wire comes from the password through 200,000 rounds of PBKDF2, so a short password can
still be guessed offline by someone who records it. Use a long one.

## Layout

| File | |
|---|---|
| `src/net.cpp` | States, joining, places, events and the exported calls |
| `src/channel.cpp` | Segments, confirmations, resending, order |
| `src/link_udp.cpp`, `src/link_steam.cpp` | The two routes |
| `src/crypto.cpp` | Windows CNG |
| `src/wire.h` | Packet layout. The handshake part stays the same in every version |
| `testsupport/` | A stand-in for Steam's library and a poll benchmark. Never packaged |

## Building and testing

The toolchain pin and the PE audit are those of `native/coop`.

```
python native/net/build.py                  # DLL, manifest.json and audit.txt in native/net/build/
python native/net/build.py --repro          # two clean builds, must be byte-identical
python native/net/build.py --update-golden  # record the new DLL hash in golden.json
python -m pytest tests -k net_
```

The tests start up to five processes that talk over 127.0.0.1 only.
