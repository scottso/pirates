# 3D headphone audio

**Status: PR 1 (macOS, Apple Spatial Audio) implemented 2026-12-13. Checked: the macOS build (0 warnings), `miles_test` (the
stereo output is byte-identical to before with the option off; the direction, bus and loudness checks of the spatial
seam), a headless menu run with the option on and the muted driver (stereo output, log line, row drawn, setting
saved). NOT checked: any sound through the Apple back end (no run opened an audio device), head tracking, the default-device
rebuild, the Linux build. The user listened with AirPods Pro 3 on 2026-12-13 and accepted it (head tracking works); it is in the changelog.**

`[Modern] HeadphoneAudio` in `Config.ini`: 0 (default) the stereo mix the game always had; 1 the best 3D back end the
platform has (macOS: Apple Spatial Audio, our HRTF if that will not open; Linux: our HRTF); 2 our own HRTF (see "Our HRTF"
below; on the Mac it is the A/B mode). Options, Audio Settings, "3D Headphone Audio": Off / On on Linux, Off / Apple Spatial
/ HRTF on the Mac (Off / HRTF where the Apple back end is not there); shown whenever `MilesHeadphoneAudioAvailable()`
(always now: the HRTF is software), applied at the next start because the back end is chosen when the audio driver opens.

## What it does

- **Without it** `linux/miles/src/miles.cpp` pans each 3D voice with a constant-power law and sums everything into one
  stereo stream (SDL). That gives left and right, no front/back and no height; and the game removes the height anyway:
  `AudioDriver::SetPosition3D` passes z = 0.
- **With it (macOS)** `macos/miles_spatial.cpp` builds `AUSpatialMixer` -> DefaultOutput (joined with
  `kAudioUnitProperty_MakeConnection`; algorithm `UseOutputType`, output type from the default device: headphones,
  built-in speakers or external speakers; head tracking on for headphones when macOS 12.3 has it). 32 mono buses are
  point sources, one per positioned voice (a voice keeps its bus while it plays; a 33rd voice is panned); one stereo bus
  is bypassed (2D voices, streams, the music, the interface and the Bink movies' sound: never rotated by head tracking).
  The mix stays at the game's 22050 Hz and the output unit converts to the device (the offline check of the mixer at
  22050 Hz worked); one cycle of `Mix()` per mixer render fills the buses, run from the mixer's pre-render notify (so
  directions apply before the render; the bus callbacks only copy). What leaves the mixer is clamped to full scale in the
  post-render notify, as the stereo output's clamp does. The whole mix runs on Core Audio's IO thread, so the device buffer
  is raised to at least 1024 frames (best effort, logged when refused). A panned overflow voice (all 32 buses taken) moves
  onto a bus once one frees.
