# Turn recv.py's .rgba dumps into GIFs: each page with its top layer (clock,
# battery) composited, masked to the round display; settings_full as is.
# Usage: togif.py RAW_DIR OUT_DIR
import sys, os, glob, re
from PIL import Image, ImageDraw
src, dst = sys.argv[1], sys.argv[2]
os.makedirs(dst, exist_ok=True)
def load(path):
    w, h = map(int, re.search(r'_(\d+)x(\d+)\.rgba$', path).groups())
    return Image.frombytes('RGBA', (w, h), open(path, 'rb').read(), 'raw', 'RGBA')
files = {re.sub(r'_\d+x\d+\.rgba$', '', os.path.basename(p)): p for p in glob.glob(os.path.join(src, '*.rgba'))}
def save(img, name, round_mask):
    img = img.convert('RGB')
    if round_mask:
        w, h = img.size
        mask = Image.new('L', (w, h), 0)
        ImageDraw.Draw(mask).ellipse((0, 0, w - 1, h - 1), fill=255)
        q = img.quantize(255, dither=Image.Dither.FLOYDSTEINBERG if 'picture' in name else Image.Dither.NONE)
        q.paste(255, mask=Image.eval(mask, lambda v: 255 - v))   # index 255 = transparent outside the circle
        q.save(os.path.join(dst, name + '.gif'), transparency=255)
    else:
        img.quantize(256, dither=Image.Dither.NONE).save(os.path.join(dst, name + '.gif'))
    print(name, img.size)
for name, p in sorted(files.items()):
    if name.endswith('@top'):
        continue
    img = load(p)
    if name == 'settings_full':
        canvas = Image.new('RGBA', (img.width + 56, img.height + 56), (0, 0, 0, 255))
        canvas.alpha_composite(img, (28, 28))
        save(canvas, name, False)
        continue
    img = Image.alpha_composite(Image.new('RGBA', img.size, (0, 0, 0, 255)), img)
    if name + '@top' in files:
        img = Image.alpha_composite(img, load(files[name + '@top']))
    save(img, name, True)
