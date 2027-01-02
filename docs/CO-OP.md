# Co-op

Up to four players share one game. The host's save is the only save. Each seat controls one party member with its own
command window, target cursor and gambits, on a pad or on keyboard and mouse. Players can join and leave mid-game.
Guests walk around town with the party and get their own interaction prompt.

Setup happens in game, under Mod Config > Ivalice Legacy: online play, players, controls (rebindable, with clash checks)
and the battle HUD. Everything else sits under Dev. There's no external tool and no config file to edit. Pads keep working
when the window loses focus, and one key ends co-op immediately. The page warns you when another mod's options would break
co-op and can put them right. Solo play works as before.

## Playing online

Online play is still early and has only been played by two people on a local network. Up to three friends join one host, over
Steam or a local network ("Play over" on the page).

- **Host Game and Join Game** are on the title screen, and in Mod Config > Ivalice Legacy > Online.
- **The password** is the text after `password =` in `IvaliceLegacy-Password.txt` in the game folder. Host and friends
  write the same text.
- **The host answers for each friend.** The question shows at the top of the screen while no menu is open: hold Right on
  the D-pad to let them in, or Left for no (Y and N on a keyboard). A friend who is let in this way plays a character.
  Under Online the host can also let them talk to people, trade, open doors and set up characters nobody is playing, or
  remove them again. Gear, licences and gambits of a character somebody else plays stay that player's own.
- **One story, one save.** Everyone plays in the host's game, with the host's party, foes, gear and bag. A friend cannot
  save there, and their own saves are never changed. Leaving brings them back to their own game.
- **Only one character.** As long as the party has one character, the host plays and a friend watches. They can turn the
  camera, and the battle log says "You play once somebody joins". Their command window comes as soon as somebody has joined.
- **Defeat.** When the whole party falls, a friend sees no Game Over. They stay there until the host goes on.
- **Different mods.** Once connected, both games compare the files that change how the game plays. When they differ, the
  battle log says so and `IvaliceLegacy-Mods.txt` in the game folder names each mod and where to get it. Nobody is
  refused and nothing is downloaded.
- **The host's rules.** Foe variation, EXP share, status resistance, job growth, class skills and ally answers follow the
  host while you are in their game. Your own choices come back when you leave.
- **The host's settings of other mods.** Bountiful Bundle, Manifesto and Companions read their settings when the game
  starts. If yours differ from the host's, "Use the host's settings" appears under Mod Config > Ivalice Legacy > Online.
  Press it twice, restart the game and join again. This takes over the settings that change how the game plays, such as
  the EXP and LP multipliers or the party in towns. They also count in your own game until you press "Back to your own
  settings" twice and restart once more. Both games need the mod itself.
- **The same area.** Friends see the host's chests and traps, and foes that hide or wait appear for them when they do for the host.
  A door, gate, bridge or switch stands for everybody as it does for the host, also for a friend who comes in later.
- **Speed.** Everyone plays at the same speed. Pressing the speed button (L1) asks the others, and the game speeds up when
  more than half of them press it too. One press by anyone brings back normal speed. Each PC has one vote.
- **Nobody waits for a menu.** While one player is in a menu or a shop, talks to somebody or saves at a crystal, the
  others walk and fight on. Only story scenes and area changes are for everyone at once.
- **Your character answers at once.** Walking, attacks and spells start on your own screen as you press. The host's game
  takes them over, and still decides hits, damage and costs.
- **Films.** When a film of the story plays for the host, friends see it too. The host decides whether it is skipped. In
  every other scene a friend waits in the field until the host is done.

## Screen and menus

![Battle HUD](images/battle-hud.png)

With co-op on, Legacy draws its own HUD: a command window per seat along the bottom, the party list,
Target Info and a colour-coded battle log. Damage dealt is amber, damage taken red, healing green, buffs blue,
ailments violet and loot gold. Revives, traps, level-ups and restored MP show too. Poison ticks and "out of range"
messages are left out. Chests open without pausing the fight and the reward goes to the log. Three themes are built in
and more can be dropped into a folder. With co-op off you get the game's normal HUD.

The main menu shows the active party standing in the area you're in, with the reserve on the right. You can swap members, open their screens and change the leader from there.

L3 doesn't open the see-through map over the field, in co-op or alone. The full map works as usual.

Themes are described in [THEMES-README.md](THEMES-README.md).
