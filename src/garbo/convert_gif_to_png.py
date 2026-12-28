#!/usr/bin/env python
# coding: utf-8

# In[ ]:


from pathlib import Path
from PIL import Image, ImageSequence
from glob import glob


# In[ ]:


def extract_gif_frames(gif_path: str, output_dir=None):
    fname = gif_path.split('/')[-1]
    out_dir_name = fname.replace('.','_')
    print(fname)
    out_path = Path(f'../../GRAPHICS/png/{out_dir_name}') #from garbo
    out_path.mkdir(parents=True, exist_ok=True)

    stem = Path(gif_path).stem
    with Image.open(gif_path) as im:
        for i, frame in enumerate(ImageSequence.Iterator(im)):
            # Convert to RGBA to preserve transparency and avoid palette artifacts
            rgba_frame = frame.convert("RGBA")
            rgba_frame.save(out_path / f"{stem}_frame_{i:04d}.png", "PNG")

for path in glob('../../GRAPHICS/gif/*.gif'): 
    extract_gif_frames(path)

