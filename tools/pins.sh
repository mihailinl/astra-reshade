# The upstream files every package of ours ships unmodified, pinned by digest (sourced by tools/package-unreal.sh and
# tools/package-cyberpunk.sh): one place, so the packages never disagree on which ReShade they carry.
# ReShade 6.8.0 with full add-on support: ReShade64.dll from ReShade_Setup_6.8.0_Addon.exe (BSD-3-Clause)
RESHADE_DLL_SHA256=0cee63f9c9f13f3ac909c5b4903f4dbb4b719a7ab3b4f13b0deaf83c814b94f7
# ReShade's shader header: crosire/reshade-shaders, branch slim at fd00221 (CC0-1.0)
RESHADE_FXH_SHA256=6dabfbbaf968c3871905d2ea17f96572ff7b1cec01310b5d0e5252b66b30174f
