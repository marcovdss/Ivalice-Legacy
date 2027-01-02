"""Build the co-op module ivalice-legacy-coop.dll into native/coop/build/ (or --out). No game files are touched.

Toolchain pin: MSYS2 UCRT64 g++ 16.2.0 (Rev3), GNU ld 2.47.20260726 and the pacman versions in EXPECTED_PACKAGES;
anything else is refused. UCRT, static libgcc and libstdc++, no exceptions or RTTI. The DLL must pass audit_pe.py
against pe-allowlist.json, and tools/bridge_schema.cpp's output must equal schema/bridge-abi-v1.json byte for byte
(its SHA-256 comes back in HELLO).

  python build.py                  build into native/coop/build/
  python build.py --out DIR        build into DIR
  python build.py --repro          build twice in fresh temporary folders and require identical bytes
  python build.py --update-schema  rewrite schema/bridge-abi-v1.json from the header
  python build.py --update-golden  record the DLL hash in golden.json (the golden test compares against it)
"""
from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import audit_pe  # noqa: E402

sys.path.insert(0, str(HERE / 'third_party' / 'sdl2'))
import build_sdl2  # noqa: E402

sys.path.insert(0, str(HERE / 'third_party' / 'minhook'))
import build_minhook  # noqa: E402

DLL_NAME = 'ivalice-legacy-coop.dll'
MAP_NAME = 'ivalice-legacy-coop.map'
SCHEMA = HERE / 'schema' / 'bridge-abi-v1.json'
GOLDEN = HERE / 'golden.json'
EXPECTED_COMPILER = 'g++.exe (Rev3, Built by MSYS2 project) 16.2.0'
EXPECTED_LINKER = 'GNU ld (GNU Binutils) 2.47.20260726'
EXPECTED_PACKAGES = {
    'mingw-w64-ucrt-x86_64-gcc': '16.2.0-3',
    'mingw-w64-ucrt-x86_64-binutils': '2.47-3',
    'mingw-w64-ucrt-x86_64-crt': '14.0.0.r353.g6df76fa52-4',
    'mingw-w64-ucrt-x86_64-headers': '14.0.0.r353.g6df76fa52-2',
}
SOURCES = ['src/boot/dllmain.cpp', 'src/boot/efl_exports.cpp', 'src/bridge/bridge.cpp',
           'src/bridge/validate.cpp', 'src/runtime/probe.cpp',
           'src/input/input_core.cpp', 'src/input/input_live.cpp', 'src/input/input_service.cpp',
           'src/input/sha256.cpp']
# Action layer, seat commands, keyboard reader.
SOURCES += ['src/input/actions.cpp', 'src/input/seat_control.cpp', 'src/input/keyboard_live.cpp']
# Patch layer: MinHook 1.3.4, static, pinned in its lock.
SOURCES += ['src/patch/patch_engine.cpp', 'src/patch/patch_stubs.cpp']
# Call-type sites: rel32 rewrite to a jump-only island, stubs with static unwind data.
SOURCES += ['src/patch/call_island.cpp', 'src/patch/call_stubs.cpp']
# Input isolation: guest devices never drive the game; P1 on SDL is fed through the finalize hooks.
SOURCES += ['src/input/pad_mirror.cpp', 'src/isolation/isolation.cpp']
# Co-op switches: kill switch (ordered disarm), drop-in/out, P1 lock.
SOURCES += ['src/control/control.cpp']
# Shared camera.
SOURCES += ['src/camera/camera_math.cpp', 'src/camera/camera.cpp']
# Game-thread queue and UT-01: not called until the boot wires them.
SOURCES += ['src/runtime/game_thread.cpp', 'src/runtime/tick.cpp']
# Developer diagnostics: counters record and stall test.
SOURCES += ['src/runtime/diag.cpp']
# Options word and hook.log lines.
SOURCES += ['src/runtime/options.cpp', 'src/runtime/log.cpp']
# Boot: host probe, instance guard, Together detection, start-up switch, init thread.
SOURCES += ['src/boot/boot.cpp', 'src/boot/together_detect.cpp', 'src/boot/settings_file.cpp']
# Session core and per-consumer edge cursors.
SOURCES += ['src/session/reader.cpp', 'src/session/world.cpp', 'src/session/policy.cpp', 'src/session/handoff.cpp',
            'src/session/session.cpp', 'src/input/edge_history.cpp']
# Guest movement and the follow-the-leader operation.
SOURCES += ['src/movement/steering.cpp', 'src/movement/planner.cpp', 'src/movement/movement.cpp',
            'src/movement/hooks.cpp']
