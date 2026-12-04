"""Lantern Rush's sound effects from Kenney's CC0 packs (#469): "Impact Sounds", "RPG Audio" and "Music Jingles".

Cuts the quiet lead off each, trims it to the length the game wants with a short fade, evens out the loudness
and writes mono OGG files into assets/sounds/. Needs numpy and soundfile.

    python make_sounds.py <folder with the packs' .ogg files> <assets/sounds>
"""

import pathlib
import sys

import numpy as np
import soundfile as sf

# name the game loads: (file in the packs, longest seconds, peak after evening out)
SOUNDS = {
    "shoot_1": ("knife_slice_2", 0.22, 0.55),
    "shoot_2": ("knife_slice", 0.22, 0.55),
    "hit_1": ("impact_punch_medium_000", 0.25, 0.7),
    "hit_2": ("impact_punch_medium_001", 0.25, 0.7),
    "hit_3": ("impact_punch_medium_002", 0.25, 0.7),
    "death_1": ("impact_soft_heavy_000", 0.4, 0.8),
    "death_2": ("impact_soft_heavy_001", 0.4, 0.8),
    "death_3": ("impact_soft_heavy_002", 0.4, 0.8),
    "hurt_1": ("impact_punch_heavy_000", 0.45, 0.9),
    "hurt_2": ("impact_punch_heavy_001", 0.45, 0.9),
    "pickup_1": ("handle_coins_2", 0.3, 0.55),
    "pickup_2": ("handle_coins", 0.3, 0.55),
    "pulse": ("impact_bell_heavy_000", 1.2, 0.6),
    "blast": ("impact_wood_medium_000", 0.35, 0.9),
    "chest": ("door_open_1", 0.7, 0.7),
    "latch": ("metal_latch", 0.25, 0.6),
    "card": ("book_flip_1", 0.35, 0.7),
    "step_1": ("footstep_grass_000", 0.18, 0.5),
    "step_2": ("footstep_grass_001", 0.18, 0.5),
    "step_3": ("footstep_grass_002", 0.18, 0.5),
    "step_4": ("footstep_grass_003", 0.18, 0.5),
    "step_5": ("footstep_grass_004", 0.18, 0.5),
    "rustle": ("cloth_2", 0.35, 0.5),
    "dash": ("cloth_1", 0.3, 0.8),
    "level_up": ("jingles_pizzi_10", 1.0, 0.8),
    "item": ("jingles_pizzi_16", 0.6, 0.7),
    "rare_offer": ("jingles_steel_10", 1.1, 0.8),
    "epic_offer": ("jingles_steel_2", 1.5, 0.9),
}


def main():
    packs, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    for name, (source, seconds, peak) in SOUNDS.items():
        data, rate = sf.read(str(packs / f"{source}.ogg"), dtype="float32", always_2d=True)
        mono = data.mean(axis=1)
        loud = np.flatnonzero(np.abs(mono) > 0.04 * np.abs(mono).max())
        mono = mono[max(0, loud[0] - int(0.002 * rate)):][: int(seconds * rate)].copy()
        fade = min(len(mono), int(0.04 * rate))
        mono[-fade:] *= np.linspace(1.0, 0.0, fade, dtype="float32")
        mono *= peak / max(float(np.abs(mono).max()), 1e-6)
        sf.write(str(out / f"{name}.ogg"), mono, rate, format="OGG", subtype="VORBIS")
    print(len(SOUNDS), "sounds")


if __name__ == "__main__":
    main()
