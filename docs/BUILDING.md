# Building from source

No game files are in this repository. Packages are built from your own installed game. You need Python 3.10 or newer
and nothing else.

```
python -m ivalice_legacy build --game "<game folder>"              # shops, loot, Kings, magicks, saves
python -m ivalice_legacy build-base-jobs --game "<game folder>"    # jobs
python -m ivalice_legacy build-arsenal --game "<game folder>"      # weapons and armour
python -m ivalice_legacy build-proficiency --game "<game folder>"  # Clan Proficiency
```

Each command writes a zip and a hash manifest to `dist/`. It stops if your game files aren't the supported version or
if another mod already replaces the same data.

These build the systems as separate packages. The enemy rework and the co-op module can't be rebuilt into one release
from this repository yet. To play, use the [setup download](INSTALL.md).

The co-op module in `native/coop/` has its own pinned MSYS2 UCRT64 toolchain; see
[native/coop/README.md](../native/coop/README.md).

Tests: `python -m unittest discover -s tests`. Set `IVALICE_LEGACY_GAME` to your game folder for the full build
tests. The Lua tests need [Lupa](https://pypi.org/project/lupa/).

| Path | Contents |
|---|---|
| `patches/` | Patch definitions with hashes of the expected input and output |
| `ivalice_legacy/` | Archive reader, file formats, writers and build commands |
| `package/` | Lua runtime and config shipped in the game package |
| `package_base_jobs/`, `package_arsenal/` | Docs and changelogs for jobs and weapons |
| `prototypes/` | Proficiency, weapon identities, MP economy and damage formula (Lua) |
| `native/hybrid_boards/` | Hybrid board core and its build tools |
| `native/coop/` | Co-op module: input, session, menus, overlay HUD, themes (C++) |
| `tests/` | Tests for the writers, Lua modules, co-op module and full builds |
| `docs/` | Feature guide, HUD themes, screenshots |