# Town visibility: only player-controlled characters keep a body in towns.
SOURCES += ['src/towns/filter.cpp', 'src/towns/towns.cpp', 'src/towns/hooks.cpp']
# Guest interactions through the consumer window.
SOURCES += ['src/interaction/rules.cpp', 'src/interaction/interaction.cpp', 'src/interaction/hooks.cpp']
# The guests' "!" prompt (IX-21).
SOURCES += ['src/interaction/prompt.cpp']
# Chests to the combat log without a pause (TL-01/TL-02).
SOURCES += ['src/interaction/treasure_log.cpp']
# Seat changes: swaps, leader changes, the leader watcher.
SOURCES += ['src/party/assign.cpp', 'src/party/remap.cpp', 'src/party/party.cpp']
# Guest battle menus: catalogs, per-seat model, Gambits state.
SOURCES += ['src/menu/tables.cpp', 'src/menu/catalog.cpp', 'src/menu/model.cpp', 'src/menu/gambits.cpp',
            'src/menu/live.cpp', 'src/menu/menus.cpp']
# Action costs as the game charges them, Legacy's MP economy, help text.
SOURCES += ['src/menu/cost.cpp', 'src/menu/help.cpp']
# Input firewall and stock-frontend gate.
SOURCES += ['src/firewall/policy.cpp', 'src/firewall/firewall.cpp', 'src/firewall/hooks.cpp']
# Targets, request slots, game-thread operations and the summoner.
SOURCES += ['src/targets/targets.cpp', 'src/targets/live.cpp', 'src/submit/submit.cpp', 'src/submit/ops.cpp']
# Co-op battle menus at run time and the Wait engine.
SOURCES += ['src/wait/wait.cpp', 'src/frontend/rules.cpp', 'src/frontend/presenter.cpp', 'src/frontend/frontend.cpp']
# Keep running in background: P1's pads and mouse read neutral while another window has focus.
SOURCES += ['src/focus/focus.cpp']
# HUD canvas: HD-01 replays a frame with the game's text and sprite functions under a draw guard.
SOURCES += ['src/runtime/guard.cpp', 'src/hud/canvas.cpp', 'src/hud/replay.cpp']
# Native HUD relayout and target circles off.
SOURCES += ['src/hud/relayout.cpp', 'src/hud/circles.cpp', 'src/hud/native.cpp']
SOURCES += ['src/hud/driver.cpp', 'src/hud/snapshot.cpp']
SOURCES += ['src/hud/party_rows.cpp']
SOURCES += ['src/hud/menus_draw.cpp', 'src/hud/menus_draw_view.cpp']
# Expanded Target Info; TI-01 keeps the native window closed.
SOURCES += ['src/hud/target_info.cpp', 'src/hud/target_info_sample.cpp']
SOURCES += ['src/hud/target_info_native.cpp']
# Battle log; LG-01 copies the message feed.
SOURCES += ['src/hud/battle_log.cpp', 'src/hud/battle_log_model.cpp', 'src/hud/battle_log_sample.cpp']
SOURCES += ['src/hud/world_marks.cpp', 'src/hud/rings.cpp']
SOURCES += ['src/hud/target_circle.cpp']
SOURCES += ['src/hud/battle_hud.cpp', 'src/hud/layout.cpp']
# Overlay (OV-01): D3D11 inside the game's frame, baked SDF font, precompiled shaders.
SOURCES += ['src/overlay/font.cpp', 'src/overlay/batch.cpp', 'src/overlay/scene.cpp', 'src/overlay/gpu.cpp',
            'src/overlay/overlay.cpp']
# HUD themes: three built-ins (C default, A, B), reader, marks.
SOURCES += ['src/overlay/theme_builtin.cpp', 'src/overlay/theme_builtin_bold.cpp', 'src/overlay/theme_builtin_humanist.cpp',
            'src/overlay/theme_builtin_crisp.cpp', 'src/overlay/theme_json.cpp', 'src/overlay/theme_read.cpp',
            'src/overlay/theme.cpp', 'src/overlay/marks.cpp']
# HUD elements on the overlay, the vanilla pieces they hide, their feed and script states.
SOURCES += ['src/overlay/hud_scene.cpp', 'src/overlay/hide.cpp', 'src/overlay/feed.cpp', 'src/overlay/states.cpp',
            'src/overlay/marquee.cpp']
SOURCES += ['src/overlay/icons.cpp']
SOURCES += ['src/overlay/diorama.cpp', 'src/overlay/diorama_scene.cpp']
# DN-01: the windows the overlay replaces are skipped in the game's window draw.
SOURCES += ['src/overlay/never_draw.cpp']
# Party stage (LM-12, RI-01..RI-03).
SOURCES += ['src/overlay/diorama_stage.cpp']
# IN-G, HN-1 and the driver.
SOURCES += ['src/overlay/diorama_input.cpp']
# Backdrop: an RT-pool texture under the party stage (test card or .bdpk zone scene).
SOURCES += ['src/overlay/backdrop.cpp', 'src/overlay/bdpk.cpp', 'src/overlay/backdrop_pack.cpp',
            'src/overlay/backdrop_scene.cpp']
