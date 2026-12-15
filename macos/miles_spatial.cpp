// The spatial back end of linux/miles on macOS (linux/miles/src/spatial_backend.h): Apple's AUSpatialMixer feeding the
// default output unit, through the AudioToolbox C API. The mixer's rendering for headphones (HRTF), and head tracking
// with AirPods (macOS 12.3), come with the unit; this file only builds it and feeds it.
//
// 32 mono buses are point sources, one per positioned voice; one stereo bus is bypassed (the 2D voices, the movies'
// sound, the music and the interface), so it stays in the head and is not turned with it. Each cycle linux/miles mixes
// once into the block (spatial_backend.h) from the mixer's pre-render notify, and the buses copy their part out. The
// mixer's own distance is fixed at the reference distance, so the loudness is the game's.
//
// Two more buses: a stereo ambience bed (the game's wind, waves and room tones: rotated with the head, unlike the
// bypass), and a mono reverb send. The mixer's internal reverb has no wet signal from a UseOutputType bus (its
// ReverbBlend only lowers the dry), so every voice bus has the blend at 0 and the send is an HRTFHQ bus straight ahead,
// at blend 100. The scene's room is a property (set off the audio thread, behind a fade), the level a parameter.
//
// Built as its own object library (macos/CMakeLists.txt): Apple's headers must not see the game's compatibility
// prefix.
#include "spatial_backend.h"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>

#include <dispatch/dispatch.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <mutex>
#include <vector>

namespace milesspatial {

namespace {

const int MAX_FRAMES = 4096;  // a mixer slice
const int STEREO_BUS = VOICE_BUSES;
const int AMBIENCE_BUS = VOICE_BUSES + 1;
const int REVERB_BUS = VOICE_BUSES + 2;
const int BUS_COUNT = VOICE_BUSES + 3;
// Every voice bus is turned down by this (-1.55 dB): the mixer's default reverb blend had lowered the voices by that
// much, and the blend is now 0, which would make them louder than in the version the user accepted.
const float VOICE_BUS_TRIM = 0.83660f;  // 10^(-1.55 / 20)
// The room the mixer starts in, until a scene asks for another.
const int DEFAULT_ROOM = kReverbRoomType_MediumRoom;
// The reverb's level (dB) while a room changes, and how fast it falls to it and comes back (dB per second): the room
// is switched at the floor, where the old room's tail is gone.
const float REVERB_FLOOR_DB = -40.0f;
const float FADE_DOWN_DB_PER_SECOND = 800.0f;
const float FADE_UP_DB_PER_SECOND = 200.0f;
// Cycles after which the personalized HRTF is asked again (it settles once audio flows), once.
const int PERSONALIZED_RECHECK_CYCLE = 200;
// The built-in output's data source for its headphone jack ('hdpn').
const UInt32 HEADPHONES_DATA_SOURCE = ('h' << 24) | ('d' << 16) | ('p' << 8) | 'n';
// The device buffer the output asks for, in frames, when the device's is smaller.
const UInt32 MIN_DEVICE_BUFFER_FRAMES = 1024;
// A direction that moved less than this is not sent again.
const float DIRECTION_EPSILON = 0.05f;

}  // namespace

struct Backend;

struct BusRef {
    Backend* backend;
    int bus;
};

struct Backend {
    int rate = 22050;
    RenderFn render = NULL;
    void* user = NULL;

    // The units are replaced when the default output device changes, on this queue; the graph lock keeps that from a
    // latency query.
    dispatch_queue_t queue = NULL;
    std::mutex graphMutex;
    bool broken = false;  // a rebuild failed: no output until the next one succeeds
    AudioUnit output = NULL;
    AudioUnit mixer = NULL;
    bool started = false;
    bool listening = false;
    char device[128] = "";
    bool headphones = true;
    bool headTracking = false;
    // The offline test (PIRATES_SPATIAL_TEST) renders the mixer by hand: no output unit.
    bool offline = false;
    // The development switches (environment, read when the back end opens): PIRATES_HP_NO_PERSONAL, _NO_REVERB, _NO_BEDS.
    bool personalizedAllowed = true;
    bool reverbEnabled = true;
    bool bedsEnabled = true;
    // -1 unknown (macOS before 14), else whether the mixer renders with the user's own HRTF.
    int personalized = -1;
    bool reverbWorks = false;
    // The room the mixer is in (the audio thread reads it, the queue writes it) and the one being switched to.
    std::atomic<int> currentRoom{DEFAULT_ROOM};
    std::atomic<bool> switching{false};
    // The audio thread asks, the queue's poll answers: no allocation, no dispatch from the IO thread.
    std::atomic<int> pendingRoom{-1};
    std::atomic<int> refusedRoom{-1};
    std::atomic<bool> recheck{false};
    dispatch_source_t poll = NULL;
    float reverbDb = 0.0f;  // audio thread: the level last set
    long cycles = 0;

