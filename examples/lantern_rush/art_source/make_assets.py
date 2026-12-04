#!/usr/bin/env python3
"""Builds Lantern Rush's art and its arena from the Tiny Swords pack (Pixel Frog, the CC0 old version).

    python make_assets.py <path to "Tiny Swords (Update 010)"> [<output directory> [<map preview.png>]]

Writes sprites/, ui/ and maps/ under the output directory (default: ../assets/tiny_swords). Needs Pillow. The arena is
generated from a fixed seed, so the same pack gives the same files; maps/arena.tmj opens in Tiled and can be
edited there instead (running this again overwrites it).
"""

import json
import random
import sys
from collections import deque
from pathlib import Path

from PIL import Image, ImageDraw

CELL = 64  # texels of a tile, and of a world unit

# --- sheets ------------------------------------------------------------------------------------------------


def frames_of(path, width, height=None, row=0, count=None, start=0):
    """The frames of one row of a strip or grid."""
    image = Image.open(path).convert("RGBA")
    height = height or width
    count = count or image.width // width
    return [image.crop(((start + i) * width, row * height, (start + i + 1) * width, (row + 1) * height))
            for i in range(count)]


def solid_box(image):
    return image.getchannel("A").point(lambda a: 255 if a > 8 else 0).getbbox()


def centered(frames, anchor):
    """Crops frames to one box centered on `anchor`, so a sprite with pivot {0.5, 0.5} stands on it."""
    half_x = half_y = 1
    for frame in frames:
        box = solid_box(frame)
        if box:
            half_x = max(half_x, anchor[0] - box[0], box[2] - anchor[0])
            half_y = max(half_y, anchor[1] - box[1], box[3] - anchor[1])
    return [frame.crop((anchor[0] - half_x, anchor[1] - half_y, anchor[0] + half_x, anchor[1] + half_y))
            for frame in frames]


class Sheet:
    """Regions packed in shelves into one texture, written as <name>.png and <name>.sheet.json."""

    def __init__(self, name, width=2048):
        self.name, self.width = name, width
        self.items = []

    def add(self, region, image):
        self.items.append((region, image))

    def add_strip(self, prefix, frames):
        for index, frame in enumerate(frames):
            self.add(f"{prefix}_{index:02d}", frame)

    def write(self, folder):
        regions, places = [], []
        x = y = shelf = 0
        for name, image in self.items:
            if x + image.width + 2 > self.width:
                x, y, shelf = 0, y + shelf, 0
            places.append((x + 1, y + 1))
            regions.append({"name": name, "position": [x + 1, y + 1], "size": [image.width, image.height]})
            x += image.width + 2
            shelf = max(shelf, image.height + 2)
        texture = Image.new("RGBA", (self.width, y + shelf), (0, 0, 0, 0))
        for (_, image), place in zip(self.items, places):
            texture.paste(image, place)
        texture.save(folder / f"{self.name}.png", optimize=True)
        document = {"texture": f"{self.name}.png", "pixelsPerUnit": CELL, "regions": regions}
        (folder / f"{self.name}.sheet.json").write_text(json.dumps(document) + "\n", encoding="utf-8")


def clip(folder, name, sheet, prefix, fps, mode="loop"):
    document = {"sheet": f"{sheet}.sheet.json", "prefix": f"{prefix}_", "fps": fps}
    if mode != "loop":
        document["mode"] = mode
    (folder / f"{name}.anim.json").write_text(json.dumps(document) + "\n", encoding="utf-8")


def mirrored(frames):
    return [frame.transpose(Image.FLIP_LEFT_RIGHT) for frame in frames]