# The backdrop pack, built in memory from the game's archive.
SOURCES += ['src/overlay/map_inflate.cpp', 'src/overlay/map_reader.cpp', 'src/overlay/map_phyre.cpp',
            'src/overlay/map_scene.cpp', 'src/overlay/map_build.cpp']
# The 3D layer through the game's post-AA pass.
SOURCES += ['src/overlay/menu_aa.cpp']
# The Ivalice picture over the 3D scene (LK-01).
SOURCES += ['src/overlay/look.cpp']
# Job-tied stat growth (GA-01, GA-02) and its per-save history.
SOURCES += ['src/growth/growth.cpp']
# The title screen's menu (TM-01).
SOURCES += ['src/title/title_menu.cpp', 'src/title/title_art.cpp', 'src/title/title_screen.cpp', 'src/title/title_link.cpp']
# Class skills on the Quickening rows (SK-01).
SOURCES += ['src/skills/skills.cpp', 'src/skills/use_skill.cpp']
# Online: the session kept by the network module, which this DLL only looks up.
SOURCES += ['src/online/online.cpp', 'src/online/net_module.cpp', 'src/online/text.cpp', 'src/online/password_file.cpp',
            'src/online/stream.cpp', 'src/online/scene.cpp', 'src/online/watch.cpp',
            'src/online/save_lock.cpp', 'src/online/world_image.cpp',
             'src/online/world_hold.cpp', 'src/online/world_start.cpp', 'src/online/world_runs.cpp', 'src/online/page_world.cpp', 'src/online/talk_world.cpp',
            'src/online/units_here.cpp', 'src/online/mirror.cpp', 'src/online/walk.cpp', 'src/online/puppets.cpp',
            'src/online/perform.cpp', 'src/online/friends.cpp', 'src/online/own.cpp', 'src/online/pace.cpp', 'src/online/vote.cpp', 'src/online/roster.cpp',
            'src/online/hits.cpp', 'src/online/show.cpp', 'src/online/visit.cpp', 'src/online/still.cpp',
            'src/online/leave.cpp', 'src/online/gear.cpp', 'src/online/sheets.cpp', 'src/online/looks.cpp', 'src/online/music.cpp', 'src/online/rules.cpp', 'src/online/foes.cpp', 'src/online/chests.cpp', 'src/online/marks.cpp',
            'src/online/doors.cpp', 'src/online/traps.cpp', 'src/online/film.cpp',
            'src/online/join_prompt.cpp', 'src/overlay/join_scene.cpp',
            'src/online/member.cpp', 'src/online/bag.cpp', 'src/online/moments.cpp', 'src/online/area_start.cpp', 'src/online/lines.cpp', 'src/online/mod_list.cpp', 'src/online/mod_check.cpp']
NET_HEADER = '../net/include/iln.h'
MINHOOK_DIR = Path(os.environ.get('ILC_MINHOOK_DIR', str(HERE / 'build' / 'minhook')))
MINHOOK_LOCK = 'third_party/minhook/minhook.lock.json'
# SDL 2.32.10, static, pinned in its lock.
SDL2_DIR = Path(os.environ.get('ILC_SDL2_DIR', str(HERE / 'build' / 'sdl2')))
SDL2_LOCK = 'third_party/sdl2/sdl2.lock.json'
# What SDL's CMake links on Windows; --gc-sections keeps only the imports SDL reaches.
SDL2_SYSTEM_LIBS = ['-lsetupapi', '-lole32', '-loleaut32', '-luuid', '-lversion', '-limm32', '-lwinmm', '-lgdi32',
                    '-luser32', '-ladvapi32', '-lshell32', '-ldinput8']