- **Distance falloff, cones and doppler are the game's** (`Attenuate3D` / `DopplerPitch`, the split twins of the pan's `Gains3D` arithmetic, which stays verbatim for the stereo path; the
  mixer's own distance is held at its reference; unity gain, a bus carries the same energy as the panned voice, checked
  in `miles_test`). The level still changes with direction, because that is what the HRTF does. Re-measured offline
  (2026-12-13, `macos/tests/audio/miles_spatial_offline.cpp`, the real mixer configuration, white noise, the energy of both
  ears against the input's, dB; the voice buses have `ReverbBlend` 0 and the trim below, see Reverb): straight ahead -3.0, the
  near ear to the side -0.4 (both ears -0.2 / -0.0), behind -5.4, ahead and 30 degrees below -3.4, ahead and 45 degrees above
  -2.8 (so the overhead battle comes out about 0.3 dB quieter than the horizon, not 2). The mixer's default blend of 30
  had been lowering every voice by 1.55 dB at every angle; with the blend at 0 they would be 1.55 dB louder than in the
  version the user accepted, so every voice bus is turned down by exactly that (`VOICE_BUS_TRIM` = 10^(-1.55/20) = 0.8366,
  applied where `BusInput` copies a voice bus to the mixer in `macos/miles_spatial.cpp`; not the bed, the bypass or the
  send; the shim and the stereo path are untouched). Offline the trimmed blend-0 figures equal the old blend-30 ones to
  0.01 dB. The figures written here before the fix (-0.9, +1.3, -3.5, -2.1) came from another method of measuring and are
  not reproduced by this one.
- **Direction** (`SpatialDirection` in `miles.cpp`, shared by every spatial back end): the listener's frame is `listenerFace`
  and the right axis `Gains3D` already uses (the game passes `-up`, a flipped up; the real up is derived from the same
  cross product). Azimuth is 0 ahead, positive to the right; elevation positive above. The source's z is the height
  the game now passes (`MilesSetSample3DHeight`, called after the position in `AudioDriver::SetPosition3D`); the
  listener's z is its own, so a raised listener hears a sea-level sound below it. Elevation is clamped to -30..+60 degrees
  (an overhead battle camera would otherwise put everything far below). Height never changes the distance falloff (distance still
  uses z = 0).
- **Elevation table** (`s_scriptElevations`, `src/audio/Sound3D.cpp`): script-placed sounds are put level with the listener
  (`GetPlacement`), so a gull would come from the horizon. A row gives a script an elevation (a fixed one, or a random one
  in a range, drawn per play from a generator of its own, never the game's `g_audioRandomSeed` or `rand`, so a seeded run
  plays the same). It is applied through `MilesSetSample3DElevation`, overrides the height, is direction-only, and is used only when
  `HeadphoneAudio` is not 0. The table is the one the user approved on 2026-12-13 (birds above, thunder, owl, sails and
  pulleys above, wake, splashes, reef, crickets, mice, creaks and farm animals below; the ship battle's splashes and sail
  up/down are explicit 0 rows, because without a row they would take the height path and sound below a raised battle
  listener). The wake, the sails and the reef are placed by the caller; they get theirs by id too (`ApplyScript`).
- **Muted runs stay muted.** `SDL_AUDIO_DRIVER=dummy` (or `disk`), and manual mixing (the tests), always use the SDL stereo
  output whatever the setting. If Apple Spatial Audio cannot open or start, the stereo output is used. The log line
  `pirates64: audio back end: <name> (<detail>)` names what is in use (the Apple one names the device, headphones or
  speakers, and whether head tracking is on: that is the property read back from the mixer, not proof that tracking is
  running).
- The default output device changing (headphones plugged, AirPods connected) rebuilds the units on a private queue, so the
  mixer's output type and head tracking follow the device; a failed rebuild is logged and leaves silence until the next one
  succeeds.

## Follow-up (macOS): personalized HRTF, reverb, ambience beds

**Status: implemented 2026-12-13; accepted by listening 2026-12-13 with AirPods Max (personalized HRTF, scene reverb send bus, head-tracked ambience beds, the -1.55 dB voice trim, the distance-faded send; the first version was accepted earlier with AirPods Pro 3).** Checked: the macOS build (0 warnings), `miles_test` (seam tests for the
send, the beds and the resets, off-path hashes unchanged: macOS `a018ab581211e981`, Linux `81ac5bfaf2d9f33d`), the Linux
build and `miles_test` in the container, the offline harness `macos/tests/audio/miles_spatial_offline.cpp` (the real
`BuildUnits` configuration rendered by hand: the send bus gives a tail, a voice bus gives none, the bed bus carries audio,
the room is switched), and a muted headless run (the stereo back end, nothing played through the Apple one). Not checked
by the harness (covered by the listening test above): the personalized HRTF with a real profile, the room switch on a device, head tracking with the bed.

- **Personalized HRTF.** `BuildUnits` sets `kAudioUnitProperty_SpatialMixerPersonalizedHRTFMode` to Auto (follow System
  Settings, which is also the default) on macOS 13+. After the initialisation `AnyInputIsUsingPersonalizedHRTF` (macOS 14+)
  is read into the back-end log line (`personalized HRTF yes/no/unknown`), and asked again once after about 200 cycles
  (a line of its own), because the answer straight after init can be a not-yet. Offline, with nothing playing, it says no.
- **The blend fix.** A `UseOutputType` bus produces no wet signal; its `ReverbBlend` (default 30) only lowers the dry. All
  voice buses and the bed now have blend 0; the voice buses are trimmed by -1.55 dB to keep the accepted loudness (see What it does).
- **Reverb.** One more mono bus (the send) with the algorithm HRTFHQ, straight ahead at the reference distance, blend 100,
  next to the voice buses; `UsesInternalReverb` is on for the mixer. A scene's room (`AUReverbRoomType`) is a property, set
  off the audio thread (the back end's queue, under the graph lock) while the global reverb gain (a parameter) is at -40 dB:
  when the scene wants another room the level falls to the floor (800 dB/s), the room is set, and the level comes back
  (200 dB/s). A scene with no room leaves the room as it is and sends nothing. The mixer starts in MediumRoom.
  - The scene: `AudioManager::PushScene` / `PopScene` call `MilesSetHeadphoneRoom(room, amount)` from the top of the scene
    stack (`s_sceneReverbs`, `AudioManager.cpp`); an empty stack is none. The room never comes from the loaded sound
    contexts.
  - A sound's send is its own multiplier (`MilesSetSampleReverb`; wet 1.0, light 0.4, dry 0, by script id) times the
    scene's amount, in the mixer (`MixVoiceSpatial`, `Mix`), ramped across the block. A 3D voice sends its mono source at its sample volume times the square root of the distance rolloff (the game's
    distance law, `Attenuation::rolloff`, no cone, no pan): half the dry signal's falloff in dB, so far sounds are
    relatively wetter, a distance cue, without becoming all reverb; muted at its maximum distance, it sends nothing. A 2D voice stays on the stereo bypass for its dry part and also sends the mono of what it plays, (L+R)/2.
    The Bink movies' sound and anything played through `PrepareMusic` (`g_musicSound`: the narration, leaders'
    speeches, stingers, the jail bed) are dry (`Sound2D::SetHeadphoneDry`, set by `AudioManager::PlayStreamed2D`); other
    streams follow the tables.
  - The tables: 3D in `Sound3D.cpp` (`s_reverb3DScripts`), 2D in `Sound.cpp` (`s_reverb2DScripts`), next to
    `s_scriptElevations`. Text-key sounds (`PlaySoundByName`) are scripts, so the id tables cover them. A script not in a
    table is dry. Duel hit, parry and miss cues, stealth alerts, the interface, music and the fame sting are in no table.
  - **How every sound is treated.** The rule set is the two tables plus the dry rules: a sound has a send only if a row
    holds it (wet 1.0 or light 0.4), and the music path (`SetHeadphoneDry`) overrides any row. Every room-scene sound is
    either in a table or dry by a rule; the full inventory (live/dead, scene, treatment) is regenerated by the
    inventory script and lists none unclassified. Decided dry (2026-12-13): the 14 `S2D_Generic_` interface sounds
    (IF*, PriceUp), ShipBell, CoinLoop, CoinsEnd, `S2D_Carib_Boing`, `S2D_Opening_Pencil`, the fame sting, the Caribbean
    leaders' speeches (Chief_Sells/TakeThis/Buy, Monk_Amnesty/Sells/Buy, HavenMustache, HavenKnife), the opening
    narration (OpenBart, OpenPC, OpenPoints, OpenChoice), the dance stumble footsteps (FootHard/Norm/Soft/Slide),
    `S3D_Town_CrewSneak`, plus the duel hit/parry/miss cues, stealth alerts and outdoor animals. The dance tuning and
    outro rows (0.33) are dead, as the music path forces them dry. Merchant/shipwright ambience beds are light sends
    but not in the bed list.
