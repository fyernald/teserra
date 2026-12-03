# Lantern Rush

The engine's showcase game: an original survivors-like built only on Teserra's public API. Shades pour out of the dark toward the lantern bearer, whose lantern fires at the nearest one on its own. Banished shades drop coins of XP, and every level offers a choice of upgrades. Survive as long as you can.

| Key | Action |
|---|---|
| Enter (gamepad: Start) | Begin, resume, or try again |
| WASD / arrows (left stick) | Move |
| 1, 2, 3 (X, A, B) | Choose an upgrade |
| Esc (Back, Start) | Pause; quits from the title and game-over screens |
| M | Music on or off |
| ` | Debug UI |

`--autoplay` runs a demo (the bearer wanders, cannot die and has every weapon), `--stress N` keeps N shades alive and logs the frame time, `--frames N --hidden-window` is the smoke run.

## Files

| | |
|---|---|
| `main.cpp` | The App, the input and the flow between title, round, level-up and game over |
| `gameplay.cpp` | Components and systems: the rules |
| `balance.hpp` | The numbers: upgrades with their rarity and maximum levels, weapons, the crowd |
| `offer.hpp` | The level-up draw by rarity; `offer_test.cpp` checks it |
| `art.cpp` | Loads `assets/`; makes the light effects, the Shade Lord's roar and the music in code |
| `assets/` | Sprite sheets (`.sheet.json`), animation clips (`.anim.json`), floor tiles and sounds, mounted as `assets://` |
| `art_source/` | Aseprite sources of the bearer |

The build copies `assets/` next to the executable. A debug build hot reloads it: while the game runs, edit a PNG or a clip and build the `teserra_lantern_rush_assets` target (or edit the copy next to the executable), and the change shows within half a second. Retime a walk cycle in `assets/sprites/bearer_walk_*.anim.json`.

## Credits

The art and the sound effects are third-party and **not** covered by the repository's MIT license; see [THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md#lantern-rush-art-and-sounds).

- Monsters, coin and floor tiles: *2D Pixel Dungeon Asset Pack* by Pixel_Poem.
- The bearer: an imported character pack (source to be added).
- Sound effects: Kenney's *Interface Sounds* (CC0).