# Host tests only: shipped sources plus testsupport/ and ILCT_* exports.
TEST_DLL_NAME = 'ilc-coop-test.dll'
TEST_SOURCES = ['testsupport/input_replay.cpp', 'testsupport/test_exports.cpp']
TEST_SOURCES += ['testsupport/patch_tests.cpp', 'testsupport/island_tests.cpp', 'testsupport/isolation_tests.cpp']
TEST_SOURCES += ['testsupport/control_tests.cpp']
# Host tests only; the shipped DLL has no ILC_LOOPBACK_CODEC, so every hook is empty there.
TEST_SOURCES += ['testsupport/loopback.cpp', 'testsupport/loopback_drill.cpp']
TEST_DEFINES = ['-DILC_LOOPBACK_CODEC=1']
TEST_SOURCES += ['testsupport/camera_tests.cpp']
TEST_SOURCES += ['testsupport/twin_drills.cpp', 'testsupport/slot_tests.cpp']
TEST_SOURCES += ['testsupport/action_tests.cpp']
TEST_SOURCES += ['testsupport/boot_tests.cpp']
TEST_SOURCES += ['testsupport/session_tests.cpp']
TEST_SOURCES += ['testsupport/movement_tests.cpp']
TEST_SOURCES += ['testsupport/towns_tests.cpp']
TEST_SOURCES += ['testsupport/interaction_tests.cpp', 'testsupport/prompt_tests.cpp']
TEST_SOURCES += ['testsupport/party_tests.cpp']
TEST_SOURCES += ['testsupport/menu_tests.cpp']
TEST_SOURCES += ['testsupport/cost_help_tests.cpp']
TEST_SOURCES += ['testsupport/firewall_tests.cpp']
TEST_SOURCES += ['testsupport/submit_tests.cpp']
TEST_SOURCES += ['testsupport/frontend_tests.cpp']
TEST_SOURCES += ['testsupport/focus_tests.cpp']
TEST_SOURCES += ['testsupport/hud_tests.cpp']
TEST_SOURCES += ['testsupport/relayout_tests.cpp']
TEST_SOURCES += ['testsupport/hud_driver_tests.cpp']
TEST_SOURCES += ['testsupport/party_rows_tests.cpp']
TEST_SOURCES += ['testsupport/menus_draw_tests.cpp']
TEST_SOURCES += ['testsupport/target_info_tests.cpp']
TEST_SOURCES += ['testsupport/battle_log_tests.cpp']
TEST_SOURCES += ['testsupport/world_marks_tests.cpp']
TEST_SOURCES += ['testsupport/battle_hud_tests.cpp', 'testsupport/layout_tests.cpp']
TEST_SOURCES += ['testsupport/options_tests.cpp']
TEST_SOURCES += ['testsupport/overlay_tests.cpp', 'testsupport/title_tests.cpp']
TEST_SOURCES += ['testsupport/treasure_log_tests.cpp']
TEST_SOURCES += ['testsupport/overlay_hud_tests.cpp']
TEST_SOURCES += ['testsupport/theme_tests.cpp']
TEST_SOURCES += ['testsupport/icons_tests.cpp']
TEST_SOURCES += ['testsupport/diorama_tests.cpp']
TEST_SOURCES += ['testsupport/diorama_stage_tests.cpp']
TEST_SOURCES += ['testsupport/diorama_input_tests.cpp']
TEST_SOURCES += ['testsupport/backdrop_tests.cpp']
TEST_SOURCES += ['testsupport/map_build_tests.cpp']
TEST_SOURCES += ['testsupport/menu_aa_tests.cpp', 'testsupport/look_tests.cpp']
TEST_SOURCES += ['testsupport/growth_tests.cpp']
TEST_SOURCES += ['testsupport/skills_tests.cpp']
TEST_SOURCES += ['testsupport/online_tests.cpp']
SCHEMA_TOOL = 'tools/bridge_schema.cpp'
DEF_FILE = 'coop.def'
CXXFLAGS = ['-std=c++20', '-O2', '-ffp-contract=off', '-Wall', '-Wextra', '-Werror', '-fno-exceptions', '-fno-rtti',
            '-fno-stack-protector', '-fno-ident', '-ffunction-sections', '-U_FORTIFY_SOURCE',
            '-Iinclude', '-Isrc']
LDFLAGS = ['-shared', '-s', '-static-libgcc', '-static-libstdc++', '-Wl,--entry,DllMainCRTStartup',
           '-Wl,--subsystem,windows', '-Wl,--no-insert-timestamp', '-Wl,--image-base,0x180000000',
           '-Wl,--dynamicbase', '-Wl,--nxcompat', '-Wl,--high-entropy-va', '-Wl,--gc-sections',
           '-Wl,-Map,{out}/' + MAP_NAME]


def source_files() -> list[str]:
    """Every file that goes into the image, as sorted paths relative to native/coop."""
    files = {DEF_FILE, SDL2_LOCK, MINHOOK_LOCK, NET_HEADER, *SOURCES}
    for folder in ('include', 'src'):
        files.update(p.relative_to(HERE).as_posix() for p in (HERE / folder).rglob('*') if p.is_file())
    return sorted(files)


def source_id(files: list[str]) -> str:
    digest = hashlib.sha256()
    for rel in files:
        data = (HERE / rel).read_bytes().replace(b'\r\n', b'\n')
        digest.update(rel.encode() + b'\0' + len(data).to_bytes(8, 'little') + data)
    return digest.hexdigest()


def tool_version(executable: Path, *args: str) -> str:
    return subprocess.check_output([str(executable), *args], text=True).splitlines()[0].strip()


