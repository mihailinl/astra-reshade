# gi-overrides.sh - sourced by the REDengine packers (tools/package-cyberpunk.sh, tools/package-witcher3.sh): the
# release's own [integration] lines in a copy of the manifest, when its zip goes to another repository than the code's.
#   gi_overrides <manifest> <copy>   with GI_REPO, GI_VERSION or GI_ID set, writes <copy> with them and sets MANIFEST to
#                                    it; with none set, MANIFEST stays the manifest itself
# GI_REPO (a GitHub URL): the catalogue refuses an entry whose manifest names another repo than its release's
# (claim-mismatch). GI_VERSION: a test release's own version ("0.1.0-test.1": a tag names its version byte for byte).
# GI_ID: a release outside Astra's own repositories may not carry Astra's reserved "astra." prefix (reserved-id). Such
# a release is a community one, whose game files launcher 0.9.1 refuses (a loader's name it does not declare, a file
# neither beside the exe nor below a folder named after its id), and launchers before 0.9.0 refuse ${game_root}
# itself: its copy has no [[game_files]], and its game's files are the hand install (runners/redengine/README.md).
gi_overrides() {
	MANIFEST="$1"
	[ -n "$GI_REPO$GI_VERSION$GI_ID" ] || return 0
	MANIFEST="$2"
	cp "$1" "$MANIFEST"
	if [ -n "$GI_REPO" ]; then
		case "$GI_REPO" in https://github.com/*/*) ;; *) echo "GI_REPO is not a GitHub repository URL: $GI_REPO"; exit 1 ;; esac
		sed -i "0,/^repo = \".*\"/s||repo = \"$GI_REPO\"|" "$MANIFEST"
		grep -q "^repo = \"$GI_REPO\"" "$MANIFEST" || { echo "the manifest has no [integration] repo line to set"; exit 1; }
	fi
	if [ -n "$GI_VERSION" ]; then
		case "$GI_VERSION" in *[!0-9A-Za-z.+-]*) echo "GI_VERSION is not a version: $GI_VERSION"; exit 1 ;; esac
		sed -i "0,/^version = \".*\"/s||version = \"$GI_VERSION\"|" "$MANIFEST"
		grep -q "^version = \"$GI_VERSION\"" "$MANIFEST" || { echo "the manifest has no [integration] version line to set"; exit 1; }
	fi
	if [ -n "$GI_ID" ]; then
		case "$GI_ID" in
		astra.*) echo "GI_ID $GI_ID: the astra. prefix is Astra's own (a community release is refused reserved-id)"; exit 1 ;;
		*[!0-9a-z._-]*) echo "GI_ID is not an id: $GI_ID"; exit 1 ;;
		esac
		sed -i "0,/^id = \".*\"/s||id = \"$GI_ID\"|" "$MANIFEST"
		grep -q "^id = \"$GI_ID\"" "$MANIFEST" || { echo "the manifest has no [integration] id line to set"; exit 1; }
		# every [[game_files]] table, to the next table's header (a comment line in between goes too: a copy)
		awk '/^\[\[game_files\]\]/ { skip = 1; next } /^\[/ { skip = 0 } !skip' "$MANIFEST" > "$MANIFEST.tmp"
		mv "$MANIFEST.tmp" "$MANIFEST"
		! grep -q '^\[\[game_files\]\]' "$MANIFEST" || { echo "the copy still has [[game_files]]"; exit 1; }
	fi
}
