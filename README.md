# Ivalice Legacy

![Game](https://img.shields.io/badge/FINAL%20FANTASY%20XII-The%20Zodiac%20Age%20(PC)-1f4e79)
![Version](https://img.shields.io/badge/version-0.1.115-2e7d32)
![Players](https://img.shields.io/badge/players-1--4%20co--op-6a1b9a)
![Status](https://img.shields.io/badge/status-early%20development-c77c02)

**[Download](https://github.com/marcovdss/Ivalice-Legacy/releases)** | [Install](docs/INSTALL.md) | [Features](docs/FEATURES.md) | [Co-op](docs/CO-OP.md) | [Build](docs/BUILDING.md)

An overhaul mod for FINAL FANTASY XII THE ZODIAC AGE (PC), built around a party of four and up to four players, on
one machine or online. The pace is closer to FINAL FANTASY XI: slower fights, jobs that combine, gear that changes how a
character plays, and enemies reworked one by one.

![Title screen with Host Game and Join Game](docs/images/title-screen.png)

The title screen isn't in the download yet.

![Main menu with the party standing in the current area](docs/images/main-menu.png)

![Battle HUD: Target Info, battle log, party list and a seat's command window](docs/images/battle-hud.png)

## What it changes

- **Jobs.** Twelve new jobs with their own boards. A second job fuses both boards into one of 66 hybrids: Knight and
  White Mage make a Paladin.
- **Job growth.** Each level grows a character in the shape of the job held at that moment, and past jobs keep
  counting.
- **Clan Proficiency.** Montblanc's 12 Clan ranks unlock three passive stages for each job.
- **Class skills.** Quickenings become job skills that chain between characters, with no cinematic. A switch in the
  Mod Menu brings the originals back.
- **Weapons and armour.** Each weapon family plays its own way, and 105 pieces of armour guard against what enemies
  cast at that point in the story.
- **Magick.** Spells keep up with weapons for the whole game, and stronger casters pay more MP.
- **Enemies.** All 911 main-game foes were reworked by hand. Most stop for three seconds before their biggest move.
  Hit them with what they fear in that pause and the move is gone.
- **Bosses, hunts and Kings.** They fight in phases and change tactics. Every rare game is the King of its zone, with
  its own move and its own spoils.
- **Espers.** Each one helps in its own way and saves its great attack for the end.
- **World.** New shop stock, chests, Bazaar recipes and Clan rewards along the whole story.
- **Co-op.** Up to four players on one PC, over Steam or on a local network.

The [feature guide](docs/FEATURES.md) has every system in detail.

## Before you play

This is an early version. The first hours have been played, but most of the later game has only been checked outside it.
Expect rough balance and some bugs, and please [report them](https://github.com/marcovdss/Ivalice-Legacy/issues).

- Start a new game. Legacy keeps its saves apart from your normal ones.
- Online play has only been tried with two copies on one PC.
- The game language has to be English.

## Installing

You need the Steam version of the game (1.0.4.0) and these nine mods, installed and enabled when you play:

- [FF12 External File Loader](https://www.nexusmods.com/finalfantasy12/mods/170) 1.6.1
- [FF12 LUA Loader](https://www.nexusmods.com/finalfantasy12/mods/171?tab=files) 2.0.1, under Old files. Newer ones like 2.0.5 haven't been tested yet
- [The Insurgent's Forge](https://www.nexusmods.com/finalfantasy12/mods/386) 1.0.4
- [The Insurgent's Stat Lores](https://www.nexusmods.com/finalfantasy12/mods/299) 1.2.1
- [The Insurgent's Descriptive Inventory](https://www.nexusmods.com/finalfantasy12/mods/319) 1.2.2
- [Dynamic Description](https://www.nexusmods.com/finalfantasy12/mods/466) 1.1.14 or 1.2.0
- [The Insurgent's Manifesto](https://www.nexusmods.com/finalfantasy12/mods/218) 1.5.2, for the status icons in descriptions
- [Dynamic Bosses](https://www.nexusmods.com/finalfantasy12/mods/503) 1.0.2
- [Instanced Foes](https://www.nexusmods.com/finalfantasy12/mods/528) 1.0.1

With Vortex:

1. Install the nine mods above with Vortex: on each mod's page open Files and press the Vortex or Mod manager
   download button. Enable them.
2. Download `IvaliceLegacy-<version>-setup.zip`, unpack it and run `IvaliceLegacySetup.exe`. It builds the mod from
   your own game and your copy of Dynamic Description, and makes a zip.
3. Drop that zip into Vortex, on the Mods page. Install and enable it.
4. If Vortex reports conflicts, let Ivalice Legacy load after the other mods. Then press Deploy Mods.
5. Start a new game.

The download has no game files in it. The [install guide](docs/INSTALL.md) also covers installing by hand, optional mods
and mods that don't work with this one.

## Credits

The file format work builds on the FFXII modding community: The Insurgent's Workshop and Toolkit (Xeavin), the FF12
External File Loader and Lua Loader (ffgriever), FehDead's dialog system and VBFTool (topher-au). Thanks to the
authors of every mod in the [install guide](docs/INSTALL.md). The co-op module statically links SDL2 and MinHook; their licences
are in `native/coop/THIRD_PARTY_NOTICES.txt`.

FINAL FANTASY XII is a trademark of Square Enix. This is an unofficial fan project and distributes no game files.