def make_units(pack, out):
    folder = out / "sprites"
    knight = Sheet("knight")
    archer = pack / "Factions/Knights/Troops/Archer/Blue/Archer_Blue.png"
    anchor = (96, 106)
    # Rows of the archer: idle, run, then shooting up, up-right, right, down-right and down.
    parts = {"idle": (0, 6), "run": (1, 6), "up": (2, 8), "upside": (3, 8), "side": (4, 8),
             "downside": (5, 8), "down": (6, 8)}
    strips = {name: frames_of(archer, 192, row=row, count=count) for name, (row, count) in parts.items()}
    every = [f for frames in strips.values() for f in frames]
    cropped = centered(every + mirrored(every), anchor)
    at = 0
    for facing in ("right", "left"):
        for name, frames in strips.items():
            knight.add_strip(f"{name}_{facing}", cropped[at:at + len(frames)])
            at += len(frames)
    dead = pack / "Factions/Knights/Troops/Dead/Dead.png"
    skull = centered(frames_of(dead, 128, row=0, count=7) + frames_of(dead, 128, row=1, count=7), (64, 75))
    knight.add_strip("death", skull)
    knight.write(folder)
    for facing in ("right", "left"):
        clip(folder, f"knight_idle_{facing}", "knight", f"idle_{facing}", 8)
        clip(folder, f"knight_run_{facing}", "knight", f"run_{facing}", 10)
        for name in ("up", "upside", "side", "downside", "down"):
            clip(folder, f"knight_shoot_{name}_{facing}", "knight", f"{name}_{facing}", 24, "once")
    clip(folder, "knight_death", "knight", "death", 12, "once")

    goblins = Sheet("goblins")
    troops = pack / "Factions/Goblins/Troops"
    kinds = {
        # name: (sheet, frame size, anchor, (idle row, count), (run row, count), (attack row, count))
        "torch": (troops / "Torch/Red/Torch_Red.png", 192, (96, 106), (0, 7), (1, 6), (2, 6)),
        "tnt": (troops / "TNT/Red/TNT_Red.png", 192, (96, 106), (0, 6), (1, 6), (2, 7)),
        "barrel": (troops / "Barrel/Red/Barrel_Red.png", 128, (64, 75), (0, 1), (3, 6), (4, 3)),
        "chief": (troops / "Torch/Purple/Torch_Purple.png", 192, (96, 106), (0, 7), (1, 6), (2, 6)),
    }
    for name, (path, size, anchor, *rows) in kinds.items():
        strips = [frames_of(path, size, row=row, count=count) for row, count in rows]
        every = [f for frames in strips for f in frames]
        cropped = centered(every + mirrored(every), anchor)
        at = 0
        for facing in ("right", "left"):
            for action, frames in zip(("idle", "run", "attack"), strips):
                goblins.add_strip(f"{name}_{action}_{facing}", cropped[at:at + len(frames)])
                clip(folder, f"{name}_{action}_{facing}", "goblins", f"{name}_{action}_{facing}",
                     9 if action != "attack" else 12)
                at += len(frames)
    goblins.write(folder)

    effects = Sheet("effects")
    effects.add_strip("fire", centered(frames_of(pack / "Effects/Fire/Fire.png", 128), (64, 80)))
    effects.add_strip("boom", centered(frames_of(pack / "Effects/Explosion/Explosions.png", 192), (96, 96)))
    effects.add_strip("skull", skull)
    arrow = Image.open(pack / "Factions/Knights/Troops/Archer/Arrow/Arrow.png").convert("RGBA")
    effects.add("arrow", arrow.crop((0, 0, 64, 64)))
    for name, path in (("gold", "Resources/Resources/G_Idle.png"), ("meat", "Resources/Resources/M_Idle.png")):
        image = Image.open(pack / path).convert("RGBA")
        effects.add(name, image.crop(solid_box(image)))
    effects.write(folder)
    clip(folder, "fire", "effects", "fire", 12)
    clip(folder, "boom", "effects", "boom", 16, "once")
    clip(folder, "skull", "effects", "skull", 14, "once")