- **Ambience beds.** A stereo bus in the mode AmbienceBed with the algorithm `UseOutputType` (set explicitly: left at its default, equal-power panning, it was a crude pan and 1.8 dB louder than the bypass), blend 0: rotated with the head's yaw, unlike the
  bypass, fixed in the world's orientation, not position. The 2D scripts SmoothWind 97, SSWindRampart 132, OceanWaves 100,
  BeachWaves 101, WindStream 94, RainStorm 91, Rumble 93, ShipDuelSFXBed 119, DuelCourtAmb 124, DuelTavernAmb 125,
  LandBattle_AmbientBed 164 and TavernAmbBed 301 are marked after every open in `Sound2D` (also the re-open in
  `UpdateDelay`) through `AudioDriver::SetAmbience2D`, which resolves to the sample or the stream's sample
  (`s_ambienceScripts`, `Sound.cpp`). `RumbleAmb` 105 is a one-shot: it stays on the bypass. Volume, pan and pitch
  are applied before the routing, as for the bypass. Measured offline (the real configuration): stereo noise in the bed bus comes out 0.01 dB from the
  bypass; for a left-only signal the left ear is 0.8 dB lower than the bypass and the right ear gets it 8 dB down.
- **Shim.** `miles_ext.h`: `MilesSetHeadphoneRoom`, `MilesSetSampleReverb`, `MilesSetSampleAmbience`. `spatial_backend.h`:
  `Block` has an optional stereo `ambience` and a mono `reverb` (NULL: the back end has none, and the voices go where
  they went), `room` and `reverbAmount`. The send and bed fields of a sample are reset when it is loaded again, like the
  elevation (so the game sets them after every open). All of it is in `MixVoiceSpatial` and `Mix`'s spatial branch: the
  original `MixVoice` / `Gains3D` are untouched.
