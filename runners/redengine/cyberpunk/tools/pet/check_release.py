"""The release archive's gate: it fails unless the archive holds only our own petting device.

  py -I check_release.py <files dir> <json dir>

<files dir> is the folder that is packed, or an unbundled archive. <json dir> holds the same files serialized by
`WolvenKit.CLI convert serialize <files dir> -o <json dir>` (flat: <name>.<ext>.json).

It fails (exit 1, one line per fault) when:
- a file is not on the list (`ALLOWED`): nothing but astra\\pet\\astra_pet_w.{anims,ent,workspot};
- an animset holds a clip that is not one of our three (`CLIPS`), or carries the game's fallback data (a fallback
  buffer, fallback frames), or any file carries embedded files;
- the entity holds anything but its game object and one workspot component;
- any resource path points outside astra\\pet\\, except V's two rigs, which an animset and a workspot must name.
A game clip that rides along in an animset (the lab's did: an import keeps what its input animset has) is exactly
what this catches. Build the release only with build_release.ps1, which runs this before and after packing."""
import json
import os
import sys

ALLOWED = {
    'astra\\pet\\astra_pet_w.anims',
    'astra\\pet\\astra_pet_w.ent',
    'astra\\pet\\astra_pet_w.workspot',
}
CLIPS = {
    'stand__astra_pet__01',
    'stand__2h_on_sides__01__to__stand__astra_pet__01__turn0__01',
    'stand__astra_pet__01__to__stand__2h_on_sides__01__turn0__01',
}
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
            if root.get('fallbackAnimDataBuffer') is not None:
                faults.append('%s: a fallback anim data buffer (the game\'s)' % r)
            if root.get('fallbackAnimFrameDescs'):
                faults.append('%s: fallback frames %d' % (r, len(root['fallbackAnimFrameDescs'])))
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
