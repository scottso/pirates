#ifndef AUDIO_AUDIOSYSTEM_H
#define AUDIO_AUDIOSYSTEM_H

#include <vector>

#include <NiAVObject.h>
#include <NiPoint3.h>

#include "audio/AudioDefines.h"
#include "audio/AudioDriver.h"
#include "audio/SharedSoundData.h"
#include "audio/Sound.h"
#include "core/Remarks.h"
#include "core/String.h"
#include "game/GameTypes.h"

// A remark in the sound group (g_soundRemarkGroup).
bool OutputSoundRemarksF3(int level, const char* format, ...);

// What AudioSystem::Init takes; the system keeps its copy (AudioSystem::m_settings), whose first two fields and last
// are its clock and pause state. Reset sets the defaults (22050 Hz, 16 bits, 2 channels, ...).
struct AudioSettings {
    AudioSettings() {
        Reset();
    }

    void Reset();

#ifdef PIRATES_BUGFIX
    DWORD m_clock;  // timeGetTime at the last update
#else
    float m_clock;  // seconds of timeGetTime at the last update
#endif
    float m_time;   // seconds the system has run unpaused (AudioSystem::GetTime)
    bool m_use3D;   // a 3D provider and a listener
    bool m_unused09;
    bool m_unused0A;
    bool m_unused0B;
    bool m_unused0C;
    bool m_unused0D;
    bool m_unused0E;
    bool m_unused0F;
    int m_unused10;
    int m_unused14;
    // The sounds of a kind (2D or 3D, samples and streams) past which Sound2D / Sound3D::Open steal a voice;
    // m_altVoiceLimit while AudioVoiceStats::m_useAltVoiceLimit is set (nothing sets it).
    unsigned int m_voiceLimit;
    int m_unused1C;
    unsigned int m_altVoiceLimit;
    int m_unused24;
    int m_unused28;
    int m_bits;
    int m_sampleRate;
    int m_channels;
    int m_unused38;
    float m_dopplerFactor;
    float m_distanceFactor;  // AIL_set_3D_distance_factor
    String m_3dDriverName;  // the config file's 3DAudioDriver
    size_t m_cacheLimit;    // bytes of dynamic sound data kept loaded
    bool m_paused;
};

// A volume level; its effective volume is its own times its parent's (and so on up the chain).
struct VolumeChannel {
    VolumeChannel() : m_volume(1.0f), m_parent(NULL) {}
    ~VolumeChannel() {}

    // The effective volume: this channel's times its parents'.
    float GetVolume() {
        if (m_parent != NULL) {
            return m_parent->GetVolume() * m_volume;
        }
        return m_volume;
    }

    // Puts parent at the end of this channel's chain of parents.
    void Chain(VolumeChannel* parent) {
        if (parent != NULL) {
            if (m_parent == NULL) {
                m_parent = parent;
            } else {
                m_parent->Chain(parent);
            }
        }
    }

    float m_volume;
    VolumeChannel* m_parent;
};

// The volume channels, in the order the options screen sets them.
enum eVolumeChannel {
    VC_Master = 0,
    VC_Music = 1,
    VC_Sound = 2,
    VC_Dance = 3,
    VC_Shell = 4,
    VC_COUNT = 5,
};

// What the listener starts from.
struct AudioListenerParams {
    AudioListenerParams() : position(0.0f, 0.0f, 0.0f), front(0.0f, 0.0f, 1.0f), up(0.0f, 1.0f, 0.0f) {}

    void Reset() {
        position.x = 0.0f;
        position.y = 0.0f;
        position.z = 0.0f;
        front.x = 0.0f;
        front.y = 0.0f;
        front.z = 1.0f;
        up.x = 0.0f;
        up.y = 1.0f;
        up.z = 0.0f;
        node = NULL;
    }

    NiPoint3 position;
    NiPoint3 front;
    NiPoint3 up;
    NiAVObjectPtr node;
};

// The listener: the parameters it was given and the driver's listener (driver slots 9..13). Made by
// AudioSystem::GetListener.
class AudioListener {
public:
    AudioListener();

