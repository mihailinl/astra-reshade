"""The PRODUCT's petting device, written from scratch as WolvenKit JSON (no game file is read or copied):

  astra\\pet\\astra_pet.ent       an entity template: a gameObject with one workspot component, "playerWorkspot"
  astra\\pet\\astra_pet.workspot  one sequence: idle stand__astra_pet__01 looping, one pause of a stroke cycle
                                 (so a natural exit waits at most one cycle); the entry and exit are found by the
                                 auto-transition names the animset carries
  (astra\\pet\\astra_pet.anims comes from make_prod_animset.py + the import of bl_pet.py's clips)

  py -I make_prod.py <json out dir> [base|exits|soft|w]
                                        then: WolvenKit.CLI convert deserialize <dir> -o <bin dir>

The exit (seen live: the fast exit is a 0.2-0.5 s blend, our 1 s exit clip is not played, a jump to it is ignored):
  base   astra_pet.*    the first device: the exit is left to the auto-transition names
  exits  astra_pet_x.*  the exit written INTO the tree the way the game's player workspots do it (the bar lean:
                        workFastExit beside the looping sequence, workExitAnim entries in the root sequence), both
                        naming our exit clip: SendFastExitSignal should then play it
  soft   astra_pet_s.*  no exit entries, the forced and natural exit inertialization 1.0 s instead of 0.2/0.5
All three name the same animset, so one archive carries them and the core's [debug] PetEnt picks one.

V's hand on her head by the game's own hand IK (seen live: the wrist within 0.06 m of the core's target):
  w      astra_pet_w.*  soft, on its OWN animset astra_pet_w.anims, imported from glb_ikjnt.py's output: the loop keys
                        the rig's rightHandWorldSpace = 1 and holds the right-hand IK joints at one point C, and the
                        core's [debug] PetIK aims the hand at a point on her crown that sweeps left and right

Both rigs (male and female V) name the same animset: the clip is authored on the male rig; the female check is open."""
import json
import os
import sys

OUT = sys.argv[1]
VARIANT = sys.argv[2] if len(sys.argv) > 2 else 'base'
SUFFIX = {'base': '', 'exits': '_x', 'soft': '_s', 'w': '_w'}[VARIANT]
ANIMS = 'astra\\pet\\astra_pet_w.anims' if VARIANT == 'w' else 'astra\\pet\\astra_pet.anims'
WORKSPOT = 'astra\\pet\\astra_pet%s.workspot' % SUFFIX
ENT = 'astra\\pet\\astra_pet%s.ent' % SUFFIX
IDLE = 'stand__astra_pet__01'
EXIT = IDLE + '__to__stand__2h_on_sides__01__turn0__01'
CYCLE = 1.1 if VARIANT == 'w' else 2.2  # the loop's length, s (w: bl_pet.py's calm stroke; the others: the first loop)
RIGS = ('base\\characters\\entities\\player\\player_man_skeleton.rig',
        'base\\characters\\entities\\player\\player_woman_skeleton.rig')


def fnv64(s):
    h = 0xcbf29ce484222325
    for b in s.encode('utf-8'):
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h


def cname(v):
    return {'$type': 'CName', '$storage': 'string', '$value': v}


def path(v, flags='Default'):
    return {'DepotPath': {'$type': 'ResourcePath', '$storage': 'string', '$value': v}, 'Flags': flags}


def no_path(flags='Default'):
    return {'DepotPath': {'$type': 'ResourcePath', '$storage': 'uint64', '$value': '0'}, 'Flags': flags}


def entry_id(n):
    return {'$type': 'workWorkEntryId', 'id': n}


def tags():
    return {'$type': 'redTagList', 'tags': []}


def doc(root):
    return {'Header': {'WolvenKitVersion': '9.1.1', 'WKitJsonVersion': '0.0.9', 'GameVersion': 2310,
                       'ExportedDateTime': '2026-12-12T00:00:00Z', 'DataType': 'CR2W', 'ArchiveFileName': ''},
            'Data': {'Version': 195, 'BuildVersion': 0, 'RootChunk': root, 'EmbeddedFiles': []}}


NO_COLOR = {'$type': 'Color', 'Alpha': 0, 'Blue': 0, 'Green': 0, 'Red': 0}


def node_common():
    return {'debugName': cname('None'), 'id': 4294967295, 'poseInfoLogger': None, 'visAxes': 0, 'visMask': None,
            'visNames': 0, 'visPostPose': 0, 'visPostPoseColor': dict(NO_COLOR), 'visPrePose': 0,
            'visPrePoseColor': dict(NO_COLOR), 'visRigPartMask': cname('None'), 'visWhenActive': 0}


