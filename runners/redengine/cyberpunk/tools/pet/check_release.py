"""The release archive's gate: it fails unless the archive holds only our own petting device.

  py -I check_release.py <files dir> <json dir>

<files dir> is the folder that is packed, or an unbundled archive. <json dir> holds the same files serialized by
`WolvenKit.CLI convert serialize <files dir> -o <json dir>` (flat: <name>.<ext>.json).

It fails (exit 1, one line per fault) when:
- a file is not on the list (`ALLOWED`): nothing but astra\\pet\\astra_pet.{anims,ent,workspot};
- an animset holds a clip that is not our one (`CLIPS`), or its fallback frames are not our clip's own two (its
  first and last pose are one pose, and nothing else is in the buffer), or any file carries embedded files;
- an animset's data chunks are not one per clip, each clip's own and spanned by it whole (`chunk_faults`): a game
  clip's frames can ride along in a chunk no animation entry names;
- the entity holds anything but its game object and one workspot component;
- any resource path points outside astra\\pet\\, except V's two rigs, which an animset and a workspot must name.
A game clip that rides along in an animset (the lab's did: an import keeps what its input animset has) is exactly
what this catches. Build the release only with build_release.ps1, which runs this before and after packing."""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # python -I leaves it out
from fallback_frames import decode, rot_far  # noqa: E402

ALLOWED = {
    'astra\\pet\\astra_pet.anims',
    'astra\\pet\\astra_pet.ent',
    'astra\\pet\\astra_pet.workspot',
}
CLIPS = {'astra_pet__01'}
RIGS = {
    'base\\characters\\entities\\player\\player_man_skeleton.rig',
    'base\\characters\\entities\\player\\player_woman_skeleton.rig',
}
ENT_TYPES = {'gameObject', 'workWorkspotResourceComponent'}


def files_under(root):
    out = []
    for d, _, names in os.walk(root):
        for n in names:
            out.append(os.path.relpath(os.path.join(d, n), root).replace('/', '\\').lower())
    return sorted(out)


def depot_paths(o, out):
    if isinstance(o, dict):
        p = o.get('DepotPath')
        if isinstance(p, dict) and p.get('$type') == 'ResourcePath':
            v = p.get('$value')
            if v not in (None, '', 0, '0'):
                out.append(str(v))
        for v in o.values():
            depot_paths(v, out)
    elif isinstance(o, list):
        for v in o:
            depot_paths(v, out)
    return out


def types_in(o, out):
    if isinstance(o, dict):
        if '$type' in o:
            out.append(o['$type'])
        for v in o.values():
            types_in(v, out)
    elif isinstance(o, list):
        for v in o:
            types_in(v, out)
    return out


def fallback_faults(root):
    """Our clip starts and ends at one standing pose: its two fallback frames are one pose, and the buffer holds no more."""
    if not root.get('fallbackAnimDataBuffer'):
        return ['no fallback frames (fallback_frames.py): the first frame of the clip would show the reference pose']
    try:
        poses = decode(root)
    except (ValueError, KeyError, IndexError, TypeError) as e:
        return ['fallback frames that do not read: %s' % e]
    if len(poses) != 2 or len(root['fallbackAnimFrameDescs']) != 1:
        return ['%d fallback frames of %d kinds, want our two of one' % (len(poses), len(root['fallbackAnimFrameDescs']))]
    (p0, r0), (p1, r1) = poses
    far = max([max(abs(a - b) for a, b in zip(p0[j], p1[j])) for j in p0] + [0.0])
    turn = max([rot_far(r0[j], r1[j]) for j in r0] + [0.0])
    if far > 0.003 or turn > 0.002:
        return ['fallback frames of two poses (%.3f m, %.4f apart): not our clip\'s' % (far, turn)]
    return []