    virtual bool Init(const AudioListenerParams* params);
    virtual void Shutdown();
    // Follow spNode (Update takes its world transform); NULL stops following.
    virtual void SetNode(NiAVObjectPtr spNode);
    virtual NiAVObjectPtr GetNode();
    // From the node, when there is one.
    virtual void Update();
    virtual bool Set(const AudioListenerParams* params);
    // The position and orientation (not the node).
    virtual void Get(AudioListenerParams* params);
    // Hands the position to the driver when it changed.
    virtual bool SetPosition(const NiPoint3& position);
    virtual void GetPosition(NiPoint3* position);
    virtual bool SetTransform(const NiPoint3& front, const NiPoint3& up);
    virtual void GetTransform(NiPoint3* front, NiPoint3* up);
    virtual ~AudioListener();

    AudioListenerParams m_params;
};

// What AudioSystem::GetVoiceStats fills; the debug key Ctrl+S shows "2D = count2D 3D = count3D Streams = streams".
struct AudioVoiceStats {
    AudioVoiceStats()
        : m_useAltVoiceLimit(false), m_unused1(false), m_samples(0), m_unused8(0), m_count2D(0), m_count3D(0),
          m_streamedData(0), m_unused18(0), m_streams(0), m_streams3D(0), m_unused24(0) {}

    bool m_useAltVoiceLimit;
    bool m_unused1;
    int m_samples;  // sound data loaded whole
    int m_unused8;
    int m_count2D;  // 2D sounds not streamed
    int m_count3D;
    int m_streamedData;  // sound data streamed
    int m_unused18;
    int m_streams;  // 2D sounds streamed
    int m_streams3D;
    int m_unused24;
};

// While visible is set, UpdateSailingSounds draws markers at, ahead of and above the listener; nothing sets it.
struct AudioListenerMarkers {
    void Reset();

    bool visible;
    NiPoint3 unused04;
    NiPoint3 unused10;
};

// The game's sound layer over Miles, one object: g_audioSystem. Packed to 4 because the original's members start
// right after the vtable pointer (m_driver at +4); the 64-bit m_bytesAllocated would give the class 8-byte alignment,
// and cl then pads the vtable pointer to 8 and moves every member by 4 (NOTES 2026-11-13, audio u130).
#pragma pack(push, 4)
class AudioSystem {
public:
    AudioSystem();

    // Copies the settings, opens the driver, makes the pools of sounds.
    virtual bool Init(const AudioSettings* settings);
    virtual bool InitListener();
    virtual void Shutdown();
    virtual void ShutdownListener();
    virtual void Update();
    virtual float GetTime();
    virtual bool IsInitialised();
    virtual bool GetVoiceStats(AudioVoiceStats* stats);
    virtual void SetRolloffFactor(float factor);
    virtual bool CreateSound2D(Sound2D** sound);
    virtual bool CreateSound3D(Sound3D** sound);
    // Destroys the sounds that have played out, taking them out of the sound scapes and the music.
    virtual void DestroyFinishedSounds();
    // Destroys the sound data whose contexts were unloaded and that no sound plays any more.
    virtual void FreeUnloadedSoundData();
    virtual bool CreateSoundData(SharedSoundData** data);
    // Made on first use.
    virtual AudioListener* GetListener();
    // The volume of every sound, 0..1 (clamped); each sound applies it again.
    virtual bool SetVolume(float volume);
    virtual bool GetVolume(float* volume);
    // A second level beside the volume, 0..1 (clamped), that only these two slots touch: no sound applies it.
    virtual bool SetSecondaryVolume(float value);
    virtual bool GetSecondaryVolume(float* value);
    // Empties the sound scapes; every sound gets its slot 11.
    virtual bool StopSoundScapes();
    // Pauses the playing sounds; with keepGeneric set, not those of the generic context.
    virtual bool Pause(bool keepGeneric);
    virtual bool Resume();
    virtual float GetDopplerFactor();
    virtual void SetDopplerFactor(float factor);
    virtual float GetDistanceFactor();
    virtual void SetDistanceFactor(float value);
    virtual ~AudioSystem();

    VolumeChannel* GetChannel(int index) {
        return index < m_channelCount ? &m_channels[index] : NULL;
    }
    SoundDefine* GetSoundDefine(int soundId) {
        return soundId >= 0 && soundId < m_soundDefineCount ? &m_soundDefines[soundId] : NULL;
    }
    bool IsLoadType(int soundId, int loadType) {
        return soundId >= 0 && soundId < m_soundDefineCount && m_soundDefines[soundId].loadType == loadType;
    }
    // Streamed by its define; -2, the data loaded last (a file played from memory), is not.
    bool IsStreamedSound(int soundId) {
        return soundId != -2 && IsLoadType(soundId, SLT_Streamed);
    }
    // The system's calls report and do nothing while it is not running.
    bool CheckInitialised() {
        if (!IsInitialised()) {
            OutputSoundRemarksF3(RL_Info, "The audio manager has not been properly initialized yet");
            return false;
        }
        return true;
    }

