"""Prepare the reviewed, generated 10x10 folder icon sheet as a tintable atlas."""
from pathlib import Path
from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "assets/generated/folder-icons-original.png"
TARGET = ROOT / "cpp/resources/folder-icons.png"

def prepare():
    image = ImageOps.grayscale(Image.open(SOURCE))
    width, height = image.size
    # The generator's rows are not evenly spaced. Locate actual ink bands,
    # leaving the reviewed, evenly separated columns in their original order.
    bands = []
    for y in range(height):
        dark = sum(image.getpixel((x, y)) < 160 for x in range(width))
        if dark <= 2:
            continue
        if bands and y - bands[-1][1] < 12:
            bands[-1][1] = y + 1
        else:
            bands.append([y, y + 1])
    if len(bands) != 10:
        raise ValueError(f"Expected 10 icon rows, found {len(bands)}")
    columns = [0]
    ink = [sum(image.getpixel((x, y)) < 160 for y in range(height)) for x in range(width)]
    for index in range(1, 10):
        expected = index * width / 10
        low, high = round(expected - width * .038), round(expected + width * .038)
        gaps, start = [], None
        for x in range(low, high + 1):
            if ink[x] == 0 and start is None:
                start = x
            if (ink[x] > 0 or x == high) and start is not None:
                gaps.append((start, x))
                start = None
        if not gaps:
            raise ValueError(f"No clear boundary before column {index}")
        begin, end = max(gaps, key=lambda gap: gap[1] - gap[0])
        columns.append((begin + end) // 2)
    columns.append(width)
    atlas = Image.new("RGBA", (1000, 1000))
    for row, (top, bottom) in enumerate(bands):
        for column in range(10):
            left, right = columns[column:column + 2]
            tile = image.crop((left, max(0, top - 2), right, min(height, bottom + 2)))
            alpha = tile.point(lambda value: max(0, min(255, round((220 - value) * 255 / 200))))
            bounds = alpha.getbbox()
            if not bounds or bounds[0] == 0 or bounds[2] == tile.width:
                raise ValueError(f"Empty or clipped icon at row {row}, column {column}")
            alpha = alpha.crop(bounds)
            alpha.thumbnail((82, 82), Image.Resampling.LANCZOS)
            glyph = Image.new("RGBA", alpha.size)
            glyph.putalpha(alpha)
            atlas.alpha_composite(glyph, (column * 100 + (100 - alpha.width) // 2, row * 100 + (100 - alpha.height) // 2))
    TARGET.parent.mkdir(parents=True, exist_ok=True)
    atlas.save(TARGET, optimize=True)
    print(f"Prepared 100 transparent glyphs: {TARGET}")

if __name__ == "__main__":
    prepare()
