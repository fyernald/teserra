# Lantern Rush

The engine's showcase game: an original survivors-like built only on Teserra's public API. Goblins come at the bearer across an island, and the bearer's bow shoots the nearest one on its own. Every fallen goblin drops its own bag of gold (XP), which trembles and is gone if left lying; every level offers a choice of upgrades, from sharper arrows to bombs that burst where goblins fall, a burning trail, ghost friends that gather gold and a shield that blocks a hit and comes back; most have no last level, and a few strong ones (Multishot, Quick draw, Shockwave, Ricochet, Ghost friend) stop at one. A chest offers three items to choose one from (rarely the EPIC clones: two copies of the bearer that fight along for 15 seconds), a Goblin Chief that keeps coming back charges, leaps and slams (each marked on the ground first), rages when hurt, attacks with the weather it brought (crawling flames at night, lightning on marked spots in a gale, rings of water to dash through in a storm) and leaves a chest of rarer cards, and arrows at the screen's edge point to those out of view. The first chiefs are far weaker than later ones: each later chief has more health, more still against a bearer who hits harder, and hits harder itself. The island helps and hurts: powder barrels burst when shot, a gold mine blesses whoever holds its door while the horde closes in, and now and then a sheep leaves a meal. Rune stones stand about the island: wait a few seconds in one's circle and raise a card you already have; a used stone lights again elsewhere. Every round starts with a choice of three relics out of six, each a strength with a price: a glass lantern's damage for less health, a treasure key's chest for tougher goblins, and so on. Now and then the island throws something else at the bearer, named by a banner: a ring of goblins closing in, a stampede crossing, or a treasure goblin that flees dropping gold and bursts into a hoard if caught within 15 seconds. Goblins felled one after another build a streak; 40 in a row set off an 8 second frenzy of faster arrows and doubled gold, and each further frenzy of the same streak takes more. Every Goblin Chief changes the sky: night (farther reach), a storm (twice as strong lightning) or a gale (faster feet and dashes). Survive as long as you can.

It plays with the mouse alone, the keyboard alone or a gamepad alone.