    BusRef refs[BUS_COUNT];
    Block block;
    std::vector<float> stereo;
    std::vector<float> voices;
    std::vector<float> ambience;
    std::vector<float> reverb;
    // Audio thread only. The frames of the cycle the buses are copying out (0 before the first).
    int cycleFrames = 0;
    bool haveDirection[VOICE_BUSES];
    float sentAzimuth[VOICE_BUSES];
    float sentElevation[VOICE_BUSES];
};

namespace {

AudioStreamBasicDescription Format(double rate, UInt32 channels) {
    AudioStreamBasicDescription d = {};
    d.mSampleRate = rate;
    d.mFormatID = kAudioFormatLinearPCM;
    d.mFormatFlags = kAudioFormatFlagsNativeFloatPacked | kAudioFormatFlagIsNonInterleaved;
    d.mBitsPerChannel = 32;
    d.mChannelsPerFrame = channels;
    d.mFramesPerPacket = 1;
    d.mBytesPerFrame = d.mBytesPerPacket = 4;
    return d;
}

bool Check(OSStatus status) {
    return status == noErr;
}

AudioComponent FindComponent(OSType type, OSType subType) {
    AudioComponentDescription description = {type, subType, kAudioUnitManufacturer_Apple, 0, 0};
    return AudioComponentFindNext(NULL, &description);
}

// Whether the mixer renders with the user's own HRTF (macOS 14), -1 when it cannot be asked.
int QueryPersonalized(AudioUnit mixer) {
    if (__builtin_available(macOS 14.0, *)) {
        UInt32 value = 0;
        UInt32 size = sizeof(value);
        if (Check(AudioUnitGetProperty(mixer, kAudioUnitProperty_SpatialMixerAnyInputIsUsingPersonalizedHRTF,
                                       kAudioUnitScope_Global, 0, &value, &size))) {
            return value != 0 ? 1 : 0;
        }
    }
    return -1;
}

const char* PersonalizedText(int personalized) {
    return personalized < 0 ? "unknown" : personalized != 0 ? "yes" : "no";
}

// On the back end's queue, once, a while after the first cycle: asked straight after the initialisation no input has
// rendered yet, so the answer there can be a not yet.
void RecheckPersonalized(Backend* b) {
    std::lock_guard<std::mutex> lock(b->graphMutex);
    if (b->mixer == NULL) {
        return;
    }
    b->personalized = QueryPersonalized(b->mixer);
    fprintf(stderr, "pirates64: audio: personalized HRTF %s (asked again after the first cycles)\n",
            PersonalizedText(b->personalized));
}

// On the back end's queue: the scene's room, set as a property while the reverb is at its floor.
void SwitchRoom(Backend* b, int wanted) {
    {
        std::lock_guard<std::mutex> lock(b->graphMutex);
        if (b->mixer != NULL) {
            UInt32 room = (UInt32)wanted;
            if (Check(AudioUnitSetProperty(b->mixer, kAudioUnitProperty_ReverbRoomType, kAudioUnitScope_Global, 0, &room,
                                           sizeof(room)))) {
                b->currentRoom = wanted;
            } else {
                // Not a room this system has: the one it has stays, and the scene is not asked for it again.
                fprintf(stderr, "pirates64: audio: reverb room %d was refused\n", wanted);
                b->refusedRoom = wanted;
            }
        }
    }
    b->switching = false;
}

// The queue's timer (every 20 ms): what the audio thread left in the atomics.
void PollWork(void* client) {
    Backend* b = (Backend*)client;
    int room = b->pendingRoom.exchange(-1);
    if (room >= 0) {
        SwitchRoom(b, room);
    }
    if (b->recheck.exchange(false)) {
        RecheckPersonalized(b);
    }
}

void StartPoll(Backend* b) {
    b->poll = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, b->queue);
    dispatch_source_set_timer(b->poll, dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_MSEC), 20 * NSEC_PER_MSEC,
                              5 * NSEC_PER_MSEC);
    dispatch_source_set_event_handler_f(b->poll, PollWork);
    dispatch_set_context(b->poll, b);
    dispatch_resume(b->poll);
}

void StopPoll(Backend* b) {
    if (b->poll != NULL) {
        dispatch_source_cancel(b->poll);
        dispatch_release(b->poll);
        b->poll = NULL;
    }
}

// Audio thread, each cycle: the reverb level follows the scene. A scene that wants another room than the mixer's lowers
// the level to the floor, has the room switched there, and brings the level back; a scene with no room leaves the room
// (nothing is sent to it).
void FollowRoom(Backend* b, int wanted, int frames) {
    if (!b->reverbWorks) {
        return;
    }
    bool differs = wanted >= 0 && wanted != b->currentRoom.load() && wanted != b->refusedRoom.load();
    float goal = differs || b->switching.load() ? REVERB_FLOOR_DB : 0.0f;
    float seconds = (float)frames / (float)b->rate;
    float db = b->reverbDb;
    if (goal < db) {
        db = fmaxf(goal, db - FADE_DOWN_DB_PER_SECOND * seconds);
    } else if (goal > db) {
        db = fminf(goal, db + FADE_UP_DB_PER_SECOND * seconds);
    }
    if (db != b->reverbDb) {
        AudioUnitSetParameter(b->mixer, kSpatialMixerParam_GlobalReverbGain, kAudioUnitScope_Global, 0, db, 0);
        b->reverbDb = db;
    }
    if (differs && !b->switching.load() && db <= REVERB_FLOOR_DB) {
        b->switching = true;
        b->pendingRoom = wanted;
    }
}

