"""The petting device, written from scratch as WolvenKit JSON (README.md, "The steps"):

  astra\\pet\\astra_pet.workspot  one clip, astra_pet__01 of astra_pet.anims, played once. The game's own doors are made
                                 this way (player_singledoor_workspot: one clip in the root sequence, no idle). With an
                                 idle and the game's auto-transition names the game skipped our entry and our exit.
  astra\\pet\\astra_pet.ent       a bare game object with one workWorkspotResourceComponent, playerWorkspot

  py -I make_prod.py <json out dir>

Both rigs (male and female V) name the same animset: the clip is authored on the male rig; the female check is open."""
import json
import os
import sys

OUT = sys.argv[1]
ANIMS = 'astra\\pet\\astra_pet.anims'
WORKSPOT = 'astra\\pet\\astra_pet.workspot'
ENT = 'astra\\pet\\astra_pet.ent'
CLIP = 'astra_pet__01'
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


# WolvenKit's JSON header, the same at every build: no export date (deserialize leaves it out of the CR2W bytes
# either way; make_prod_animset.py writes the same header)
HEADER = {'WolvenKitVersion': '9.1.1', 'WKitJsonVersion': '0.0.9', 'GameVersion': 2310, 'DataType': 'CR2W',
          'ArchiveFileName': ''}


def doc(root):
    return {'Header': dict(HEADER),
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
clip = {'$type': 'workAnimClip', 'animName': cname(CLIP), 'blendOutTime': 0, 'flags': 2, 'id': entry_id(2)}
root_seq = {'$type': 'workSequence', 'category': 'Any', 'disableAutoTransition': 0, 'flags': 0, 'id': entry_id(1),
            'idleAnim': cname('None'), 'list': [{'HandleId': '6', 'Data': clip}], 'loopInfinitely': 0,
            'previousLoopInfinitely': 0}
tree = {'$type': 'workWorkspotTree', 'animGraphSlotName': cname('WORKSPOT'), 'autoTransitionBlendTime': 0.5,
        'blacklistVisualTags': tags(), 'blendOutTime': 0, 'censorshipFlags': '0', 'customTransitionAnims': [],
        'disableAutoAnimsetGeneraion': 0, 'dontInjectWorkspotGraph': 0, 'finalAnimsets': animsets,
        'frezeAtTheLastFrame_UseWithCaution': 0, 'globalProps': [], 'idCounter': 2,
        'inertializationDurationEnter': 0.3, 'inertializationDurationExitForced': 0.3,
        'inertializationDurationExitNatural': 0.3, 'initialActions': [], 'initialCanUseExits': 1,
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
for name, root in (('astra_pet.workspot.json', workspot), ('astra_pet.ent.json', ent)):
    json.dump(doc(root), open(os.path.join(d, name), 'w', encoding='utf-8'), indent=2)
    print('wrote', os.path.join(d, name))
print('component id', comp_id, 'setup hash', setup_hash)
