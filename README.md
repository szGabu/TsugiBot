# TsugiBot

TsugiBot is a bot for Half-Life. Its AI is based on the [ReGameDLL_CS](https://github.com/rehlds/ReGameDLL_CS) reverse engineering of Valve's CSBot (known in the community as "zbot"), ported to run on top of any Half-Life game DLL.

TsugiBots **do not need waypoints**. They navigate with a `.nav` navigation mesh, the same kind CSBot uses, which TsugiBot generates by itself the first time a map is played without one.

## Features

- Works next to any Half-Life game DLL. The AI only reads edicts, user messages, sounds and events, and never touches the game DLL's classes. It is intended to be a bot that can be dropped and used in any game.
- No waypoint files. The navigation mesh is loaded from `maps/<mapname>.nav` when the map starts, and built automatically if it doesn't exist.
- Bots see and hear (footsteps, gunfire, noises), investigate, hide, hunt, follow human teammates, collect items and use wall chargers.
- Bots that carry the long jump module use it all the time: down long straight stretches of their path, and from side to side towards their target in a fight. Every jump is checked first so it never ends in a wall, a pit, lava or a fall that hurts.
- Bots with a gauss jump with it while they hunt: a charged shot at the floor behind them throws them down long open stretches of their path. The jump is checked before the charge starts and again before the shot.
- Bots use lifts. Vertical `func_door` and `func_plat` elevators are found when the map loads and their two floors are linked in the navigation mesh, so bots plan routes through them. A bot calls the lift with its button when it's on the other floor, waits beside the shaft instead of walking into it, presses the button once aboard (from the lift itself when it can reach it), rides, and steps off at the top. Buttons are found through `trigger_relay` and `multi_manager` too. A bot that can't get a lift to move within 30 seconds leaves it alone for a minute.
- Bots know which doors never open. A `func_door` or `func_door_rotating` with a name that no entity of the map fires or refers to, that can't be touched, used or shot open and doesn't start open, is sealed: the navigation links through it are blocked in memory (the `.nav` file is never changed), and the rooms only reachable through it are left out of hunting, hiding and item collecting. A door the plugin can't be sure about counts as openable. Sealed doors are checked every few seconds, and one that moves after all (a plugin opened it, say) is a way through again for the rest of the map.
- Bots recognize and fight monsters (`FL_MONSTER` entities), with optional help from AMX Mod X.
- Per-mod tuning: arena style for Half-Life Deathmatch and similar, and tactical style for slower paced games.
- Bot personalities come from a `BotProfile.db` file, in the same format as the Counter-Strike: Condition Zero one.
- Linux (`.so`) and Windows (`.dll`) builds, both 32-bit.

## Requirements

- A Half-Life based server (HLDS or ReHLDS).
- [Metamod-P](https://github.com/Bots-United/metamod-p), or [AMX Mod X](https://www.amxmodx.org/), which loads the plugin through Metamod.

## Installation

Each build ships with this layout, so you can copy it over your game folder (for example `valve/`):

```
addons/tsugibot/BotProfile.db
addons/tsugibot/dlls/tsugibot_mm_i386.so     (Linux)
addons/tsugibot/dlls/tsugibot_mm.dll         (Windows)
addons/amxmodx/modules/tsugibot_amxx_i386.so (Linux, AMX Mod X module)
addons/amxmodx/modules/tsugibot_amxx.dll     (Windows, AMX Mod X module)
```

Load it **one** of two ways, not both:

**As a Metamod plugin.** Add this to `addons/metamod/plugins.ini`:

```
linux addons/tsugibot/dlls/tsugibot_mm_i386.so
win32 addons/tsugibot/dlls/tsugibot_mm.dll
```

**As an AMX Mod X module.** Add `tsugibot` to `addons/amxmodx/configs/modules.ini`. This is only needed if you want bots to correctly identify enemy monsters.

If both happen at once, the first copy to attach runs the bots and the other stays idle.

Once the server is running, type `tsugibot_about` in the console to check how it was loaded.

## Quick start

```
tsugibot_quota 4        // keep 4 bots in the game
tsugibot_add            // or add one bot by hand (a random profile)
tsugibot_add Shinobu    // add the bot defined as "Shinobu" in BotProfile.db
```

On a map with no `.nav` file the first bot request starts navigation mesh generation (unless `tsugibot_auto_generate` is `0`), and bots join once it finishes. The result is saved to `<gamedir>/maps/<mapname>.nav`, so this only happens once per map.

## Console commands

| Command | Description |
| --- | --- |
| `tsugibot_about` | Version, how the plugin was loaded and where monster relationships come from. |
| `tsugibot_add [name]` | Add a bot, optionally using a named profile from `BotProfile.db`. A bot added by hand also raises `tsugibot_quota` by one. |
| `tsugibot_kick [name\|all]` | Kick one bot by name, or all of them (also with no argument). Lowers `tsugibot_quota` so they aren't added back. |
| `tsugibot_kill [name\|all]` | Kill one bot by name, or all of them (also with no argument). |
| `tsugibot_nav_generate` | Build the navigation mesh for the current map. |
| `tsugibot_nav_analyze` | Analyze the navigation mesh (compute hiding, sniper and approach spots). |
| `tsugibot_nav_save` / `tsugibot_nav_load` | Save or load the navigation mesh. |
| `tsugibot_memory_usage` | Print memory used by the navigation data. |

TsugiBot also includes the full set of `tsugibot_nav_*` editing commands inherited from CSBot's navigation editor (`tsugibot_nav_delete`, `_split`, `_merge`, `_mark`, `_connect`, `_disconnect`, `_splice`, `_crouch`, `_jump`, `_precise`, `_no_jump`, the place commands, `_corner_*`, `_strip`, `_warp`, `_check_consistency`), plus `tsugibot_goto_mark`. They only matter if you want to hand edit a mesh, and they work together with `tsugibot_nav_edit 1`.

## Convars

All convars are registered with the `tsugibot_` prefix, so TsugiBot can sit next to a game DLL that has its own `bot_*` cvars (Counter-Strike, Condition Zero, ...). Defaults are shown in parentheses.

### Bot population

| Convar | Default | Description |
| --- | --- | --- |
| `tsugibot_quota` | `0` | How many bots to keep in the game. Bots are added or kicked to match. See `tsugibot_quota_mode`. |
| `tsugibot_quota_mode` | `normal` | `normal`: `tsugibot_quota` bots. `fill`: bots plus humans add up to `tsugibot_quota`. `match`: `tsugibot_quota` bots for every human player. |
| `tsugibot_prefix` | *(empty)* | Text put in front of every bot's name, e.g. `[BOT]`. |
| `tsugibot_join_after_player` | `0` | If `1`, bots only join once at least one human is in the game. |
| `tsugibot_join_delay` | `0` | Seconds to wait after the map starts before bots begin to join. |
| `tsugibot_auto_vacate` | `1` | If `1`, one slot is kept free so a human can always join. |
| `tsugibot_difficulty` | `1` | `0` easy, `1` normal, `2` hard, `3` expert. Picks which profiles in `BotProfile.db` can be used. |
| `tsugibot_allow_rogues` | `1` | Allows "rogue" bots, as in CSBot: bots that go off on their own instead of following the team. |

### Behavior and game kind

| Convar | Default | Description |
| --- | --- | --- |
| `tsugibot_gamekind` | `auto` | How bots play: `auto` (detect from the game directory), `arena`, `tactical` or `coop`. See [Mod Support](#mod-support). |
| `tsugibot_longjump` | `1` | If non-zero, bots that carry the long jump module use it, in game kinds that allow it (`arena` and `coop`). |
| `tsugibot_gaussjump` | `1` | If non-zero, hunting bots use the kick of a charged gauss shot to cover ground, in game kinds that allow it (`arena` and `coop`). |
| `tsugibot_walk` | `0` | If non-zero, bots walk along their paths instead of running. |
| `tsugibot_zombie` | `0` | If non-zero, bots stand still and do nothing, for testing. |
| `tsugibot_stop` | `0` | If non-zero, bots stop acting after their basic per-frame update. |
| `tsugibot_freeze` | `0` | If non-zero, bots are frozen in place. |
| `tsugibot_mimic` | `0` | Client index of a human player whose movement the bots copy. |
| `tsugibot_mimic_yaw_offset` | `0` | Yaw offset applied to the mimicked player's aim. |

### Navigation mesh

| Convar | Default | Description |
| --- | --- | --- |
| `tsugibot_auto_generate` | `1` | If `1`, a map with no `.nav` file gets one generated automatically the first time a bot is requested. If `0`, run `tsugibot_nav_generate` yourself. |
| `tsugibot_quicksave` | `0` | If non-zero, skips computing sniper spots and approach/encounter spots for navigation areas, which makes mesh analysis faster but leaves bots with less tactical information. |
| `tsugibot_nav_edit` | `0` | Enables the navigation mesh editor and its drawing. |
| `tsugibot_show_nav` | `0` | Shows the navigation area the bot you are watching is standing in. |
| `tsugibot_show_danger` | `0` | Shows areas bots consider dangerous. |
| `tsugibot_nav_zdraw` | `4` | Height offset used when drawing navigation areas. |

### Profiles and debugging

| Convar | Default | Description |
| --- | --- | --- |
| `tsugibot_profile_db` | `addons/tsugibot/BotProfile.db` | Path of the bot profile file, relative to the game directory. Read when the map starts. |
| `tsugibot_debug` | `0` | Bot debug output: `1` messages for the bot you watch, `2` all bots, `3` and `4` also log events. |
| `tsugibot_traceview` | `0` | Draws bot line-of-sight, pathing and other debug traces (values `1`-`3`, `10`, `100`, `101`). |
| `tsugibot_version` | *(version)* | The running version. Read only in practice. |

## Mod Support

TsugiBot groups each mod into a **game kind**, and the AI reads its tuning from it instead of checking for specific mods.

| Game kind | Style | Detected for these game directories |
| --- | --- | --- |
| `arena` | Fast paced deathmatch. Bots never sneak, always dodge while fighting (including jumps), rarely camp, keep their combat range at every skill level, and collect items and use wall chargers between fights. | `valve` (Half-Life Deathmatch), `gearbox` (Opposing Force), `ag` (Adrenaline Gamer), `dmc` (Deathmatch Classic) |
| `tactical` | The original CSBot behavior: walking near goals, crouching and holding while attacking, camping with low morale or a sniper rifle, retreating when pinned down. | `cstrike`, `czero`, `dod` |

Tactical games have CS-Specific behavior stripped, so normal CSBots may be more useful in your use case. Games that aren't in this table play as `arena`, and it will be notified in the server's console. Set `tsugibot_gamekind` to `arena` or `tactical` to override the detection.

Other mod related behavior:

- **Long jump.** A bot has the long jump module when its `slj` physics key is `1`. That is the key the game sets on pickup and the player movement code reads back, in every mod built on the Half-Life player movement code, so no mod is special-cased. Bots launch it the way players do (duck and jump while moving) and simulate the jump's arc against the map and the navigation mesh before every jump.
- **Gauss jumping.** Only in multiplayer, where a charged gauss shot pushes its shooter back (five units per second for each point of damage). A bot needs at least 40 uranium and 50 health, and hasn't seen an enemy or been hurt for 3 seconds. It charges for 0.6 to 1.2 seconds, depending on the room ahead, so it never comes near overcharging, and shoots the floor steeply enough that the beam doesn't bounce back. If the jump isn't safe once the charge is ready, the bot keeps the charge for the next enemy. A charge nobody turned up for is fired at the ceiling, where the kick can't throw the bot anywhere. Three shots in a row that don't move the bot, as in mods without the kick, turn gauss jumping off.
- **Teams.** Team games (`mp_teamplay`) pick a bot's team through its player model.
- **Weapons.** Bots know the Half-Life deathmatch weapons (9mmAR, shotgun, 357, crossbow, RPG, gauss, egon, and so on), including alt-fire. `WeaponPreference` in a profile may list weapons of several mods, since unknown names are ignored.
- **Models.** Mods whose `liblist.gam` sets `"nomodels" "1"` ignore model and color settings, and keep the game's own.
- **Monsters.** Bots see, hear and shoot `FL_MONSTER` entities. There are two ways to decide if a monster is hostile:
  - *Safe logic* (every load mode): a live monster is hostile once it has seen the bot, or has hurt a player. A short table of classnames marks friendly monsters (scientists, security guards, ...) and harmless ambient ones (cockroaches, the G-Man, ...), which only turn hostile by hurting a player.
  - *The game's own answer* (only when TsugiBot is loaded as an **AMX Mod X module**): the monster's `IRelationship()` is called through the vtable slot taken from AMXX's `common.games` gamedata. If only `classify` is known, the stock Half-Life relationship table is used. If the gamedata doesn't cover the mod, the safe logic is used.
  - Projectiles that the game flags as monsters, like hornets, are never targets, whatever their relationship says. A projectile is a hornet by classname, or any small flying or bouncing monster with an owner, which covers other mods' versions of it.
  - Bots aim at a monster's center of mass: the middle of its model in the current animation, read from the `.mdl`, rather than its hull, which often doesn't match the model (a gargantua's hull is a 64 unit cube). Splash weapons still aim at the feet, and when the middle is behind cover bots aim at the top or bottom that shows.

  `tsugibot_about` shows which source is active.

## Bot Profiles

Bot personalities live in `addons/tsugibot/BotProfile.db` (change the path with `tsugibot_profile_db`). It is read at map start. The format is the one used by Counter-Strike: Condition Zero, so a CS:CZ `BotProfile.db` also loads (its `Cost`, `VoicePitch`, `VoiceBank` and `Team` attributes are accepted and ignored).

If the file is missing or has no usable profiles, TsugiBot falls back to a built-in roster. If every named profile is already in use, a generic numbered profile is used.

### File structure

```
Default ... End                 values every bot starts from
Template <Name> ... End         a reusable set of values
<Template>[+<Template>...] <BotName> ... End    a bot
```

Comments start with `//`. Templates are combined with `+` and applied in order, so later ones override earlier ones, and attributes set inside the bot's own block override them all.

### Attributes

| Attribute | Description |
| --- | --- |
| `Skill` | `0`-`100`. Aim, reaction to noises and peripheral vision. |
| `Aggression` | `0`-`100`. How eagerly the bot fights and how far it chases. |
| `Teamwork` | `0`-`100`. How often it follows human teammates. |
| `ReactionTime` | Seconds before the bot "sees" a new enemy. |
| `AttackDelay` | Seconds before it starts shooting at a new enemy. |
| `WeaponPreference` | Weapon entity names, best first. The `weapon_` prefix is optional, and the line can be repeated. Unknown names are ignored. `none` clears the list. |
| `Model` | Player model, such as `barney`. Team games pick teams by model. `Skin` is accepted as an older name. |
| `TopColor` / `BottomColor` | Shirt and pants color, `0`-`255`, or `random` to pick a new one every time. |
| `Difficulty` | `EASY`, `NORMAL`, `HARD` or `EXPERT`. Join several with `+`. `tsugibot_difficulty` picks bots whose list contains the chosen level. |

A model and colors left unset are picked at random: a model installed in `models/player` and a color from `0`-`255`.

### Example

```
Default
	Skill = 50
	Aggression = 50
	Teamwork = 75
	ReactionTime = 0.3
	Difficulty = NORMAL
End

Template Elite
	Skill = 100
	Aggression = 90
	ReactionTime = 0.15
	Difficulty = EXPERT
End

Template Marksman
	WeaponPreference = weapon_crossbow
	WeaponPreference = weapon_357
	WeaponPreference = weapon_9mmAR
End

Elite+Marksman Quarry
	Model = barney
End
```

`tsugibot_add Quarry` then adds that bot, and with `tsugibot_difficulty 3` it can also be picked at random.

The shipped `BotProfile.db` defines the templates `Rookie`, `Regular`, `Veteran` and `Elite` (skill levels, `EASY` to `EXPERT`), and `Rifleman`, `Brawler`, `Marksman` and `Demolition` (weapon tastes), and a roster of named bots built from them.

## Building

TsugiBot needs the headers of two upstream projects:

- [Metamod-P](https://github.com/Bots-United/metamod-p) (the `metamod` sub-folder), as `METAMOD_DIR`
- the [Half-Life 25th Anniversary SDK](https://github.com/ValveSoftware/halflife), as `HLSDK_DIR`

```
make linux  METAMOD_DIR=/path/to/metamod-p/metamod HLSDK_DIR=/path/to/halflife   # build/tsugibot_mm_i386.so
make win32  METAMOD_DIR=... HLSDK_DIR=...                                         # build/tsugibot_mm.dll
make        METAMOD_DIR=... HLSDK_DIR=...                                         # both
make test   METAMOD_DIR=... HLSDK_DIR=...                                         # smoke test against a fake engine
```

Both targets are 32-bit. Linux uses `g++ -m32`, Windows uses MinGW-w64. Release builds use `make LINUX_TOOLCHAIN=zig` (`pip install ziglang`), which builds against glibc 2.17 so the `.so` loads on any Linux HLDS from the last ten years. GitHub Actions builds, tests and packages every push to `dev` and `master`.

## License

TsugiBot is licensed under the **GNU General Public License v3.0**. See [LICENSE](LICENSE). It is GPL-3 because it is built to be loaded by, and links against interfaces from, AMX Mod X and Metamod.

Much of the bot AI is derived from [ReGameDLL_CS](https://github.com/rehlds/ReGameDLL_CS), which is released under the **MIT License** (it was GPL-3 before July 2025, see [LICENSE-TRANSITION.ReGameDLL_CS.md](LICENSE-TRANSITION.ReGameDLL_CS.md)). The MIT license is compatible with the GPL, so that code is included here under its original terms. The MIT license text and copyright notice for it are kept in [LICENSE.ReGameDLL_CS](LICENSE.ReGameDLL_CS).

## Credits

- The original CSBot by Michael S. Booth and Turtle Rock Studios, for Valve.
- The [ReGameDLL_CS](https://github.com/rehlds/ReGameDLL_CS) contributors, for the reverse engineering.
- [Metamod-P](https://github.com/Bots-United/metamod-p) and [AMX Mod X](https://www.amxmodx.org/).

![Alt](https://repobeats.axiom.co/api/embed/0108f171ee9708c0b84c898b6f8049d8fb350c15.svg "Repobeats analytics image")