// One cycle, from the mixer's pre-render notify: all of the mixer's input for this render is mixed here, and the
// directions are set before the mixer reads them.
void RunCycle(Backend* b, int frames) {
    if (frames > MAX_FRAMES) {
        frames = MAX_FRAMES;
    }
    Block* block = &b->block;
    block->frames = frames;
    memset(block->stereo, 0, (size_t)frames * 2 * sizeof(float));
    for (int bus = 0; bus < VOICE_BUSES; bus++) {
        memset(block->voice[bus], 0, (size_t)frames * sizeof(float));
        block->active[bus] = false;
    }
    if (block->ambience != NULL) {
        memset(block->ambience, 0, (size_t)frames * 2 * sizeof(float));
    }
    if (block->reverb != NULL) {
        memset(block->reverb, 0, (size_t)frames * sizeof(float));
    }
    block->ambienceActive = false;
    block->reverbActive = false;
    block->room = -1;
    block->reverbAmount = 0.0f;
    b->render(b->user, block);
    if (block->reverb != NULL) {
        FollowRoom(b, block->room, frames);
    }
    if (++b->cycles == PERSONALIZED_RECHECK_CYCLE) {
        b->recheck = true;
    }
    for (int bus = 0; bus < VOICE_BUSES; bus++) {
        if (!block->active[bus]) {
            b->haveDirection[bus] = false;
            continue;
        }
        if (!b->haveDirection[bus] || fabsf(block->azimuth[bus] - b->sentAzimuth[bus]) > DIRECTION_EPSILON) {
            AudioUnitSetParameter(b->mixer, kSpatialMixerParam_Azimuth, kAudioUnitScope_Input, (UInt32)bus,
                                  block->azimuth[bus], 0);
            b->sentAzimuth[bus] = block->azimuth[bus];
        }
        if (!b->haveDirection[bus] || fabsf(block->elevation[bus] - b->sentElevation[bus]) > DIRECTION_EPSILON) {
            AudioUnitSetParameter(b->mixer, kSpatialMixerParam_Elevation, kAudioUnitScope_Input, (UInt32)bus,
                                  block->elevation[bus], 0);
            b->sentElevation[bus] = block->elevation[bus];
        }
        b->haveDirection[bus] = true;
    }
    b->cycleFrames = frames;
}

// The buses copy out what the cycle mixed for them.
OSStatus BusInput(void* refCon, AudioUnitRenderActionFlags* flags, const AudioTimeStamp*, UInt32, UInt32 frames,
                  AudioBufferList* io) {
    BusRef* ref = (BusRef*)refCon;
    Backend* b = ref->backend;
    if (ref->bus < VOICE_BUSES) {
        float* to = (float*)io->mBuffers[0].mData;
        if ((int)frames > b->cycleFrames || !b->block.active[ref->bus]) {
            memset(to, 0, (size_t)frames * sizeof(float));
            *flags |= kAudioUnitRenderAction_OutputIsSilence;
        } else {
            // The voice buses are trimmed (VOICE_BUS_TRIM); the bed, the bypass and the send are not.
            const float* from = b->block.voice[ref->bus];
            for (UInt32 i = 0; i < frames; i++) {
                to[i] = from[i] * VOICE_BUS_TRIM;
            }
        }
    } else if (ref->bus == REVERB_BUS) {
        float* to = (float*)io->mBuffers[0].mData;
        if ((int)frames > b->cycleFrames || !b->block.reverbActive || b->block.reverb == NULL) {
            memset(to, 0, (size_t)frames * sizeof(float));
            *flags |= kAudioUnitRenderAction_OutputIsSilence;
        } else {
            memcpy(to, b->block.reverb, (size_t)frames * sizeof(float));
        }
    } else {
        // The stereo bypass, and the ambience beds (the same copy from their own buffer).
        bool bed = ref->bus == AMBIENCE_BUS;
        float* left = (float*)io->mBuffers[0].mData;
        float* right = (float*)io->mBuffers[1].mData;
        const float* from = bed ? b->block.ambience : b->block.stereo;
        if (from == NULL || (bed && !b->block.ambienceActive)) {
            memset(left, 0, (size_t)frames * sizeof(float));
            memset(right, 0, (size_t)frames * sizeof(float));
            *flags |= kAudioUnitRenderAction_OutputIsSilence;
            return noErr;
        }
        for (UInt32 i = 0; i < frames; i++) {
            bool ok = (int)i < b->cycleFrames;
            left[i] = ok ? from[i * 2] : 0.0f;
            right[i] = ok ? from[i * 2 + 1] : 0.0f;
        }
    }
    return noErr;
}