- **Switches for A/B (environment, read when the back end opens):** `PIRATES_HP_NO_PERSONAL=1` (personalized HRTF Off),
  `PIRATES_HP_NO_REVERB=1` (no send bus, no internal reverb), `PIRATES_HP_NO_BEDS=1` (beds stay on the bypass). The
  blend fix has no switch.
- **The tables as coded** are in `DECISIONS.md` (2026-12-13, reverb and beds).
- **Open:** the amounts were guesses, accepted by listening 2026-12-13 (a send is `multiplier x amount` as a linear gain into a reverb at
  0 dB): 0.25 is -12 dB. The duel captains' and pirates' Hit and Miss voices (not the weapons' cues) are light, the
  town sneak's Mice, Distract and CrewSneak are dry (unlisted), the tavern duel uses MediumRoom, the deck duels and the
  rampart no room. The Indian village pushes `AS_Carib`, so it gets the Caribbean town's room (LargeRoom 0.05), which is
  within the approved "none or faint". The 3D voices' loudness is the accepted one (the 1.55 dB the blend fix adds is trimmed off).
- **Threading.** The audio thread allocates and dispatches nothing: it leaves the room to switch and the one-off
  personalized check in atomics, and a 20 ms timer on the back end's queue picks them up. A refused room is remembered
  and not asked for again until the device is rebuilt.

## Our HRTF (Linux mode 1 and 2, macOS mode 2)

**Status: implemented 2026-12-13; accepted by listening 2026-12-13 (macOS, AirPods, mode 2 against mode 1 Apple Spatial: "Listen test sounds good."). Heard on macOS only; Linux hardware and the Steam Deck have not been tried yet.** Checked: the macOS build (0 warnings),
`miles_test` on macOS and in the Linux container (off-path hash unchanged on both: `a018ab581211e981`, `81ac5bfaf2d9f33d`; all
the HRTF checks below pass on both), the full Linux build (the container, x86-64 under emulation), a muted headless menu run on
the Mac with `HeadphoneAudio = 2` (stereo output, the row draws "HRTF"), and a scratch program that opened the real CoreAudio
device with mode 2 and with mode 1, played a silent moving voice through the audio callback and logged `Software HRTF (SADIE II D1,
SDL coreaudio)` and the Apple line. NOT checked: the sound itself (no listening yet), a Linux audio device, a Steam Deck.

- **Where it sits.** `linux/miles/src/hrtf.cpp` (plain C++, no platform calls) consumes the same `Block` the Apple back end
  does: the positioned voices are on the voice buses with their azimuth and elevation (`SpatialDirection`: the listener's
  frame, the game's real heights, the per-script elevations), at the game's loudness (`Attenuate3D`, cones, doppler: the
  Apple path's code, the twin of the pan's `Gains3D`, which stays verbatim). `MixHrtf` in `miles.cpp` runs the mix with such a block, convolves every active bus
  and adds the two ears to the stereo mix (2D voices, streams, the music, the interface and the Bink movies' sound are in
  it, untouched), clamps, and hands it to the SDL stereo stream as the plain output does. So it works on any SDL audio
  device and has no head tracking. Stereo 3D sources are downmixed to mono, as for the Apple buses. The 32 voice buses are
  the limit (a 33rd positioned voice is panned, as on the Apple path): it is the seam's size, shared with the Apple back end.
- **Data.** SADIE II subject D1 (the Neumann KU100 dummy head), University of York, Apache-2.0: 256-tap, 48 kHz HRIRs
  (diffuse-field equalised, low-frequency extended and windowed by the authors), from Zenodo record 12092466. The table
  `linux/miles/third_party/sadie2_d1/hrtf_sadie2_d1_22k.h` is generated once by `convert.py` there (download, md5 check,
  h5py + scipy; not run at build time): resampled to the mixer's 22050 Hz (`resample_poly` 147/320, no trimming, so the
  interaural delays stay), padded to 128 taps (118 are non-zero), 9 rings of elevation (-45 to 75 degrees every 15) with
  80 azimuths each plus the +90 degree pole, 721 directions, int16 with one scale, 0.73 MB of source. The database's azimuths
  are every whole degree plus 40 extra points a ring, not a regular 0.9 degrees, so each of the 80 is the native point nearest a
  multiple of 4.5 degrees (never more than 0.5 degrees off). SOFA's azimuth is counter-clockwise (+90 is the left; checked: the
  left ear is the louder there), ours is positive to the right: the renderer turns it around. The source file is not
  vendored; the licence text and the Apache 4(b) modification notice (the header's comment) are, and the packages ship the
  licence (`SADIE-II-LICENSE.txt`: the macOS bundle's `licenses/`, the AppImage's `share/doc/pirates64/`) and list it in
  `THIRD_PARTY_LINUX.txt` and `THIRD_PARTY_MACOS.txt`.
- **Rendering.** Per voice, the filter for its direction is the bilinear interpolation of the four nearest measured
  responses (ring and azimuth; above the last ring toward the pole; below -45 degrees the lowest ring), time-domain
  FIR convolution in a 16-output tile kernel the compiler vectorises, history of 127 frames per voice bus. A direction that
  moved by half a degree or more since the filter in use gets a new filter, and the output ramps linearly from the old one
  to it over a fixed 256 frames (11.6 ms), carried across cycles of any size (a direction that changes mid-ramp starts the
  next ramp from what the last had reached; two convolutions while ramping, one otherwise), so a moving source never steps.
  A voice is identified by the start of its sample (`Block::start`, counted by `AIL_start_sample`): a handle started again on
  the bus it had gets fresh state, not the last sound's filter and history. When a bus stops being used the filter's last
  127 frames ring out on silence before the state is dropped, so a stopped sound does not end in a step. The table is the head's free field only:
  no room, no reverb, no distance filtering beyond the game's own.
- **Loudness.** The game's attenuation is unchanged. One global gain (2.45 on the table's scale) is set so that white noise
  straight ahead carries the energy of the constant-power pan's: the two ears together equal 0.5 + 0.5 of the input's
  (`hrtf::Calibration`; measured in `miles_test` through the mixer: -0.03 dB against the stereo pan, tolerance 1 dB).
  Other directions differ, as a head does (offline, white noise, both ears against the pan, dB): 90 degrees right +2.9 (the
  near ear +5.7, the far ear -7.7), 45 degrees right +2.0, behind -2.1, 90 degrees left +1.9.
