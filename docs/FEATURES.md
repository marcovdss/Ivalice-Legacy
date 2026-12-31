# Ivalice Legacy: feature guide

Everything Ivalice Legacy changes, system by system. The [README](../README.md) has the short version,
requirements and installation.

- [Jobs](#jobs)
- [Hybrid jobs](#hybrid-jobs)
- [Clan Proficiency](#clan-proficiency)
- [Class skills and chains](#class-skills-and-chains)
- [Summoned Espers](#summoned-espers)
- [Weapons](#weapons)
- [Armour and accessories](#armour-and-accessories)
- [Magicks, MP and Technicks](#magicks-mp-and-technicks)
- [Enemies](#enemies)
- [Kings of the zone](#kings-of-the-zone)
- [Shops, loot and the world](#shops-loot-and-the-world)
- [Interface and text](#interface-and-text)
- [Playing online](#playing-online)
- [Separate saves and settings](#separate-saves-and-settings)

---

## Jobs

Twelve standalone jobs replace the Zodiac Age roster. Each has a compact board of its own. The native job slots
keep their IDs, so saves continue and licenses you already own stay owned. There is no automatic respec.

| Job | Replaces | Proficiency line | Legendary families it masters |
|---|---|---|---|
| Knight | Knight | Bulwark | Sword |
| Lancer | Uhlan | Grounding | Spear |
| Warrior | Foebreaker | Cleave | Greatsword, Axe |
| Samurai | Bushi | Zanshin | Katana, Ninja sword |
| Hunter | Archer | Pursuit | Bow, Dagger |
| Gunner | Machinist | Suppression | Gun |
| Chemist | Shikari | Contagion | Crossbow, Measure |
| Green Mage | Red Battlemage | Mana Leech | Mace |
| Time Mage | Time Battlemage | Detonate | Hand-bomb, Hammer |
| Mystic | Monk | Ki Flow | Pole |
| White Mage | White Mage | Overflow | Rod |
| Black Mage | Black Mage | Resonance | Staff |

**Boards.** Each board is a compact region around Essentials. Gear sits above, accessories to the left, passive
augments to the right, and magicks and Technicks below, with the cheaper licenses nearest the centre. Espers and
Quickenings sit on the outer edge. An ordinary board costs 4,276 to 5,376 LP and has two Swiftness licenses, both
reachable before half that total. Connected opening kits cost 70 to 145 LP. Licenses never supply the weapon or
command itself.

**Shared basic tools.** Where another role needs a basic tool, its board has one. Knight and Warrior get Decoy and
Oil, Knight gets Cure and Blindna, and Gunner, Green Mage and Mystic get Libra. The schools and signature Technicks
stay with their own job.

**Licenses that changed boards.** Telekinesis moves from the Knight to the Warrior. Achilles moves from the
Mystic to the Gunner, who can load the shot of the element it opens. Protectga and Shellga (White Magick 12) move from
the Knight to the White Mage. The Lancer no longer carries White Magick 5 (Dispel and Stona), which stay with the White
Mage. A character who already learned one of these keeps it, and hybrid boards follow the base boards they fuse.

**Legendary islands.** Every board carries the same thirteen islands. Each Esper gates the zodiac weapon of its sign,
and Zodiark gates Masamune. An island opens only for a character who owns that Esper.
[Summons For All](https://www.nexusmods.com/finalfantasy12/mods/381) lets anyone license any Esper.

| Esper | Weapon | Esper | Weapon |
|---|---|---|---|
| Belias | Mesa | Shemhazai | Kanya |
| Mateus | Mina | Chaos | Vrsabha |
| Adrammelech | Kumbha | Zeromus | Dhanusha |
| Hashmal | Simha | Exodus | Tula |
| Cuchulainn | Vrscika | Ultima | Karkata |
| Famfrit | Makara | Zodiark | Masamune |
| Zalera | Mithuna | | |

**Job stat trainings.** The deep, repeated Battle and Magick Lores are gone. Every job keeps the shared basics (HP
Lore 1-10, Battle Lore 1-4, Magick Lore 1-4) and has two trainings of its own: I at 50 LP and II at 100 LP (the Warrior's Juggernaut Lore costs 130 and 220). Totals
stay close to the base game's, but each job grows the stats its weapons and role use. This needs
[The Insurgent's Stat Lores](https://www.nexusmods.com/finalfantasy12/mods/299).

| Job | Training | I | II |
|---|---|---|---|
| Knight | Bulwark Lore | Defense +3, shield evasion +5 | Defense +4, magick shield evasion +5 |
| Lancer | Dragoon Lore | Strength +3, Magick Resist +3 | Strength +4, Magick Resist +4 |
| Warrior | Juggernaut Lore | HP +435, Strength +2, Vitality +4 | HP +500, Strength +3, Vitality +6 |
| Samurai | Bushido Lore | Strength +2, MP +40 | Strength +2, Magick +1, MP +60 |
| Hunter | Fleetfoot Lore | Strength +2, Speed +2 | Strength +3, Speed +3 |
| Gunner | Deadeye Lore | Speed +2, Attack +1 | Speed +2, Attack +1 |
| Chemist | Field Medic Lore | Vitality +3, Magick Resist +3, Strength +2 | Vitality +4, Magick Resist +4, Strength +2 |
| Green Mage | Hexcraft Lore | Magick +5, MP +30 | Magick +7, MP +50 |
| Time Mage | Chronomancy Lore | Magick +2, Speed +2 | Magick +4, Speed +2 |
| Mystic | Mysticism Lore | Strength +2, Magick +2 | Strength +2, Magick +2 |
| White Mage | Devotion Lore | Magick +4, Magick Resist +3 | Magick +5, Magick Resist +4 |
| Black Mage | Sorcery Lore | Magick +6 | Magick +8 |

**Job growth.** Each level a character gains grows their stats in the shape of the job they hold at that moment: a
Knight gains more HP and Vitality, a Black Mage more MP and Magick. With two jobs, the level follows that hybrid's own
growth. Each character keeps their own base, so Basch stays sturdier than Penelo in any job. The total of every level
equals the base game's, so only the shape changes, never the overall power.

- What a level gave stays. After Reset Jobs with Montblanc, the levels already earned keep their growth, and new
  levels follow the new job. Levels gained with no job grow as in the base game.
- On a save from before this feature, the levels already gained stay as they were and growth by job starts from the
  next level.
- Each save keeps a small record of the job behind every level (`IvaliceLegacyGrowth.json` in the save's folder),
  used when the game rebuilds a character, such as Penelo rejoining the party. If the record is missing or belongs to
  another save, those levels count as base-game growth.
- Gained stats are written into the save. Turning the feature off or removing the mod changes only the levels gained
  afterwards.
- Guests, Espers and level 99 are untouched. Gear and job stat trainings add on top as before.
- Setting: Mod Menu, Dev, Rules, **Job growth** (On by default). It works with co-op off, as long as the co-op module
  starts with the game.


## Hybrid jobs

A character's second job (unlocked natively after Belias) turns the two license boards into **one board**, named for
the hybrid. Knight + White Mage is a **Paladin**, whichever job you picked first. All 66 pairs exist. Job IDs, license
meanings, prices, owned licenses and LP all stay native: only the board's layout and name change. If the mod is
removed, bought licenses stay bought and the two native tabs return.

On a fused board, the first job's gear goes on the left and the second job's on the right. Weapons sit in the centre,
then shields, then armour further out. Accessories form a block on the left, commands a block below and passives a
block on the right, with the cheapest licenses nearest Essentials. Every license stays reachable. Each hybrid has its
own Proficiency line instead of either parent's.

<details>
<summary>All 66 hybrids (names are provisional)</summary>

| Hybrid | Jobs | Line |
|---|---|---|
| Alchemist | Chemist + Green Mage | Transmute |
| Arithmetician | Time Mage + Black Mage | Entropy |
| Artillerist | Gunner + Black Mage | Barrage |
| Assassin | Samurai + Green Mage | Ansatsu |
| Astrologer | Time Mage + Mystic | Starfall |
| Bard | Hunter + White Mage | Ballad |
| Battlemage | Warrior + Black Mage | Alternation |
| Beastslayer | Lancer + Hunter | Big Game |
| Berserker | Warrior + Samurai | Frenzy |
| Bishop | Chemist + White Mage | Sacrament |
| Magebreaker | Lancer + Green Mage | Unmake |
| Cannoneer | Lancer + Gunner | Siege |
| Chaplain | Gunner + White Mage | Last Rites |
| Chrono Knight | Knight + Time Mage | Tempo Guard |
| Chrono Lancer | Lancer + Time Mage | Window |
| Cleric | Time Mage + White Mage | Dawnwind |
| Corsair | Warrior + Gunner | Point Blank |
| Crusader | Warrior + White Mage | Chakra |
| Dark Knight | Knight + Mystic | Abyss |
| Defender | Knight + Warrior | Last Stand |
| Despoiler | Lancer + Chemist | Corrode |
| Divine Knight | Samurai + Mystic | Mind Blade |
| Dragonkin | Lancer + Black Mage | Fracture |
| Dragoon | Lancer + Samurai | Highwind |
| Engineer | Gunner + Chemist | Field Kit |
| Fell Knight | Warrior + Mystic | Blood Price |
| Geomancer | Hunter + Mystic | Earthsense |
| Gladiator | Warrior + Chemist | Arena |
| Detonator | Chemist + Black Mage | Ignite |
| Gunbreaker | Knight + Gunner | Overwatch |
| Gunslinger | Samurai + Gunner | Quickdraw |
| Heaven Knight | Lancer + White Mage | Crusade |
| Hell Knight | Lancer + Mystic | Hellfire |
| Ki Gunner | Gunner + Mystic | Hex Round |
| Lanista | Warrior + Green Mage | Leech |
| Monk | Green Mage + Mystic | Umbra |
| Ninja | Samurai + Hunter | Kage |
| Oracle | Green Mage + Time Mage | Prophecy |
| Paladin | Knight + White Mage | Vow |
| Quartermaster | Knight + Chemist | Provision |
| Ranger | Hunter + Time Mage | Long Hunt |
| Ravager | Lancer + Warrior | Havoc |
| Red Mage | White Mage + Black Mage | Doublecast |
| Riskbreaker | Knight + Hunter | Watch |
| Ronin | Samurai + Chemist | Wanderer |
| Rune Knight | Knight + Black Mage | Runeguard |
| Seer | Green Mage + White Mage | Foresight |
| Shaman | Chemist + Mystic | Spirit Medicine |
| Sharpshooter | Gunner + Time Mage | Timing |
| Sniper | Hunter + Gunner | Scope |
| Sohei | Samurai + White Mage | Kaji |
| Spellblade | Samurai + Black Mage | Imbue |
| Spellbow | Hunter + Black Mage | Seeker |
| Spellfist | Mystic + Black Mage | Omniscience |
| Stalker | Hunter + Green Mage | Quarry |
| Swiftblade | Samurai + Time Mage | Ma |
| Sword Saint | Knight + Samurai | Iai |
| Tempest | Warrior + Time Mage | Stormfront |
| Templar | Knight + Lancer | Phalanx |
| Tinker | Chemist + Time Mage | Clockwork |
| Trapper | Hunter + Chemist | Snaretrap |
| Trickster | Gunner + Green Mage | Dirty Trick |
| Viking | Warrior + Hunter | Raid |
| Warden | Knight + Green Mage | Snare |
| Warlock | Green Mage + Black Mage | Malediction |
| White Monk | Mystic + White Mage | Ki Healing |

</details>

**Hybrid names.** Sixteen hybrids were renamed so that each name fits its two jobs: Uhlan is now Chrono Lancer,
Monk (Warrior + White Mage) Crusader, Netherseer (Green Mage + Mystic) Monk, Skyseer Cleric, Arc Knight Chrono Knight,
Fusilier Gunbreaker, Flintlock Corsair, Sentinel Riskbreaker, Reaver Lanista, Kensei Swiftblade, Arcanist
Arithmetician, Hexgunner Ki Gunner, Sage Spellfist, Elementalist Dragonkin, Arcane Archer Spellbow and Saboteur
Despoiler. Boards, licenses and Proficiency lines are unchanged, so nothing needs to be respecced.

**Two more hybrid renames.** Grenadier (Chemist + Black Mage) is now **Detonator** and Breaker (Lancer + Green
Mage) is now **Magebreaker**. Boards, licenses and line names are unchanged.

Fused boards are tied to the supported game executable (Steam 1.0.4.0). If a game update changes the executable, the
boards switch themselves off and the game shows the two native tabs until Legacy is updated. The log records the reason.


## Clan Proficiency

Each job and each hybrid has a Clan line. **Montblanc** awards it, and it applies to whatever weapon the character
holds.

- **12 Clan ranks = 3 stages x 4 levels.** Ranks 1-4 raise stage I, 5-8 stage II and 9-12 stage III, so every new
  rank is a reward.
- **It follows the job.** A character uses the line of the job they have now, at the levels the Clan has earned.
  Changing jobs never loses progress.
- **Montblanc speaks.** Ask him in the Clan hall: "About Proficiency." in his menu opens a talk in the game's own
  dialogue windows with five choices. "Have I earned anything new?" hands over a rank he hasn't rewarded yet, with its
  Writ or stamp; "Where do I stand?" names your rank, your stages and what the next rank needs; "Tell me about the
  Writs." and "What is Proficiency?" explain; "That's all." ends the talk. Saves that were already ranked catch up
  once. Leaving the hall hands nothing out: with a rank waiting, he reminds you once per visit. Until a Legacy save is
  loaded (a new game too, until you save it and load it), he asks you to save your journey and load it, and hands
  nothing out.
- **The Writs are key items.** He hands over an Apprentice's, Journeyman's and Master's Writ at ranks 1, 5 and 9, and
  stamps it at every other rank. A stage only works while its Writ is in Key Items.
- **Clan Primer tips.** "Clan Proficiency" joins the Traveler's Tips once the Apprentice's Writ is in Key Items. With it
  come tips on second jobs, the 66 pairs, Class Skills and chains, breaking a big move and foe states.
- **Shown on the gear.** In the Equipment menu, weapons show stage I, body armour stage II and helmets stage III,
  with that stage's current level and effect for the selected character. Locked stages point to Montblanc.
- **Fair statuses.** Statuses that Proficiency adds respect the same immunities as the game's own, and a shorter grant
  never cuts a longer one short. A spell that hits several foes gives its self, ally and party rewards once per cast.
- **Legendary mastery.** At rank 12, a character whose job owns a legendary weapon's family deals +25% with it. A
  hybrid counts as a master if either parent job owns the family. Everyone else wields it at base power.

| Job | Line | Stage I in short |
|---|---|---|
| Knight | Bulwark | A parry or block draws the attacker to the Knight |
| Lancer | Grounding | Hits strip Float and Haste, then Faith, Regen and Bravery |
| Warrior | Cleave | A kill grants Bravery |
| Samurai | Zanshin | A combo or a hit on a foe about to act grants Haste, and a critical hit too from level 2, but only if the Samurai is not already Hasted |
| Hunter | Pursuit | More damage to targets hindered by an ailment or Broken |
| Gunner | Suppression | Hits push back the target's next action, more for a slow weapon: hits push the charge back 10% x weapon charge time / 24, at most double, so the gun carries it best |
| Chemist | Contagion | A status your attack lands has a 35% chance to spread to another foe, and a measure buff it lands spreads to a second ally at the same chance |
| Green Mage | Mana Leech | Hits leech the foe's MP into the wielder; once the foe has no MP left, the same share heals the wielder's HP instead (see Leech, below) |
| Time Mage | Detonate | Hits on a Slowed or Disabled foe have a 15% chance to Stop it for half as long. An Immobilized foe counts from level 2 and a Confused foe from level 3 (Chaos Bombs set it up), and the chance is 25% at level 4. When Stop cannot land, because the foe is immune, has just shaken a Stop off or has Status Immunity, the same roll Staggers a charging foe instead: its charge is pushed back by what is left of its push-back budget. Stage II Slows other foes on a Stop or a Stagger. Stage III pays on party weapon hits, not spells: Haste and 15% more damage on a Stopped foe, and on a foe Detonate Staggered until that foe acts. Only a real Stop is extended |
| Mystic | Ki Flow | Counterattacks heal the Mystic; a complete fists Cadence streak counts as one counter |
| White Mage | Overflow | Healing past full HP becomes Regen |
| Black Mage | Resonance | Casting the same element twice makes the next action charge faster; another member's hit or spell of that element on the same foe in the last 5 seconds counts as the first cast, and so does a Broken foe, whatever the element |

Two rules for the later stages: Zanshin's first Haste window can only be opened while the Samurai is not
already Hasted, so a kill while Hasted (stage III) is the way to extend it; and Zanshin stage II removes the dodge
first (level 1: cannot be dodged) and the parry and block second (level 2: dodged, parried or blocked), so a ninja sword, which already cannot be parried or blocked,
is unevadable from level 1.

Stages II and III add new facets of the same idea. A hybrid's line mixes both jobs: its Stage I takes its trigger from
one parent and its payoff from the other, and a parent's MP or HP sustain carries over (a Green Mage who adds White
Mage keeps draining MP with every hit). Every one of the 144 base levels and all 66 hybrid lines have an
effect, built from statuses, HP and MP changes, damage scaling and charge pushback. Pushback has a budget: one foe
can be pushed back at most 25% of a turn between its own actions, or 12.5% for bosses, marks and rare game.

**Hybrid lines.** All 66 hybrid lines were rebuilt on one rule: a stage takes its trigger from one parent and
its payoff from the other, and no two stages share a trigger and a first effect. The rules the lines now keep:

- No Proficiency stage grants Libra. Pursuit stage II now stretches restarted ailment timers by 10%, and Contagion stage
  III strips Regen from the foes its spread reaches.
- Protect belongs to Knight, White Mage and Mystic parents, in one stage per line, for you or one ally. Only a line with
  a Knight parent gives the party Protect. Contagion II cures one ailment on each healed ally, and Cleave II-2 to II-4
  now Break the foe your hit lands on (the shared Broken state; Reckless is gone, see below).
- A line has at most one Shell stage. A line has at most one party-wide effect, at stage III.
- No Bravery from a stage that only spells or gun shots benefit, and no Faith for yourself on a job that does not cast.
- A Haste you give yourself from a frequent trigger applies only when you are not already Hasted.
- Stages on a hit you take say "physical hit": foes' spells and status never set them off. A parry or block that
  answers with a counter also counts as a parry or block, so Counter gear does not remove guard stages.
- "Big game" is a boss, a mark or a rare foe. "About to act" is a foe at 75% or more of its charge, or one that stands still
  before a big move (see Breaking a big move); the hook log counts how often it fires so play can tune it.
- A full Cadence streak counts as a counter for every line with a counter stage. A counter parries at 30% on any weapon
  but fists whose own evade is lower (a roll under 30 turns the blow aside; it is not guaranteed).

**Shared states.** The pillars (weapon identities, Proficiency, hybrids, armour and accessories)
talk to each other through a few states the party sets up on a foe: one pillar writes the state and another reads it,
so a fight is a team effort. Every payoff fires by itself, so gambit allies run it too. No state adds a status or a
new item.

- **Broken.** A foe is Broken for 10 seconds after a party member cuts its Defense or Magick Resist: any axe Sunder
  hit (a fresh dent, or a hit on a foe already at the Sunder floor, which renews Broken without a deeper dent), the
  party's Expose or Shear, a spear hit by a Brave wielder, or a damage spell from a staff caster who has Faith. A foe
  whose big move was broken is Broken too (see Breaking a big move). Lancer Grounding II (rank 5 and up) strips
  Protect or Shell from a Broken foe exactly as it does from an ailing one. Broken also counts wherever a line asks
  for "a foe with an ailment": Hunter Pursuit I and its Haste on a kill, every hybrid stage that reads "a foe with an
  ailment" (its text says "a foe ailing or Broken"; it counts as one ailment, so "2+ ailments" still needs real ones)
  and Hyper Wrist. It is not a status: Contagion's spread and Pursuit II's timer restarts ignore it, and so does the
  "Foe: any ailment" gambit, which reads only the game's own statuses. It lives in the script only, is forgotten on
  load, new game and map change, and belongs to one foe (a later foe at the same memory address does not inherit it).
- **Staggered.** A foe whose charge push-back budget for its current turn is used up (25%, or 12.5% for bosses, marks
  and rare game; the budget itself did not change) is Staggered until it acts. Sunder dents twice as deep on a
  Staggered foe (the floor stays at half), Hyper Wrist fires on a foe an ally Staggered, and three hybrid stages read it
  and no longer push on their own: Chaplain Last Rites II (heals the most hurt ally and adds damage), Artillerist
  Barrage II (returns MP) and Ki Gunner Hex Round III (a counter on a Staggered foe). Engineer Field Kit I does not read it
  (see "Field Kit pays on any ailment" below). A Time Mage's Detonate writes it too: on a foe Stop cannot land on, a
  proc Staggers the foe, and the party's stage III payoff holds until that foe acts.
  Any turn a foe takes ends it, whatever the foe did: an attack that hit, missed or was evaded, a status or buff spell,
  a damage spell or a heal. The record belongs to one foe (its maxHp and level), so a later foe at the same memory address does not
  inherit it. An area attack or a multi-hit is one action: every target and every hit of it hears the state the action
  started with (Hex Round III on each), and the record ends with the action.
- **Brave and Faithful.** While the wielder holds Bravery, spear hits Break the foe. Hybrid Frenzy I and Havoc II
  read "while Brave" instead of "below half HP", and Frenzy I-3 gives the most hurt ally Bravery, not the
  wielder. Faith is the caster's key: a staff damage spell cast with Faith Breaks the foe, and Spellblade Imbue II and
  Rune Knight Runeguard II fire on Faith or on their other trigger (an imbued blade; Lure from Knight lines), not both, and give
  their Faith grant to an ally.
- **Foes tire too.** The guard rule below applies to every foe a party member attacks with a melee, bow or crossbow
  roll: each attack it avoids in a row leaves its next evasion 25% lower, four in a row leave none, and a landed hit,
  ten seconds without being attacked, or an avoid against a Blinded attacker resets or skips it. Evasion is a delay,
  not a wall.
- **Unseen reads a held or tired foe.** A ninja sword's hits also ignore the dodge against a foe that is Slowed,
  Immobilized or Stopped, or has avoided two attacks in a row.
- **True aim interrupts.** A gun hit on a foe about to act (charge at 75% or more) pushes it back 10%, inside the
  shared budget.
- **Regen steadies the guard.** A party member holding Regen has a fresh guard five seconds after the last attack on
  them, not ten.
- **Party element rhythm.** Black Mage Resonance I also counts another member's hit or spell of the same element on
  that foe within the last 5 seconds, so an elemental archer or gunner opens the element and the Black Mage bursts it.
- **Magebreaker reads low MP.** Unmake III reads "a foe with a quarter of its MP or less", since a boss never
  runs out of MP, and Unmake I drains it from ailing or Broken foes. Mana Leech's Silence on a foe drained to 0 is unchanged.
- **Leech.** Every MP drain against a foe already known to have 0 MP heals the drainer's HP
  instead, at the same share, and the MP economy does not change. It covers the base Green Mage's Mana Leech and every
  hybrid `drain` (the damage share: Foresight I, Hellfire II, Dirty Trick II, Prophecy I, Leech I, Quarry I, Malediction I,
  Ansatsu I, Transmute I and the later levels that carry one) and `drainFoe` (a counter or a hit taken takes a share of
  YOUR max MP from the attacker: Umbra I, Snare II levels 3-4, Abyss I levels 3-4, Last Stand I levels 3-4). A weapon hit
  leeches at most 2% of your max HP, like the 2% MP cap; a spell has no cap, and a counter or a hit taken pays its share of
  your max HP. A foe counts as dry only with a real pool (max MP above 0) and 0 MP left; an unknown MP pays nothing, a combo follow-up pays nothing, and the Silence on a foe drained to
  0 needs MP to drain. The Clan Primer's Proficiency tip defines the word once.
- **Hellfire I pays on counters only.** Hell Knight's Hellfire I pays per counter swing, not per hit taken. How often
  that happens is up to the player: the pole's Counterflow, the Counter licence (Battle Harness, Magepower Shishak),
  Counter Boost and the flow stacks. A foe's multi-hit attack counts as one action: per-action rewards (HP, MP,
  statuses, the counter drain) pay on its first qualifying hit, and later hits only apply per-hit effects such as
  strips and pushes.
- **Hex Round II heals once per wind-up.** Ki Gunner's hits on a foe about to act (charge past
  75%) heal 5% of max HP (8% at level 4) on the first such Attack by that member in a foe's wind-up. Later Attacks in
  the same wind-up do not heal; the MP restore and ailment cure still come with every hit. The foe acting starts a new
  wind-up, so the heal is ready again when it charges past 75% once more. Pushing a foe back below 75% does not give a
  second heal in that wind-up. Each member and each foe keeps its own window, and a combo follow-up never uses it up.
- **Entropy builds its own chain.** Arithmetician Entropy I is "repeating an element" (Slows the foe, rank 1-4) and
  Entropy II "the same element twice on a Slowed foe" (the Stop chance, from rank 5), so the first stage sets up the
  second.
- **Field Kit pays on any ailment.** Engineer Field Kit I is "an ailment you land", with no Staggered gate:
  it heals the most hurt ally for 10% of the damage (15% at level 4), pushes the foe's charge back 10% from level 2 and
  cures an ally's ailment from level 3. The push also counts as Staggered progress for the partners that read it.

- **"Right after" means right after.** A counter swing doesn't erase the parry, block or dodge it answered, so
  Omniscience III ("a damage spell right after a counter") and Runeguard III ("your first damage spell after a parry
  or block") pay as written. The first stage that uses the reaction consumes it, and any other hit breaks the chain.
  These "after" memories expire after 10 seconds.

## Class skills and chains

A character's three Quickenings become the skill of each job they hold, and a hybrid has a third that belongs to the pair.
They sit in the Mist menu under Class Skills, and each has its own name, motion and effect. A job's skill costs one Mist
Charge and a pair's costs two. They cannot be dodged and have no cinematic. The rest of the battle holds still while the character acts, and so do the timers of statuses
and chains. The acting character cannot be walked until it is over.

A Class Skill licence is the former Quickening licence. The first opens the first job's skill, the second the second
job's and the third the pair's. Each one also adds a Mist Charge.

| Job | Skill | Element | Strike | What else it does |
|---|---|---|---|---|
| Knight | Holy Bulwark | Holy | 1.75 | Foes turn on the Knight for at least 20 seconds, and the Knight's guard is fresh again |
| Lancer | Levin Thrust | Lightning | 2 | Disables for half the usual time; an immune foe is Staggered |
| Warrior | Earthbreaker | Earth | 2 | Breaks the foe for 20 seconds |
| Samurai | Winter Moon | Ice | 2 | The foe cannot dodge, parry or block for 10 seconds |
| Hunter | Gale Fangs | Wind | 1.5 | 0.25 more for each ailment, Broken and Staggered on the foe, up to three |
| Gunner | Piercing Flare | Fire | 1.75 | Ignores Defense; 2.25 on a Staggered foe |
| Chemist | Contagion | Water | 1.5 | Spreads the foe's ailments to two foes within 10 metres, for half the time left |
| Green Mage | Soul Leech | Dark | 1.5 | Burns 20% of the foe's full MP; 10% on bosses, marks and rare game |
| Time Mage | Hastening Tide | Water | 1.5 | The party gains Haste for at least 20 seconds; 40 if the foe is Slowed, Stopped or Staggered |
| Mystic | Quaking Palm | Earth | 2 | Measured against Magick Resist; with a pole, the counter chance is at its highest for 10 seconds |
| White Mage | Saint's Mercy | Holy | 1 | Heals the party for 20% of their full HP |
| Black Mage | Cinderfall | Fire | 1.25 | Uses the strongest attack magick you know; foes within 10 metres that Fire can hurt take half |

Haste, Disable and the Knight's pull last longer with the user's Vitality, as they do from any other action.

Strike is a multiple of an ordinary hit with your weapon, or of the spell for the Black Mage. A foe that is immune to the
element or absorbs it takes the plain strike, and no chain starts. A foe that is immune to physical attacks stops every
skill but the Black Mage's and the pair skills measured in casts, and one that is immune to magick stops those.

**The skill of the pair.** Each of the 66 pairs has one that does what neither job can do alone. Statuses last half their
usual time, and a foe that none of them can hold is Staggered. "Nearby" is within 10 metres of the foe. "Breaks a big move"
works on any foe, whatever it fears, unless it has just lost one.

| Pair | Skill | Element | Strike and effect |
|---|---|---|---|
| Heaven Knight | Heaven's Lance | Holy | 2 attacks. Takes Protect and Shell from the foe and gives them to the whole party. |
| Chaplain | Last Sacrament | Holy | 1.5 attacks. One fallen ally stands up with half of its full HP. |
| Seer | Third Eye | Holy | 1.75 attacks. The party gains Bubble, and the foe's next big move can be broken again. |
| Paladin | Oath of Light | Holy | 2 attacks. Foes turn on you. The party recovers some HP and gains Protect. |
| White Monk | Palm of Mercy | Holy | 2 attacks. Every ailment leaves the whole party. |
| Cleric | Daybreak | Holy | 1.5 attacks. The party gains Regen, and one fallen ally stands up with a quarter of its HP. |
| Crusader | Zeal | Holy | 2 attacks. Costs a fifth of your full HP. Each other member recovers almost a third of theirs. |
| Bard | Battle Hymn | Wind | 1.75 attacks. The party gains Bravery and Faith. |
| Red Mage | Vermilion Verse | Fire | 2 casts of your best attack magick. Each member recovers a quarter of the damage. |
| Sohei | Moonlit Vow | Ice | 2 attacks. The party gains Shell. The foe cannot dodge, parry or block for 10 seconds. |
| Bishop | Benediction | Holy | 1.25 attacks. The party recovers a quarter of its HP and some of its MP. |
| Cannoneer | Broadside | Fire | 2 attacks. Foes nearby take just as much. |
| Magebreaker | Spellbreaker | Dark | 2 attacks. Breaks a big move before it lands, whatever the foe fears, and Silences the foe. |
| Templar | Temple Edict | Holy | 2 attacks. The foe loses all its buffs and cannot move. |
| Hell Knight | Hellgate | Dark | 3.25 attacks. Costs a fifth of your full HP, but never fells you. |
| Chrono Lancer | Stasis Lance | Lightning | 1.75 attacks. Stops the foe, or Staggers one that cannot be Stopped. |
| Ravager | Ruin | Earth | 2.25 attacks, or 3 if the foe is Broken. Leaves it Broken for 20 seconds. |
| Beastslayer | Killing Thrust | Wind | 1.75 attacks. Twice as strong on a foe below a third of its HP. |
| Dragonkin | Dragonbreath | Fire | 1.5 casts of your best attack magick. Foes nearby take most of it. All of them are Oiled. |
| Dragoon | Skyfall | Wind | 3 attacks that ignore Defense. |
| Despoiler | Strip the Dead | Water | 1.75 attacks. The foe loses all its buffs, and each one gives you MP. |
| Trickster | Smoke and Mirrors | Dark | 1.75 attacks. Blinds and Confuses the foe. |
| Gunbreaker | Burst Edge | Fire | 2 attacks. Breaks a big move before it lands, whatever the foe fears. The party gains Protect. |
| Ki Gunner | Spirit Round | Lightning | 2 attacks, or 3 if the foe is Staggered. Burns a fifth of its MP, less for bosses. |
| Sharpshooter | Bullet Time | Lightning | 1.75 attacks. Slows the foe. The next action of each member charges almost a third faster. |
| Corsair | Boarding Volley | Water | 1.75 attacks. Foes nearby take most of it. All of them are left Broken. |
| Sniper | Dead Aim | Wind | 2.25 attacks that ignore Defense, or 3.25 if the foe cannot move or act. |
| Artillerist | Bombardment | Fire | 1.25 casts of your best attack magick to the foe and all foes nearby. All of them are Staggered. |
| Gunslinger | Quickdraw | Lightning | 2.25 attacks. Your next action needs no time to charge. |
| Engineer | Flash Charge | Lightning | 1.75 attacks. Disables the foe and all foes nearby. |
| Warden | Iron Decree | Earth | 1.75 attacks. Slows the foe. The party gains Protect and Shell. |
| Monk | Pressure Point | Earth | 2 attacks. Disables the foe. It cannot dodge, parry or block for 10 seconds. |
| Oracle | Portent | Dark | 2 attacks. Every ailment on the foe starts its time again. |
| Lanista | Roar of the Crowd | Earth | 1.75 attacks. The foe goes Berserk. The party gains Bravery. |
| Stalker | Creeping Venom | Wind | 1.5 attacks, and a quarter more for each ailment, up to four. Then Poisons and Blinds. |
| Warlock | Malediction | Dark | 1.25 casts of your best attack magick. Every ailment spreads to all foes nearby. |
| Assassin | Death's Whisper | Dark | 2.25 attacks. Fells a foe below a quarter of its HP, but not a boss, mark or rare game. |
| Alchemist | Transmutation | Water | 1.5 attacks. Every ailment leaves the party, and each one restores a tenth of full HP. |
| Dark Knight | Sanguine Sword | Dark | 2.5 attacks. You recover a third of the damage as HP. |
| Chrono Knight | Timeguard | Ice | 1.75 attacks. The party gains Haste and Protect. |
| Defender | Unbroken Wall | Earth | 1.75 attacks, and up to 3.25 the less HP you have. Foes turn on you, and your guard is fresh. |
| Riskbreaker | Long Odds | Fire | 2 attacks, and half an attack more for each skill in the chain so far. Breaks a big move. |
| Rune Knight | Runic Edge | Lightning | 2 attacks. Moves a fifth of the foe's MP to you, less from bosses. The party gains Shell. |
| Sword Saint | Saint's Edge | Holy | 2.5 attacks that ignore Defense. Leaves the foe Broken. |
| Quartermaster | Supply Line | Water | 1.25 attacks. The party recovers some HP and MP, and each member loses one ailment. |
| Astrologer | Falling Star | Earth | 1.25 casts of your best attack magick. Foes nearby take most of it. All of them are Slowed. |
| Fell Knight | Duskfall | Dark | 2 attacks. Moves some of the foe's MP to you and leaves the foe Broken. |
| Geomancer | Land's Wrath | Earth | 1.75 attacks. Foes nearby take half as much. All of them are Immobilized. |
| Spellfist | Burning Fist | Fire | 2.25 attacks, against Magick Resist. Foes nearby take half as much. |
| Divine Knight | Heavenly Wheel | Holy | 2.25 attacks. For 10 seconds the foe cannot evade, and with a pole you counter most often. |
| Shaman | Spirit Smoke | Wind | 1.75 attacks. Every ailment leaves the party and settles on the foe if it can. |
| Tempest | Eye of the Storm | Wind | 1.75 attacks. Foes nearby take half as much. All of them are Slowed, and you gain Haste. |
| Ranger | Pinning Shot | Wind | 2 attacks. Immobilizes the foe. The next action of each member charges a quarter faster. |
| Arithmetician | Prime Proof | Dark | 1.25 casts of your best attack magick. Foes nearby take it too if 3, 4 or 5 divides their level. |
| Swiftblade | Flash Step | Lightning | 2.25 attacks. You gain Haste, and your next action needs no time to charge. |
| Tinker | Clockwork | Ice | 1.5 attacks. Every buff on the party starts its time again. |
| Viking | Stormcaller | Lightning | 1.75 attacks, and a quarter more for each foe nearby, up to four. They take half as much. |
| Battlemage | Meteor Swing | Fire | 2 attacks. Foes nearby take most of it. Leaves the first one Broken. |
| Berserker | Red Haze | Fire | 3.5 attacks. You go Berserk. |
| Gladiator | Sand in the Eyes | Earth | 2 attacks. Blinds the foe and leaves it Broken. You gain Bravery. |
| Spellbow | Comet Arrow | Ice | 2.25 casts of your best attack magick that ignore Magick Resist. |
| Ninja | Shadow Bind | Dark | 2.25 attacks. Immobilizes the foe. It cannot dodge, parry or block for 10 seconds. |
| Trapper | Snare Field | Earth | 1.75 attacks. The foe and all foes nearby are Immobilized and Oiled. |
| Spellblade | Elemental Edge | Ice | 1.25 attacks and 1 cast of your best attack magick in a single blow. |
| Detonator | Chain Reaction | Fire | 1.5 attacks, and half an attack more for up to four ailments, which burn away. Foes nearby take half. |
| Ronin | Last Cup | Water | 2.25 attacks, and three quarters more for each fallen ally. |

**Chains.** A skill leaves its element on the foe for 8 seconds of battle. When another character follows with a partner
element, the chain makes a finisher. One character cannot chain alone, except with the Masamune.

| Step | Elements | Finisher | Effect |
|---|---|---|---|
| 2 | Fire and Holy | Inferno | Removes one buff from the foe |
| 2 | Wind and Lightning | Windburst | Staggers the foe |
| 2 | Earth and Dark | Cataclysm | Breaks the foe for 10 seconds |
| 2 | Ice and Water | Torrent | Slows the foe for half the usual time |
| 3 | Inferno with Wind or Lightning, or Windburst with Fire or Holy | Luminescence | Heals the party for 10% of their full HP |
| 3 | Cataclysm with Ice or Water, or Torrent with Earth or Dark | Black Hole | Burns 10% of the foe's full MP; 5% on bosses, marks and rare game |
| 4 | Any fourth character after a step 3 finisher | Ark Blast | The largest bonus |

A finisher adds 50%, 75% or 100% of the chain's average strike by step, and never more than 5% of the full HP of a boss,
mark or rare game. A follow-up that does not match adds 15%. During the 8 seconds after a finisher, each character's
first attack spell of one of its elements deals 25% more damage. A skill that does not match ends this early. After a
chain with a finisher, the foe needs 30 seconds of battle before the next one.

**Gauge.** Mist Charges are shared with Espers, as before. Restoring MP fills the gauge as in the original game. Every
Attack and spell that lands now fills it as well, and slow weapons and long casts fill more at a time.

**Gear that changes class skills.** Nineteen pieces, each the first-kill gift of a King or a boss, add something to most
class skills of their wearer. The item's own text says what. Some are also sold later in the story.

| Piece | Won from | What it adds |
|---|---|---|
| Blood Sword | Phyllo | Finishes a chain as if the skill were Dark |
| Icebrand | A boss | The same, as Ice |
| Cloud Staff | A boss | The same, as Lightning |
| Burning Bow | Apsara | The same, as Fire |
| Zephyr Pole | Grey Molter | The same, as Wind |
| Jade Gown | Wood Toad | The same, as Water |
| Holy Lance | Anubys | The same, as Holy |
| Gaia Gear | Myath | The same, as Earth |
| Rancor Bracelet | Anchag | Staggers the foe |
| Staff of the Magi | Ishteen | The skill's statuses last their full time |
| Genji Shield | Biding Mantis | The chain waits 12 seconds for the next skill instead of 8 |
| Demon Shield | Arioch | Removes the foe's buffs |
| Lordly Robes | Helvinek | The party recovers a tenth of its full HP |
| Brave Suit | Vagrant Soul | Up to one attack more, the lower the wearer's HP |
| Great Trango | Crystal Knight | A chain the wearer finishes gives one Mist Charge back |
| Masamune | Evil Spirit | The wearer's own skills can follow each other in one chain, up to four steps |
| Fomalhaut | Bombshell | Foes within 10 metres of the target take half a hit more, up to a full one |
| Grand Armor | Tower | The party gains Protect for half its usual time |
| Whale Whisker | Vishno | Breaks a big move, whatever the foe fears |

A skill keeps its own element for damage and for the partner that follows. The added one only counts when it closes a chain.

**In solo play** an ally with a Mist Charge can complete a chain that you started. It waits a moment, longer when another
player could go first, and never starts a chain. The switches "Class skills" and "Allies answer chains" are under Mod Config
> Ivalice Legacy > Dev > Rules. Class skills need the co-op module to start with the game, but not co-op itself.



## Summoned Espers

Each Esper now helps in its own way. It still uses its element on every foe that does not absorb it, so the right
Esper also breaks big moves. Do not call one whose element the foe is immune to: it strikes for nothing until you
order it. An Esper that can heal now does so in a fight, at half HP; before, it only healed between fights. Its great
attack comes in its last 20 seconds, when it falls below 30% HP, or when you order it. After it the Esper leaves, as in
the original game. Stats, Mist cost and the time an Esper stays are the original ones. Anyone may license any Esper, and
none gives its owner a lasting bonus. The help line of each summon says what that Esper does.

| Esper | Mist | Call it when | What it does by itself |
|---|---|---|---|
| Belias | 1 | your own weapon should hit harder | Gives you both Bravery, then burns the foe |
| Mateus | 1 | a foe acts too fast | Slows the foes, then strikes with ice |
| Adrammelech | 1 | your own spells should hit harder | Gives you Faith, then strikes with lightning |
| Zalera | 1 | ordinary foes outnumber you | Kills them one by one, and only attacks marks and bosses |
| Hashmal | 2 | heavy blows are the danger | Gives you both Protect, then strikes with earth |
| Cúchulainn | 2 | someone else must take the blows | Draws every foe to himself and drains them |
| Shemhazai | 2 | foes hurt you with spells | Gives you both Shell and silences the foes |
| Zeromus | 2 | you can let it bleed | Below 70% HP it strikes with gravity, harder the more HP it has lost |
| Exodus | 2 | a foe hides behind buffs or thick armour | Removes the buffs, then hits past all defense |
| Famfrit | 3 | you are worn down and need to last | Clears ailments, gives Regen and heals fully |
| Chaos | 3 | a crowd surrounds you, or foes fear wind | Hits a crowd with Aeroga and a single foe with a far stronger Whirlwind; spells bounce off him |
| Ultima | 3 | you face the undead or foes that fear holy | Gives you Protect and Shell, then strikes with holy |
| Zodiark | 3 | the fight must end fast | Hastes you, then strikes with dark; Final Eclipse takes 60,000 HP |

A saved game gets the new gambits when you load it, also from an earlier version of Legacy. An Esper whose gambits you
changed keeps yours.

## Weapons

**Damage formula.** Every hit keeps the game's attack minus defence, but never drops below a quarter of the attack.
Where attack minus defence is already larger, the hit is the game's own. Defense still matters in ordinary matchups;
it just can no longer erase a hit. A foe's hit on a party member keeps at least half of its attack, so armoured party
members feel real pressure. The floor reaches the hammer and hand-bomb formula too. **Glancing:** daggers and ninja
swords keep only an eighth of the attack against heavy armour, so they are the wrong answer to an armoured foe.

**A gentle attack curve.** The opening weapons keep their attack and every later weapon is lower than native. A
typical hit grows from about 47 at the start to about 830 by the last shops (native: about 1,375). Each weapon keeps
its place in its story stage. Rewards are set for where they're found. The 13 legendary weapons still lead their
families, and story and guest weapons are unchanged. A faster or more critical family hits a little softer, and a
slower one a little harder.

**Family identities.** Every weapon family has one style of play for any party member who wields it, and most pay a
price for it. It follows the weapon, while Proficiency follows the job. The Clan Primer's Traveler's Tips carries the
identities and their costs as four Weapon Families entries (Heavy, Light, Ranged, Magick). The entries also define
Broken and Staggered, say who loses the dodge to a ninja sword, and explain how foes (and allies) tire.
Broken counts as an ailment for job and hybrid triggers, not for gambits.

| Family | Identity |
|---|---|
| Sword | **Guard**: high evade on most swords (17-38, above the poles' 25-30 on average), so a sword parries often. It has no answer to armour or to a foe's evasion: among the lowest damage per second of the melee families |
| Greatsword | **Sweep**: Attack hits its target in full and every foe the half circle reaches for half of that hit (a landed hit never drops below 1); charge 40 and knockback 25, and most greatswords cannot hit flying foes (no flying icon; Nightmare II can). Against a lone armored foe a Sundered axe or a spear does more, so swapping for a boss is a real choice. Claymore and Ultima Blade are trimmed to 63 and 57 attack |
| Katana | **Chain**: the highest combo rate (30-45); a rolled combo runs 1 hit longer (the engine caps a combo at 11). Every combo hit meets the foe's full Defense, the evade sits below the sword's, and a katana leaves no hand for a shield |
| Ninja sword | **Unseen**: hits can't be parried or blocked (the dodge still applies, except against a Slowed, Immobilized or Stopped foe, or one that has avoided two attacks in a row); every blade carries Blind 10%, and five share that roll with a second status at 10% (Slow, Disable, Doom or Poison); **Glancing** against armour |
| Spear | **Pierce**: every hit ignores 30% of Defense, and while the wielder is Brave each hit also Breaks the foe; long reach. Most spears show evade 0 on the grid and so have no parry of their own (the Vrsabha keeps 40 and parries at it) |
| Pole | **Counterflow**: the wielder counters even without the Counter augment (Speed / 2; the Battle Harness and the Magepower Shishak carry it), twice as often with it; Counter Boost (Genji Armor, Black Belt) quadruples the chance, with the augment or without (Speed x 2 instead of Speed / 2); every blow taken without answering adds +10 to the next counter, up to 75 (100 with the augment); strikes Magick Resist. Its evade (25 at the third band, rising to 30 from the sixth) is what lets the counter swing |
| Bow | **Volley**: critical rate 20-30, the keenest of the ranged weapons |
| Crossbow | **Afflict**: the bolt's status chance is doubled (up to 100%); charge time 30, 24 on the Gastrophetes |
| Gun | **True aim**: a party gunner's shots never miss, and Blind does not spoil them; shots ignore Defense; Strength does not raise them, only the gun's own power; the slowest charge of any weapon (50); a hit on a foe about to act pushes its charge back 10% (inside the push budget), and in the pause before a big move it gives back half of the time that has passed, once per pause |
| Axe | **Sunder**: every hit dents the foe's Defense by 5% of its starting value for the rest of the fight (down to half; twice as deep on a Staggered foe), and every hit Breaks the foe, at the floor too. Swings land unevenly (native variance) and the axe barely parries (evade 6); swinging more never costs the wielder anything |
| Hammer | **Concussion**: Disable 15% on hit (20% on the Scorpion Tail), a 30% knockback chance; charge time 40 |
| Dagger | **Swift**: charge time 15, frequent combos, a little evade (more on the Main Gauche); **Glancing** against armour |
| Rod | **Mend**: healing spells heal +20% while it is held (potions unchanged). The weakest attack and the least Magick of the caster weapons; an overflowing heal costs the caster nothing |
| Staff | **Channel**: element potency and the most Magick of the caster weapons; a damage spell cast with Faith Breaks the foe |
| Mace | **Spellbreak**: hits burn foe MP equal to 10% of the damage (at most 10% of its pool) |
| Measure | **Tempo**: each measure grants one status to the ally it strikes (Protect, Shell, Bravery, Invisible, Haste or Bubble, by tier); the Gilt Measure is now sold from Amal's Weaponry in the third band, and a measure buff a Chemist lands can spread to a second ally (Contagion) |
| Hand-bomb | **Barrage**: the bombs you load decide the status, 25% on hit (Poison, Stop, Oil, Confuse or Sap; some carry none). Chaos Bombs (Confuse) and Stun Bombs (Stop) set up a Time Mage's Detonate |
| Unarmed | **Cadence**: each Attack in a row on the same target deals +6% more (up to +30%, five steps) and charges the next action 5% faster per step; switching targets or ten seconds of stillness restarts. A complete streak counts as one counter for Ki Flow and for every hybrid line with a counter stage, whichever two jobs the character holds |

There are four ways past armour: axes wear Defense down, spears ignore part of it, guns and measures ignore all of it,
and poles strike Magick Resist instead. Daggers and ninja swords have none, which is what Glancing costs them. Ammunition decides the element and status for bows,
crossbows, guns and hand-bombs.

**The guard itself tires.** Each attack a party member blocks, parries or dodges in a row leaves them 25% less
evasion against the next, so a streak of avoids ends in a clean hit; a landed hit, or ten seconds without being
attacked, restores the guard. The first roll against a fresh guard is always full, and a plain miss changes nothing.
An avoid against a Blinded attacker wears nothing down and resets nothing, so Blind keeps a tank's guard working. A party member holding Regen has a fresh guard after five seconds instead of ten. Foes tire by
the same rule when a party member attacks them.

**Families have downsides, never punishments.** The rule: a downside is a fixed trade or a matchup that
the player answers with a hybrid job, an accessory, a partner or a weapon swap, and it never fires on the wielder's
success, grows with use or skill, or hurts the wielder. Braced (a sword parry pushed your next charge back), Open (a
katana combo left you unguarded), Reckless (axe swings made foes hit you harder), the rod's Lure (an overflowing heal
drew foes) and the spear's run-time parry zeroing (Long haft) were removed on that rule. What stays is on the grid or in the
matchup: slow charges (greatsword, hammer, crossbow, gun), low damage per second (sword), no shield (katana, spear),
no parry (spear), a hit that meets full Defense (katana), and a dagger or ninja sword that loses its edge against
armour (**Glancing**: never worse than the native formula). A foe's physical hit also keeps a floor by the body armour worn:
at least half of its attack in heavy armour, 60% in light and 70% in mystic, but never more than the same hit would deal with that piece taken off (an armour piece cannot make a hit bigger than wearing none). A pole's evade is back to 25-30 (by band) so that Counterflow can swing. Any weapon but fists that rolled a counter parries it at 30% when its own weapon evade is lower (a roll under 30 turns the blow aside and answers it; it is not a guaranteed parry). The crossbow (charge 30, the Gastrophetes 24)
and the hammer (charge 40, trimmed to about 1.05 of its band) are slower than in the base game, and the hand-bomb's attack is
trimmed from the fifth band on.

**Shields choose a side.** The Flame Shield (evade 0, magick evade 15), the Diamond Shield (10 / 10) and the Dragon
Shield (0 / 20) now guard against magick instead of blows and keep their element wards; the other shields are
unchanged.

**Legendary weapons** stay the strongest of their families even at base power. Great Trango and Seitengrat now swing
at normal greatsword and bow speed, and Kumbha counts as a katana.

See [package_arsenal/README.md](../package_arsenal/README.md) for every weapon's numbers.


## Armour and accessories

**Armour rework.** 105 of the 140 armour and shield pieces gain one strategic property: an element ward or focus, or
a stat trade that costs something. Each one is chosen for what foes cast at that point in the story. The effects are
real item data, not description text.

- Defense, Magick Resist and augments never change.
- No new status immunities; those are reserved for future job armour lines.
- A stat gain always costs another stat. Shields trade evade for magick evade.
- Pieces of the same type, slot and story stage never share a property.

**The armour triangle.** Heavy armour defends hardest against weapons and weakest against magick; mystic armour is
the reverse; light armour sits between. 103 pieces carry their side of the trade: heavy body defence is 14% above
native and its helm magick resist 38% below; light stays a few points either side of native; mystic body defence
sits 38% below native and its helm magick resist 20% above.

**Accessory identities.** Accessories are each character's wildcard edge: offence, defence or utility. Their
identities draw on established overhauls where that adds a new answer, and never copy a job's signature passive.
Renamed accessories rename the copies you already own. Prices and locations are unchanged.

**Accessories that read the shared states.** Cameo Belt's Spotter marks a foe on a combo follow-up or a critical hit,
not on any hit: the next attack on it by another member that rolls a dodge cannot be dodged. Hyper Wrist's
Opportunist quickens your next action by 10% when you hit a foe an ally afflicted, Broke or Staggered; the
wearer's own cuts do not count. Nishijin Belt keeps reading the element another member just used.

**House rules for accessories.** A worn status counts everywhere the game asks for it: no accessory hides
its status from a job or hybrid (the Hermes and Pixie guards are gone). An accessory grants a status at most once per
fight, never refreshes it, and never grants Bravery. No accessory harms or debuffs its own wearer, whatever the role.
Five items changed on those rules: **Hermes Sandals** no longer wear Haste and instead give a real, full-length Haste at the
start of each fight (a fight is 30 seconds without touching a foe; skipped while already Hasted). **Pixie Shoes** keep
Float, which now counts for Highwind, and the wearer is weak to Wind. **Genji Gloves** are the vanilla Combo Boost again
(combo chance x 1.8 instead of x 0.7); the Double Edged recoil is gone. **Elmdore Fang** loses its auto-Sap and instead
heals the wearer 3% of max HP for each attack landed on a Sapped or Poisoned foe (once per attack; combo follow-ups do not
count); absorbing Dark and weakness to Holy stay. **Miracle Shoes** keep Protect and Shell and lose the Slow. **Ensanguined Shield** keeps evade 60 and no magick evade and loses its Equip Poison and Slow.


**Battle Harness.** The Battle Harness gives the Counter augment again, with Strength +2, and no longer
Safety. It is a second source of Counter beside the Magepower Shishak, which makes a spear's counter and the pole's twice-as-
often counter reachable. Genji Armor's and the Black Belt's Counter Boost quadruple the counter chance: with the Counter augment, or on a pole, which now takes
Speed x 2 instead of Speed / 2 as its base.

## Magicks, MP and Technicks

**Attack magicks on the weapon climb.** Spells kept their native power while weapons were lowered, so by the last
shops a spell hit 4 to 7 times as hard as a swing. Party attack spells from Aqua to Scathe, plus Holy and the
Dark line, now each have their own power, with the reason written beside it in `magicks.lua`. Fire, Thunder and Blizzard
stay native, as do area and targeting. Foes cast the same spells at full power, because the change only applies to the party's casts. The
balance between spells and weapons is still being calibrated from play.

**MP economy.** No spell can pay for itself.

- A party Magick costs what the game charges (Channeling, Parsimony, Spellspring and Offering apply as usual). The
  Magick-scaled surcharge of earlier builds is gone: it grew with Magick, so it taxed build investment.
  `mp_economy.lua` keeps CAP at 1 so the co-op menu, which reads it, shows the game's own price.
- Everything one cast gives back as MP, to the caster or to allies, is capped at half of what that cast cost. MP
  drained from a foe's own pool and MP from items are not capped.
- MP that a weapon hit hands out from its damage (a drain, or MP shared to an ally) is limited to 2% of the receiver's max MP. Combo follow-ups on the same foe give no extra
  HP or MP, and item heals restore MP only through lines that say "items".
- Leech: against a foe with no MP left, the same drain heals HP instead, and a weapon hit leeches at most 2% of the wielder's
  max HP (see "Leech" under the shared states). The MP economy itself is untouched.
- Foes' spells and the listed cost in the game's tables stay native.

**Chain rewards.** Legacy ships its own settings for
[The Insurgent's Chain Benefits](https://www.nexusmods.com/finalfantasy12/mods/296), so the chain bonus works for a party
of four. At chain level 3 the Protect and Shell rewards go to the whole party instead of only the leader. The MP a chain
restores stays at 10% of max MP at every level, which keeps it inside the MP rules above.

**Technicks.** Expose and Shear now take 30% from a foe, like Wither and Addle (instead of 10%), so armoured and warded
foes have a real answer. The party's Decoy lasts about 45 seconds. All 24 Technicks were reviewed and three became
more reliable:

| Technick | Change |
|---|---|
| First Aid | Heals a critical ally for at least 10% max HP; better rolls still count |
| Horology | Deals at least level x 10 to each foe, so low clock readings no longer waste a turn |
| Achilles | Always gives an element the foe was not already weak to; a Gunner Technick, so the matching shot follows at once |

The rest keep their identity.


## Enemies

**Foundation.** Every foe has its own copy of its data
([Instanced Foes](https://www.nexusmods.com/finalfantasy12/mods/528)), and
[Dynamic Bosses](https://www.nexusmods.com/finalfantasy12/mods/503), installed exactly as its author ships it, crowns
some ordinary foes with an element, an aura and a matching magick. Legacy's own enemy layer, built on Instanced Foes,
does the rest. Every foe it does not crown gets its own HP and MP roll (x1 to x1.5) and its own size (x0.95 to x1.10);
only ordinary foes also roll Vitality and Defense, while marks, bosses and Kings keep both as hand-made. A King hits at
least as hard as 1.25x the party average, and ordinary foes of one
species differ slightly in brightness (never in hue). A foe Dynamic Bosses crowned has its Strength, Magick and Attack
set to 1.25x the party average, and its AI keeps its one-shot rules: a spell is never inserted in front of a rule that
tests an AI flag. A data pass also raised foes' Strength, Magick, Speed and Attack without touching their HP or Defense.
The damage floor means no foe is ever unhurtable and no tank is ever untouchable.

Legacy ships Dynamic Bosses' settings file so that it only crowns ordinary foes, and its layer rolls a kind only when
Dynamic Bosses does not, so nothing is rolled twice. If you change those settings, Legacy follows them.

**Story-boss crown.** All 29 main-story bosses are crowned every time. They get twice their own HP, and their Strength, Magick and Attack rise to 1.25x the
party's average where that is higher. They also get permanent Bravery and Faith, and their kind's tiered spell in their
AI. The crown's element never matches a native weakness. Reward: the boss's rarest steal always drops, and LP x3.
Optional bosses, marks and rare games take the ordinary roll instead. Foes in Trial Mode are left exactly as they are: no roll, crown, size change or tint.

**Enemy strategies.** 1,132 behaviour branches across 610 AI scripts in 124 areas, plus 17 phase substitutions. The
game's own leading rules keep priority, and each addition uses only skills that foe's model already performs.

| Behaviour | Branches | What it does |
|---|---|---|
| Teamwork | 23 | Support foes rescue an injured or afflicted ally with a matching cure |
| Reactions | 95 | Casters, or your buffs, provoke a fitting response |
| Positioning | 377 | Party members standing close together draw an area or cone attack, with wind-up and recovery |
| Escalation | 447 | A wounded foe escalates once below 30% HP, then recovers |
| Boss variety | 190 | Bosses, hunts and Kings switch to another move below 50% HP |

**Breaking a big move.** Many foes stand still for three seconds or more before their biggest moves. Hit one with the
element it fears in that time, or while it charges, and the move is lost: the foe stands open for a few seconds and is
Broken for 10. Wither, Addle, Expose and Shear do the same when they land. Spells, Fangs, motes, class skills, and weapons
or ammunition with that element all count. A foe that fears no element, like the Judges and Vayne, loses the move to Dispel or
a Dispel Mote, even when it has no buff to lose. Gilgamesh also loses it to a Steal that lands. A foe rarely loses two big
moves in a row. This covers 1,372 moves, with most bosses, hunts and Kings among them, and the great moves of the late
bosses have such a pause too. Vayne Novus, King Disma and the Avenger sometimes cast several spells after one pause, and a
break takes all of them. A few moves cannot be broken.

Some pauses prepare something other than a blow. Vossler and Judge Bergan take a stance that strikes back at whoever hits
them, and Gabranth on the Bahamut heals himself fully once. A break takes that away: the stance until they try again at
lower HP, the heal for good.

**What you break stays broken.** Twelve bosses and Kings lose one big move for the rest of the fight once you have broken it
twice, and use another of their moves in its place: Ba'Gamnan (High Jump in the Lhusu Mines, Shining Ray at the Pharos),
Belias (Firaja), Adrammelech (Thundaja), Abelisk (Crushing Fangs), Shemhazai (Flare), Cúchulainn (Invert), Famfrit
(Aquaja), Doctor Cid at the Pharos (Gatling Gun), the Undying (Megaflare), Zodiark (Darkja) and Chaos (Aeroja). A new
attempt starts fresh.

Blind ends Garuda's speed and her stronger attacks for the rest of the fight, as Eksir Berries do.

**Bosses answer like their region.** Nine bosses repeat, bigger, a trick that common foes near them teach first. Any spell
makes Firemane charge whoever stands nearest, Mateus cast Shell on itself, Ash Wyrm answer with Thundaga, Hydro with Bio or
Darkra, and Famfrit with Aquaga. Below 60% HP a spell also makes Shemhazai prepare Silencega, which can be broken like a big
move. The Tyrant returns Fire, Ice, Lightning and Dark in kind. Daedalus and Fenrir answer Wither, Addle, Expose and Shear
with Ice Break, unless they land in the pause before a big move, where they still break it. An answer replaces the boss's next
ordinary turn. A boss whose big move was broken gives no answers until its next big move has gone through.

**Status resistance.** Bosses, hunts and Kings build up resistance to the party's control ailments. Each time Stop,
Sleep, Confuse, Disable, Immobilize, Slow or Berserk lands on one, the next lasts shorter: full, then three quarters,
half and a quarter, which is the floor. When any of these, or Blind, Silence or Disease, leaves the foe (it wears off,
is cured, or the foe cleanses itself), the foe is immune to that ailment for 30 seconds of battle time, and a status
spell shows Immune. Silence on one of them lifts on the first hit after 60 seconds of battle time, and it is then immune for
30 seconds. Each full minute without that ailment gives one step back. The first one always works. Every party
source counts the same: spells, weapon riders and bombs, and Proficiency (Detonate's Stop and its Slow on other foes,
Contagion's spread, reactions). Recasting an ailment that is still on never runs it past the end its
landing was allowed. Poison, Oil, Sap, Reverse and Doom are unchanged, and so are ordinary foes. The switch is Mod
Config > Ivalice Legacy > Dev > Rules > Status resistance (on by default). Two test options, Observe only and Clock log, sit under
Dev > Logs and start Off at every launch.

**Monster family signatures.** Families fight in their own way. Rats go for the lowest Defense, and wounded Mimics
turn on the party member furthest away.

**Foe skills and the answers to them.** 41 enemy skills across the game gain riders or wind-ups. Elemental beast
attacks carry a 10% rider, Sonic Fangs' KO becomes 20% Sap, Darkja's KO becomes Doom, and Self-Sacrifice and Kamikaze
get a wind-up. Twelve consumables answer them:

| Item | Change |
|---|---|
| Gold Needle | Also cures Doom |
| Chronos Tear | Also cures Disable and Immobilize |
| Antidote | Also cures Sap |
| Echo Herbs | Also cures Berserk |
| Soleil / Rime / Lightning Fang | 10% Oil / Slow / Disable |
| Gaia Fang (new) | Earth damage, 10% Immobilize |
| Dark / Aero / Aquara Mote | 10% Blind / Slow / Silence |
| Serum | Costs 150 gil (was 700) |

**Estersand hunts.** Flowering Cactoid no longer uses 1000 Needles and casts Cure at most once per stage of the fight.
Ripe Rampager starts recovering below 60% HP (was 50%) and stops at 70% (was 60%).

**Enemy rework.** Every main-game region, from Nalbina to the Sky Fortress Bahamut and the endgame
superbosses, has been gone through foe by foe in four groups: ordinary foes, bosses, hunts and Kings. A value changes
only when it fails a named test (its band, how readable the fight is, whether the party has an answer, fight length,
a defect carried over from another mod, or the foe's role). "Harder" alone is never a reason, so many numbers go down:
foes that never cast lose an unused, inflated MP pool, which Spellbreak and Mana Leech can now empty. The danger comes
from behaviour and composition instead.

- **Ordinary foes.** Each pack has one threat, one complication and a clear first target. Families fight in their own
  lines, and weaknesses and immunities rotate within a region, so one element or one status does not solve the game.
  Every encounter opens at least one shared state (Broken, Staggered, foe fatigue, low MP) and resists at least one.
  Some foes gain a fitting weakness (Crystalbug to Lightning, Magick Pot to Wind), a few gain a half resistance to one
  element while keeping their weakness, and only on foes that never fill a whole pack. Nightmare and Undin Entite pause
  for two seconds and use a single Dark or Fear once below half HP; Dark is never cast into Reflect.
- **Bosses** fight in phases, and story bosses keep their full HP. Each phase brings a new problem, a window and an
  answer the party has at that point, with warnings before the big moves. A boss, hunt or King that casts magick
  clears its own ailments once per phase line, so one status does not last the whole fight. A Silenced one cannot.
  Story bosses use an authored crown per boss (28 of them): its own element or none, immunities, an offence floor
  against the party average, an MP floor and twice its HP. Esper and optional-boss HP pools are kept. Nineteen bosses
  that gave only items or loot drop one piece of gear the first time you beat them.
- **Superbosses.** Hell Wyrm and Yiazmat have far less HP than in the original game: about one hour and two hours at
  level 60 by our estimate. They hit as hard as before and use more moves.
- **Hunts** keep their HP pools, gain phases, and aim for about 20 minutes at most.
- **MP is a casting budget.** A foe heals, buffs and casts from a small, real pool, so draining it stops its spells.
- **Set pieces.** A few spawns change: more foes at once in some packs, a different foe in a pack of the same size,
  and statuses opened on chosen foes.
- Trial Mode is left exactly as it is.


## Kings of the zone

Every rare game (the Bestiary's 80 entries) is the King of its zone. It is there on every visit until you defeat it
once. After that it follows the game's own conditions (a roll, play time, a chain and so on), so it can return, but
rarely. "Defeated" is the Bestiary's own count, so Kings you defeated before installing Legacy already count.

- Kings are stronger than ordinary foes in both offence and defence.
- Kings are immune to Doom. Doom is a one-cast win, so a King has to be fought.
- Hunt Club Kings are there from the start, quest or no quest, and leave once you earn their trophy.
- Rain Dancer only exists in Giza Plains' rainy season. Aeros appears after Bull Croc falls.
- Where several spawners hold one King, the first one you trigger takes it, so that King appears as you reach the
  spot rather than when you enter the map. On the four maps with two Kings, each is checked separately.
- Keep Bountiful Bundle's "Always Spawn Rare Game" **off**: it answers "yes" everywhere, so every defeated King would
  return on every visit.

**Each King's own fight.** Every King fights with its own moves, in three parts.

- **Signature.** One move it keeps coming back to, usually when the fight starts, below 70% HP and below 50%. It stops
  for a moment before using it, so you can heal, move or get a status on it. A close-range area move that comes once a
  fight waits until the King is below 90% HP.
- **An answer.** Most Kings are open to an ailment that shuts down part of what they do, for example Silence on a
  caster or Slow on a rusher. Status resistance applies, so each landing is shorter than the last.
- **Last stand.** Low on HP, usually below 30%, it makes one final push with a warning first. Many leave an opening
  right after.

A King also clears its own ailments once at each of its phase lines if it has a move for that. If it is Silenced or out
of MP at that moment, it loses that chance.

Most Kings are meant to take about 4-5 minutes with a party near their level. Razorfin, Ripe Rampager and Nekhbet are
short early fights. Kings keep their own level wherever they live, so some are far stronger than the zone around them
and are better left for later.

### Rewards

A King's best drop is still guaranteed, and its rare steal also fills the common slot. On top of that:

- **Spoil and piece.** Each King carries a spoil of its own and one piece of gear. Both are guaranteed drops until you
  have picked up its spoil once. Kings you beat before this update carry them too, the next time they appear.
- **Later kills.** The spoil becomes a rare drop and the piece is not dropped again.
- **Bazaar.** Selling the spoils of a region's Kings (usually three) unlocks a repeatable recipe for that region's
  pieces. These recipes replace consumable bundles and one early armour recipe.
- **Strongest pieces.** Eighteen of them are never part of a recipe, so a King gives them only on that first kill, for
  example Hermes Sandals, Masamune and Miracle Shoes.
- **Bosses.** Nineteen bosses that gave only items or loot also drop a piece of gear the first time you beat them.
- **Class skills.** Nineteen of these pieces change the class skills of whoever wears them ([list](#class-skills-and-chains)).


## Shops, loot and the world

**Opening stock.** Rabanastre's merchants sell a wider set of opening tools from the start. Items they would have
stocked later move to the start instead of appearing twice. Prices are unchanged.

| Merchant | New from the start |
|---|---|
| Amal's Weaponry | Bowgun, Iron Hammer, Rod, Oak Staff, Mace, Hornito |
| Panamis's Protectives | Bangle, Orrachea Armlet |
| Migelo's Sundries | Phoenix Down, Antidote, Onion Bolts, Onion Bombs |
| Yugri's Magicks | Thunder, Blizzard, Blind, Silence |
| Batahn's Technicks | First Aid, Steal |

**Story stock.** As the story advances, shops add the gear, ammunition, magicks and Technicks of that stage, so the
shelf grows with the journey instead of all at once. Items that replace a consumable come after it: Phoenix Down
before Raise, Gold Needle before Stona.

**Reliable ability chests.** Cleanse (Cerobi Steppe), Addle (Henne Mines) and Wither (Pharos) always appear.

**Early loot moves.** Three weapons that could be found far ahead of their time now wait until later. Seitengrat
moves from the Skyferry to a Pharos at Ridorana chest. Burning Bow moves from the desert Dive Talons to the Cerobi
Steppe Bellwyvern. Gladius moves from two early chests and the Westersand Lindbur Wolf to a steal from the Paramina
Rift Feral Retriever. Every early slot they leave keeps a weapon of its own tier.

**Early elemental tools.** From the Estersand to the Tomb of Raithwall, 21 chests that only held one kind of item can also
hold a Fang or a mote, matched to what the foes nearby fear. A few steals that gave a handful of gil give one too, and the
Leviathan's Mastiffs can drop a Lightning Fang. Any job can throw them, so many of the first big moves can be broken without magick.

**Gaia Fang.** A fourth Fang, for foes that fear Earth. Anyone can throw it, it hits as hard as the other three and costs
200 gil. The Nomads of the Giza Plains, Burrogh in the Barheim Passage, Migelo's Sundries and Dyce in the Sandseas sell it.

**Bazaar and finds for the fight ahead.** Six Bazaar recipes that only repeated the shops now add something for the next
fights: Holy, Dispel and Dark Motes, Soleil Fangs, Sapping Bolts or Stink Bombs. The four with motes and Fangs can be
bought again whenever you sell the loot again. Eight one-time chests, from the Royal Palace to the Phon Coast, hold a
Fang or a mote for a foe nearby, and two chests on the Ozmone Plain can hold an Aero Mote for the Elder Wyrm.

**Finds for the second half.** From the Tchita Uplands to the Bahamut, chests that repeated a Potion or a Knot of Rust can
now hold what the next fight fears: Dispel Motes in Old Archades for Draklor, Aero Motes in the Feywood for Rafflesia,
Lightning Fangs on the way to Hydro, a Gaia Fang and an Aquara Mote below Fenrir. Nine one-time chests with cheap old gear
do the same, Judges and Mastiffs carry a Dispel Mote or a Lightning Fang, and a few steals that gave a handful of gil give a
mote. Three more Bazaar recipes prepare for a fight: War Axe comes with five Dispel Motes and Warped Blade with five Holy
Motes, as often as you sell the loot again, and Blindflight Quarrels adds Time Bolts, which no shop sells.

**Clan Centurio.** Each of the 12 Clan ranks now arms you for the hunts of its time. The Clan Provisioner sells Fangs from
the first rank and one or two more motes at each rank after it, where all 19 motes used to wait for the last. What he sold
before stays at its rank, and prices are the usual ones. Montblanc's gift for a new rank keeps its first item, and motes or
Fangs for the fights ahead take the place of the Teleport Stones.

**Guest gear.** Guest weapons that [The Insurgent's Companions](https://www.nexusmods.com/finalfantasy12/mods/217)
makes reachable get proper names and descriptions.


## Interface and text

- **Equipment descriptions.** Status and element groups (Hit, Equip, Immune, Weak, Half, Absorb, Amplify) join the
  stats and are packed by width, so every description fits on screen even with the Proficiency lines. Notes explain
  hidden mechanics only, never visible stats.
- **Help boxes** keep their position even with long text.
- **Gambits.** Legacy ships its own list of 255 gambits in 15 pages, so Gambit Rework is not needed. More than 90 rows
  have conditions of their own, many with two parts on the same target, such as "Foe: strongest without Blind". Every
  gambit costs 100 gil. The five big gambit sellers carry all of them except the ones characters bring along when they
  join; Burrogh sells 45 from the start.
  - **Big moves:** "Foe: winding up" and "Foe: winding up on me" pick a foe that is preparing a big move, in time to
    break it. Burrogh sells the second one.
  - **Focus:** the party leader's target if it is a boss, if it is ailing, or while the character has at least 50% MP;
    the weakest foe on an ally; the nearest foe within 5 metres.
  - **Care:** a foe that is awake and not Confused, a boss with a buff to Dispel, a foe with two or more others in its
    sight for area magick, the most targeted ally below 70% HP, and the best caster below 50% MP.
  - An ally never casts an ailment or a buff on somebody who already has it, so "Foe: any" with Sleep already looks for
    a foe without Sleep. "Highest" and "lowest" gambits pick one target first, so those keep their "without" versions.
  - "Foe: any ailment" reads the game's own ailments, so Broken does not count.
  - Gambits are stored by number. A changed gambit that a save owns or has set takes the new meaning, so check each
    character's gambits after loading an older save.
- **Cure items'** battle help lists their new cures.
- The native **TARGET INFO** window is drawn at 75% size.
- **Legacy's own HUD** (with co-op on) draws the command windows, the party list, Target Info and the battle log
  over the game's. **Target Info** shows only when a player asks: D-pad Left shows that player's current target and
  hides it again (it also goes when the target falls or leaves), and choosing a target for any action shows the foe
  being aimed at. After Attack it stays while that player attacks it. In the **command windows** a long title slides so
  that all of it can be read, and a choice, command or character change that is not possible plays the game's own
  refusal sound. The **battle log** is colour-coded: damage dealt amber, damage taken red, healing green,
  buffs blue, ailments violet, loot, gil and EXP gold, foe names copper; worn-off statuses and repeat counts are dimmed.
  It leaves out routine noise: small Poison, Sap and Regen ticks, a foe's ailments wearing off (a foe losing a buff
  still shows), "out of range" and "out of time" cancels, "target too far" and the reserve members' restores.
  A revive shows on the line of the action that did it, a trap names who set it off, party members who level up
  together share one line, and an action that restores MP shows how much.
  Steal, poach and chest lines name every item, Potions included; a steal or poach shows on its action's own line. A party member's name turns red while any foe
  targets them. Each command-menu item, the motes included, shows the name and help of the item it uses.
  The **party list** shows a character's Mist Charges as short orange bars under the MP number: a full bar is bright and
  pulses, the one that is filling is darker.
- **Main menu** (with co-op on): the Diorama replaces the game's own main menu. It draws the active party as live 3D models on a dark background, with a card for each member:
  seat colour, job or hybrid name, level, HP, MP, LP and statuses. Reserve members get small cards. The footer shows
  gil, steps and play time with the button hints. On the Party page, A picks a member and A on another swaps them,
  X moves an active member to the reserve, and B cancels. A member a foe is targeting shows in red with a lock and
  cannot be moved. Status, Equip and Licenses return to the member list. The game's own party list, battle log and
  target window stay hidden while ours are on, through a party wipe too.


## Playing online

Online play is still early. Up to three friends join one host, over Steam or a local network ("Play over" on the page).

- **Host Game and Join Game** are on the title screen and in Mod Config > Ivalice Legacy > Online. A friend needs no save of
  their own to join from the title.
- **The password** is the text after `password =` in `IvaliceLegacy-Password.txt` in the game folder. Host and friends
  write the same text.
- **The host answers for each friend.** The question shows at the top of the screen while no menu is open: hold Right on
  the D-pad to let them in, or Left for no (Y and N on a keyboard). A friend who is let in this way plays a character.
  Under Online the host can also let them talk to people, trade and open doors, or remove them again.
- **One story, one save.** Everyone plays in the host's game, with the host's party, foes, gear and bag. A friend cannot
  save there, and their own saves are never changed. Leaving brings them back to their own game.
- **Different mods.** Once connected, both games compare the files that change how the game plays. When they differ, the
  battle log says so and `IvaliceLegacy-Mods.txt` in the game folder names each mod and where to get it. Nobody is
  refused and nothing is downloaded.
- **The same area.** Friends see the host's chests and traps, and foes that hide or wait appear for them when they do for the host.
  A door, gate, bridge or switch stands for everybody as it does for the host, also for a friend who comes in later.
- **Films.** When a film of the story plays for the host, friends see it too. The host decides whether it is skipped. In
  every other scene a friend waits in the field until the host is done.

## Separate saves and settings

**Separate save files.** Ivalice Legacy lists and writes `LEGCY_000`, `LEGCY_001`, ... instead of `FFXII_###`, so a
Legacy campaign never mixes with your normal saves. Normal saves are left alone, and nothing is copied, renamed or
converted. Disabling Legacy and restarting the game restores the normal save names. If activation ever fails, the log
says **FATAL** and the script undoes its own changes: stop before loading or saving.

To continue a very early Legacy game saved as `FFXII_###`, copy its `FFXII_###` file (and its `FFXII_###.dir` folder, if present)
to `LEGCY_###` in the same save folder.

**Separate settings.** While Legacy is enabled, Bountiful Bundle, Global Gameplay Settings, Vision and Orderkeeper keep
their own copies of their settings, so your normal game's settings stay as they were. Legacy also ships its own settings
for The Insurgent's Companions (the whole party in towns, guest equipment collected), Hunter's Insight (a foe's drop
names show only once you have obtained them) and Chain Benefits (see Chain rewards).

**Settings warning.** Mod Config > Ivalice Legacy shows a warning row while another mod's option breaks co-op: Vision's No
Combat Log removes the call the co-op HUD is drawn from, and Manifesto's No Auto Pause changes the part of the game that
co-op reads controllers from. Press the row twice to switch that option off in the other mod's settings file. It applies
when you restart the game, and nothing else is changed.