// Before each render of the mixer the cycle is mixed; after it, what leaves is clamped to full scale, as the mix on
// the stereo path is (a busy battle sums past it).
OSStatus MixerNotify(void* refCon, AudioUnitRenderActionFlags* flags, const AudioTimeStamp*, UInt32,
                     UInt32 frames, AudioBufferList* io) {
    Backend* b = (Backend*)refCon;
    if ((*flags & kAudioUnitRenderAction_PreRender) != 0) {
        RunCycle(b, (int)frames);
        return noErr;
    }
    if ((*flags & kAudioUnitRenderAction_PostRender) == 0 || io == NULL) {
        return noErr;
    }
    for (UInt32 c = 0; c < io->mNumberBuffers; c++) {
        float* samples = (float*)io->mBuffers[c].mData;
        UInt32 count = io->mBuffers[c].mDataByteSize / (UInt32)sizeof(float);
        if (count > frames * io->mBuffers[c].mNumberChannels) {
            count = frames * io->mBuffers[c].mNumberChannels;
        }
        for (UInt32 i = 0; i < count; i++) {
            samples[i] = samples[i] < -1.0f ? -1.0f : samples[i] > 1.0f ? 1.0f : samples[i];
        }
    }
    return noErr;
}

// What the device is, for the mixer's rendering: headphones (this includes Bluetooth, USB and anything not known to
// be speakers), the laptop's own speakers, or speakers at the end of a cable or a display.
UInt32 OutputTypeOf(AudioDeviceID device) {
    AudioObjectPropertyAddress address = {kAudioDevicePropertyTransportType, kAudioObjectPropertyScopeGlobal,
                                          kAudioObjectPropertyElementMain};
    UInt32 transport = 0;
    UInt32 size = sizeof(transport);
    if (!Check(AudioObjectGetPropertyData(device, &address, 0, NULL, &size, &transport))) {
        return kSpatialMixerOutputType_Headphones;
    }
    switch (transport) {
    case kAudioDeviceTransportTypeBuiltIn: {
        // The jack and the speakers are two data sources of one device.
        AudioObjectPropertyAddress source = {kAudioDevicePropertyDataSource, kAudioObjectPropertyScopeOutput,
                                             kAudioObjectPropertyElementMain};
        UInt32 value = 0;
        size = sizeof(value);
        if (Check(AudioObjectGetPropertyData(device, &source, 0, NULL, &size, &value)) &&
            value == HEADPHONES_DATA_SOURCE) {
            return kSpatialMixerOutputType_Headphones;
        }
        return kSpatialMixerOutputType_BuiltInSpeakers;
    }
    case kAudioDeviceTransportTypeHDMI:
    case kAudioDeviceTransportTypeDisplayPort:
    case kAudioDeviceTransportTypeAirPlay:
        return kSpatialMixerOutputType_ExternalSpeakers;
    default:
        return kSpatialMixerOutputType_Headphones;
    }
}

void DeviceName(AudioDeviceID device, char* name, size_t size) {
    name[0] = 0;
    AudioObjectPropertyAddress address = {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal,
                                          kAudioObjectPropertyElementMain};
    CFStringRef text = NULL;
    UInt32 length = sizeof(text);
    if (Check(AudioObjectGetPropertyData(device, &address, 0, NULL, &length, &text)) && text != NULL) {
        CFStringGetCString(text, name, (CFIndex)size, kCFStringEncodingUTF8);
        CFRelease(text);
    }
}

// The whole Miles mix runs on the device's IO thread: a buffer of at least this many frames keeps a busy battle, or a
// lock the game thread holds a moment, from underrunning. Best effort; a larger buffer is left as it is.
void RaiseBufferSize(AudioUnit output) {
    UInt32 frames = 0;
    UInt32 size = sizeof(frames);
    if (!Check(AudioUnitGetProperty(output, kAudioDevicePropertyBufferFrameSize, kAudioUnitScope_Global, 0, &frames,
                                    &size)) ||
        frames >= MIN_DEVICE_BUFFER_FRAMES) {
        return;
    }
    UInt32 wanted = MIN_DEVICE_BUFFER_FRAMES;
    OSStatus status = AudioUnitSetProperty(output, kAudioDevicePropertyBufferFrameSize, kAudioUnitScope_Global, 0,
                                           &wanted, sizeof(wanted));
    if (status != noErr) {
        fprintf(stderr, "pirates64: audio: the device buffer stays at %u frames (asked for %u: error %d)\n",
                (unsigned)frames, (unsigned)wanted, (int)status);
    }
}

void DisposeUnits(Backend* b) {
    if (b->output != NULL) {
        if (b->started) {
            AudioOutputUnitStop(b->output);
            b->started = false;
        }
        AudioUnitUninitialize(b->output);
        AudioComponentInstanceDispose(b->output);
        b->output = NULL;
    }
    if (b->mixer != NULL) {
        AudioUnitUninitialize(b->mixer);
        AudioComponentInstanceDispose(b->mixer);
        b->mixer = NULL;
    }
}