def chunk_faults(root):
    """One animationDataChunk per clip; each clip's buffer addresses its own chunk, from its first byte to its last."""
    import base64
    chunks = root.get('animationDataChunks') or []
    anims = root.get('animations') or []
    faults = []
    if len(chunks) != len(anims):
        faults.append('data chunks %d for %d clips' % (len(chunks), len(anims)))
    used = set()
    for a in anims:
        try:
            buf = a['Data']['animation']['Data']['animBuffer']['Data']
            name = a['Data']['animation']['Data']['name']['$value']
        except (KeyError, TypeError):
            faults.append('a clip without a buffer')
            continue
        addr = buf.get('dataAddress') or {}
        i, off, size = addr.get('unkIndex'), addr.get('fsetInBytes'), addr.get('zeInBytes')
        if not isinstance(i, int) or not 0 <= i < len(chunks):
            faults.append('%s: its data address names chunk %r of %d' % (name, i, len(chunks)))
            continue
        if i in used:
            faults.append('%s: chunk %d is another clip\'s too' % (name, i))
        used.add(i)
        try:
            have = len(base64.b64decode(chunks[i]['buffer']['Bytes']))
        except (KeyError, TypeError, ValueError):
            faults.append('%s: chunk %d holds no bytes' % (name, i))
            continue
        if off != 0 or size != have:
            faults.append('%s: it spans bytes %r..+%r of chunk %d, which holds %d' % (name, off, size, i, have))
    return faults


def check(files_dir, json_dir):
    faults = []
    rel = files_under(files_dir)
    if not rel:
        faults.append('no files in %s' % files_dir)
    for r in rel:
        if r not in ALLOWED:
            faults.append('not on the list: %s' % r)
    for want in sorted(ALLOWED):
        if want not in rel:
            faults.append('missing: %s' % want)
    for r in rel:
        name = os.path.basename(r)
        jp = os.path.join(json_dir, name + '.json')
        if not os.path.isfile(jp):
            faults.append('%s: no serialized JSON at %s' % (r, jp))
            continue
        doc = json.load(open(jp, encoding='utf-8'))
        data = doc.get('Data', {})
        root = data.get('RootChunk', {})
        if data.get('EmbeddedFiles'):
            faults.append('%s: embedded files %d' % (r, len(data['EmbeddedFiles'])))
        for p in depot_paths(root, []):
            low = p.lower()
            if not (low.startswith('astra\\pet\\') or low in RIGS):
                faults.append('%s: a resource outside astra\\pet\\: %s' % (r, p))
        ext = os.path.splitext(name)[1]
        if ext == '.anims':
            if root.get('$type') != 'animAnimSet':
                faults.append('%s: not an animset (%s)' % (r, root.get('$type')))
            names = []
            for a in root.get('animations', []):
                try:
                    names.append(a['Data']['animation']['Data']['name']['$value'])
                except (KeyError, TypeError):
                    faults.append('%s: an animation entry without a name' % r)
            for n in names:
                if n not in CLIPS:
                    faults.append('%s: a clip that is not ours: %s' % (r, n))
            if sorted(names) != sorted(CLIPS):
                faults.append('%s: clips %s, want exactly %s' % (r, sorted(names), sorted(CLIPS)))
            faults += ['%s: %s' % (r, f) for f in fallback_faults(root)]
            faults += ['%s: %s' % (r, f) for f in chunk_faults(root)]
        elif ext == '.ent':
            comps = root.get('components', [])
            ctypes = [c.get('$type') for c in comps]
            if ctypes != ['workWorkspotResourceComponent']:
                faults.append('%s: components %s, want one workWorkspotResourceComponent' % (r, ctypes))
            chunks = ((root.get('compiledData') or {}).get('Data') or {}).get('Chunks', [])
            ktypes = [c.get('$type') for c in chunks]
            if sorted(ktypes) != sorted(ENT_TYPES):
                faults.append('%s: compiled chunks %s, want %s' % (r, ktypes, sorted(ENT_TYPES)))
            if root.get('appearances'):
                faults.append('%s: appearances %d' % (r, len(root['appearances'])))
            ent_types = set(types_in(root, []))
            for bad in ('entMeshComponent', 'entSkinnedMeshComponent', 'entGarmentSkinnedMeshComponent',
                        'entAnimatedComponent', 'entEffectSpawnerComponent'):
                if bad in ent_types:
                    faults.append('%s: holds %s' % (r, bad))
        elif ext == '.workspot':
            if root.get('$type') != 'workWorkspotResource':
                faults.append('%s: not a workspot (%s)' % (r, root.get('$type')))
    return rel, faults


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    rel, faults = check(sys.argv[1], sys.argv[2])
    for f in faults:
        print('FAIL', f)
    if faults:
        print('release check: %d fault(s) in %d file(s)' % (len(faults), len(rel)))
        return 1
    print('release check: ok, %d file(s): %s' % (len(rel), ', '.join(rel)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