| Input | Action |
|---|---|
| Mouse | Menus and cards: click. In a round: hold the left button to walk toward the cursor; the pause button is top right |
| WASD / arrows (left stick) | Move |
| Space, right click or A | Dash: a short burst nothing can hurt, then a wait (the blue bar under the health). A right click dashes toward the cursor |
| Arrows or d-pad, then Enter or A | Move the focus in menus and press |
| Middle button (draw); Q or RB (hold and walk) | The trail wall: on release the line becomes a stone wall of up to 12 cells. Goblins go round it, you and your arrows pass over it; it stands 8 seconds, and the next one is ready after 2 minutes |
| 1, 2, 3 | Choose a card, of a level-up or a chest, or the relic a round starts with |
| Tab or Y (hold), or the Map button | The island's map: you, the chief, chests, rune stones and mines. The round goes on |
| R or X | Deal the cards anew: once on every card screen, also the button under them |
| Esc (Back, Start) | Pause and resume; Esc quits from the title and game-over screens |
| M | Mute |
| ` | Debug UI |

The settings (from the title or the pause screen) have the volumes, mute and a switch for the fog.

What you keep between rounds (#443): every round pays embers, one for 6 seconds, one for 10 goblins and 40 for each Goblin Chief banished. The **Shop** on the title screen sells perks that every round starts with: more health, an extra reroll on every card screen, and a head start (the fire spirits, then the shockwave). Three goals unlock a card and a color for the bearer's lantern, which the title screen's **Lantern** button cycles: survive 5 minutes (the Shield card, a green lantern), banish a Goblin Chief (the Ghost card, a violet one) and take down 1,000 goblins in all (the Bomb card, a blue one). The **Records** screen has the best round, the totals, the cards that felled the most and the goals. All of it, and the settings, is saved in `progress.json` in the game's folder of the user's data directory (`%APPDATA%\LanternRush` on Windows, `~/.local/share/LanternRush` on Linux). A file that cannot be read is kept as `progress.json.bad` and the game starts from nothing. `--autoplay` and `--stress` neither read nor write it and have every card.

`--autoplay` runs a demo (the bearer wanders, cannot die, has every weapon and goes for chests), `--stress N` keeps N goblins alive and logs the frame time, `--frames N --hidden-window` is the smoke run; `--weather night|rain|wind` holds one weather through a stress run.

## Files

| | |
|---|---|
| `main.cpp` | The App, the input and the flow between title, round, level-up and game over |
| `gameplay.cpp` | Components and systems: the rules, the crowd (the engine's `CrowdGrid` and flow fields) and the game feel |
| `pools.cpp`, `pools.hpp` | The pools of goblins, gold, arrows and effects: made once behind the loading screen, and switched on and off in a round |
| `powers.cpp` | The elements and cards: venom, frost, blaze, storm, sky strike, aura, leech and their effects |
| `loot.cpp` | Chests, items and the buffs they give |
| `allies.cpp` | Who fights beside the bearer: the clones and the ghost friends |
| `mapview.cpp`, `mapview.hpp` | The island's map: its picture, painted from the tiles, and the marks on it (`mapview_test.cpp`) |
| `walls.cpp`, `wall.hpp` | The trail wall: the line drawn, the cells it takes, rising and crumbling (`wall_test.cpp`) |
| `entrance.hpp` | A Goblin Chief's entrance: the round stands still while the camera glides to it, holds and glides back (`entrance_test.cpp`) |
| `guard.hpp` | The shield goblin's rules: which arrows its shield takes, how many, and when the goblins join the crowd (`guard_test.cpp`) |
| `omens.cpp`, `omens.hpp` | What the island throws at the bearer now and then: a closing ring, a stampede, a treasure goblin (`omens_test.cpp`) |
| `tension.cpp`, `tension.hpp` | The tension of a chief's fight: a heartbeat that quickens as the chief weakens, a red pulse at the screen's edge, faster music, shaking steps (`tension_test.cpp`) |
| `trials.cpp`, `trials.hpp` | The night and the storm that come every few minutes outside a chief's weather: bolder goblins and richer gold, or lightning marked ahead of the bearer (`trials_test.cpp`) |
| `relics.cpp`, `relics.hpp` | The relic taken as a round starts: what each of six gives and costs (`relics_test.cpp`) |
| `streak.hpp` | Kill streaks and the frenzy a long one sets off (`streak_test.cpp`) |
| `runes.cpp`, `runes.hpp` | The rune stones: where they may stand, the wait and the card it raises (`runes_test.cpp`) |
| `chief.cpp`, `chief.hpp` | The Goblin Chief's moves: charge, leap and slam, rage and each weather's attack, each warned of on the ground for at least half a second, quicker and leaping more often the later the chief comes, over walls and props with a shadow below, and from the second chief on burrowing under moving dirt to burst out where the bearer was, and making false copies of itself that move the same way and hurt nobody (`chief_test.cpp`) |
| `post.cpp`, `post.hpp`, `reveal.hpp` | The bloom and vignette: soft at all times, redder and closer in as health drops, ablaze for an EPIC card's arrival (`post_test.cpp`, `reveal_test.cpp`) |
| `lens.hpp` | The lens effects' rules: the colors parting on a hit, the rings of blasts and of an EPIC card, the shimmer over fire, in steps of an art pixel (`lens_test.cpp`) |
| `spit.cpp`, `spit.hpp` | The spitter: a goblin that stops at a distance and spits slow green blobs at the bearer, who dodges them or dashes through; a stress run keeps a quarter of its goblins spitters (`spit_test.cpp`) |
| `evolve.hpp` | Evolutions: two cards taken far enough make an evolved weapon, the Lance of Dawn (Sharp and Piercing arrows), the Guardian Ring (Orbit and Shield) and the Hive (Swarm and Might) (`evolve_test.cpp`) |
| `orbit.cpp`, `orbit.hpp` | The Orbit card: two to six orbs circle the bearer, hurt the goblins they touch and stop the spitters' blobs (`orbit_test.cpp`) |
| `swarm.cpp`, `swarm.hpp` | The Swarm card: every few seconds sparks leave the bearer and hunt the nearest goblins (`swarm_test.cpp`) |
| `split.hpp` | The splitter: a big, slow goblin in purple that bursts into three small ones when it falls (`split_test.cpp`) |
| `elite.hpp` | Elites: now and then a goblin of the crowd is bigger, tinted and either swift or hardy, and leaves a chest where it falls (`elite_test.cpp`) |
| `progress.hpp`, `progress.cpp` | What the player keeps: the shop's perks, the embers a round pays, the milestones and what they unlock, the records, and the save file (`progress_test.cpp`) |
| `deals.cpp`, `deals.hpp` | The card screens: what a level-up, a boss chest and a chest each deal, and what choosing a card does |
| `hitstop.hpp` | Which freezes happen: barrel goblins that burst one after another do not freeze the round each time, a chief's blows always do (`hitstop_test.cpp`) |
| `gold.cpp`, `gold.hpp` | The bags of gold: their time on the ground and their flight to the bearer (`gold_test.cpp`) |
| `events.cpp` | The island's own: barrels that arrows set off, mines that bless whoever holds their door, sheep that leave meals |
| `dash.hpp` | The dash, tested on its own (`dash_test.cpp`) |
| `weather.hpp`, `weather.cpp` | The night, rain or wind a Goblin Chief brings, each with a boon (`weather_test.cpp`), drawn with the engine's pixel-art 2D lights, particles and color grade; the island's look under each sky, the clear day included |
| `arena.cpp` | The island from its Tiled map: collision, props, foam, trees and their falling leaves |
| `hud.cpp` | The screens on the engine's UI layer: HUD, level-up cards and their animations, menus and settings |
| `combat.hpp` | What the systems share: damage, sounds and the arrows' hits |
| `balance.hpp` | The numbers: upgrades with their rarity and what their levels add up to, weapons, the crowd |
| `offer.hpp`, `items.hpp`, `status.hpp` | The level-up draw, the items' odds and times, the statuses; each tested on its own (`*_test.cpp`) |
| `sound.hpp` | The tones that make more sounds of a few samples, kept from ever being shrill or muddy (`sound_test.cpp`) |
| `art.cpp` | Loads `assets/`; makes the light effects, the chief's roar and the music in code |
| `shaders/` | The game's own materials: the burning frame of an EPIC card, the fog, swaying plants, glints on the sea, cloud shadows, felled goblins falling apart and the glint across a chest |
| `assets/` | Sprite sheets, animation clips, the map, UI, sounds, materials and the font (compiled to `.tfont` by the build), mounted as `assets://` |
| `art_source/` | `make_assets.py` builds `assets/tiny_swords/` from the art pack, `make_sounds.py` builds `assets/sounds/` from Kenney's packs |