// The mixer and the output, joined and initialised, not started.
bool BuildUnits(Backend* b) {
    AudioComponent outputComponent = FindComponent(kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput);
    AudioComponent mixerComponent = FindComponent(kAudioUnitType_Mixer, kAudioUnitSubType_SpatialMixer);
    if ((outputComponent == NULL && !b->offline) || mixerComponent == NULL) {
        return false;
    }
    if ((!b->offline && !Check(AudioComponentInstanceNew(outputComponent, &b->output))) ||
        !Check(AudioComponentInstanceNew(mixerComponent, &b->mixer))) {
        DisposeUnits(b);
        return false;
    }
    AudioUnit mixer = b->mixer;
    AudioUnit output = b->output;

    AudioDeviceID device = 0;
    UInt32 size = sizeof(device);
    UInt32 outputType = kSpatialMixerOutputType_Headphones;
    if (!b->offline &&
        Check(AudioUnitGetProperty(output, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &device,
                                   &size)) &&
        device != 0) {
        outputType = OutputTypeOf(device);
        DeviceName(device, b->device, sizeof(b->device));
    }
    b->headphones = outputType == kSpatialMixerOutputType_Headphones;
    if (!b->offline) {
        RaiseBufferSize(output);
    }

    // The mix is at the game's rate; the output unit converts to the device's.
    AudioStreamBasicDescription stereo = Format(b->rate, 2);
    AudioStreamBasicDescription mono = Format(b->rate, 1);
    UInt32 slice = MAX_FRAMES;
    bool ok = Check(AudioUnitSetProperty(mixer, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &stereo,
                                         sizeof(stereo))) &&
              (b->offline || Check(AudioUnitSetProperty(output, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input,
                                                        0, &stereo, sizeof(stereo)))) &&
              Check(AudioUnitSetProperty(mixer, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0,
                                         &slice, sizeof(slice))) &&
              (b->offline || Check(AudioUnitSetProperty(output, kAudioUnitProperty_MaximumFramesPerSlice,
                                                        kAudioUnitScope_Global, 0, &slice, sizeof(slice))));
    // The internal reverb is for the send bus alone; the voice buses are all dry (UseOutputType produces no wet signal).
    b->reverbWorks = false;
    if (b->reverbEnabled) {
        UInt32 on = 1;
        UInt32 room = (UInt32)b->currentRoom.load();
        b->reverbWorks = Check(AudioUnitSetProperty(mixer, kAudioUnitProperty_UsesInternalReverb, kAudioUnitScope_Global,
                                                    0, &on, sizeof(on))) &&
                         Check(AudioUnitSetProperty(mixer, kAudioUnitProperty_ReverbRoomType, kAudioUnitScope_Global, 0,
                                                    &room, sizeof(room)));
    }
    b->reverbDb = 0.0f;
    b->switching = false;
    UInt32 buses = BUS_COUNT;
    ok = ok && Check(AudioUnitSetProperty(mixer, kAudioUnitProperty_ElementCount, kAudioUnitScope_Input, 0, &buses,
                                          sizeof(buses)));
    MixerDistanceParams distance = {1.0f, 100000.0f, 120.0f};
    for (int bus = 0; ok && bus < BUS_COUNT; bus++) {
        bool isStereo = bus == STEREO_BUS || bus == AMBIENCE_BUS;
        AURenderCallbackStruct input = {BusInput, &b->refs[bus]};
        ok = Check(AudioUnitSetProperty(mixer, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, (UInt32)bus,
                                        isStereo ? &stereo : &mono, sizeof(stereo))) &&
             Check(AudioUnitSetProperty(mixer, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input,
                                        (UInt32)bus, &input, sizeof(input)));
        UInt32 mode = bus == STEREO_BUS      ? kSpatialMixerSourceMode_Bypass
                      : bus == AMBIENCE_BUS ? kSpatialMixerSourceMode_AmbienceBed
                                            : kSpatialMixerSourceMode_PointSource;
        ok = ok && Check(AudioUnitSetProperty(mixer, kAudioUnitProperty_SpatialMixerSourceMode, kAudioUnitScope_Input,
                                              (UInt32)bus, &mode, sizeof(mode)));
        if (bus == AMBIENCE_BUS) {
            // Left at its default (equal-power panning) the bed is a crude pan and 1.8 dB louder than the bypass.
            UInt32 algorithm = kSpatializationAlgorithm_UseOutputType;
            ok = ok && Check(AudioUnitSetProperty(mixer, kAudioUnitProperty_SpatializationAlgorithm,
                                                  kAudioUnitScope_Input, (UInt32)bus, &algorithm, sizeof(algorithm)));
        }
        if (!isStereo) {
            // The send is the one bus that renders the mixer's reverb (HRTFHQ, whatever the output); the voices follow
            // the output type.
            UInt32 algorithm = bus == REVERB_BUS ? kSpatializationAlgorithm_HRTFHQ : kSpatializationAlgorithm_UseOutputType;
            ok = ok && Check(AudioUnitSetProperty(mixer, kAudioUnitProperty_SpatializationAlgorithm,
                                                  kAudioUnitScope_Input, (UInt32)bus, &algorithm, sizeof(algorithm)));
            AudioUnitSetProperty(mixer, kAudioUnitProperty_SpatialMixerDistanceParams, kAudioUnitScope_Input,
                                 (UInt32)bus, &distance, sizeof(distance));
            AudioUnitSetParameter(mixer, kSpatialMixerParam_Distance, kAudioUnitScope_Input, (UInt32)bus, 1.0f, 0);
        }
    }
    ok = ok && Check(AudioUnitSetProperty(mixer, kAudioUnitProperty_SpatialMixerOutputType, kAudioUnitScope_Global, 0,
                                          &outputType, sizeof(outputType)));
    // Personalized HRTF: follow the system setting (Auto is the default; it is set so that the log says what is meant).
    if (ok) {
        if (__builtin_available(macOS 13.0, *)) {
            UInt32 mode = b->personalizedAllowed ? kSpatialMixerPersonalizedHRTFMode_Auto
                                                 : kSpatialMixerPersonalizedHRTFMode_Off;
            AudioUnitSetProperty(mixer, kAudioUnitProperty_SpatialMixerPersonalizedHRTFMode, kAudioUnitScope_Global, 0,
                                 &mode, sizeof(mode));
        }
    }
    b->headTracking = false;
    if (ok && b->headphones) {
        if (__builtin_available(macOS 12.3, *)) {
            UInt32 on = 1;
            if (Check(AudioUnitSetProperty(mixer, kAudioUnitProperty_SpatialMixerEnableHeadTracking,
                                           kAudioUnitScope_Global, 0, &on, sizeof(on)))) {
                UInt32 value = 0;
                size = sizeof(value);
                b->headTracking = Check(AudioUnitGetProperty(mixer, kAudioUnitProperty_SpatialMixerEnableHeadTracking,
                                                             kAudioUnitScope_Global, 0, &value, &size)) &&
                                  value != 0;
            }
        }
    }
    AudioUnitConnection connection = {mixer, 0, 0};
    ok = ok &&
         (b->offline || Check(AudioUnitSetProperty(output, kAudioUnitProperty_MakeConnection, kAudioUnitScope_Input, 0,
                                                   &connection, sizeof(connection)))) &&
         Check(AudioUnitInitialize(mixer)) && (b->offline || Check(AudioUnitInitialize(output)));
    if (!ok) {
        DisposeUnits(b);
        return false;
    }
    // The parameters need the initialised mixer. No voice bus has a wet part (blend 0: the default 30 lowered the dry by
    // 1.4 dB); the send bus is all wet, straight ahead at the reference distance.
    for (int bus = 0; bus < VOICE_BUSES; bus++) {
        AudioUnitSetParameter(mixer, kSpatialMixerParam_ReverbBlend, kAudioUnitScope_Input, (UInt32)bus, 0.0f, 0);
    }
    AudioUnitSetParameter(mixer, kSpatialMixerParam_ReverbBlend, kAudioUnitScope_Input, (UInt32)AMBIENCE_BUS, 0.0f, 0);
    AudioUnitSetParameter(mixer, kSpatialMixerParam_ReverbBlend, kAudioUnitScope_Input, (UInt32)REVERB_BUS, 100.0f, 0);
    AudioUnitSetParameter(mixer, kSpatialMixerParam_Azimuth, kAudioUnitScope_Input, (UInt32)REVERB_BUS, 0.0f, 0);
    AudioUnitSetParameter(mixer, kSpatialMixerParam_Elevation, kAudioUnitScope_Input, (UInt32)REVERB_BUS, 0.0f, 0);
    AudioUnitSetParameter(mixer, kSpatialMixerParam_Distance, kAudioUnitScope_Input, (UInt32)REVERB_BUS, 1.0f, 0);
    AudioUnitSetProperty(mixer, kAudioUnitProperty_SpatialMixerDistanceParams, kAudioUnitScope_Input, (UInt32)REVERB_BUS,
                         &distance, sizeof(distance));
    AudioUnitSetParameter(mixer, kSpatialMixerParam_GlobalReverbGain, kAudioUnitScope_Global, 0, 0.0f, 0);
    b->personalized = QueryPersonalized(mixer);
    AudioUnitAddRenderNotify(mixer, MixerNotify, b);
    memset(b->haveDirection, 0, sizeof(b->haveDirection));
    b->cycleFrames = 0;
    return true;
}

