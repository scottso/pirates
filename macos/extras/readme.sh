#!/bin/bash
# Writes the README.txt of one platform's extras download (this readme is inside each: a disk image for macOS, a .zip for Linux and Windows).
#
#   readme.sh <mac|linux|windows> <out file> [<base readme>]
#
# The text is the extras notice (what this build is, what it adds, how to get the High Res Textures row to appear, whether the file is
# signed), then the platform's own readme:
#   mac      written here (upstream's macos/package/README.txt describes the ad hoc signed plain build: wrong for this signed one)
#   linux    written here (linux/README.md is for people who build the game; the AppImage's own text is in AppRun and
#            README-steamdeck.md, which this readme summarises)
#   windows  the readme the build's package already holds (pirates64_readme.txt), given as <base readme>; its lines are kept as they are
#            and the notice is put in front of them (CRLF, like the file)
# Environment: TAG (1.2.4-extras), VER (1.2.4), FORK and UPSTREAM (owner/repo), SIGNING (mac only: adhoc for a dry run, else
# developer-id). The Windows output has CRLF line ends, the others LF.
set -euo pipefail
die() { echo "readme.sh: $*" >&2; exit 1; }
[ $# -ge 2 ] && [ $# -le 3 ] || die "usage: readme.sh <mac|linux|windows> <out file> [<base readme>]"
platform=$1 out=$2 base=${3:-}
: "${TAG:?}" "${VER:?}" "${FORK:?}" "${UPSTREAM:?}"
fork_url="https://github.com/$FORK"
up_url="https://github.com/$UPSTREAM"

case "$platform" in
  mac)
    if [ "${SIGNING:-developer-id}" = adhoc ]; then
      signed="This copy of Pirates64.app is only ad hoc signed and not notarized (a dry run of the build workflow), so macOS may
refuse a downloaded copy: try to open it once, then System Settings > Privacy & Security > Open Anyway, or run
xattr -dr com.apple.quarantine /path/to/Pirates64.app in Terminal."
    else
      signed="This copy of Pirates64.app is signed with a Developer ID and notarized by Apple."
    fi
    folder="your Pirates! folder (the one you chose when the game first asked for it)"
    folder_note=""
    ;;
  linux)
    signed="This AppImage is not code-signed."
    folder="your Pirates! folder, next to Assets"
    folder_note="       On every start the AppImage links that folder into the game's own folder,
       ~/.local/share/pirates64/Sid Meier's Pirates!/, where the game looks for it. A real folder of that name
       already there is never replaced."
    ;;
  windows)
    signed="pirates64.exe and the DLLs are not code-signed, so Windows SmartScreen may warn when you start it."
    folder="your Pirates! folder, next to pirates64.exe"
    folder_note=""
    ;;
  *) die "unknown platform '$platform'";;
esac
[ "$platform" != windows ] || [ -f "$base" ] || die "windows needs the build's readme as the third argument"