The build copies `assets/` next to the executable and compiles `shaders/` into `assets/shaders/` there. A debug build hot reloads: while the game runs, edit a PNG or a clip and build the `teserra_lantern_rush_assets` target (or edit the copy next to the executable), and the change shows within half a second.

## Rebuilding the art

```
python art_source/make_assets.py <unpacked "Tiny Swords (Update 010)"> assets/tiny_swords map_preview.png
python art_source/make_sounds.py <folder with the packs' .ogg files> assets/sounds
```

The first needs Pillow, the second numpy and soundfile. The art pack is the download "TS_old version_CC0 Licensed" of [Tiny Swords](https://pixelfrog-assets.itch.io/tiny-swords).

## Credits

The art, the sound effects and the font are third-party and **not** covered by the repository's MIT license; see [THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md#lantern-rush-art-sounds-and-font).

- Art: [*Tiny Swords*](https://pixelfrog-assets.itch.io/tiny-swords) by Pixel Frog, the old version under CC0 1.0. It is used here for an example and tech demo, which the author was told about and had no objection to. The newer Tiny Swords packs have other terms and are not used.
- Font: *Zero Cool* by [GGBotNet](https://ggbot.net/fonts) (SIL Open Font License 1.1, `assets/fonts/License.txt`).
- Sound effects: Kenney's *Impact Sounds*, *RPG Audio* and *Music Jingles* (CC0).