// The default device changed (the headphones went away, the AirPods came): the new device may be another kind, and
// the mixer's output type and head tracking are settled when it is built. Runs on the back end's queue.
void Rebuild(void* client) {
    Backend* b = (Backend*)client;
    std::lock_guard<std::mutex> lock(b->graphMutex);
    bool wasStarted = b->started;
    DisposeUnits(b);
    b->cycles = 0;
    b->refusedRoom = -1;
    b->broken = !BuildUnits(b);
    if (b->broken) {
        fprintf(stderr, "pirates64: audio: the default output changed and Apple Spatial Audio could not be rebuilt; "
                        "silent until it can\n");
        return;
    }
    if (wasStarted) {
        b->started = Check(AudioOutputUnitStart(b->output));
    }
    fprintf(stderr, "pirates64: audio: output changed to %s (%s, head tracking %s, personalized HRTF %s%s)\n",
            b->device[0] != 0 ? b->device : "the default output", b->headphones ? "headphones" : "speakers",
            b->headTracking ? "on" : "off", PersonalizedText(b->personalized),
            b->started || !wasStarted ? "" : "; it would not start");
}

// Core Audio's notification thread: the work is the queue's.
OSStatus OnDefaultDeviceChanged(AudioObjectID, UInt32, const AudioObjectPropertyAddress*, void* client) {
    Backend* b = (Backend*)client;
    dispatch_async_f(b->queue, b, Rebuild);
    return noErr;
}

