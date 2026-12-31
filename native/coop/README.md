# Co-op module

`ivalice-legacy-coop.dll` is Legacy's couch co-op, HUD and main menu. It is a module for the FF12 External File
Loader, which loads it from `x64/modules/`. It does not touch the network, Steam or any
launcher; Online goes through `ivalice-legacy-net.dll` (`native/net/`), which this module only looks up.

Everything is configured in game through the Mod Menu pages in `package/x64/scripts/IvaliceLegacyCoop.lua`, which
talk to the DLL through one exported function, `ILC_Bridge`.

## How it hooks the game

- Every patch site is a row in a reverse-engineered site table. `tools/gen_site_table.py` turns it into
  `src/patch/sites.inc`, pinned to the Steam 1.0.4.0 exe: address, length, the exact original bytes, and every byte
  MinHook will relocate.
- Before anything is written, a read-only preflight checks the exe's timestamp and size and every pinned byte. If
  anything differs the module stays off and the game runs stock.
- Hooks go in all at once: other threads are suspended and checked so none sits inside a hook window, every hook is
  enabled in one MinHook batch, and any failure rolls all of them back.
- The module starts dry-armed, with hooks installed but every co-op gate closed. It goes live once the Lua side sends
  the first settings record. Each subsystem can be switched off on its own, and the kill switch closes them all.
- Every detour checks a heartbeat from the co-op thread. If the heartbeat is older than 2 s, that call runs the
  game's own code. A fault in a subsystem latches it off.
- MinHook 1.3.4's `MH_DisableHook` can leave a thread parked in a trampoline, so hooks are only ever disabled
  through `MH_QueueDisableHook` + `MH_ApplyQueued` or removed with `MH_RemoveHook`.

## What's in it

| Folder | |
|---|---|
| `src/boot/` | `DllMain`, the loader exports, start-up, the periodic log report |
| `src/bridge/` | `ILC_Bridge` and record validation |
| `src/patch/` | Site table, preflight, install and rollback, detour stubs |
| `src/runtime/` | Fault-safe memory probe, game-thread job queue, UI tick, options, log, diagnostics |
| `src/input/` | XInput and SDL2 devices, seat frames, rebindable actions |
| `src/isolation/`, `src/focus/` | Keeps each seat's input apart; pads keep working when the window loses focus |
| `src/session/` | Seats, ownership hand-off between players, epochs |
| `src/party/` | Seat changes when members join or leave the party |
| `src/movement/`, `src/towns/`, `src/interaction/` | Guests moving, being visible in town, talking and looting |
| `src/camera/` | Shared camera |
| `src/online/` | Online: the session kept by the network module, its status and sentences for the Mod Menu |
| `src/menu/`, `src/targets/`, `src/submit/`, `src/frontend/` | Guest battle menus: catalogues, costs, targets, sending the action to the game |
| `src/firewall/` | Keeps player 1's input out of the menus a guest owns |
| `src/wait/` | Wait mode: time stops while every seat has its menu open |
| `src/hud/` | HUD data: party rows, Target Info, battle log, world marks, layout |
| `src/overlay/` | D3D11 overlay drawn inside the game's Present, themes and font, the main menu (diorama, party stage, backdrop) |
| `include/ilc/` | Bridge ABI (X-macro tables), defaults, loader ABI, version |
| `schema/` | `bridge-abi-v1.json`, generated from the ABI header, and a Python codec for it |
| `tools/` | Site table and shader generators, schema tool |
| `testsupport/` | Extra code for the host-test DLL only |
| `third_party/` | SDL2 2.32.10 and MinHook 1.3.4 build recipes and pins |

## Bridge

`include/ilc/bridge_abi.h` defines every op, record and field range once, as X-macro tables. The DLL compiles them
into structs and range checks, and `tools/bridge_schema.cpp` writes the same tables to `schema/bridge-abi-v1.json` for
the Lua side and the tests. The build fails if the committed JSON is out of date. `HELLO` returns the schema's
SHA-256 so the Lua side can refuse a DLL built from a different one.

`ILC_Bridge(op, in, inLen, out, outCap)` returns the number of bytes written or a negative error code, and writes
nothing on error. The main ops are `HELLO`, `SET_SETTINGS`, `COMMAND` (seat moves, pairing, kill switch),
`GET_STATUS`, `GET_SEATS`, `GET_DEVICES`, `POP_EVENTS`, `GET_SETTINGS` and `GET_COUNTERS`.

