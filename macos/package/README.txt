Sid Meier's Pirates! - 64-bit rebuild for macOS (Apple silicon)
================================================================

An unofficial reconstruction of Sid Meier's Pirates! (2004) from source. It plays the game from your own copy: it
needs the game's data folder (the one that holds Pirates!.exe and the Assets folder, e.g. from a GOG, Steam or
retail install). This app contains none of the game's data.

Start
-----
Open Pirates64.app. On the first start it asks for the game folder and remembers it
(~/Library/Application Support/pirates64/Config.ini). To use another folder, set PIRATES_GAME_DIR, or edit that file.

macOS says the app cannot be opened
-----------------------------------
The app is signed ad hoc, not with a Developer ID, and is not notarized, so Gatekeeper blocks a downloaded copy.
macOS 15 and later: try to open it once, then System Settings > Privacy & Security > scroll down > "Open Anyway".
Or, in Terminal:  xattr -dr com.apple.quarantine /path/to/Pirates64.app

Graphics are native Metal (Apple silicon, macOS 12 or later). Third-party components: THIRD_PARTY_MACOS.txt and the
licences folder.