void NoWork(void*) {}

}  // namespace

bool Available() {
    return FindComponent(kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput) != NULL &&
           FindComponent(kAudioUnitType_Mixer, kAudioUnitSubType_SpatialMixer) != NULL;
}

Backend* Open(int rate, RenderFn render, void* user, char* description, int descriptionSize) {
    Backend* b = new Backend;
    b->rate = rate;
    b->render = render;
    b->user = user;
    b->stereo.assign((size_t)MAX_FRAMES * 2, 0.0f);
    b->voices.assign((size_t)MAX_FRAMES * VOICE_BUSES, 0.0f);
    b->personalizedAllowed = getenv("PIRATES_HP_NO_PERSONAL") == NULL;
    b->reverbEnabled = getenv("PIRATES_HP_NO_REVERB") == NULL;
    b->bedsEnabled = getenv("PIRATES_HP_NO_BEDS") == NULL;
    b->block.frames = 0;
    b->block.stereo = b->stereo.data();
    b->block.ambience = NULL;
    b->block.reverb = NULL;
    if (b->bedsEnabled) {
        b->ambience.assign((size_t)MAX_FRAMES * 2, 0.0f);
        b->block.ambience = b->ambience.data();
    }
    if (b->reverbEnabled) {
        b->reverb.assign((size_t)MAX_FRAMES, 0.0f);
        b->block.reverb = b->reverb.data();
    }
    b->block.ambienceActive = false;
    b->block.reverbActive = false;
    b->block.room = -1;
    b->block.reverbAmount = 0.0f;
    for (int bus = 0; bus < VOICE_BUSES; bus++) {
        b->block.voice[bus] = &b->voices[(size_t)bus * MAX_FRAMES];
        b->block.active[bus] = false;
        b->block.azimuth[bus] = 0.0f;
        b->block.elevation[bus] = 0.0f;
    }
    for (int bus = 0; bus < BUS_COUNT; bus++) {
        b->refs[bus] = {b, bus};
    }
    b->queue = dispatch_queue_create("pirates64.miles.spatial", DISPATCH_QUEUE_SERIAL);
    StartPoll(b);
    if (!BuildUnits(b)) {
        StopPoll(b);
        dispatch_sync_f(b->queue, NULL, NoWork);
        dispatch_release(b->queue);
        delete b;
        return NULL;
    }
    AudioObjectPropertyAddress address = {kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal,
                                          kAudioObjectPropertyElementMain};
    b->listening = Check(AudioObjectAddPropertyListener(kAudioObjectSystemObject, &address, OnDefaultDeviceChanged, b));
    if (description != NULL && descriptionSize > 0) {
        // "On" is the property read back from the mixer, not proof that tracking is running (no headset, no motion).
        snprintf(description, (size_t)descriptionSize,
                 "%s, %s, head tracking %s, personalized HRTF %s, reverb %s, beds %s",
                 b->device[0] != 0 ? b->device : "default output", b->headphones ? "headphones" : "speakers",
                 b->headTracking ? "on" : "off", PersonalizedText(b->personalized), b->reverbWorks ? "on" : "off",
                 b->bedsEnabled ? "on" : "off");
    }
    return b;
}

bool Start(Backend* b) {
    std::lock_guard<std::mutex> lock(b->graphMutex);
    if (b->output == NULL) {
        return false;
    }
    b->started = Check(AudioOutputUnitStart(b->output));
    return b->started;
}