def make_world(pack, out):
    """The scenery: foam, water rocks, trees, buildings and decorations. Returns each prop's pivot."""
    folder = out / "sprites"
    world = Sheet("world")
    pivots = {}

    world.add_strip("foam", frames_of(pack / "Terrain/Water/Foam/Foam.png", 192))
    clip(folder, "foam", "world", "foam", 9)
    for i in range(1, 5):
        world.add_strip(f"rock{i}", centered(frames_of(pack / f"Terrain/Water/Rocks/Rocks_0{i}.png", 128), (64, 64)))
        clip(folder, f"rock{i}", "world", f"rock{i}", 8)
        pivots[f"rock{i}"] = (0.5, 0.5)

    def standing(name, frames, anchor):
        """A prop that stands on `anchor`: cropped to its content, with the pivot there."""
        box = None
        for frame in frames:
            found = solid_box(frame)
            box = found if box is None else (min(box[0], found[0]), min(box[1], found[1]),
                                             max(box[2], found[2]), max(box[3], found[3]))
        pivots[name] = (round((anchor[0] - box[0]) / (box[2] - box[0]), 4),
                        round((anchor[1] - box[1]) / (box[3] - box[1]), 4))
        return [frame.crop(box) for frame in frames]

    tree = pack / "Resources/Trees/Tree.png"
    sway = frames_of(tree, 192, row=0, count=4) + frames_of(tree, 192, row=1, count=2)
    # A tree shakes once when something brushes past, and ends as it began.
    world.add_strip("tree", standing("tree", sway + [sway[0]], (96, 162)))
    clip(folder, "tree", "world", "tree", 12, "once")

    # The sheep: both its clips cropped alike, so switching between them does not move it.
    sheep = pack / "Resources/Sheep/HappySheep_All.png"
    flock = standing("sheep", frames_of(sheep, 128, row=0) + frames_of(sheep, 128, row=1, count=6), (64, 88))
    world.add_strip("sheep_idle", flock[:8])
    world.add_strip("sheep_bounce", flock[8:])
    clip(folder, "sheep_idle", "world", "sheep_idle", 8)
    clip(folder, "sheep_bounce", "world", "sheep_bounce", 12)
    barrel = frames_of(pack / "Factions/Goblins/Troops/Barrel/Red/Barrel_Red.png", 128, row=0, count=1)
    world.add("barrel_00", standing("barrel", barrel, (64, 90))[0])

    stills = {
        # name: (file, anchor): the anchor is the middle of the cells the prop blocks.
        "house": ("Factions/Goblins/Buildings/Wood_House/Goblin_House.png", (64, 134)),
        "ruin": ("Factions/Goblins/Buildings/Wood_House/Goblin_House_Destroyed.png", (64, 134)),
        "home": ("Factions/Knights/Buildings/House/House_Blue.png", (64, 134)),
        "tower": ("Factions/Knights/Buildings/Tower/Tower_Blue.png", (64, 190)),
        "castle": ("Factions/Knights/Buildings/Castle/Castle_Blue.png", (160, 160)),
    }
    # The gold mines are the island's shrines: dark while they rest, lit while they offer a blessing.
    mines = [Image.open(pack / f"Resources/Gold Mine/GoldMine_{state}.png").convert("RGBA")
             for state in ("Inactive", "Active")]
    both = standing("mine", mines, (96, 64))
    world.add("mine_00", both[0])
    world.add("mine_lit_00", both[1])
    pivots["mine_lit"] = pivots["mine"]
    stills.update({f"deco{i:02d}": (f"Deco/{i:02d}.png", None) for i in range(1, 19)})
    for name, (path, anchor) in stills.items():
        image = Image.open(pack / path).convert("RGBA")
        if anchor is None:  # a decoration stands near the bottom of its content
            box = solid_box(image)
            anchor = ((box[0] + box[2]) // 2, box[3] - min(20, (box[3] - box[1]) // 2))
        world.add(f"{name}_00", standing(name, [image], anchor)[0])
    world.write(folder)
    return pivots


# --- UI ----------------------------------------------------------------------------------------------------


def cropped(path):
    image = Image.open(path).convert("RGBA")
    return image.crop(solid_box(image))


def compact(image, border, middle=8):
    """A nine-slice with the corners as drawn and the stretched parts smoothed to their median colors, so the
    pack's hatching and speckles never smear when a panel grows. `border` is left, top, right, bottom."""
    left, top, right, bottom = border
    width, height = image.size

    def median(box):
        data = image.crop(box).tobytes()
        pixels = [data[i:i + 4] for i in range(0, len(data), 4)]
        return tuple(sorted(p[channel] for p in pixels)[len(pixels) // 2] for channel in range(4))

    out_width = left + middle + right
    out_height = top + (middle if top or bottom else height) + bottom
    out = Image.new("RGBA", (out_width, out_height), (0, 0, 0, 0))
    across = (left, left + middle)  # the stretched columns of the output
    down = (top, out_height - bottom)
    corners = (((0, 0), (0, 0, left, top)), ((across[1], 0), (width - right, 0, width, top)),
               ((0, down[1]), (0, height - bottom, left, height)),
               ((across[1], down[1]), (width - right, height - bottom, width, height)))
    if top or bottom:
        for place, box in corners:
            out.paste(image.crop(box), place)
    else:  # a three-slice: the whole ends
        out.paste(image.crop((0, 0, left, height)), (0, 0))
        out.paste(image.crop((width - right, 0, width, height)), (across[1], 0))
    rows = range(height) if not (top or bottom) else None
    for y in range(out_height):  # the top and bottom edges, or every row of a three-slice
        if rows is None and down[0] <= y < down[1]:
            continue
        source = y if rows is not None or y < top else height - (out_height - y)
        color = median((left, source, width - right, source + 1))
        for x in range(*across):
            out.putpixel((x, y), color)
    if rows is None:
        for x in range(out_width):  # the left and right edges
            if across[0] <= x < across[1]:
                continue
            source = x if x < left else width - (out_width - x)
            color = median((source, top, source + 1, height - bottom))
            for y in range(*down):
                out.putpixel((x, y), color)
        color = median((left, top, width - right, height - bottom))
        for y in range(*down):
            for x in range(*across):
                out.putpixel((x, y), color)
    return out


def make_ui(pack, out):
    folder = out / "ui"
    ui = pack / "UI"
    # The borders are hud.cpp's kPanelBorder, kButtonBorder and kRibbonBorder.
    slices = {
        "panel": ("Banners/Carved_9Slides.png", (28, 28, 28, 28)),
        "button": ("Buttons/Button_Blue_9Slides.png", (36, 36, 36, 40)),
        "button_selected": ("Buttons/Button_Hover_9Slides.png", (36, 36, 36, 40)),
        "button_pressed": ("Buttons/Button_Blue_9Slides_Pressed.png", (36, 36, 36, 40)),
    }
    for name, (path, border) in slices.items():
        compact(cropped(ui / path), border).save(folder / f"{name}.png", optimize=True)
    for color in ("Blue", "Red", "Yellow"):
        image = Image.open(ui / f"Ribbons/Ribbon_{color}_3Slides.png").convert("RGBA")
        compact(image, (64, 0, 64, 0)).save(folder / f"ribbon_{color.lower()}.png", optimize=True)

    for name, path in (("pause", "Buttons/Button_Blue.png"), ("pause_selected", "Buttons/Button_Hover.png")):
        image = Image.open(ui / path).convert("RGBA")
        draw = ImageDraw.Draw(image)
        for x in (23, 35):
            draw.rectangle((x, 19, x + 6, 41), fill=(30, 38, 62, 255))
        image.save(folder / f"{name}.png", optimize=True)

    # The upgrades' icons, put together from the pack's pieces.
    def solid(path, frame=None):
        image = Image.open(pack / path).convert("RGBA")
        if frame:
            image = image.crop(frame)
        return image.crop(solid_box(image))

    def icon(name, *layers):
        canvas = Image.new("RGBA", (96, 96), (0, 0, 0, 0))
        for image, (x, y), angle, width in layers:
            scaled = image.resize((width, max(1, round(image.height * width / image.width))), Image.NEAREST)
            turned = scaled.rotate(angle, Image.NEAREST, expand=True)
            canvas.alpha_composite(turned, (x - turned.width // 2, y - turned.height // 2))
        canvas.save(folder / f"icon_{name}.png", optimize=True)

    arrow = solid("Factions/Knights/Troops/Archer/Arrow/Arrow.png", (0, 0, 64, 64))
    fire = solid("Effects/Fire/Fire.png", (0, 0, 128, 128))
    boom = solid("Effects/Explosion/Explosions.png", (2 * 192, 0, 3 * 192, 192))
    gold = solid("Resources/Resources/G_Idle.png")
    meat = solid("Resources/Resources/M_Idle.png")
    run = solid("Factions/Knights/Troops/Pawn/Blue/Pawn_Blue.png", (192, 192, 384, 384))
    icon("damage", (arrow, (48, 48), 45, 90), (fire, (66, 30), 0, 34))
    icon("fire_rate", (arrow, (40, 30), 0, 66), (arrow, (56, 48), 0, 66), (arrow, (40, 66), 0, 66))
    icon("bolt", (arrow, (48, 22), 28, 78), (arrow, (50, 48), 0, 78), (arrow, (48, 74), -28, 78))
    icon("speed", (run, (48, 48), 0, 76))
    icon("reach", (gold, (48, 48), 0, 78))
    icon("pierce", (meat, (34, 52), 0, 36), (meat, (62, 44), 0, 36), (arrow, (48, 48), 12, 94))
    icon("vigor", (meat, (48, 48), 0, 78))
    icon("embers", (fire, (48, 48), 0, 58))
    icon("pulse", (boom, (48, 48), 0, 92))

    # The elements and the newer cards: the pack's pieces in their colors, with a few drawn pixel marks.
    def tinted(image, rgb):
        bands = image.split()
        colored = [band.point(lambda value, scale=scale: round(value * scale / 255)) for band, scale in zip(bands, rgb)]
        return Image.merge("RGBA", (*colored, bands[3]))

    def mark(rows, color):
        """A tiny image from text: '#' is `color` with a dark outline around the shape."""
        size = (len(rows[0]) + 2, len(rows) + 2)
        image = Image.new("RGBA", size, (0, 0, 0, 0))
        filled = {(x + 1, y + 1) for y, row in enumerate(rows) for x, cell in enumerate(row) if cell == "#"}
        for x, y in filled:
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                if (x + dx, y + dy) not in filled:
                    image.putpixel((x + dx, y + dy), (30, 38, 62, 255))
        for cell in filled:
            image.putpixel(cell, (*color, 255))
        return image

    drop = mark(["...#...", "...#...", "..###..", ".#####.", "#######", "#######", ".#####.", "..###.."], (110, 220, 60))
    flake = mark(["....#....", ".#..#..#.", "..#.#.#..", "...###...", "#########", "...###...", "..#.#.#..",
                  ".#..#..#.", "....#...."], (190, 235, 255))
    bolt = mark(["....###.", "...###..", "..###...", ".######.", "...###..", "..###...", ".##.....", "##......"],
                (255, 225, 70))
    heart = mark([".##...##.", "####.####", "#########", "#########", ".#######.", "..#####..", "...###...",
                  "....#...."], (230, 60, 70))
    ring = mark(["...#####...", ".##.....##.", ".#.......#.", "#.........#", "#.........#", "#.........#",
                 ".#.......#.", ".##.....##.", "...#####..."], (255, 150, 40))

    icon("venom", (tinted(arrow, (140, 255, 90)), (42, 54), 45, 84), (drop, (68, 30), 0, 36))
    icon("frost", (tinted(arrow, (150, 215, 255)), (42, 54), 45, 84), (flake, (66, 30), 0, 44))
    icon("blaze", (tinted(arrow, (255, 150, 60)), (42, 54), 45, 84), (fire, (66, 30), 0, 42))
    icon("storm", (tinted(arrow, (255, 235, 110)), (42, 54), 45, 84), (bolt, (66, 30), 0, 40))
    icon("strike", (bolt, (30, 40), 0, 40), (bolt, (62, 56), 0, 54))
    icon("aura", (ring, (48, 48), 0, 90), (run, (48, 48), 0, 44))
    icon("ricochet", (arrow, (34, 34), -40, 62), (arrow, (62, 62), 40, 62))
    icon("knockback", (boom, (62, 40), 0, 56), (arrow, (36, 58), 25, 72))
    icon("leech", (heart, (48, 46), 0, 72), (arrow, (48, 70), 0, 56))
    icon("might", (tinted(arrow, (255, 120, 100)), (48, 48), 90, 84), (arrow, (24, 56), 90, 52),
         (arrow, (72, 56), 90, 52))

    # The island's chests and items (#464): the chests and the trinkets drawn here, in a few pixels each.
    def drawn(rows, palette):
        """An image from text, each letter a color of `palette`, '.' clear."""
        image = Image.new("RGBA", (len(rows[0]), len(rows)), (0, 0, 0, 0))
        for y, row in enumerate(rows):
            for x, cell in enumerate(row):
                if cell != ".":
                    image.putpixel((x, y), (*palette[cell], 255))
        return image

    def save_item(name, image, size=64):
        """Centered in a square of `size`, scaled up by a whole factor."""
        factor = max(1, size // max(image.size))
        scaled = image.resize((image.width * factor, image.height * factor), Image.NEAREST)
        canvas = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        canvas.alpha_composite(scaled, ((size - scaled.width) // 2, (size - scaled.height) // 2))
        canvas.save(folder / f"{name}.png", optimize=True)

    chest = [
        "...oooooooooo...",
        "..oWWWWGGWWWWo..",
        ".oWwwwwGGwwwwWo.",
        ".oWwwwwGGwwwwWo.",
        ".oGGGGGGGGGGGGo.",
        ".oWWWWogGoWWWWo.",
        ".oWwwwogGowwwWo.",
        ".oWwwwwoowwwwWo.",
        ".oWwwwwGGwwwwWo.",
        ".oWWWWWGGWWWWWo.",
        ".oGGGGGGGGGGGGo.",
        "..oooooooooooo..",
    ]
    wood = {"o": (30, 38, 62), "W": (150, 92, 52), "w": (188, 122, 66), "G": (240, 196, 72), "g": (255, 236, 150)}
    save_item("chest", drawn(chest, wood))
    save_item("chest_boss", drawn(chest, {**wood, "W": (96, 52, 128), "w": (132, 76, 170)}))
    magnet = drawn([
        "..oooooo..",
        ".oRRRRRRo.",
        "oRRRRRRRRo",
        "oRRooooRRo",
        "oRRo..oRRo",
        "oRRo..oRRo",
        "oRRo..oRRo",
        "oSSo..oSSo",
        "oSSo..oSSo",
        ".oo....oo.",
    ], {"o": (30, 38, 62), "R": (220, 60, 70), "S": (220, 228, 236)})
    save_item("item_magnet", magnet)
    save_item("item_bracelet", drawn([
        "...oooooo...",
        "..oGGGGGGo..",
        ".oGGooooGGo.",
        "oGGo....oGGo",
        "oGo......oGo",
        "oGo......oGo",
        "oGGo....oGGo",
        ".oGGooooGGo.",
        "..oGGRRGGo..",
        "...oRrrRo...",
        "....oooo....",
    ], {"o": (30, 38, 62), "G": (240, 196, 72), "R": (220, 60, 70), "r": (255, 150, 150)}))
    save_item("item_boots", drawn([
        "..oooo......",
        "..oBBo......",
        "..oBbo...ss.",
        "..oBbo......",
        "..oBBo..sss.",
        "..oBBooo....",
        ".oBBBBBBoo..",
        "oBBBbbbBBBo.",
        "oDDDDDDDDDo.",
        ".ooooooooo..",
    ], {"o": (30, 38, 62), "B": (150, 92, 52), "b": (188, 122, 66), "D": (96, 56, 34), "s": (225, 240, 255)}))

    # Meat and the quiver's arrows are the pack's.
    for name, layers in (("item_meat", [(meat, (32, 32), 0, 58)]),
                         ("item_quiver", [(arrow, (24, 34), 70, 56), (arrow, (34, 32), 90, 56),
                                          (arrow, (44, 34), 110, 56)])):
        canvas = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
        for image, (x, y), angle, width in layers:
            scaled = image.resize((width, max(1, round(image.height * width / image.width))), Image.NEAREST)
            turned = scaled.rotate(angle, Image.NEAREST, expand=True)
            canvas.alpha_composite(turned, (x - turned.width // 2, y - turned.height // 2))
        canvas.save(folder / f"{name}.png", optimize=True)


# --- the arena ---------------------------------------------------------------------------------------------

WIDTH, HEIGHT = 256, 192  # cells
MARGIN, SPACING, COLUMNS = 1, 2, 8
GRASS, SAND, CLIFF, WALL, WATER = 0, 4, 32, 36, 37  # first tile ids in the atlas


def make_tiles(pack, folder):
    """The atlas: the pack's flat and elevated ground, and the two invisible blocking tiles, each with its
    edge repeated into the spacing so that neighbors never bleed in."""
    flat = Image.open(pack / "Terrain/Ground/Tilemap_Flat.png").convert("RGBA")
    high = Image.open(pack / "Terrain/Ground/Tilemap_Elevation.png").convert("RGBA")
    rows = 10
    cells = {}
    for row in range(4):
        for column in range(4):
            cells[row * COLUMNS + column] = flat.crop((column * CELL, row * CELL, (column + 1) * CELL, (row + 1) * CELL))
            x = (column + 5) * CELL
            cells[row * COLUMNS + 4 + column] = flat.crop((x, row * CELL, x + CELL, (row + 1) * CELL))
    for row in range(6):
        for column in range(4):
            cells[(row + 4) * COLUMNS + column] = high.crop((column * CELL, row * CELL, (column + 1) * CELL, (row + 1) * CELL))
    for tile in (WALL, WATER):
        cells[tile] = Image.new("RGBA", (CELL, CELL), (0, 0, 0, 0))
    step = CELL + SPACING
    atlas = Image.new("RGBA", (COLUMNS * step, rows * step), (0, 0, 0, 0))
    for tile, image in cells.items():
        x, y = MARGIN + (tile % COLUMNS) * step, MARGIN + (tile // COLUMNS) * step
        atlas.paste(image, (x, y))
        atlas.paste(image.crop((0, 0, CELL, 1)), (x, y - 1))
        atlas.paste(image.crop((0, CELL - 1, CELL, CELL)), (x, y + CELL))
        atlas.paste(image.crop((0, 0, 1, CELL)), (x - 1, y))
        atlas.paste(image.crop((CELL - 1, 0, CELL, CELL)), (x + CELL, y))
    atlas.save(folder / "tiles.png", optimize=True)
    return {"name": "terrain", "firstgid": 1, "image": "tiles.png", "imagewidth": atlas.width,
            "imageheight": atlas.height, "tilewidth": CELL, "tileheight": CELL, "margin": MARGIN,
            "spacing": SPACING, "columns": COLUMNS, "tilecount": COLUMNS * rows,
            "tiles": [{"id": tile, "properties": [{"name": "solid", "type": "bool", "value": True}]}
                      for tile in (WALL, WATER)]}


def autotile(cells, x, y):
    """The (column, row) of a 4 x 4 block of edge pieces for the cell (x, y), +y up."""
    west, east = (x - 1, y) in cells, (x + 1, y) in cells
    north, south = (x, y + 1) in cells, (x, y - 1) in cells
    column = 1 if west and east else 0 if east else 2 if west else 3
    row = 1 if north and south else 0 if south else 2 if north else 3
    return column, row


def around(x, y, reach=1):
    return [(x + dx, y + dy) for dx in range(-reach, reach + 1) for dy in range(-reach, reach + 1)]


def island(rng):
    """Land on a half-size grid, so that nothing is thinner than two cells: a wavy rounded rectangle with a
    few ponds."""
    half_w, half_h = WIDTH // 2, HEIGHT // 2
    waves = [(rng.uniform(0.15, 0.55), rng.uniform(0, 6.28), rng.uniform(0.6, 1.3)) for _ in range(3)]

    def wobble(t):
        import math
        return sum(a * math.sin(t * f + p) for f, p, a in waves)

    land = set()
    for x in range(half_w):
        for y in range(half_h):
            inset_x = 3.2 + wobble(y)
            inset_y = 3.0 + wobble(x + 17)
            if inset_x <= x < half_w - inset_x and inset_y <= y < half_h - inset_y:
                land.add((x, y))
    for corner_x in (4, half_w - 5):  # round the corners
        for corner_y in (4, half_h - 5):
            for x, y in around(corner_x, corner_y, 2):
                if abs(x - corner_x) + abs(y - corner_y) >= 2 and (x < corner_x) == (corner_x < half_w / 2) \
                        and (y < corner_y) == (corner_y < half_h / 2):
                    land.discard((x, y))
    ponds = []
    while len(ponds) < 18:  # ponds and lakes, none by the start, none touching
        cx, cy = rng.uniform(10, half_w - 10), rng.uniform(9, half_h - 9)
        rx, ry = rng.uniform(2.2, 6.0), rng.uniform(1.8, 4.0)
        if (abs(cx - half_w / 2) < 14 and abs(cy - half_h / 2) < 11) or any(
                abs(cx - a) < rx + c + 5 and abs(cy - b) < ry + d + 4 for a, b, c, d in ponds):
            continue
        ponds.append((cx, cy, rx, ry))
    # Bays bite into the coast, so it does not read as a rectangle.
    bays = []
    for side in range(4):
        for _ in range(3):
            along = rng.uniform(0.15, 0.85)
            rx, ry = rng.uniform(5.0, 11.0), rng.uniform(4.0, 8.0)
            if side < 2:
                bays.append((half_w * along, 2.0 if side == 0 else half_h - 3.0, rx, ry))
            else:
                bays.append((2.0 if side == 2 else half_w - 3.0, half_h * along, ry, rx))
    for cx, cy, rx, ry in ponds + bays:
        for x in range(half_w):
            for y in range(half_h):
                if ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2 <= 1.0:
                    land.discard((x, y))
    for _ in range(3):  # no single tongues of land
        land = {(x, y) for x, y in land
                if sum(n in land for n in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1))) >= 2}
    return {(x * 2 + dx, y * 2 + dy) for x, y in land for dx in (0, 1) for dy in (0, 1)}


class Arena:
    def __init__(self, seed):
        self.rng = random.Random(seed)
        self.land = island(self.rng)
        self.water = {(x, y) for x in range(WIDTH) for y in range(HEIGHT)} - self.land
        self.walls = set()  # blocked by something standing there
        self.cliffs = {}  # cell -> atlas tile
        self.sand = set()
        self.props = []  # (name, x, y in cells with +y up, clip or None)
        self.spawn = (WIDTH / 2, HEIGHT / 2)

    def room(self, cells, gap):
        """Whether `cells` are on land and keep `gap` free cells to the coast, other obstacles and the
        start."""
        for x, y in cells:
            if (x, y) not in self.land or abs(x - WIDTH / 2) + abs(y - HEIGHT / 2) < 9:
                return False
            if any(n not in self.land or n in self.walls for n in around(x, y, gap)):
                return False
        return True

    def block(self, x0, y0, w, h, gap):
        cells = [(x, y) for x in range(x0, x0 + w) for y in range(y0, y0 + h)]
        if not self.room(cells, gap):
            return None
        self.walls.update(cells)
        return cells

    def place(self, count, tries, w, h, gap, where=None):
        placed = []
        for _ in range(tries):
            if len(placed) >= count:
                break
            x0, y0 = self.rng.randrange(WIDTH - w), self.rng.randrange(HEIGHT - h)
            if where and not where(x0, y0):
                continue
            if self.block(x0, y0, w, h, gap):
                placed.append((x0, y0))
        return placed

    def plateau(self, w, h):
        """A raised block of stone: its top, and the cliff face below it."""
        for x0, y0 in self.place(1, 400, w, h + 1, 3):
            top = {(x, y) for x in range(x0, x0 + w) for y in range(y0 + 1, y0 + 1 + h)}
            for x, y in top:
                column, row = autotile(top, x, y)
                row = 4 if h == 1 else min(row, 2)
                self.cliffs[(x, y)] = CLIFF + row * COLUMNS + column
            for x in range(x0, x0 + w):
                column = autotile(top, x, y0 + 1)[0]
                self.cliffs[(x, y0)] = CLIFF + (5 if h == 1 else 3) * COLUMNS + column

    def building(self, name, w, h, where=None):
        for x0, y0 in self.place(1, 600, w, h, 3, where):
            self.props.append((name, x0 + w / 2, y0 + h / 2, None))

    def forest(self, trees):
        for _ in range(200):
            cx, cy = self.rng.randrange(8, WIDTH - 8), self.rng.randrange(8, HEIGHT - 8)
            if not self.room([(cx, cy)], 4):
                continue
            grown = [(cx, cy)]
            for _ in range(60):
                if len(grown) >= trees:
                    break
                x, y = cx + self.rng.randrange(-4, 5), cy + self.rng.randrange(-3, 4)
                # Two cells apart: a goblin slips between the trunks, a wall of them never closes.
                if all(max(abs(x - a), abs(y - b)) >= 2 for a, b in grown) and (x, y) in self.land \
                        and all(n in self.land and n not in self.walls for n in around(x, y, 2)):
                    grown.append((x, y))
            for x, y in grown:
                self.walls.add((x, y))
                self.props.append(("tree", x + 0.5, y + 0.5, "tree"))
            return

    def build(self):
        self.building("castle", 5, 2, lambda x, y: y > HEIGHT * 0.66 and WIDTH * 0.35 < x < WIDTH * 0.6)
        for _ in range(7):
            self.building("tower", 2, 2)
        # Villages spread over the island, and homes of their own in the west.
        for cx, cy, names in ((0.72, 0.3, ("house", "house", "house", "ruin", "ruin")),
                              (0.2, 0.22, ("house", "house", "ruin")),
                              (0.8, 0.76, ("house", "house", "house", "ruin")),
                              (0.5, 0.14, ("ruin", "ruin", "ruin", "house"))):
            camp = (WIDTH * cx, HEIGHT * cy)
            for name in names:
                self.building(name, 2, 2, lambda x, y: abs(x - camp[0]) < 11 and abs(y - camp[1]) < 9)
        for _ in range(6):
            self.building("home", 2, 2, lambda x, y: x < WIDTH * 0.4 and y > HEIGHT * 0.4)
        for w, h in ((6, 3), (5, 2), (4, 3), (7, 1), (3, 2), (4, 2), (3, 3), (5, 1), (3, 1)) * 6:
            self.plateau(w, h)
        for trees in (6, 5, 4, 4, 3, 3, 2, 2) * 3:
            self.forest(trees)
        for x, y in self.place(150, 8000, 1, 1, 3):
            self.props.append(("deco06", x + 0.5, y + 0.5, None))  # a boulder
        self.building("mine", 3, 2, lambda x, y: x < WIDTH / 2 and y < HEIGHT / 2)  # one in each quarter
        self.building("mine", 3, 2, lambda x, y: x >= WIDTH / 2 and y < HEIGHT / 2)
        self.building("mine", 3, 2, lambda x, y: x < WIDTH / 2 and y >= HEIGHT / 2)
        self.building("mine", 3, 2, lambda x, y: x >= WIDTH / 2 and y >= HEIGHT / 2)
        for _ in range(4):
            self.building("mine", 3, 2)
        self.walls -= self.water
        self.open_up()
        self.beaches()
        self.scenery()
        self.creatures()
        return self

    def open_up(self):
        """Every free cell can be walked to from the start."""
        start = (WIDTH // 2, HEIGHT // 2)
        free = self.land - self.walls
        reached, queue = {start}, deque([start])
        while queue:
            x, y = queue.popleft()
            for n in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                if n in free and n not in reached:
                    reached.add(n)
                    queue.append(n)
        lost = free - reached
        assert not lost, f"{len(lost)} cells cannot be reached, e.g. {sorted(lost)[:4]}"

    def beaches(self):
        patches = [(WIDTH // 2, HEIGHT // 2, 6, 4)]  # one by the start
        patches += [(self.rng.randrange(8, WIDTH - 8), self.rng.randrange(8, HEIGHT - 8),
                     self.rng.randrange(4, 9), self.rng.randrange(3, 7)) for _ in range(28)]
        for cx, cy, rx, ry in patches:
            for x in range(cx - rx, cx + rx + 1):
                for y in range(cy - ry, cy + ry + 1):
                    block = (x // 2 * 2, y // 2 * 2)
                    if ((block[0] + 1 - cx) / rx) ** 2 + ((block[1] + 1 - cy) / ry) ** 2 <= 1.0 \
                            and all(n in self.land for n in around(x, y, 1)) and (x, y) not in self.cliffs:
                        self.sand.add((x, y))

    def scenery(self):
        free = sorted(self.land - self.walls)
        self.rng.shuffle(free)
        kinds = (["deco07", "deco10", "deco11", "deco08"] * 5 + ["deco04", "deco05", "deco09"] * 3
                 + ["deco01", "deco02", "deco03"] * 2 + ["deco12", "deco13", "deco14", "deco15"])
        for x, y in free[:700]:  # strewn about
            self.props.append((self.rng.choice(kinds), x + self.rng.uniform(0.3, 0.7),
                               y + self.rng.uniform(0.3, 0.7), None))
        open_ground = set(free)
        for cx, cy in free[700:880]:  # and in little patches of a kind, which breaks up the meadows
            kind = self.rng.choice(kinds)
            for _ in range(self.rng.randrange(3, 7)):
                x, y = cx + self.rng.randrange(-2, 3), cy + self.rng.randrange(-2, 3)
                if (x, y) in open_ground:
                    self.props.append((kind, x + self.rng.uniform(0.15, 0.85), y + self.rng.uniform(0.15, 0.85), None))
        for name, (x, y) in zip(("deco16", "deco17", "deco18", "deco17", "deco16", "deco18") * 5,
                                free[880:910]):
            self.props.append((name, x + 0.5, y + 0.5, None))
        open_water = sorted(c for c in self.water if all(n in self.water for n in around(*c, 2)))
        self.rng.shuffle(open_water)
        rocks = []
        for x, y in open_water:
            if len(rocks) >= 140:
                break
            if all(abs(x - a) + abs(y - b) > 6 for a, b in rocks):
                rocks.append((x, y))
                kind = f"rock{self.rng.randrange(1, 5)}"
                self.props.append((kind, x + 0.5, y + 0.5, kind))

    def creatures(self):
        """Barrels and sheep, on ground of their own: the game makes them move and burst."""
        taken = {(int(x), int(y)) for _, x, y, _ in self.props}
        free = sorted(c for c in self.land - self.walls - taken
                      if all(n in self.land and n not in self.walls for n in around(*c, 1))
                      and abs(c[0] - WIDTH / 2) + abs(c[1] - HEIGHT / 2) > 8)
        self.rng.shuffle(free)
        barrels = []
        for x, y in free:
            if len(barrels) >= 200:
                break
            if all(abs(x - a) + abs(y - b) > 7 for a, b in barrels):
                barrels.append((x, y))
                self.props.append(("barrel", x + 0.5, y + 0.5, None))
        flocks = [c for c in free if c not in barrels and c not in self.sand][:30]
        for x, y in flocks:  # sheep in threes
            for dx, dy in ((0.2, 0.3), (0.8, 0.6), (0.4, 0.9)):
                self.props.append(("sheep", x + dx, y + dy, None))

    def tiled(self, tileset, pivots):
        def layer(index, name, tile_of):
            data = []
            for row in range(HEIGHT):  # Tiled counts rows from the top
                y = HEIGHT - 1 - row
                data.extend(tile_of(x, y) for x in range(WIDTH))
            return {"id": index, "name": name, "type": "tilelayer", "x": 0, "y": 0, "width": WIDTH,
                    "height": HEIGHT, "opacity": 1, "visible": True, "data": data}

        def edged(cells, first):
            def tile(x, y):
                if (x, y) not in cells:
                    return 0
                column, row = autotile(cells, x, y)
                return 1 + first + row * COLUMNS + column
            return tile

        layers = [
            layer(1, "grass", edged(self.land, GRASS)),
            layer(2, "sand", edged(self.sand, SAND)),
            layer(3, "cliffs", lambda x, y: 1 + self.cliffs[(x, y)] if (x, y) in self.cliffs else 0),
            layer(4, "collision", lambda x, y: 1 + WATER if (x, y) in self.water
                  else 1 + WALL if (x, y) in self.walls else 0),
        ]
        objects = []

        def point(name, kind, x, y, properties=()):
            objects.append({"id": len(objects) + 1, "name": name, "type": kind, "visible": True, "rotation": 0,
                            "x": round(x * CELL - CELL / 2, 2), "y": round((HEIGHT - y) * CELL - CELL / 2, 2),
                            "width": CELL, "height": CELL, "properties": list(properties)})

        point("player", "spawn", *self.spawn)
        for name, x, y, animation in self.props:
            pivot_x, pivot_y = pivots[name]
            properties = [{"name": "pivot_x", "type": "float", "value": pivot_x},
                          {"name": "pivot_y", "type": "float", "value": pivot_y}]
            if animation:
                properties.append({"name": "clip", "type": "string", "value": animation})
            kind = "water" if name.startswith("rock") else {"mine": "shrine", "barrel": "barrel",
                                                            "sheep": "sheep"}.get(name, "prop")
            point(name, kind, x, y, properties)
        layers.append({"id": 5, "name": "props", "type": "objectgroup", "draworder": "topdown", "opacity": 1,
                       "visible": True, "x": 0, "y": 0, "objects": objects})
        return {"type": "map", "version": "1.10", "tiledversion": "1.11.0", "orientation": "orthogonal",
                "renderorder": "right-down", "infinite": False, "width": WIDTH, "height": HEIGHT,
                "tilewidth": CELL, "tileheight": CELL, "nextlayerid": 6, "nextobjectid": len(objects) + 1,
                "tilesets": [tileset], "layers": layers}


def preview(pack, out, arena, path):
    """A small top view of the map, for looking at a change without running the game."""
    scale = 4
    image = Image.new("RGB", (WIDTH * scale, HEIGHT * scale), (71, 171, 169))
    draw = ImageDraw.Draw(image)
    for cells, color in ((arena.land, (140, 175, 85)), (arena.sand, (230, 215, 130)),
                         (set(arena.cliffs), (110, 160, 160)), (arena.walls, (60, 70, 60))):
        for x, y in cells:
            draw.rectangle((x * scale, (HEIGHT - 1 - y) * scale, x * scale + scale - 1,
                            (HEIGHT - y) * scale - 1), fill=color)
    image.save(path)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    pack = Path(sys.argv[1])
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else Path(__file__).resolve().parent.parent / "assets" / "tiny_swords"
    for folder in ("sprites", "ui", "maps"):
        (out / folder).mkdir(parents=True, exist_ok=True)
    make_units(pack, out)
    pivots = make_world(pack, out)
    make_ui(pack, out)
    tileset = make_tiles(pack, out / "maps")
    arena = Arena(seed=7).build()
    document = arena.tiled(tileset, pivots)
    (out / "maps" / "arena.tmj").write_text(json.dumps(document, separators=(",", ":")) + "\n", encoding="utf-8")
    if len(sys.argv) > 3:
        preview(pack, out, arena, sys.argv[3])
    names = [p[0] for p in arena.props]
    print(f"island {len(arena.land)} cells, blocked {len(arena.walls)}, props {len(names)}: "
          f"trees {names.count('tree')}, boulders {names.count('deco06')}, "
          f"buildings {sum(n in ('castle', 'tower', 'house', 'ruin', 'home') for n in names)}")


if __name__ == "__main__":
    main()
