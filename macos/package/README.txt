Sid Meier's Pirates! - 64-bit rebuild for macOS (Apple silicon)
Build @BUILD_DATE@, @BUILD_COMMIT@

What this is
------------
A rebuild of Sid Meier's Pirates! (2004) from reconstructed source, as a native Mac app (Apple silicon only; macOS 12
or later). It plays the game from your own copy: it needs the Windows version of Pirates! (GOG, Steam or the retail CD
version), which you copy to your Mac. This download contains none of the game's data. It adds widescreen and modern
resolutions, an optional WASD control scheme, controller support and fixes for bugs of the original. The project's
changelog (changelog.txt in its repository) lists every difference from the original.

Install
-------
1. Drag Pirates64.app to Applications, or anywhere else you like, and eject the disk image. It does not need to be near
   the game.
2. Have the game's folder on your Mac: the one that holds Pirates!.exe and the Assets folder (with Assets/Pak0.FPK).
   Nothing is installed into it or changed in it.
3. Open Pirates64.app. The first time, it asks for the game folder (picking the Assets folder itself works too) and
   remembers the choice. To use another copy later, change GameFolder in the [Modern] group of Config.ini (see below).

If macOS says it can't verify the app
-------------------------------------
macOS checks a downloaded app. If it says it cannot verify that Pirates64.app is free of malware, or that the
developer cannot be verified, the copy you have is not notarized by Apple. Try to open the app once, then open
System Settings > Privacy & Security, scroll down and choose "Open Anyway" (macOS 15 and later; on older versions,
right-click the app and choose Open). Or, in Terminal:
    xattr -dr com.apple.quarantine /path/to/Pirates64.app
You only need to do this once per downloaded copy.

Settings and saves
------------------
Nothing is written to the game folder or to the app. Everything is under ~/Library/Application Support/pirates64/:
- Settings: Config.ini there, written by the game on its first run. Most settings are in the game's Options screens
  (Video Settings, Audio Settings, Controls and Timing, Gameplay Fixes); the rest are keys in its [Modern] group.
- Saved games, the Hall of Fame and KeyMap.ini: in Documents/My Games/<name of your game folder>/ there.
- The WASD controls: Options, "Controls: Numpad / WASD" (or ControlScheme = 1 in the [Modern] group of Config.ini).
  Their keys are in KeyMap_WASD.ini inside the app (right-click Pirates64.app, Show Package Contents, Contents,
  Resources). To change them, copy that file into the My Games folder above and edit the copy: the game reads that
  copy when there is one.
- Controllers (Xbox, PlayStation, Switch Pro and most others) work without setup. Options, "Controller Layout" shows
  what each button does.
- Options, Audio Settings, "3D Headphone Audio" renders 3D sounds for headphones (Off, Apple Spatial, HRTF); it applies
  at the next start.
- Troubleshooting: the graphics log is ~/Library/Logs/pirates64/d3d9metal.log (rewritten every run); the shader cache
  in ~/Library/Caches/pirates64/ is safe to delete.

@KEYBOARD_CONTROLS@Uninstall
---------
Delete Pirates64.app. To remove its settings and saved games as well, delete ~/Library/Application Support/pirates64
(and, if you like, ~/Library/Logs/pirates64 and ~/Library/Caches/pirates64). The game folder is never touched.

Graphics are native Metal. Third-party components and their licences are inside the app, in Contents/Resources
(THIRD_PARTY_MACOS.txt and the licenses folder).