def installed_packages(compiler: Path) -> dict[str, str]:
    """pacman -Q for the pinned packages; the MSYS2 root is two levels above ucrt64/bin."""
    pacman = compiler.parents[2] / 'usr' / 'bin' / 'pacman.exe'
    if not pacman.is_file():
        raise RuntimeError(f'pacman not found at {pacman}; cannot verify the pinned packages')
    output = subprocess.run([str(pacman), '-Q', *EXPECTED_PACKAGES], capture_output=True, text=True)
    found = {}
    for line in output.stdout.splitlines():
        name, _, version = line.strip().partition(' ')
        found[name] = version
    return found


def check_toolchain(compiler: Path) -> dict:
    compiler_version = tool_version(compiler, '--version')
    if compiler_version != EXPECTED_COMPILER:
        raise RuntimeError(f'compiler is "{compiler_version}", expected "{EXPECTED_COMPILER}"')
    linker_version = tool_version(compiler.parent / 'ld.exe', '--version')
    if linker_version != EXPECTED_LINKER:
        raise RuntimeError(f'linker is "{linker_version}", expected "{EXPECTED_LINKER}"')
    packages = installed_packages(compiler)
    wrong = {name: packages.get(name) for name, version in EXPECTED_PACKAGES.items() if packages.get(name) != version}
    if wrong:
        raise RuntimeError(f'pacman packages differ from the pin {EXPECTED_PACKAGES}: found {wrong}')
    return {'compiler': compiler_version, 'linker': linker_version,
            'packages': {name: f'{name} {version}' for name, version in packages.items()}}


def tool_environment(compiler: Path) -> dict:
    environment = dict(os.environ)
    environment['PATH'] = str(compiler.parent) + os.pathsep + environment.get('PATH', '')
    return environment


def generate_schema(compiler: Path) -> str:
    """Compile and run tools/bridge_schema.cpp; return the canonical JSON text (LF, trailing newline)."""
    with tempfile.TemporaryDirectory(prefix='ilc-schema-') as temp:
        exe = Path(temp) / 'bridge_schema.exe'
        subprocess.run([str(compiler), '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror', '-Iinclude', '-Isrc',
                        SCHEMA_TOOL, '-static', '-o', str(exe)], check=True, cwd=HERE, env=tool_environment(compiler))
        result = subprocess.run([str(exe)], capture_output=True, text=True, env=tool_environment(compiler))
    if result.returncode != 0:
        raise RuntimeError(f'bridge_schema failed:\n{result.stderr}')
    return json.dumps(json.loads(result.stdout), indent=2, ensure_ascii=True) + '\n'


def schema_digest(text: str) -> str:
    return hashlib.sha256(text.replace('\r\n', '\n').encode('utf-8')).hexdigest()


def committed_schema() -> str | None:
    return SCHEMA.read_bytes().decode('utf-8').replace('\r\n', '\n') if SCHEMA.is_file() else None


def sdl2_inputs(compiler: Path, tarball: Path | None) -> tuple[dict, list[str], list[str]]:
    """Built from the tarball when the cache does not match the lock. Returns manifest, include flags, link inputs."""
    manifest = build_sdl2.ensure(compiler.parent / 'gcc.exe', SDL2_DIR, tarball)

    def rel(path: Path) -> str:
        try:
            return path.resolve().relative_to(HERE).as_posix()
        except ValueError:
            return path.resolve().as_posix()

    include = ['-isystem', rel(SDL2_DIR / 'include')]
    link = [rel(SDL2_DIR / build_sdl2.LIB_NAME), *SDL2_SYSTEM_LIBS]
    return manifest, include, link


def minhook_inputs(compiler: Path, tarball: Path | None) -> tuple[dict, list[str], list[str]]:
    """Built from the tarball when the cache does not match the lock."""
    manifest = build_minhook.ensure(compiler.parent / 'gcc.exe', MINHOOK_DIR, tarball)

    def rel(path: Path) -> str:
        try:
            return path.resolve().relative_to(HERE).as_posix()
        except ValueError:
            return path.resolve().as_posix()

    return manifest, ['-isystem', rel(MINHOOK_DIR / 'include')], [rel(MINHOOK_DIR / build_minhook.LIB_NAME)]


def test_def_file(out: Path) -> Path:
    """coop.def plus every ILCT_* function of the testsupport sources."""
    names = [name for source in TEST_SOURCES if source.endswith('.cpp')
             for name in re.findall(r'^\w[\w\s\*]*?\b(ILCT_\w+)\(', (HERE / source).read_text(encoding='utf-8'),
                                    flags=re.M)]
    lines = (HERE / DEF_FILE).read_text(encoding='utf-8').replace(DLL_NAME, TEST_DLL_NAME).rstrip().splitlines()
    lines += [f'    {name}' for name in sorted(set(names))]
    path = out / 'ilc-coop-test.def'
    path.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    return path


