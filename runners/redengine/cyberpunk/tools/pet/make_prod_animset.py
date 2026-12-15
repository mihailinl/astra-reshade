"""Write an EMPTY animset (no clips, no data chunks, no fallback) as WolvenKit JSON, from scratch: the product's
clips are imported into it, so nothing of the game's clips rides along.  py -I make_prod_animset.py <out.json>"""
import json
import sys


def cname(v):
    return {"$type": "CName", "$storage": "string", "$value": v}


# WolvenKit's JSON header, the same at every build: no export date (make_prod.py's HEADER)
HEADER = {"WolvenKitVersion": "9.1.1", "WKitJsonVersion": "0.0.9", "GameVersion": 2310, "DataType": "CR2W",
          "ArchiveFileName": ""}

doc = {
    "Header": HEADER,
    "Data": {
        "Version": 195,
        "BuildVersion": 0,
        "RootChunk": {
            "$type": "animAnimSet",
            "animationDataChunks": [],
            "animations": [],
            "cookingPlatform": "PLATFORM_PC",
            "fallbackAnimDataBuffer": None,
            "fallbackAnimDescIndexes": [],
            "fallbackAnimFrameDescs": [],
            "fallbackDataAddresses": [],
            "fallbackDataAddressIndexes": [],
            "fallbackNumFloatTrackData": 0,
            "fallbackNumPositionData": 0,
            "fallbackNumRotationData": 0,
            "rig": {"DepotPath": {"$type": "ResourcePath", "$storage": "string",
                                  "$value": "base\\characters\\entities\\player\\player_man_skeleton.rig"},
                    "Flags": "Default"},
            "tags": {"$type": "redTagList", "tags": []},
            "version": 0,
        },
        "EmbeddedFiles": [],
    },
}
json.dump(doc, open(sys.argv[1], "w", encoding="utf-8"), indent=2)
print("wrote", sys.argv[1])
