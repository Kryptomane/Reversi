# Erzeugt das App-Icon (Android-Mipmaps, adaptives Icon, Windows-.ico, PNG fuer das Fenster).
# Aufruf im Projektordner: python tools/make_icon.py .   (braucht Pillow)
import os, sys
from PIL import Image, ImageDraw, ImageFilter

S = 1024  # Arbeitsgroesse
GREEN_TOP, GREEN_BOTTOM = (76, 175, 80), (27, 94, 32)

def gradient(size, top, bottom):
    img = Image.new('RGBA', (size, size))
    d = ImageDraw.Draw(img)
    for y in range(size):
        t = y / (size - 1)
        d.line([(0, y), (size, y)], fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,))
    return img

def board_layer(size, scale=1.35):
    """Gruener Hintergrund mit dezentem Feldraster; die Felder passen genau zu den Steinen (discs_layer)."""
    img = gradient(size, GREEN_TOP, GREEN_BOTTOM)
    lines = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(lines)
    cell = size * 0.205 * scale
    c = size / 2
    w = max(2, int(size * 0.010))
    for k in (-2, -1, 0, 1, 2):
        p = c + k * cell
        d.line([(p, 0), (p, size)], fill=(0, 40, 0, 70), width=w)
        d.line([(0, p), (size, p)], fill=(0, 40, 0, 70), width=w)
    img.alpha_composite(lines)
    return img

def disc(size, r, black):
    """Ein Stein mit Schatten und Glanz, auf transparentem Quadrat der Groesse size."""
    img = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    c = size / 2
    # Schatten
    sh = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    ImageDraw.Draw(sh).ellipse([c - r * 0.98, c - r * 0.9 + r * 0.14, c + r * 0.98, c + r * 1.06 + r * 0.14], fill=(0, 0, 0, 120))
    img.alpha_composite(sh.filter(ImageFilter.GaussianBlur(r * 0.12)))
    d = ImageDraw.Draw(img)
    rim = (20, 20, 20, 255) if black else (176, 176, 176, 255)
    body = (38, 38, 38) if black else (246, 246, 246)
    d.ellipse([c - r, c - r, c + r, c + r], fill=rim)
    # Koerper mit weichem Verlauf (hell oben links)
    steps = 40
    for i in range(steps):
        t = i / steps
        rr = r * (0.94 - 0.30 * t)
        shift = r * 0.22 * t
        lift = 70 * t if black else 9 * t
        col = tuple(min(255, int(v + lift)) for v in body) + (255,)
        d.ellipse([c - rr - shift, c - rr - shift, c + rr - shift, c + rr - shift], fill=col)
    # Glanzlicht
    gl = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    ImageDraw.Draw(gl).ellipse([c - r * 0.62, c - r * 0.70, c - r * 0.05, c - r * 0.28], fill=(255, 255, 255, 90 if black else 150))
    img.alpha_composite(gl.filter(ImageFilter.GaussianBlur(r * 0.08)))
    return img

def discs_layer(size, scale=1.0):
    """Die vier Startsteine (oben links weiss, oben rechts schwarz, unten links schwarz, unten rechts weiss)."""
    img = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    cell = size * 0.205 * scale
    r = cell * 0.43
    c = size / 2
    tile = int(cell * 1.4)
    for (dx, dy, black) in ((-0.5, -0.5, False), (0.5, -0.5, True), (-0.5, 0.5, True), (0.5, 0.5, False)):
        dsk = disc(tile, r, black)
        img.alpha_composite(dsk, (int(c + dx * cell - tile / 2), int(c + dy * cell - tile / 2)))
    return img

def rounded_mask(size, radius):
    m = Image.new('L', (size, size), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, size - 1, size - 1], radius=radius, fill=255)
    return m

def circle_mask(size):
    m = Image.new('L', (size, size), 0)
    ImageDraw.Draw(m).ellipse([0, 0, size - 1, size - 1], fill=255)
    return m

def full_icon(size=S, shape='rounded'):
    img = board_layer(size)
    img.alpha_composite(discs_layer(size, 1.35))
    out = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    mask = rounded_mask(size, int(size * 0.22)) if shape == 'rounded' else circle_mask(size)
    out.paste(img, (0, 0), mask)
    return out

def main(root):
    res = os.path.join(root, 'android', 'res')
    legacy = full_icon()
    round_icon = full_icon(shape='round')
    # Adaptiv (Android 8+): 108dp, sichtbar sind die mittleren ~72dp -> Steine kleiner
    fg = discs_layer(S, 1.35 * 72 / 108 * 1.08)
    bg = board_layer(S, 1.35 * 72 / 108 * 1.08)
    for name, px in (('mdpi', 48), ('hdpi', 72), ('xhdpi', 96), ('xxhdpi', 144), ('xxxhdpi', 192)):
        d = os.path.join(res, 'mipmap-' + name)
        os.makedirs(d, exist_ok=True)
        legacy.resize((px, px), Image.LANCZOS).save(os.path.join(d, 'ic_launcher.png'))
        round_icon.resize((px, px), Image.LANCZOS).save(os.path.join(d, 'ic_launcher_round.png'))
        ap = px * 108 // 48
        fg.resize((ap, ap), Image.LANCZOS).save(os.path.join(d, 'ic_launcher_foreground.png'))
        bg.resize((ap, ap), Image.LANCZOS).save(os.path.join(d, 'ic_launcher_background.png'))
    d = os.path.join(res, 'mipmap-anydpi-v26')
    os.makedirs(d, exist_ok=True)
    xml = ('<?xml version="1.0" encoding="utf-8"?>\n'
           '<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">\n'
           '    <background android:drawable="@mipmap/ic_launcher_background"/>\n'
           '    <foreground android:drawable="@mipmap/ic_launcher_foreground"/>\n'
           '</adaptive-icon>\n')
    for n in ('ic_launcher.xml', 'ic_launcher_round.xml'):
        open(os.path.join(d, n), 'w').write(xml)
    # Desktop: Fenster-Icon (qrc) und Windows-Programmsymbol
    r = os.path.join(root, 'resources')
    os.makedirs(r, exist_ok=True)
    legacy.resize((256, 256), Image.LANCZOS).save(os.path.join(r, 'icon.png'))
    legacy.save(os.path.join(r, 'reversi.ico'), sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    legacy.resize((512, 512), Image.LANCZOS).save(os.path.join(root, 'Claude outputs', 'icon_preview.png'))

main(sys.argv[1])