def free_memory_gb() -> float:
    class Status(ctypes.Structure):
        _fields_ = [('length', ctypes.c_uint32), ('load', ctypes.c_uint32), ('total', ctypes.c_uint64),
                    ('free', ctypes.c_uint64), ('rest', ctypes.c_uint64 * 5)]
    status = Status(length=ctypes.sizeof(Status))
    return status.free / 2**30 if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status)) else 0.0


def compile_objects(compiler: Path, sources: list[str], flags: list[str], cache: Path) -> list[str]:
    """One object per source, compiled side by side; an object is reused while its source, headers and flags match."""
    cache.mkdir(parents=True, exist_ok=True)
    digests: dict[str, str] = {}

    def digest(path: str) -> str:
        if path not in digests:
            file = HERE / path
            digests[path] = hashlib.sha256(file.read_bytes()).hexdigest() if file.is_file() else ''
        return digests[path]

    def one(source: str) -> str:
        stem = cache / source.replace('/', '-').removesuffix('.cpp')
        obj, deps, state = (stem.with_name(stem.name + ext) for ext in ('.o', '.d', '.json'))
        if obj.is_file() and state.is_file():
            known = json.loads(state.read_text(encoding='utf-8'))
            if known['flags'] == flags and all(digest(p) == d for p, d in known['inputs'].items()):
                return str(obj)
        state.unlink(missing_ok=True)
        subprocess.run([str(compiler), *flags, '-MMD', '-MF', str(deps), '-MT', 'x', '-c', source, '-o', str(obj)],
                       check=True, cwd=HERE, env=tool_environment(compiler))
        names = re.split(r'(?<!\\)\s+', deps.read_text(encoding='utf-8').replace('\\\n', ' ').partition(':')[2].strip())
        inputs = {n.replace('\\ ', ' '): digest(n.replace('\\ ', ' ')) for n in names if n}
        state.write_text(json.dumps({'flags': flags, 'inputs': inputs}), encoding='utf-8')
        return str(obj)

    # About 0.5 GB per compiler; 3 GB stay free for other programs.
    workers = max(1, min((os.cpu_count() or 2) - 2, int((free_memory_gb() - 3) / 0.5)))
    with ThreadPoolExecutor(workers) as pool:
        return list(pool.map(one, sources))


def build_test_dll(compiler: Path, out: Path, sdl2_tarball: Path | None = None,
                   minhook_tarball: Path | None = None) -> Path:
    """Shipped sources + testsupport/, exports from coop.def plus ILCT_*. Never audited or packaged."""
    check_toolchain(compiler)
    _, sdl_include, sdl_link = sdl2_inputs(compiler, sdl2_tarball)
    _, mh_include, mh_link = minhook_inputs(compiler, minhook_tarball)
    sdl_include, sdl_link = sdl_include + mh_include, mh_link + sdl_link
    out.mkdir(parents=True, exist_ok=True)
    def_file = test_def_file(out)
    flags = [f for f in LDFLAGS if not f.startswith('-Wl,-Map')]
    version = tool_version(compiler, '--version')
    objects = compile_objects(compiler, [*SOURCES, *TEST_SOURCES],
                              [*CXXFLAGS, *TEST_DEFINES, f'-DILC_TEST_COMPILER="{version}"', *sdl_include, '-Itestsupport'],
                              HERE / 'build' / 'test-objects')
    # The object list goes through a file: the command line would pass Windows' length limit.
    listing = out / 'objects.rsp'
    listing.write_text('\n'.join('"' + o.replace('\\', '/') + '"' for o in objects), encoding='utf-8')
    subprocess.run([str(compiler), f'@{listing}', str(def_file), *flags, '-o', str(out / TEST_DLL_NAME), *sdl_link],
                   check=True, cwd=HERE, env=tool_environment(compiler))
    return out / TEST_DLL_NAME