    // Empties everything; the driver and the pools stay.
    void Clear();
    void ResetMusic();

    // Frees the name lists below (the definition tables keep their ids); with keepScriptNames, not those of the 2D
    // and 3D scripts and the sound scapes.
    void FreeNameLists(bool keepScriptNames);

    // Index of name in a list below, by _stricmp.
    int FindName(int list, const char* name);  // eAudioNameList
    int FindSoundId(const char* name);         // 0 when not found
    int FindContext(const char* name);         // 0 when not found
    int FindSoundType(const char* name);       // 0 when not found
    int FindPositionType(const char* name);    // 0 when not found
    int FindScriptType(const char* name);      // 0 when not found or empty
    int FindLoadType(const char* name);        // -1 when not found or empty

    // The loaded sound data a sound of soundId plays, referenced (AddRef); offset is where it starts and is reset to
    // 0 past the data's end. NULL when there is none.
    SharedSoundData* AcquireSoundData(int soundId, int* offset);
    // The reverse of AcquireSoundData: marks data for unloading once nothing needs it.
    bool ReleaseSoundData(int soundId, SharedSoundData* data);
    // Loads the sounds of a context (eSoundContext); variant is SharedSoundData::Init's (the game passes -2: each
    // sound's every variant).
    bool LoadContext(int context, int variant);
    // Unloads the loaded sounds, except those also in a context of keepMask.
    bool UnloadContexts(int keepMask);
    // A sound of soundId is in a context of mask.
    bool IsInContexts(int soundId, int mask);
    // Opens data's stream of the file name through the driver (SharedSoundData::Init).
    bool OpenStream(SharedSoundData* data, const char* name, int variant);
    // Makes room for sound when the voices run out: stops the sound that matters least, unless sound matters less
    // still (false then).
    bool StealVoice2D(Sound2D* sound);
    bool StealVoice3D(Sound3D* sound);

    // Start a sound and return it (NULL when it did not start). Volumes are 0..1, pans 0 (left) .. 1 (right); -1
    // for either is the script's own; pitch (Hz, -1: the script's) and variant (-1: a random one) likewise. With
    // reportStart, m_startPosition follows the play position (-1 until the sound starts). With prepare the sound is
    // not started (a streamed one has its stream serviced). volumeFlag goes with the volume to the driver, which
    // ignores it (the game passes false). A 3D sound's distances: full volume within minDistance, silent beyond
    // maxDistance (-1: the script's); its position is spNode's when that is set, else position unless it is
    // (-1, -1, -1).
    Sound2D* PlayScript2D(int script, bool reportStart, bool volumeFlag, float volume, float pan, int pitch,
                          int variant, bool prepare);
    Sound2D* PlaySoundFile2D(const char* name, float volume, float pan, int pitch, bool volumeFlag);
    Sound3D* PlayScript3D(int script, bool volumeFlag, NiAVObjectPtr spNode, NiPoint3 position, float volume,
                          int pitch, float minDistance, float maxDistance, int variant);
    Sound3D* PlaySoundFile3D(const char* name, NiPoint3 position, float volume, int pitch, float minDistance,
                             float maxDistance, NiAVObjectPtr spNode);
    // Starts sound scape id in a free group, or fades the group already playing it; NULL when all are busy.
    SoundGroup* PlaySoundGroup(int id, float volume, float fadeTime);
    // MusicPlayer::Play.
    bool PlayMusic(int script, float volume, float pan, int pitch, bool loop, float fadeTime, bool fullFadeOut,
                   Sound2D** handle, int variant);
    // PlayMusic, unless the music player is already playing.
    bool PlayMusicIfIdle(int script, float volume, float pan, int pitch, bool loop, float fadeTime, bool fullFadeOut,
                         Sound2D** handle, int variant);

