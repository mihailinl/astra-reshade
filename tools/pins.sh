# The upstream files every package of ours ships unmodified, pinned by digest (sourced by tools/package-unreal.sh and
# tools/redengine-pack.sh): one place, so the packages never disagree on which ReShade they carry.
# ReShade 6.9.1 with full add-on support: ReShade64.dll from ReShade_Setup_6.9.1_Addon.exe (BSD-3-Clause), fetched by
# tools/fetch-reshade.sh. 6.9 dropped ReShade's update check: 6.8.0 told every player at every game start to install a
# newer ReShade. The add-on is still built against 6.8.0's API (version 20, ImGui 19250: the submodule's fetch_deps.sh),
# which 6.9.1 still serves.
RESHADE_VERSION=6.9.1
RESHADE_SETUP_SHA256=bbc176d567b1c4f68b91f1362fb24f3f607104a494f431d99427c2d819551f5a
RESHADE_DLL_SHA256=df86e94e6ed75c8cc19866a33064ca6467e6122f8bcdb595f8d234241540852b
# The Dear ImGui commit ReShade 6.9.1 is made with (its deps/imgui): the headers of our generic depth (generic-depth/)
RESHADE_IMGUI_COMMIT=144727fad6ded3055d388dadc4072c9c25ee1891
# ReShade's shader header: crosire/reshade-shaders, branch slim at fd00221 (CC0-1.0)
RESHADE_FXH_SHA256=6dabfbbaf968c3871905d2ea17f96572ff7b1cec01310b5d0e5252b66b30174f
# RED4ext 1.31.1 (WopsS/RED4ext, MIT), Cyberpunk 2077's plugin loader: the release zip as GitHub publishes it
# (red4ext-1.31.1.zip, its asset digest), and the two files of it the game gets (tools/package-cyberpunk.sh)
RED4EXT_VERSION=1.31.1
RED4EXT_ZIP_SHA256=ce10bda503fd48c8674ef3e517d635636a262c089055f189caabeb300eef7932
RED4EXT_LOADER_SHA256=531efcb3d50dbbd03abd385963cf6cea97a24cdbed4a45cbb1997733b8feaf47
RED4EXT_DLL_SHA256=988f26cc714e795c5f4dbe93c381c8bf748551f4fd022d529a0d56e863d65d38
# Ours: the petting device for Cyberpunk 2077 (runners/redengine/cyberpunk/pet/astra_pet.archive, MIT; its RELEASE.txt
# names the commit it was built from by tools/pet/build_release.ps1). Pinned so a package never ships another build.
PET_ARCHIVE_SHA256=7965db2f479370823aa50122e4b77674a0b0e9715e457c6f04cbe9e3a903ec91