# ---- the workspot
hub = {'$type': 'animAnimNode_WorkspotHub', 'additionalLinkIds': [], 'additionalLinks': [],
       'animLoopEventName': cname('None'), 'emotionalExpression': cname('None'), 'eventFilterType': 'Default',
       'facialIdleFemaleAnimation': cname('idle__neutral__female'), 'facialIdleKey_FemaleAnimation': cname('None'),
       'facialIdleKey_MaleAnimation': cname('None'), 'facialIdleMaleAnimation': cname('idle__neutral__male'),
       'facialKeyWeight': 1, 'isCoverHubHack': 0, 'mainEmotionalState': cname('None'), **node_common()}
output = {'$type': 'animAnimNode_Output', 'node': {'$type': 'animPoseLink', 'node': {'HandleId': '2', 'Data': hub}},
          **node_common()}
rootn = {'$type': 'animAnimNode_Root', 'nodes': [{'HandleId': '1', 'Data': output}],
         'outputNode': {'$type': 'animPoseLink', 'node': None}, **node_common()}
setup_hash = str(fnv64(ANIMS))
animsets = [{'$type': 'workWorkspotAnimsetEntry',
             'animations': {'$type': 'animAnimSetup',
                            'cinematics': [{'$type': 'animAnimSetupEntry', 'animSet': path(ANIMS), 'priority': 128,
                                            'variableNames': []}],
                            'gameplay': [], 'hash': setup_hash},
             'loadingHandles': [path(ANIMS)], 'rig': path(rig, 'Soft')} for rig in RIGS]
pause = {'$type': 'workPauseClip', 'blendOutTime': 0.5, 'flags': 32, 'id': entry_id(3), 'timeMax': CYCLE,
         'timeMin': CYCLE}
petting = {'$type': 'workSequence', 'category': 'Any', 'disableAutoTransition': 0, 'flags': 0, 'id': entry_id(2),
           'idleAnim': cname(IDLE), 'list': [{'HandleId': '7', 'Data': pause}], 'loopInfinitely': 1,
           'previousLoopInfinitely': 0}
root_list = [{'HandleId': '6', 'Data': petting}]
id_counter = 3
NO_OFFSET = {'$type': 'Transform', 'orientation': {'$type': 'Quaternion', 'i': 0, 'j': 0, 'k': 0, 'r': 1},
             'position': {'$type': 'Vector4', 'W': 0, 'X': 0, 'Y': 0, 'Z': 0}}
if VARIANT == 'exits':
    # field for field the game's own entries (flags as the bar lean has them: fast exit 32772, exit 8)
    fast_exit = {'$type': 'workFastExit', 'animName': cname(EXIT), 'flags': 32772, 'forcedBlendIn': 0.2,
                 'id': entry_id(4), 'movementType': 'Stand'}
    exit_anim = {'$type': 'workExitAnim', 'animName': cname(EXIT), 'disableAutoTransition': 0,
                 'disableRandomExit': 0, 'flags': 8, 'forceNoZSnap': 0, 'id': entry_id(5),
                 'idleAnim': cname('None'), 'isSynchronized': 0, 'movementType': 'Stand',
                 'slotName': cname('None'), 'snapZToNavmesh': 0, 'stayOnNavmesh': 0,
                 'syncOffset': json.loads(json.dumps(NO_OFFSET))}
    root_list += [{'HandleId': '8', 'Data': fast_exit}, {'HandleId': '9', 'Data': exit_anim}]
    id_counter = 5
exit_forced, exit_natural = (1.0, 1.0) if VARIANT in ('soft', 'w') else (0.2, 0.5)
root_seq = {'$type': 'workSequence', 'category': 'Any', 'disableAutoTransition': 0, 'flags': 0, 'id': entry_id(1),
            'idleAnim': cname('None'), 'list': root_list, 'loopInfinitely': 0,
            'previousLoopInfinitely': 0}
tree = {'$type': 'workWorkspotTree', 'animGraphSlotName': cname('WORKSPOT'), 'autoTransitionBlendTime': 0.5,
        'blacklistVisualTags': tags(), 'blendOutTime': 0, 'censorshipFlags': '0', 'customTransitionAnims': [],
        'disableAutoAnimsetGeneraion': 0, 'dontInjectWorkspotGraph': 0, 'finalAnimsets': animsets,
        'frezeAtTheLastFrame_UseWithCaution': 0, 'globalProps': [], 'idCounter': id_counter,
        'inertializationDurationEnter': 0.5, 'inertializationDurationExitForced': exit_forced,
        'inertializationDurationExitNatural': exit_natural, 'initialActions': [], 'initialCanUseExits': 1,
        'itemsPolicy': 'ItemPolicy_SpawnItemOnIdleChange, ItemPolicy_DespawnItemOnIdleChange, ItemPolicy_DespawnItemOnReaction',
        'propsPlaySyncAnim': 0, 'rootEntry': {'HandleId': '5', 'Data': root_seq}, 'sequencesTimeLimit': 1,
        'snapToTerrain': 0, 'statusEffectID': {'$type': 'TweakDBID', '$storage': 'uint64', '$value': '0'},
        'tags': tags(), 'unmountBodyCarry': 1, 'useTimeLimitForSequences': 0, 'whitelistVisualTags': tags(),
        'workspotRig': no_path('Soft')}