- **Cost.** 32 voices, every one changing direction every cycle (every filter crossfading), 1 s of audio: 12 ms on an
  Apple M-series core (`miles_test` has a 500 ms budget, half of real time).
- **Modes.** Linux: 1 and 2 are the HRTF. macOS: 1 is Apple Spatial Audio and, if it cannot open or start, the HRTF; 2 is the
  HRTF, so the two can be compared by ear. The log line names it: `pirates64: audio back end: Software HRTF (SADIE II D1, SDL
  <driver>)`. A muted SDL driver (dummy, disk) and manual mixing keep the stereo pan whatever the mode;
  `MilesMixHrtfForTest` is how `miles_test` runs the HRTF output offline.
- **Speakers.** The HRTF path is binaural whatever the output is: on speakers it still sounds as on headphones (Apple's
  mode 1 switches its output type with the device; this one does not). It is meant for headphones.
- **Not on the HRTF path (future work).** The scene reverb sends and the ambience beds (macOS' Apple back end only): with the
  HRTF the beds play as plain stereo on the bypass and nothing is sent to a reverb, so a tavern or courtyard is dry. A reverb
  for it (a feedback delay network or a short convolution per scene) and a bed rendered as a rotating field are possible;
  neither is decided. No head tracking (the Mac's Apple back end has it). No individualised HRTF: one dummy head, so the
  elevation and front/back cues work for some people more than others; the interpolation is in the time domain without
  aligning the interaural delays, which smears the highest frequencies between grid points a little. The HRIR's own onset
  delay (a few milliseconds) is not in `AIL_digital_latency`.
- **Checks** (`linux/miles/test/miles_test.cpp`, `TestHrtf`): the off-path hash is the old one (macOS `a018ab581211e981`,
  Linux `81ac5bfaf2d9f33d`); the filters are calibrated, a source on the left gives the left ear 11.8 dB more energy (right: 13.4
  dB); ahead the ears are within 2 dB (1.5 measured: the dummy head is not exactly symmetric); front and back, up and down, the
  front-left and back-left spectra differ by up to 4.0, 13.4, 9.7 and 8.5 dB across seven bands (band means); a source 3 above
  the listener at 4 ahead has the table's +36.9 degree spectrum (1.0 dB off, against 12.3 dB from the -36.9 one), 3 below the
  -30 degree one; a direction step every 23 ms and a fast 180 degree turn between cycles, also in cycles of 7, 13 and 64
  frames, make steps no larger than a still source's (the fast turn fails the check without the ramp: 0.348 against 0.079);
  a handle restarted on its bus has the new side from the first frame (right 31.3 against left 1.1 in energy); a stopped voice
  rings out 127 frames and is then silent, in cycles of 8 frames too; level straight ahead against the pan; no NaN or subnormal; 32 moving voices
  in time; a 33rd still plays; a 2D voice is bit-identical through the HRTF output and the stereo one.

## Seams (spatial back ends)

`linux/miles/src/spatial_backend.h` is the interface: a `Block` per cycle (stereo plus 32 mono voice buses with azimuth and
elevation) filled by `Mix()`. The Apple back end owns its device and consumes the block on its audio thread; our HRTF
consumes it inside the SDL callback (`MixHrtf`). `MilesHeadphoneAudioAvailable()`, `MilesAppleSpatialAvailable()`,
`MilesSetHeadphoneMode` and `MilesActiveAudioBackend` are the public side (`linux/miles/include/miles_ext.h`, outside
`mss.h`, gated `PIRATES_LINUX || PIRATES_MACOS` in the game because Windows links RAD's Miles 9.3). `MilesMixSpatialForTest`
runs a block offline.

## Checks

- `clang++ -std=c++17 -Wall -Wextra -Ilinux/miles/src macos/tests/audio/miles_spatial_offline.cpp -framework AudioToolbox
  -framework CoreAudio -framework CoreFoundation -o <out>` and run it (no device; about a minute): the real mixer
  configuration of `BuildUnits`, with the loudness table above, the send, the bed and the room switch.
- `cmake --build build/macos --target miles_test && SDL_AUDIO_DRIVER=dummy build/macos/miles/miles_test <game folder>`:
  "off path unchanged" hashes a fixed scene of moving, turning, cone, doppler, stereo and 2D voices against the value taken
  from the mixer before the seam was cut; "spatial seam" checks azimuth and elevation (signs, the turned listener, the
  clamp, the override), the energy, and the bus assignment.
- Muted headless run with the option on: `HOME_DIR=<home with HeadphoneAudio = 1 and AudioSystem = 1> macos/tests/headless/run.sh menus <tag>`
  (the runner already sets `SDL_AUDIO_DRIVER=dummy`) logs `audio back end: SDL stereo (dummy, the SDL audio driver is muted)`.

## Open

- Listening test done 2026-12-13 (AirPods Pro 3, accepted, head tracking works). Control Center shows Spatial Audio "Not available" for the game, so the comparison with "Spatialize Stereo" was not possible; it was option off against on.
- One cycle of delay in a new voice's direction (the mixer reads a parameter set during a render on its next render);
  nothing was reported about it in the listening test.
- The HRTF has not been listened to (the user's test: mode 2 against mode 1 on the Mac, then Linux with headphones, on a
  Steam Deck too). Reverb and beds for it: see Our HRTF, "Not on the HRTF path".