    // The lists of live objects; the objects add and remove themselves.
    void AddSound2D(Sound2D* sound);
    void RemoveSound2D(Sound2D* sound);
    void AddSound3D(Sound3D* sound);
    void RemoveSound3D(Sound3D* sound);
    void AddSoundData(SharedSoundData* data);
    void RemoveSoundData(SharedSoundData* data);
    // The cache of dynamic sound data, most recently used first, at most m_settings.m_cacheLimit bytes.
    void AddToCache(SharedSoundData* data);
    void RemoveFromCache(SharedSoundData* data);
    bool MoveToCacheFront(SharedSoundData* data);
    // Unloads cached data no sound plays, least recently used first, until bytes are freed.
    bool FreeCache(size_t bytes);

    void DestroySounds2D();
    void DestroySounds3D();
    void DestroySoundData();
    void UpdateSoundVolumes();
    void UpdateSounds2D(float elapsed);
    void UpdateSounds3D(float elapsed);
    void UpdateGroups(float elapsed);

    // size bytes aligned to 16; the byte before the block is the distance back to what operator new returned.
    void* AllocSoundMemory(size_t size);

    AudioDriver* m_driver;
    bool m_initialised;
    char m_unused009[MAX_PATH];
    char m_unused10D[MAX_PATH];
    AudioSettings m_settings;
    AudioVoiceStats m_stats;
    int m_unused28C;
    unsigned __int64 m_bytesAllocated;  // by AllocSoundMemory
    SoundScapeSet m_scapes;
    MusicPlayer m_music;
    SoundDefine* m_soundDefines;  // indexed by sound id
    int m_soundDefineCount;
    int* m_contextMasks;  // the bit of each sound context (eSoundContext)
    int m_contextCount;
    int m_loadedContexts;  // the bits of the contexts loaded
    std::vector<SharedSoundData*> m_loadedSounds;
    std::vector<SharedSoundData*> m_cache;
    size_t m_cacheSize;
    std::vector<Sound2D*> m_sounds2D;
    std::vector<Sound3D*> m_sounds3D;
    float m_volume;
    float m_secondaryVolume;
    AudioListener* m_listener;
    SoundGroup m_groups[SOUND_GROUP_COUNT];
    Script2D* m_scripts2D;
    int m_script2DCount;
    Script3D* m_scripts3D;
    int m_script3DCount;
    SoundScape* m_soundScapes;
    int m_soundScapeCount;
    int m_unused740;
    VolumeChannel* m_channels;  // eVolumeChannel
    int m_channelCount;
    // Names from the definition tables: NULL-terminated lists of 32-character buffers, the index is the id.
    char** m_soundIdNames;
    char** m_contextNames;
    char** m_soundTypeNames;
    char** m_script2DNames;
    char** m_script3DNames;
    char** m_soundScapeNames;
    char** m_positionTypeNames;
    char** m_scriptTypeNames;
    char** m_loadTypeNames;
    AudioListenerMarkers m_listenerMarkers;
    NiPoint3 m_unused78C;
    int m_startPosition;  // where a sound started with reportStart is: -1 not yet, -2 it did not start
};
#pragma pack(pop)

#ifdef PIRATES_MODERN
// m_startPosition between the audio thread's updates (one every AUDIO_THREAD_PERIOD_MS, about 31 ms with Windows'
// timer): the last position read plus the time since it was read, at most REPORTED_POSITION_HOLD_MS on (a paused or
// stalled sound holds there). m_startPosition itself when it has changed since (a reset to -1 or -2). Exact ms: the
// time since the read is not whole.
const int REPORTED_POSITION_HOLD_MS = 50;
double GetReportedPositionNowMs();
// How far ahead of the output the digital driver mixes (AIL_digital_latency), in ms; 0 without a driver.
int GetDigitalOutputLatencyMs();
#endif

extern AudioSystem g_audioSystem;

// The game reaches the system through a reference: its virtual calls on it are dispatched through the vtable.
inline AudioSystem& GetAudioSystem() {
    return g_audioSystem;
}

// The audio system's calls report and do nothing while it is not running.
__forceinline bool CheckAudioSystem() {
    if (!GetAudioSystem().IsInitialised()) {
        OutputSoundRemarksF3(RL_Info, "The audio manager has not been properly initialized yet");
        return false;
    }
    return true;
}

// The file of a sound by its name: through the asset index when there is one (NULL when it has no such file). The
// result is in g_soundFilePath.
const char* FindSoundFile(const char* name);

#endif