void Close(Backend* b) {
    if (b == NULL) {
        return;
    }
    if (b->listening) {
        AudioObjectPropertyAddress address = {kAudioHardwarePropertyDefaultOutputDevice,
                                              kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
        AudioObjectRemovePropertyListener(kAudioObjectSystemObject, &address, OnDefaultDeviceChanged, b);
    }
    // A rebuild already queued finishes before the back end goes; the units stop (no more cycles, so nothing more is
    // queued from the audio thread), and what that last cycle queued finishes too.
    dispatch_sync_f(b->queue, NULL, NoWork);
    {
        std::lock_guard<std::mutex> lock(b->graphMutex);
        DisposeUnits(b);
    }
    StopPoll(b);
    dispatch_sync_f(b->queue, NULL, NoWork);
    dispatch_release(b->queue);
    delete b;
}

int LatencyMs(Backend* b) {
    std::lock_guard<std::mutex> lock(b->graphMutex);
    if (b->output == NULL) {
        return 0;
    }
    double seconds = 0.0;
    Float64 unitLatency = 0.0;
    UInt32 size = sizeof(unitLatency);
    if (Check(AudioUnitGetProperty(b->mixer, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0, &unitLatency,
                                   &size))) {
        seconds += unitLatency;
    }
    unitLatency = 0.0;
    size = sizeof(unitLatency);
    if (Check(AudioUnitGetProperty(b->output, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0, &unitLatency,
                                   &size))) {
        seconds += unitLatency;
    }
    AudioDeviceID device = 0;
    size = sizeof(device);
    if (Check(AudioUnitGetProperty(b->output, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0,
                                   &device, &size)) &&
        device != 0) {
        AudioObjectPropertyAddress rateAddress = {kAudioDevicePropertyNominalSampleRate,
                                                  kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
        Float64 deviceRate = 0.0;
        size = sizeof(deviceRate);
        AudioObjectGetPropertyData(device, &rateAddress, 0, NULL, &size, &deviceRate);
        if (deviceRate > 0.0) {
            // The device's own delay, the extra frames it keeps ahead, the buffer being played, and the stream's.
            UInt32 frames = 0;
            AudioObjectPropertySelector selectors[3] = {kAudioDevicePropertyLatency, kAudioDevicePropertySafetyOffset,
                                                        kAudioDevicePropertyBufferFrameSize};
            for (int i = 0; i < 3; i++) {
                AudioObjectPropertyAddress address = {selectors[i], kAudioObjectPropertyScopeOutput,
                                                      kAudioObjectPropertyElementMain};
                UInt32 value = 0;
                size = sizeof(value);
                if (Check(AudioObjectGetPropertyData(device, &address, 0, NULL, &size, &value))) {
                    frames += value;
                }
            }
            AudioObjectPropertyAddress streams = {kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput,
                                                  kAudioObjectPropertyElementMain};
            AudioStreamID stream = 0;
            size = sizeof(stream);
            if (Check(AudioObjectGetPropertyData(device, &streams, 0, NULL, &size, &stream)) && stream != 0) {
                AudioObjectPropertyAddress latency = {kAudioStreamPropertyLatency, kAudioObjectPropertyScopeGlobal,
                                                      kAudioObjectPropertyElementMain};
                UInt32 value = 0;
                size = sizeof(value);
                if (Check(AudioObjectGetPropertyData(stream, &latency, 0, NULL, &size, &value))) {
                    frames += value;
                }
            }
            seconds += (double)frames / deviceRate;
        }
    }
    return (int)(seconds * 1000.0 + 0.5);
}

#ifdef PIRATES_SPATIAL_TEST
// The offline harness (it includes this file): the real mixer configuration of BuildUnits, rendered by hand through the
// mixer's own render and its notify, with no output device.
Backend* OpenOfflineForTest(int rate, RenderFn render, void* user) {
    Backend* b = new Backend;
    b->offline = true;
    b->rate = rate;
    b->render = render;
    b->user = user;
    b->stereo.assign((size_t)MAX_FRAMES * 2, 0.0f);
    b->voices.assign((size_t)MAX_FRAMES * VOICE_BUSES, 0.0f);
    b->ambience.assign((size_t)MAX_FRAMES * 2, 0.0f);
    b->reverb.assign((size_t)MAX_FRAMES, 0.0f);
    b->personalizedAllowed = getenv("PIRATES_HP_NO_PERSONAL") == NULL;
    b->reverbEnabled = getenv("PIRATES_HP_NO_REVERB") == NULL;
    b->bedsEnabled = getenv("PIRATES_HP_NO_BEDS") == NULL;
    b->block.stereo = b->stereo.data();
    b->block.ambience = b->bedsEnabled ? b->ambience.data() : NULL;
    b->block.reverb = b->reverbEnabled ? b->reverb.data() : NULL;
    for (int bus = 0; bus < VOICE_BUSES; bus++) {
        b->block.voice[bus] = &b->voices[(size_t)bus * MAX_FRAMES];
    }
    for (int bus = 0; bus < BUS_COUNT; bus++) {
        b->refs[bus] = {b, bus};
    }
    b->queue = dispatch_queue_create("pirates64.miles.spatial.test", DISPATCH_QUEUE_SERIAL);
    StartPoll(b);
    if (!BuildUnits(b)) {
        delete b;
        return NULL;
    }
    return b;
}

bool RenderOfflineForTest(Backend* b, double sampleTime, int frames, float* left, float* right) {
    AudioBufferList* list = (AudioBufferList*)alloca(sizeof(AudioBufferList) + sizeof(AudioBuffer));
    list->mNumberBuffers = 2;
    list->mBuffers[0] = {1, (UInt32)frames * 4, left};
    list->mBuffers[1] = {1, (UInt32)frames * 4, right};
    AudioTimeStamp stamp = {};
    stamp.mSampleTime = sampleTime;
    stamp.mFlags = kAudioTimeStampSampleTimeValid;
    AudioUnitRenderActionFlags flags = 0;
    return Check(AudioUnitRender(b->mixer, &flags, &stamp, 0, (UInt32)frames, list));
}

int CurrentRoomForTest(Backend* b) {
    return b->currentRoom.load();
}

void SetMixerBlendForTest(Backend* b, int bus, float blend) {
    AudioUnitSetParameter(b->mixer, kSpatialMixerParam_ReverbBlend, kAudioUnitScope_Input, (UInt32)bus, blend, 0);
}

void DisposeOfflineForTest(Backend* b) {
    StopPoll(b);
    dispatch_sync_f(b->queue, NULL, NoWork);
    DisposeUnits(b);
    dispatch_release(b->queue);
    delete b;
}
#endif

}  // namespace milesspatial
