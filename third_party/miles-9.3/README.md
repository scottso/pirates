# Miles Sound System 9.3

Both games ship Miles 9.3y (AS2 `mss32.dll`, GoH `mss64.dll`, plus `mss/` plugins) and import it by name: AS2 48
functions (editor 46), GoH 50. The SDK here is 9.3b (`D:\vault\milesss-v9.3b`, the archived full SDK with source);
every one of those imports is in its `mss32.lib` / `mss64.lib`, and 9.3b's `mss.h` declares them the same way.

| path | what | used by |
|---|---|---|
| `include/` | `mss.h`, `rrcore.h` (SDK 9.3b) | all builds |
| `lib/win32/mss32.lib` | SDK 9.3b import library | matching build (runs on the game's 9.3y `mss32.dll`), modern Win32 |
| `lib/win64/mss64.lib` | SDK 9.3b import library | GoH measurement, for reference |
| `modern/win64/mss64.lib` | import library of our own x64 build of the SDK source | modern x64 |
| `runtime/win64/` | our x64 build: `mss64.dll`, `mss64midi.dll`, `miles/` plugins (asi codecs, flt filters) | modern x64 |
| `runtime/win32/` | SDK 9.3b redistributables: `mss32.dll`, `mss32midi.dll`, `miles/` plugins | modern Win32 |

The matching build never ships a Miles DLL: the original 9.3y files stay in the game directory. There is no own
Win32 build of the SDK source yet; the SDK's redistributables stand in for it.

Our x64 build has one fix of ours since 2026-12-17: a stream's position no longer jumps ahead by the whole buffer ring
when a chunk is refilled (`loadedbufstart` in `mss.h`).
