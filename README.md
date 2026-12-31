# Ivalice Legacy

![Game](https://img.shields.io/badge/FINAL%20FANTASY%20XII-The%20Zodiac%20Age%20(PC)-1f4e79)
![Version](https://img.shields.io/badge/version-0.1.114-2e7d32)
![Players](https://img.shields.io/badge/players-1--4%20co--op-6a1b9a)
![Status](https://img.shields.io/badge/status-early%20development-c77c02)

An overhaul mod for FINAL FANTASY XII THE ZODIAC AGE (PC), built around a party of four and up to four players, on
one machine or online. The pace is closer to FINAL FANTASY XI: slower fights, jobs that combine, gear that changes how a
character plays, and enemies reworked one by one.

It is early in development. Things change a lot between versions, and there is no public download yet, so for now
you build it yourself (see [Building from source](#building-from-source)). Updates are meant to keep your Legacy save
working; if one ever needs a new game, its notes will say so.

![Main menu with the party standing in the current area](docs/images/main-menu.png)

![Battle HUD: Target Info, battle log, party list and a seat's command window](docs/images/battle-hud.png)

## What it changes

The full list, system by system, is in the [feature guide](docs/FEATURES.md). Short version:

- **Jobs.** Twelve jobs replace the Zodiac Age boards: Knight, Lancer, Warrior, Samurai, Hunter, Gunner, Chemist,
  Green Mage, Time Mage, Mystic, White Mage and Black Mage. A second job fuses both boards into one hybrid board
  (Knight + White Mage is a Paladin), 66 hybrids in all. The legendary weapons sit behind their Espers on every board.
- **Job growth.** Each level grows a character's stats in the shape of the job held at that moment: a Knight gains
  more HP and Vitality, a Black Mage more MP and Magick, each hybrid its own mix. The total per level stays the
  base game's, so only the shape changes. Levels already earned keep their growth after Reset Jobs, so a character's
  past jobs keep counting.
- **Clan Proficiency.** Montblanc's 12 Clan ranks unlock each job's Proficiency line in three stages. A line stays
  with its job, so switching jobs costs nothing.
- **Class skills and chains.** Quickenings become the skill of each job, and each of the 66 pairs has one of its
  own. The battle holds still while the character acts, with no cinematic. When different characters follow each
  other with matching elements, the chain ends in a finisher that breaks, slows or drains the foe or heals the
  party. Attacks and spells both fill the gauge. In solo play your allies can complete a chain you start. Nineteen
  pieces of gear from Kings and bosses change what their wearer's class skill does. A switch in the Mod Menu brings the
  original Quickenings back.
- **Weapons.** Each weapon family plays differently. Axes wear Defense down over a fight, guns never miss and ignore
  Defense, greatswords splash half damage around the target, fists build up over consecutive Attacks, katanas combo
  more often. Weaknesses are fixed matchups (daggers glance off heavy armour, guns charge slowly) rather than
  penalties that grow with use. Defense can no longer reduce a hit to zero, on either side.
- **Armour.** 105 of the 140 armour pieces get one property picked for what enemies cast at that point in the story.
  Heavy, light and mystic armour each guard well against one kind of threat. No accessory hurts its wearer; Hermes
  Sandals start each fight with Haste.
- **Magick.** Attack spells are tuned individually to keep up with weapons, stronger casters pay more MP, and no
  spell refunds more than it costs. Expose and Shear take a real 30%.
- **Enemies.** All 911 main-game foes were gone through by hand: stats, weaknesses, immunities, statuses, skills, AI
  and loot, balanced against their own level. That is over 1,100 new AI behaviours across 610 scripts. Support foes
  rescue allies, packs punish a bunched-up party, wounded foes escalate. The 29 story bosses are crowned, scale to the
  party, change tactics mid-fight and drop their rarest steal with triple LP. Their HP was never cut to shorten
  fights. Bosses, hunts and Kings fight in phases, clear their own ailments once per phase, and build up resistance to
  control ailments, so the first Stop or Sleep always lands and each one after it lasts shorter. Silence on them wears
  off after about a minute. Hell Wyrm and Yiazmat have much less HP, for fights of about one and two hours. Ordinary
  foes from the middle of the game on get a fitting weakness or a half resistance, and some casters pause and
  telegraph a single move once they fall below half HP.
- **Breaking a big move.** Most foes stop for three seconds before their biggest move. Hit them in that pause with what
  they fear, an element or a Technick like Expose, and the move is gone and the foe is Broken for a while. A foe that
  fears no element loses it to Dispel. This covers over 1,300 moves, most bosses included.
- **Bosses that answer.** Nine bosses repeat a trick that the common foes of their region teach first. Some answer spells,
  some answer Technicks, and each answer has a way around it.
- **Espers.** Each Esper helps in its own way: one draws every foe to himself, one heals and clears ailments, one takes
  buffs off a foe. It fights on its own from the moment you call it and keeps its great attack for the end.
- **Kings.** Every rare game is the King of its zone, with its own signature move and last stand. It stays until you
  beat it once and rarely comes back after. Each one drops a spoil and a piece of gear, and the spoils unlock Bazaar
  recipes.
- **World.** Rabanastre sells a wider starting kit, shops restock as the story moves on, and weapons that used to be
  findable far too early now turn up later. Chests all along the story hold what the next fight fears, and Bazaar
  recipes lead to gear worth collecting loot for. Each Clan rank opens new tools at the Clan Provisioner, and
  Montblanc's gifts prepare you for the hunts of that rank.
- **Saves and gambits.** Legacy saves to its own `LEGCY_###` files, apart from your `FFXII_###` saves, with separate
  settings for several companion mods. It ships its own gambit list (all 255 reworded, 100 gil each, 15 pages), so
  Gambit Rework isn't needed. Gambits are stored by number, so check them after loading an older save.

### Co-op

Up to four players share one game. The host's save is the only save. Each seat controls one party member with its own
command window, target cursor and gambits, on a pad or on keyboard and mouse. Players can join and leave mid-game.
Guests walk around town with the party and get their own interaction prompt.

Setup happens in game, under Mod Config > Ivalice Legacy: online play, players, controls (rebindable, with clash checks)
and the battle HUD. Everything else sits under Dev. There's no external tool and no config file to edit. Pads keep working
when the window loses focus, and one key ends co-op immediately. The page warns you when another mod's options would break
co-op and can put them right. Solo play works as before.

Online play works over Steam or a local network and is still early. The host picks Host Game and a friend picks Join
Game, on the title screen or in the Mod Menu, and the host lets them in with a held button. Both write the same password
in `IvaliceLegacy-Password.txt` in the game folder. Friends see the host's foes, chests, doors, traps and story films,
and wait in the field during the other scenes. The host decides what each friend may do, a friend's own save is never
changed, and the game tells both when their mods don't match.

With co-op on, Legacy draws its own HUD (second screenshot): a command window per seat along the bottom, the party
list, Target Info and a colour-coded battle log. Damage dealt is amber, damage taken red, healing green, buffs blue,
ailments violet and loot gold. Revives, traps, level-ups and restored MP show too. Poison ticks and "out of range"
messages are left out. Chests open without pausing the fight and the reward goes to the log. Three themes are built in
and more can be dropped into a folder. With co-op off you get the game's normal HUD.

The main menu (first screenshot) shows the active party standing in the area you're in, with the reserve on the
right. You can swap members, open their screens and change the leader from there.

## Requirements

Legacy doesn't modify other mods' scripts or data. The only files of theirs it replaces are their settings files.

- FINAL FANTASY XII THE ZODIAC AGE, Steam version 1.0.4.0, game language set to English
- [FF12 External File Loader](https://www.nexusmods.com/finalfantasy12/mods/170) and
  [FF12 LUA Loader](https://www.nexusmods.com/finalfantasy12/mods/171) 2.0.1 with its dialog plugin
- [The Insurgent's Forge](https://www.nexusmods.com/finalfantasy12/mods/386) (Proficiency, weapon identities, damage,
  magicks, MP)
- [The Insurgent's Stat Lores](https://www.nexusmods.com/finalfantasy12/mods/299) (job stat trainings)
- [Dynamic Description](https://www.nexusmods.com/finalfantasy12/mods/466) and
  [The Insurgent's Descriptive Inventory](https://www.nexusmods.com/finalfantasy12/mods/319) (item and gear text)
- [Dynamic Bosses](https://www.nexusmods.com/finalfantasy12/mods/503) 1.0.2 and
  [Instanced Foes](https://www.nexusmods.com/finalfantasy12/mods/528) 1.0.1 (the enemy layer is built on top of these)

These are also required because Legacy ships its own copy of their settings, which keeps your normal game's settings
untouched:
[The Insurgent's Bountiful Bundle](https://www.nexusmods.com/finalfantasy12/mods/185),
[Global Gameplay Settings](https://www.nexusmods.com/finalfantasy12/mods/396),
[The Insurgent's Vision](https://www.nexusmods.com/finalfantasy12/mods/220),
[Orderkeeper](https://www.nexusmods.com/finalfantasy12/mods/527) and
[The Insurgent's Manifesto](https://www.nexusmods.com/finalfantasy12/mods/218).

Keep Vision's No Combat Log and Manifesto's No Auto Pause off; both break co-op. Keep Bountiful Bundle's Always Spawn
Rare Game off too, or beaten Kings come back every visit.

Recommended (it's what I test with):
[The Insurgent's Companions](https://www.nexusmods.com/finalfantasy12/mods/217),
[The Insurgent's Chain Benefits](https://www.nexusmods.com/finalfantasy12/mods/296),
[Hunter's Insight](https://www.nexusmods.com/finalfantasy12/mods/400),
[Second Accessory](https://www.nexusmods.com/finalfantasy12/mods/436) and
[Summons For All](https://www.nexusmods.com/finalfantasy12/mods/381).

Don't install alongside Legacy:
- [Gambit Rework](https://www.nexusmods.com/finalfantasy12/mods/471), which uses the same game files as Legacy's
  gambit list
- [Ivalice Together](https://www.nexusmods.com/finalfantasy12/mods/548); Legacy has its own co-op and stays switched
  off if it finds Together
- other content overhauls (Struggle for Freedom, The Planetary Age, Horizontal Progression Overhaul and so on), which
  replace the same data

## Installing

With Vortex, install the package as a mod in its own profile. Let Ivalice Legacy win every conflict with the mods it
builds on (Stat Lores, Dynamic Description, Descriptive Inventory, and the settings files of the mods listed above),
then deploy. Dynamic Bosses and Instanced Foes stay as shipped; the only Dynamic Bosses file Legacy wins is
`config/DynamicFoes/modMenu.json`, which limits Dynamic Bosses to ordinary foes.

To install by hand, copy the package's `mods` and `x64` folders into the game folder and merge.

To uninstall, disable the mod in Vortex or delete the files that came from the package. Normal saves are never
touched. Stats gained through job growth are part of your Legacy save and stay after an uninstall.

## Building from source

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
from this repository yet; a single build command is planned before the first public download.

The co-op module in `native/coop/` has its own pinned MSYS2 UCRT64 toolchain; see
[native/coop/README.md](native/coop/README.md).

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

## Credits

The file format work builds on the FFXII modding community: The Insurgent's Workshop and Toolkit (Xeavin), the FF12
External File Loader and Lua Loader (ffgriever), FehDead's dialog system and VBFTool (topher-au). Thanks to the
authors of every mod listed under Requirements. The co-op module statically links SDL2 and MinHook; their licences
are in `native/coop/THIRD_PARTY_NOTICES.txt`.

FINAL FANTASY XII is a trademark of Square Enix. This is an unofficial fan project and distributes no game files.