## Online

`ONLINE_COMMAND` hosts, joins, leaves, answers a friend who asks to join, changes rights and
removes a friend. `GET_ONLINE` returns the state, one sentence for the player, the open question and up to three
players. In Lua these are the `online_*` functions and `get_online` in `bridge.lua`; the Online page uses them.

The session lives on the game thread: FP-01 polls it once per main loop pass, in the field and in every menu, and
UT-01 does when FP-01 is not armed.

The password is whatever the players write in `IvaliceLegacy-Password.txt` in the game folder, after `password =`. The
module creates the file when there is none and reads it once per Host or Connect. Up to 63 bytes of UTF-8 count, and
both games need the same text, letter case included. The password never reaches Lua, a log or a status record. On Steam
a common password can be guessed, so the host still answers for each friend.

Once a friend is in, both games compare the files that change how the game plays: battle data, scripts and settings. When
they do not match, the battle log says so and `IvaliceLegacy-Mods.txt` in the game folder names each mod, what is wrong
with it and its Nexus page. Nothing is refused and nothing is downloaded.

A friend who asks to join gets two lines in the host's battle log, and again after 30 seconds without an answer.

Friends see the player's Steam name, or "Player" without one. The Windows user name and the PC's name are never read.
Names are cut to 24 characters. Accented letters lose the accent, and anything else outside plain ASCII becomes "?".

Two games join only with the same build id: `ILC_MOD_VERSION` in `include/ilc/version.h`, which must match the badge
in the main README, and the start of the source hash. Two copies on one PC can meet over the `LOCAL` route when
`coop.json` has `"diagnostics": {"localRoute": true}`; it is for tests and has no Mod Menu row.

## Building

You need MSYS2 UCRT64 with the exact packages pinned in `build.py` (gcc 16.2.0-3, binutils 2.47-3, crt and headers
14.0.0.r353.g6df76fa52). The build refuses other versions. Set `IVALICE_LEGACY_CXX` if g++ isn't at
`C:/msys64/ucrt64/bin/g++.exe`.

```
python native/coop/build.py                  # DLL, map, manifest.json and audit.txt in native/coop/build/
python native/coop/build.py --test-dll       # also the host-test DLL the tests load
python native/coop/build.py --repro          # two clean builds, must be byte-identical
python native/coop/build.py --update-schema  # after changing bridge_abi.h
python native/coop/build.py --update-golden  # record the new DLL hash in golden.json
```

The DLL is linked against the UCRT with libgcc and libstdc++ static, without exceptions or RTTI. `audit_pe.py` checks
its imports against `pe-allowlist.json`: any network or platform-service import, a DLL or function name stored as a
string, an ordinal-only export or TLS fails the build. The DLL embeds a hash of its sources, so any source change,
comments included, changes the DLL hash.

## Tests

The tests live in the repository's `tests/` folder (`test_coop_*.py`) and load the host-test DLL, which is the
shipped sources plus `testsupport/` with `ILCT_*` exports for scripted devices, synthetic game memory and log
capture. It is never packaged.

```
python native/coop/build.py --test-dll
python -m pytest tests/test_coop_diorama.py        # one area
python -m pytest tests -k coop                     # all of them
```

Some tests need more:
- `IVALICE_LEGACY_GAME` pointing at the game folder (the exe is only read), plus `unicorn` and `capstone`, for the
  tests that run the game's own code: patch engine, call islands, costs, Wait, HUD.
- `ILC_BATTLE_PACK` (and optionally `ILC_BATTLE_PACK_DIR`) for the menu catalogue on real tables, and
  `ILC_HELP_ACTION` for the help lines.

Without them those tests are skipped.

## Logs

The module writes to the loader's log through `simpleLog.dll`, looked up at run time so the import table stays
fixed. Legacy keeps a copy per session: `x64/hook-session.log`, with the last five sessions as
`hook-previous-1..5.log`. Every 30 s it adds a block of counters (overlay frames, menu stage, backdrop, input). On a
clean session the failure counters (`failed`, `faults`, `lost`, `stale`, `unreadable`) stay at 0.

Logging never blocks or allocates on a game thread: lines go into a fixed ring and are written out by the module's
own threads.

## Licences

SDL2 and MinHook are linked statically. Their licences are in `THIRD_PARTY_NOTICES.txt`, which ships next to the
DLL.