notice() {
  cat <<EOF
Pirates64 $TAG: the extras build (unofficial)
$(printf '=%.0s' $(seq 1 $((${#TAG} + 36))))

This is not an upstream release. It is built from the "extras" branch of $fork_url,
which is the upstream project's current development source ($up_url)
plus additions that upstream does not have. That source can be newer than upstream's latest release, $VER;
$VER is only the number this download is filed under. The release page
$fork_url/releases/tag/$TAG
lists what it contains. The main menu's version line (bottom right) ends in ($TAG).
A problem with the extras goes to $fork_url/issues;
a problem that also happens in the official build can go to upstream.

$signed

What it adds
------------
- High Res Textures: optional, denser textures for the 3D world (terrain, ocean, ships, buildings, props, crew;
  not the menus, fonts or the HUD), read from a folder called "High Res Assets". It is off by default. The textures
  are not included, because they come from the game's own data: you make them from your own copy of the game.
  The option appears only when the folder exists and holds textures. To get it:
    1. Make the folder with the project's tools: unpack the game's Assets/*.FPK (tools/fpk/unfpk.py), upscale the
       textures (texup, or another upscaler), then run tools/highres/build_highres.py to copy the safe ones into a
       folder named "High Res Assets". The steps, with the exact commands, are in the section "High-resolution
       textures (optional)" of
       $fork_url/blob/extras/README.md
       and the details and limits are in docs/features/high_res_assets.md there.
    2. Put "High Res Assets" in $folder.${folder_note:+
$folder_note}
    3. Start the game: Options, Video Settings, "High Res Textures" is now in the list. It takes effect after a
       restart. The same switch is HighResAssets = 1 under [Modern] in Config.ini, or /HIGHRES on the command line for
       one run. The full set is about 3.2 GB on disk and needs roughly 200 to 400 MB more memory.
  Status: it was developed and checked on macOS only (one machine). It is built into the Linux and Windows files too,
  but has not been tested on Linux or Windows.
- Anything else the release page lists under "What this build is".

EOF
}

linux_body() {
  cat <<'EOF'
Sid Meier's Pirates! - 64-bit rebuild for Linux (x86-64)
========================================================

A rebuild of Sid Meier's Pirates! (2004) from reconstructed source, as a native Linux program (no Wine, no Proton),
packed as an AppImage. It plays the game from your own copy: it needs an installed Pirates! (GOG, Steam or the retail
CD version) and uses that install's game data. This archive contains none of the game's data. Graphics go through
DXVK on Vulkan 1.4, so it needs a graphics card and driver that support it.

Start
-----
1. Run Pirates64-x86_64.AppImage. The .zip stores its executable permission; if your unpacking tool dropped it, make it
   executable again (chmod +x Pirates64-x86_64.AppImage).
2. The game needs the folder of your Pirates! install (the one that holds Pirates!.exe and Assets with Pak0.FPK). It
   looks for it by itself, in this order: PIRATES_GAME_DATA, the folder it used last time, the folder the AppImage is
   in, the current directory, a Steam install (steamapps/common/Sid Meier's Pirates! under ~/.steam/steam,
   ~/.local/share/Steam or an external drive), then ~/Games/Sid Meier's Pirates!, ~/Games/Sid Meier's Pirates,
   ~/Games/Heroic/Sid Meier's Pirates! and ~/GOG Games/Sid Meier's Pirates!. If it finds none it asks you to choose
   the folder (with zenity or kdialog, whichever is installed) and remembers the choice.
   If neither is installed, put the AppImage in your Pirates! folder, or start it with
   --game-dir /path/to/Pirates   (or PIRATES_GAME_DATA=/path/to/Pirates).
3. Your settings and saves are not in the Pirates! folder. They are under ~/.local/share/pirates64 (PIRATES64_HOME
   moves it): saves/ holds saved games, the Hall of Fame and KeyMap.ini; "Sid Meier's Pirates!/Config.ini" holds the
   settings. --import-saves DIR copies saved games from a Windows or Proton install, keeping the files you already have.

Options of the AppImage
-----------------------
  --help               what it accepts
  --game-dir DIR       use the Pirates! install in DIR (remembered)
  --import-saves DIR   copy saves (*.pirates_savegame, champ.ion, KeyMap.ini) from DIR
  --steamdeck          print the Steam Deck guide: adding it to Steam, the controller layout, the back grips
  --readme             says where its documents are
PIRATES64_DEBUG=1 in the environment sends the game's debug output to the terminal.

Controls and settings
---------------------
The AppImage holds the full readme (Options, controller and keyboard controls, the WASD scheme, fixes) as
pirates64_readme.txt, with the changelog and the licences. Unpack the AppImage with
  ./Pirates64-x86_64.AppImage --appimage-extract
and read squashfs-root/share/doc/pirates64/. Its Windows details (the Pirates! folder holding Config.ini, Steam presence,
crash files and the uninstall list) do not apply to Linux: use the paths above. Controllers work without setup; on a Steam
Deck see --steamdeck.

Uninstall
---------
Delete the AppImage, and ~/.local/share/pirates64 if you also want to remove the settings and the saved games.

EOF
}

mac_body() {
  cat <<'EOF'
Sid Meier's Pirates! - 64-bit rebuild for macOS (Apple silicon)
================================================================

An unofficial reconstruction of Sid Meier's Pirates! (2004) from source. It plays the game from your own copy: it
needs the game's data folder (the one that holds Pirates!.exe and the Assets folder, e.g. from a GOG, Steam or
retail install). This app contains none of the game's data.

Start
-----
Drag Pirates64.app to Applications (or anywhere you like) and open it from there. On the first start it asks for the
game folder and remembers it (~/Library/Application Support/pirates64/Config.ini). To use another folder, set
PIRATES_GAME_DIR, or edit that file.
Nothing is written to the game folder. Saved games and other per-user files are in
~/Library/Application Support/pirates64/Documents/My Games/<game folder name>/.

Graphics are native Metal (Apple silicon, macOS 12 or later). The options and what each setting in Config.ini does are
in the project's macOS notes (macos/README.md in the repository). Third-party components and their licences are inside
the app, in Contents/Resources (THIRD_PARTY_MACOS.txt and the licenses folder).

EOF
}

{
  notice
  case "$platform" in
    linux) linux_body;;
    mac) mac_body;;
    windows) cat "$base";;
  esac
} > "$out.tmp"
if [ "$platform" = windows ]; then
  # CRLF for the whole file, once (the base readme is CRLF already: strip first)
  tr -d '\r' < "$out.tmp" | awk '{printf "%s\r\n", $0}' > "$out"
  rm -f "$out.tmp"
else
  mv "$out.tmp" "$out"
fi