workspot = {'$type': 'workWorkspotResource', 'additionalAnimDatabases': [],
            'animFeatures': [{'$type': 'animAnimFeatureEntry', 'className': cname('animAnimFeatureUpdateWorkspot'),
                              'debugEnabled': 0, 'forceAllocate': 0, 'name': cname('UpdateWorkspot')}],
            'cookingPlatform': 'PLATFORM_PC', 'hackAlwaysSample': 0, 'hasMixerSlot': 0, 'isPaused': 0,
            'jsonFilesDirectory': '',
            'nodesToInit': [{'HandleId': '0', 'Data': rootn}, {'HandleRefId': '1'}, {'HandleRefId': '2'}],
            'oneFrameToggle': 0, 'rootNode': {'HandleRefId': '0'}, 'staticCommandsRig': no_path(),
            'timeDeltaMultiplier': 1, 'useAnimCommands': 0, 'useAnimCommandsForCrowd': 0,
            'useAnimStaticCommands': 0, 'useLunaticMode': 0,
            'variables': {'HandleId': '3', 'Data': {'$type': 'animAnimVariableContainer', 'boolVariables': [],
                                                    'floatVariables': [], 'intVariables': [],
                                                    'quaternionVariables': [], 'transformVariables': [],
                                                    'vectorVariables': []}},
            'workspotTree': {'HandleId': '4', 'Data': tree}}

# ---- the device
fixed0 = {'$type': 'FixedPoint', 'Bits': 0}
comp_id = str(fnv64(ENT + '#playerWorkspot') & 0x7FFFFFFFFFFFFFFF)
component = {'$type': 'workWorkspotResourceComponent', 'deviceWorkspotResourceSync': no_path(), 'id': comp_id,
             'isReplicable': 0,
             'localTransform': {'$type': 'WorldTransform',
                                'Orientation': {'$type': 'Quaternion', 'i': 0, 'j': 0, 'k': 0, 'r': 1},
                                'Position': {'$type': 'WorldPosition', 'x': dict(fixed0), 'y': dict(fixed0),
                                             'z': dict(fixed0)}},
             'name': cname('playerWorkspot'), 'npcWorkspotResourceSync': no_path(), 'parentTransform': None,
             'shouldCrouch': 0, 'syncSlotName': cname('None'), 'workspotResource': path(WORKSPOT)}
ent = {'$type': 'entEntityTemplate', 'appearances': [], 'backendDataOverrides': [], 'bindingOverrides': [],
       'compiledData': {'BufferId': '0', 'Flags': 7471104,
                        'Type': 'WolvenKit.RED4.Archive.Buffer.RedPackage, WolvenKit.RED4, Version=9.1.1.0, Culture=neutral, PublicKeyToken=null',
                        'Data': {'Version': 4, 'Sections': 7, 'CruidIndex': 0,
                                 'CruidDict': {'0': '0', '1': comp_id},
                                 'Chunks': [{'$type': 'gameObject'}, json.loads(json.dumps(component))]}},
       'compiledEntityLODFlags': 0, 'componentResolveSettings': [], 'components': [component],
       'cookingPlatform': 'PLATFORM_PC', 'defaultAppearance': cname('default'),
       'entity': {'HandleId': '0', 'Data': {'$type': 'gameObject'}}, 'includeInstanceBuffer': None, 'includes': [],
       'inplaceResources': [], 'localData': None, 'resolvedDependencies': [], 'visualTagsSchema': None}

d = os.path.join(OUT, 'astra', 'pet')
os.makedirs(d, exist_ok=True)
for name, root in (('astra_pet%s.workspot.json' % SUFFIX, workspot), ('astra_pet%s.ent.json' % SUFFIX, ent)):
    json.dump(doc(root), open(os.path.join(d, name), 'w', encoding='utf-8'), indent=2)
    print('wrote', os.path.join(d, name))
print('component id', comp_id, 'setup hash', setup_hash)