def check_overlay_inputs() -> dict:
    """Generated overlay inputs must match their sources: shaders, backdrop zones and built-in themes (the gen_* tools
    regenerate them; none runs here)."""
    shas = {}
    for source, inc in (('overlay.hlsl', 'shaders.inc'), ('backdrop.hlsl', 'backdrop_shaders.inc'), ('look.hlsl', 'look_shaders.inc')):
        hlsl = (HERE / 'src' / 'overlay' / source).read_bytes().replace(b'\r\n', b'\n')
        shas[source] = hashlib.sha256(hlsl).hexdigest()
        shaders = (HERE / 'src' / 'overlay' / inc).read_bytes().decode('utf-8')
        if f'// hlsl-sha256: {shas[source]}' not in shaders:
            raise RuntimeError(f'overlay shader drift: src/overlay/{inc} was not generated from {source}. '
                               'Run tools/gen_overlay_shaders.py after an intended shader change.')
    zones_json = (HERE / 'tools' / 'backdrop_zones.json').read_bytes().replace(b'\r\n', b'\n')
    zones_sha = hashlib.sha256(zones_json).hexdigest()
    zones_inc = (HERE / 'src' / 'overlay' / 'backdrop_zones.inc').read_bytes().decode('utf-8')
    if f'// zones-sha256: {zones_sha}' not in zones_inc:
        raise RuntimeError('backdrop zone drift: src/overlay/backdrop_zones.inc was not generated from '
                           'tools/backdrop_zones.json. Run tools/gen_backdrop_zones.py after an intended change.')
    hlsl_sha = shas['overlay.hlsl']
    themes = HERE / 'src' / 'overlay' / 'themes'
    lock = json.loads((themes / 'themes.lock.json').read_text(encoding='utf-8'))
    digests = {}
    for theme_id in lock['order']:
        entry = lock['themes'][theme_id]
        for name, want in entry['files'].items():
            data = (themes / theme_id / name).read_bytes().replace(b'\r\n', b'\n')
            if hashlib.sha256(data).hexdigest() != want:
                raise RuntimeError(f'theme pin: src/overlay/themes/{theme_id}/{name} differs from themes.lock.json. '
                                   'Run tools/gen_overlay_themes.py --from <the theme packages>.')
        font_inc = (themes / theme_id / 'font.inc').read_bytes().decode('utf-8')
        if f'// atlas-digest: {entry["atlasDigest"]}' not in font_inc:
            raise RuntimeError(f'theme pin: src/overlay/themes/{theme_id}/font.inc atlas digest differs from the lock')
        digests[theme_id] = entry['atlasDigest']
    return {'hlslSha256': hlsl_sha, 'backdropHlslSha256': shas['backdrop.hlsl'], 'lookHlslSha256': shas['look.hlsl'],
            'backdropZonesSha256': zones_sha,
            'themeAtlasDigests': digests}


