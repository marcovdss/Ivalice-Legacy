"""Preflight the exact native build and early-init loader used for save isolation."""
from pathlib import Path
import hashlib

EXE_SHA256 = '73461d0896204b1c259c52f61aef4efbc95a2ffc388cadb36493d5d1d89721f8'
LOADERS = {'3ac6685307e52c432b732e5803667bc0c67b471b3081f7d8a80888177a430a9e': '2.0.1',
           '003f5e4bebf4c332d8b615bd609adc9420ee686790057216764765e2c249b573': '2.0.5'}
SCRIPT_PATH = 'x64/scripts/init/IvaliceLegacySaves.lua'


def validate_runtime(game):
    """Read only. A mismatched build cannot produce the isolation-enabled package."""
    game = Path(game)
    targets = {'executable': (game/'x64/FFXII_TZA.exe', (EXE_SHA256,)),
               'luaLoader': (game/'x64/modules/ff12-lua-loader.dll', LOADERS)}
    result = {}
    for name, (path, expected) in targets.items():
        actual = hashlib.sha256(path.read_bytes()).hexdigest()
        if actual not in expected:
            raise ValueError(f'Unsupported {name} for early save isolation: {path}')
        result[name+'Sha256'] = actual
    result.update(luaLoaderVersion=LOADERS[result['luaLoaderSha256']], earlyInitScript=SCRIPT_PATH,
                  savesModified=False)
    return result
