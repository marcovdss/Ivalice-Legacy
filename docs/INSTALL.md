# Installing Ivalice Legacy

You need FINAL FANTASY XII THE ZODIAC AGE on Steam, version 1.0.4.0, with the game language set to English.

## 1. Get the mods

These have to be installed and enabled when you play:

- [FF12 External File Loader](https://www.nexusmods.com/finalfantasy12/mods/170)
- [FF12 LUA Loader](https://www.nexusmods.com/finalfantasy12/mods/171) 2.0.1 with its dialog plugin
- [The Insurgent's Forge](https://www.nexusmods.com/finalfantasy12/mods/386)
- [The Insurgent's Stat Lores](https://www.nexusmods.com/finalfantasy12/mods/299)
- [Dynamic Description](https://www.nexusmods.com/finalfantasy12/mods/466) 1.1.14 or 1.2.0
- [The Insurgent's Descriptive Inventory](https://www.nexusmods.com/finalfantasy12/mods/319)
- [Dynamic Bosses](https://www.nexusmods.com/finalfantasy12/mods/503) 1.0.2
- [Instanced Foes](https://www.nexusmods.com/finalfantasy12/mods/528) 1.0.1

These are only read by the setup program. Keep them disabled when you play:

- [Struggle for Freedom](https://www.nexusmods.com/finalfantasy12/mods/59) 1.9.2
- [Struggle for Freedom Proud Mode](https://www.nexusmods.com/finalfantasy12/mods/219) 1.0.3
- [The Planetary Age](https://www.nexusmods.com/finalfantasy12/mods/313) 1.1.1

The versions matter. The setup program tells you when one doesn't fit.

## 2. Build the mod

1. Download `IvaliceLegacy-<version>-setup.zip` from
   [Releases](https://github.com/marcovdss/Ivalice-Legacy/releases) and unpack it anywhere.
2. Start `IvaliceLegacySetup.exe`. The program isn't signed, so Windows may ask before it runs.
3. It looks for the game and the mods. Choose the folder yourself where it says something was not found. Mods that come
   as .7z have to be installed in Vortex or unpacked first.
4. Press Create. You get `IvaliceLegacy-<version>.zip`.

The program only reads the game and the mods. That zip is the one thing it makes.

## 3. Install it

**With Vortex:** make a new profile, drop the zip into Vortex and enable it with the mods from the first list. Let
Ivalice Legacy win every conflict, then deploy.

**By hand:** copy the `mods` and `x64` folders from the zip into the game folder and merge them. Do this after the other
mods are in place.

Start a new game. Legacy saves are named `LEGCY_###` and never mix with your `FFXII_###` saves.

## Optional mods

I play with these too. They use your own settings, so set them as below if you want the same game.

| Mod | Settings |
|---|---|
| [Bountiful Bundle](https://www.nexusmods.com/finalfantasy12/mods/185) | LP multiplier 1.25, party movement speed 1.5, No Anti Libra on. Always Spawn Rare Game must stay off, or beaten Kings come back every visit |
| [Vision](https://www.nexusmods.com/finalfantasy12/mods/220) | No Minimap, No Overhead HP Bars and No Overhead Status Effects on. No Combat Log must stay off, it breaks co-op |
| [Manifesto](https://www.nexusmods.com/finalfantasy12/mods/218) | Thirty Six Gambits And One Set on, No Chain Loot Pickup Punishment on, Custom Auto Sheathe Delay off. No Auto Pause must stay off, it breaks co-op |
| [Chain Benefits](https://www.nexusmods.com/finalfantasy12/mods/296) | Protect and Shell for the party instead of the leader |
| [Orderkeeper](https://www.nexusmods.com/finalfantasy12/mods/527) | Legacy brings its own settings for it |
| [Global Gameplay Settings](https://www.nexusmods.com/finalfantasy12/mods/396), [Companions](https://www.nexusmods.com/finalfantasy12/mods/217), [Hunter's Insight](https://www.nexusmods.com/finalfantasy12/mods/400), [Second Accessory](https://www.nexusmods.com/finalfantasy12/mods/436), [Summons For All](https://www.nexusmods.com/finalfantasy12/mods/381) | Your choice |

## Mods that don't work with it

- [Gambit Rework](https://www.nexusmods.com/finalfantasy12/mods/471) changes the same files as Legacy's gambit list.
- [Ivalice Together](https://www.nexusmods.com/finalfantasy12/mods/548). Legacy has its own co-op, which stays off when
  it finds Together.
- Other content overhauls, such as Struggle for Freedom, The Planetary Age or Horizontal Progression Overhaul.

## Updating and removing

To update, build the new version with its own setup download and replace the old mod in Vortex. Your Legacy save carries
on unless the release notes say otherwise.

To remove it, disable it in Vortex or delete the files that came from the zip. Your normal saves are never touched.
