"""Give every animation of a Blender-written glb WolvenKit's per-animation extras (wkit.cp2077.gltf.anims v5) made
from scratch: a Normal clip, no root motion, and the rig's float tracks held at the rig's OWN reference values
(referenceTracks of the .rig's JSON) at every frame. Nothing is taken from a game clip.

  py -I glb_extras_rig.py <rig.json> <in.glb> <out.glb>        (pure stdlib)"""
import json
import struct
import sys


def read(p):
    d = open(p, 'rb').read()
    assert d[:4] == b'glTF'
    off, chunks = 12, []
    while off < len(d):
        ln, kind = struct.unpack_from('<II', d, off)
        chunks.append([kind, d[off + 8:off + 8 + ln]])
        off += 8 + ln
    return chunks


def write(p, chunks):
    body = b''
    for kind, data in chunks:
        pad = (4 - len(data) % 4) % 4
        data += (b' ' if kind == 0x4E4F534A else b'\0') * pad
        body += struct.pack('<II', len(data), kind) + data
    open(p, 'wb').write(b'glTF' + struct.pack('<II', 2, 12 + len(body)) + body)


rig_json, src, out = sys.argv[1:4]
ref = json.load(open(rig_json, encoding='utf-8'))['Data']['RootChunk']['referenceTracks']
ch = read(src)
j = json.loads(ch[0][1])
for an in j.get('animations', []):
    acc = j['accessors'][an['samplers'][0]['input']]
    times = [round(i / 30.0, 6) for i in range(acc['count'])]
    an['extras'] = {
        'schema': {'type': 'wkit.cp2077.gltf.anims', 'version': 5},
        'animationType': 'Normal', 'rootMotionType': 'Unknown',
        'frameClamping': False, 'frameClampingStartFrame': -1, 'frameClampingEndFrame': -1,
        'numExtraJoints': 0, 'numExtraTracks': 0, 'constTrackKeys': [],
        'trackKeys': [{'trackIndex': i, 'time': t, 'value': float(v)} for t in times for i, v in enumerate(ref)],
    }
    print(f"{an['name']}: {acc['count']} frames, {len(ref)} tracks at the rig's reference values")
ch[0][1] = json.dumps(j, separators=(',', ':')).encode('utf-8')
write(out, ch)
print('wrote', out)
