# Network module

`ivalice-legacy-net.dll` carries bytes between two to four copies of the game for online co-op. It knows nothing about the
game: the co-op module finds it with `GetModuleHandleW` and `GetProcAddress` and decides what the bytes mean.

Loading it does nothing. A socket or a Steam lobby exists only between `iln_host` or `iln_connect` and `iln_close`.

## Interface

`include/iln.h` is a plain C header with every call, event and limit. Check `iln_abi()` first. All calls come from one
thread, and `iln_poll` runs once per frame, also while an area loads. In a frame, call `iln_send` first and `iln_poll` after
it: the poll is what sends.

Reliable messages arrive once and in order within their stream, up to 1 MB. Unreliable ones hold up to 1100 bytes, may be
lost, and never arrive after a newer one of the same stream. A caller that reads slowly keeps the newest 512 unreliable
messages of each peer. A peer that sends thousands more before the caller catches up is dropped.

## Routes

- **LAN**: UDP port 41712. A friend searches by broadcast or types an IPv4 address.
- **Local**: the same, bound to 127.0.0.1, for two games on one PC.
- **Steam**: an invisible lobby and P2P messages through the `steam_api64.dll` the game has already loaded and started. The
  module never starts or runs Steam. From the friends interface it reads the player's own name (`iln_own_name`) and
  nothing else. The only Steam functions it may name are the `steamExports` in `pe-allowlist.json`.
  Once this route was used, the module stays loaded until the game ends.

## What the password protects

Both sides prove the password with HMAC-SHA256 before anything else, and every later packet is sealed with AES-256-GCM, on
Steam too. Two limits are known:

- **The password can be guessed offline.** The search tag is a hash of the password, 200,000 rounds of PBKDF2-SHA256 with a
  salt that is the same for everybody. On Steam it is public: anyone can list the lobbies and read it, without joining or
  knowing a player. On a LAN every greeting carries it. A short or common password falls quickly to a graphics card, so
  use a long generated one. The module takes any length.
- **Old recordings open with the password.** The keys come from the password and two numbers that travel in the clear. There
  is no key exchange, so whoever recorded a session and learns its password later can read it.

A host answers a greeting without storing anything about it. Three failed proofs a minute per address get an answer. Later
ones are ignored, and a right password always gets through. An address has one open question at a time, waits 10, 30, then
60 seconds after a refusal, and stays out after a kick until the next `iln_host`. Players behind one router share an address.

## Time and loss

Playing with three friends costs less than 0.1 ms a frame on average. Receiving stops after 0.1 ms, and the rest waits for
the next frame. While a 350 KB image goes to three friends, a poll may take 0.25 ms on average.

Under a flood of more packets than that, the Windows receive buffer fills and packets of friends get lost with the others.

A line is lost after 30 seconds of silence, `silent_ms` in `iln_status` shows how close it is. The friend's module then looks
for the host again for 60 seconds, and the host keeps the place as long. The host drops a friend who confirms nothing for 20
seconds, or whose 4 MB of waiting messages are full when a message to all comes. That friend returns the same way.
Messages that were still waiting are gone after a return.

## Layout

| File | |
|---|---|
| `src/net.cpp` | States, joining, places, events and the exported calls |
| `src/channel.cpp` | Segments, confirmations, resending, order |
| `src/lanes.cpp` | Events that wait for the caller, a lane per peer |
| `src/gate.cpp` | Greetings that wait, failed proofs, refusals and kicks |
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
