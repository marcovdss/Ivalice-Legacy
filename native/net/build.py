"""Build the network module ivalice-legacy-net.dll into native/net/build/ (or --out). No game files are touched.

The toolchain pin, the PE reader and the audit are native/coop's. The DLL must pass the audit against pe-allowlist.json,
and the Steam functions it names must be exactly the list there.

  python build.py                  build into native/net/build/
  python build.py --out DIR        build into DIR
  python build.py --repro          build twice in fresh temporary folders and require identical bytes
  python build.py --recorder DIR   build the development recorder into DIR, never into a package
  python build.py --update-golden  record the DLL hash in golden.json (the golden test compares against it)
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
COOP = HERE.parent / 'coop'


def load(name: str, path: Path):
    if name not in sys.modules:
        spec = importlib.util.spec_from_file_location(name, path)
        module = importlib.util.module_from_spec(spec)
        sys.modules[name] = module
        spec.loader.exec_module(module)
    return sys.modules[name]


pin = load('ivalice_coop_build', COOP / 'build.py')
audit_pe = load('audit_pe', COOP / 'audit_pe.py')

DLL_NAME = 'ivalice-legacy-net.dll'
GOLDEN = HERE / 'golden.json'
DEF_FILE = 'net.def'
SOURCES = ['src/crypto.cpp', 'src/channel.cpp', 'src/lanes.cpp', 'src/gate.cpp', 'src/link_udp.cpp', 'src/link_steam.cpp', 'src/net.cpp']
LIBS = ['-lws2_32', '-lbcrypt']
LDFLAGS = [flag for flag in pin.LDFLAGS if not flag.startswith('-Wl,-Map')]
# A test file with the flat exports of Steam's library. Never packaged.
STANDIN_NAME = 'steam_api64.dll'
STANDIN = ['testsupport/steam_standin.cpp', 'testsupport/steam_standin.def']
# Takes the module's place in a development game: records a host, plays it back as a friend. Never packaged.
RECORDER = ['testsupport/recorder.cpp', DEF_FILE]


def source_files() -> list[str]:
    files = {DEF_FILE, *SOURCES}
    for folder in ('include', 'src'):
        files.update(p.relative_to(HERE).as_posix() for p in (HERE / folder).rglob('*') if p.is_file())
    return sorted(files)


def compile_dll(compiler: Path, inputs: list[str], libs: list[str], target: Path) -> list[str]:
    target.parent.mkdir(parents=True, exist_ok=True)
    arguments = [*pin.CXXFLAGS, *inputs, *LDFLAGS]
    subprocess.run([str(compiler), *arguments, '-o', str(target), *libs], check=True, cwd=HERE, env=pin.tool_environment(compiler))
    return arguments + ['-o', '{out}/' + target.name, *libs]


def steam_names(data: bytes) -> list[str]:
    """Every string in the image that looks like a function of Steam's library."""
    found = {m.group(1).decode() for m in re.finditer(rb'(?<![!-~])(Steam[A-Za-z0-9_]{3,})\x00', data)}
    return sorted(found)


def audit(data: bytes) -> dict:
    allow = json.loads((HERE / 'pe-allowlist.json').read_text(encoding='utf-8'))
    result = audit_pe.audit(data, allow)
    names = steam_names(data)
    expected = sorted(allow['steamExports'] + allow['steamInterfaces'])
    if names != expected:
        result['failures'].append(f'Steam names differ: extra={sorted(set(names) - set(expected))} missing={sorted(set(expected) - set(names))}')
        result['ok'] = False
    return result


def build(compiler: Path, out: Path) -> dict:
    toolchain = pin.check_toolchain(compiler)
    dll = out / DLL_NAME
    command = compile_dll(compiler, [*SOURCES, DEF_FILE], LIBS, dll)
    data = dll.read_bytes()
    result = audit(data)
    digest = hashlib.sha256(data).hexdigest()
    golden = json.loads(GOLDEN.read_text(encoding='utf-8')) if GOLDEN.is_file() else {}
    manifest = {
        'module': DLL_NAME, 'toolchain': toolchain, 'command': ['g++', *command],
        'sources': {rel: hashlib.sha256((HERE / rel).read_bytes().replace(b'\r\n', b'\n')).hexdigest() for rel in source_files()},
        'dllSha256': digest, 'dllSize': len(data), 'goldenMatch': golden.get('dllSha256') == digest,
        'audit': {key: result[key] for key in ('ok', 'failures', 'exports', 'imports', 'tls', 'dllCharacteristics')},
    }
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    (out / 'audit.txt').write_text(audit_pe.format_report(dll, result) + '\n', encoding='utf-8')
    if not result['ok']:
        raise RuntimeError('PE audit failed:\n  ' + '\n  '.join(result['failures']))
    return manifest


def build_standin(compiler: Path, out: Path) -> Path:
    pin.check_toolchain(compiler)
    compile_dll(compiler, STANDIN, [], out / STANDIN_NAME)
    return out / STANDIN_NAME


def build_recorder(compiler: Path, out: Path) -> Path:
    pin.check_toolchain(compiler)
    compile_dll(compiler, RECORDER, [], out / DLL_NAME)
    return out / DLL_NAME


def build_bench(compiler: Path, out: Path) -> Path:
    pin.check_toolchain(compiler)
    target = out / 'poll_bench.exe'
    out.mkdir(parents=True, exist_ok=True)
    subprocess.run([str(compiler), *pin.CXXFLAGS, 'testsupport/poll_bench.cpp', '-static', '-o', str(target)], check=True, cwd=HERE,
                   env=pin.tool_environment(compiler))
    return target


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--compiler', type=Path, default=Path(os.environ.get('IVALICE_LEGACY_CXX', 'C:/msys64/ucrt64/bin/g++.exe')))
    parser.add_argument('--out', type=Path, default=HERE / 'build')
    parser.add_argument('--repro', action='store_true', help='build twice in fresh temporary folders and compare the DLL bytes')
    parser.add_argument('--update-golden', action='store_true', help='record this build in golden.json')
    parser.add_argument('--recorder', type=Path, help='build only the development recorder, into this folder')
    args = parser.parse_args(argv)
    compiler = args.compiler.resolve()
    if args.recorder:
        print(build_recorder(compiler, args.recorder.resolve()))
        return 0
    if args.repro:
        hashes = []
        for _ in range(2):
            with tempfile.TemporaryDirectory(prefix='iln-repro-') as temp:
                hashes.append(build(compiler, Path(temp))['dllSha256'])
        print(json.dumps({'reproducible': hashes[0] == hashes[1], 'dllSha256': hashes}, indent=2))
        return 0 if hashes[0] == hashes[1] else 1
    manifest = build(compiler, args.out.resolve())
    if args.update_golden:
        golden = {'dllSha256': manifest['dllSha256'], 'dllSize': manifest['dllSize'], 'packages': manifest['toolchain']['packages']}
        GOLDEN.write_text(json.dumps(golden, indent=2) + '\n', encoding='utf-8', newline='\n')
        manifest['goldenMatch'] = True
    print(json.dumps({k: manifest[k] for k in ('module', 'dllSha256', 'dllSize', 'goldenMatch')}, indent=2))
    print('PE audit: PASS')
    return 0


if __name__ == '__main__':
    sys.exit(main())
