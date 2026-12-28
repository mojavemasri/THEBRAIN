# Turns each GIF into a vertical strip of 200x160 frames (run again if a GIF changes).
from pathlib import Path
from PIL import Image, ImageOps, ImageSequence
root = Path(__file__).resolve().parents[2]
for src, out in [("dancing-brain", "live"), ("bobbyhill", "left"), ("thinking_brain", "centre"), ("432", "right")]:
    frames = [f.convert("RGBA") for f in ImageSequence.Iterator(Image.open(root / f"GRAPHICS/gif/{src}.gif"))]
    frames = frames[::max(1, -(-len(frames) // 24))]
    sheet = Image.new("RGB", (200, 160 * len(frames)), "black")
    for i, f in enumerate(frames):
        f = ImageOps.contain(f, (200, 160))
        sheet.paste(f, ((200 - f.width) // 2, 160 * i + (160 - f.height) // 2), f)
    sheet.save(root / f"THEBRAIN_juce/Assets/{out}.jpg", quality=80)