def build(compiler: Path, out: Path, update_schema: bool = False, sdl2_tarball: Path | None = None,
          minhook_tarball: Path | None = None) -> dict:
    toolchain = check_toolchain(compiler)
    sdl_manifest, sdl_include, sdl_link = sdl2_inputs(compiler, sdl2_tarball)
    mh_manifest, mh_include, mh_link = minhook_inputs(compiler, minhook_tarball)
    sdl_include, sdl_link = sdl_include + mh_include, mh_link + sdl_link

    schema = generate_schema(compiler)
    if update_schema:
        SCHEMA.parent.mkdir(parents=True, exist_ok=True)
        SCHEMA.write_bytes(schema.encode('utf-8'))
    elif committed_schema() != schema:
        raise RuntimeError(f'schema drift: {SCHEMA.relative_to(HERE).as_posix()} differs from the header. '
                           'Run build.py --update-schema after an intended ABI change.')
    schema_sha = schema_digest(schema)
    overlay_inputs = check_overlay_inputs()

    files = source_files()
    sid = source_id(files)
    # HELLO carries each id as two little-endian u64; the hex is split so the bytes read back in order.
    defines = [f'-DILC_SOURCE_ID0=0x{sid[0:16]}ull', f'-DILC_SOURCE_ID1=0x{sid[16:32]}ull',
               f'-DILC_SCHEMA_ID0=0x{schema_sha[0:16]}ull', f'-DILC_SCHEMA_ID1=0x{schema_sha[16:32]}ull']
    out.mkdir(parents=True, exist_ok=True)
    dll = out / DLL_NAME
    # Relative inputs and cwd = native/coop keep machine paths out of the command and the image.
    arguments = [*CXXFLAGS, *sdl_include, *defines, *SOURCES, DEF_FILE, *LDFLAGS, '-o', '{out}/' + DLL_NAME,
                 *sdl_link]
    command = [str(compiler)] + [a.replace('{out}', str(out)) for a in arguments]
    subprocess.run(command, check=True, cwd=HERE, env=tool_environment(compiler))

    data = dll.read_bytes()
    allow = json.loads((HERE / 'pe-allowlist.json').read_text(encoding='utf-8'))
    result = audit_pe.audit(data, allow)
    golden = json.loads(GOLDEN.read_text(encoding='utf-8')) if GOLDEN.is_file() else {}
    manifest = {
        'module': DLL_NAME,
        'purpose': 'Co-op module: EFL identity exports, bridge ABI v1 (settings staging, status, events, device '
                   'inventory), the input service, the patch layer (MinHook) and the boot: FF12Hinit checks the host build, '
                   'the instance guard, Ivalice Together and the Co-op module switch, then an init thread starts the '
                   'input service and installs the hooks dry-armed (every detour runs stock; only the settings safe '
                   'point runs); the session core reads the world each beat and publishes epochs, gates and the seat '
                   'table',
        'toolchain': {**toolchain, 'msys2Environment': 'UCRT64',
                      'cRuntime': 'UCRT (api-ms-win-crt), mingw-w64 DllMainCRTStartup; libgcc and libstdc++ static',
                      'sdl2': {'version': sdl_manifest['sdlVersion'], 'library': build_sdl2.LIB_NAME,
                               'sha256': sdl_manifest['sha256'], 'tarballSha256': sdl_manifest['tarballSha256'],
                               'dynamicApi': 'off', 'linkage': 'static'},
                      'minhook': {'version': mh_manifest['minhookVersion'], 'tag': mh_manifest['tag'],
                                  'commit': mh_manifest['commit'], 'library': build_minhook.LIB_NAME,
                                  'sha256': mh_manifest['sha256'], 'tarballSha256': mh_manifest['tarballSha256'],
                                  'licence': 'BSD-2-Clause (+ HDE64 BSD)', 'linkage': 'static'}},
        'command': ['g++'] + arguments,
        'sourceId': sid,
        'sources': {rel: hashlib.sha256((HERE / rel).read_bytes()).hexdigest() for rel in files},
        'schema': {'path': SCHEMA.relative_to(HERE).as_posix(), 'sha256': schema_sha},
        'overlay': {**overlay_inputs, 'themes': 'legacy-bold (default), legacy-humanist, legacy-crisp: Ivalice Legacy\'s own fonts and art, baked SDF atlases'},
        'buildScripts': {name: hashlib.sha256((HERE / name).read_bytes()).hexdigest()
                         for name in ('build.py', 'audit_pe.py', 'pe-allowlist.json', SCHEMA_TOOL)},
        'dllSha256': hashlib.sha256(data).hexdigest(),
        'dllSize': len(data),
        'goldenMatch': golden.get('dllSha256') == hashlib.sha256(data).hexdigest(),
        'audit': {'ok': result['ok'], 'failures': result['failures'], 'exports': result['exports'],
                  'imports': result['imports'], 'tls': result['tls'],
                  'dllCharacteristics': result['dllCharacteristics']},
    }
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    (out / 'audit.txt').write_text(audit_pe.format_report(dll, result) + '\n', encoding='utf-8')
    if not result['ok']:
        raise RuntimeError('PE audit failed:\n  ' + '\n  '.join(result['failures']))
    return manifest


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--compiler', type=Path,
                        default=Path(os.environ.get('IVALICE_LEGACY_CXX', 'C:/msys64/ucrt64/bin/g++.exe')))
    parser.add_argument('--out', type=Path, default=HERE / 'build')
    parser.add_argument('--repro', action='store_true',
                        help='build twice in fresh temporary folders and compare the DLL bytes')
    parser.add_argument('--update-schema', action='store_true', help='rewrite schema/bridge-abi-v1.json')
    parser.add_argument('--update-golden', action='store_true', help='record this build in golden.json')
    parser.add_argument('--sdl2-tarball', type=Path, default=None,
                        help='the pinned SDL2-2.32.10.tar.gz, needed once to build the static SDL2 library')
    parser.add_argument('--minhook-tarball', type=Path, default=None,
                        help='the pinned minhook-1.3.4.tar.gz, needed once to build the static MinHook library')
    parser.add_argument('--test-dll', action='store_true', help='also build the host-test DLL (never shipped)')
    args = parser.parse_args(argv)
    compiler = args.compiler.resolve()
    if args.repro:
        hashes = []
        for _ in range(2):
            with tempfile.TemporaryDirectory(prefix='ilc-repro-') as temp:
                hashes.append(build(compiler, Path(temp), sdl2_tarball=args.sdl2_tarball,
                                    minhook_tarball=args.minhook_tarball)['dllSha256'])
        same = hashes[0] == hashes[1]
        print(json.dumps({'reproducible': same, 'dllSha256': hashes}, indent=2))
        return 0 if same else 1
    manifest = build(compiler, args.out.resolve(), update_schema=args.update_schema, sdl2_tarball=args.sdl2_tarball,
                     minhook_tarball=args.minhook_tarball)
    if args.test_dll:
        print(f'test DLL: {build_test_dll(compiler, args.out.resolve(), args.sdl2_tarball, args.minhook_tarball)}')
    if args.update_golden:
        golden = {'dllSha256': manifest['dllSha256'], 'dllSize': manifest['dllSize'],
                  'sourceId': manifest['sourceId'], 'schemaSha256': manifest['schema']['sha256'],
                  'packages': manifest['toolchain']['packages']}
        GOLDEN.write_text(json.dumps(golden, indent=2) + '\n', encoding='utf-8')
        manifest['goldenMatch'] = True
    print(json.dumps({k: manifest[k] for k in ('module', 'dllSha256', 'dllSize', 'sourceId', 'goldenMatch')},
                     indent=2))
    print('PE audit: PASS')
    return 0


if __name__ == '__main__':
    sys.exit(main())
