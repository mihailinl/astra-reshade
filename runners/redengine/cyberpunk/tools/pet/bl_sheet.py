"""Blender, background: tile PNGs into one sheet. -- <out.png> <cols> <in1.png> ..."""
import sys
import bpy
a = sys.argv[sys.argv.index('--') + 1:]
out, cols, ins = a[0], int(a[1]), a[2:]
ims = [bpy.data.images.load(p) for p in ins]
w, h = ims[0].size
rows = (len(ims) + cols - 1) // cols
sheet = bpy.data.images.new('sheet', w * cols, h * rows, alpha=False)
px = [1.0] * (w * cols * h * rows * 4)
for i, im in enumerate(ims):
    src = list(im.pixels)
    cx, cy = (i % cols) * w, (rows - 1 - i // cols) * h
    for y in range(h):
        o = ((cy + y) * w * cols + cx) * 4
        px[o:o + w * 4] = src[y * w * 4:(y + 1) * w * 4]
sheet.pixels = px
sheet.filepath_raw = out
sheet.file_format = 'PNG'
sheet.save()
print('SHEET', out)
