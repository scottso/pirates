#include "audio/Sound.h"

#include <string.h>

#include "audio/AudioDriver.h"
#include "audio/AudioSystem.h"
#include "audio/SharedSoundData.h"
#include "core/MathUtil.h"
#include "game/GameGlobals.h"

Sound3D::Sound3D() {
    m_hasParams = false;
    m_data = NULL;
    m_sample = -1;
    m_stream = -1;
    m_params.Reset();
    m_paused = false;
    m_playing = false;
    m_playTime = 0.0f;
    m_initialised = false;
}

Sound3D::~Sound3D() {
    Clear();
}

bool Sound3D::OpenSample() {
    if (!GetAudioSystem().IsInitialised()) {
        return false;
    }
    if (m_data->GetData(m_params.variant) == NULL) {
        return false;
    }
    m_sample = g_audioSystem.m_driver->Open(AVT_Sample3D, m_data->GetData(m_params.variant),
                                            m_data->GetDataSize(m_params.variant), false);
    return m_sample != -1;
}

NiPoint3 Sound3D::GetPlacement(int positionType, float distance) {
    if (GetAudioSystem().GetListener() == NULL) {
        return NiPoint3(0.0f, 0.0f, 0.0f);
    }
    NiPoint3 listener;
    GetAudioSystem().GetListener()->GetPosition(&listener);
    float x;
    float y;
    switch (positionType) {
    case PT_Random:
        return GetPlacement(RandomBelow(&g_audioRandomSeed, PT_Rears - PT_All + 1) + PT_All, distance);
    case PT_All:
        x = 0.0f;
        y = 0.0f;
        break;
    case PT_Front:
        x = 0.0f;
        y = 1.0f;
        break;
    case PT_Back:
        x = 0.0f;
        y = -1.0f;
        break;
    case PT_BackLeft:
        x = -1.0f;
        y = -1.0f;
        break;
    case PT_BackRight:
        x = 1.0f;
        y = -1.0f;
        break;
    case PT_Left:
        x = -1.0f;
        y = 0.0f;
        break;
    case PT_Right:
        x = 1.0f;
        y = 0.0f;
        break;
    case PT_FrontLeft:
        x = -1.0f;
        y = 1.0f;
        break;
    case PT_FrontRight:
        x = 1.0f;
        y = 1.0f;
        break;
    case PT_Rears:
        return GetPlacement(RandomBelow(&g_audioRandomSeed, PT_Left - PT_Back) + PT_Back, distance);
    default:
        return listener;
    }
    NiPoint3 offset(x * distance, y * distance, 0.0f * distance);
    return NiPoint3(listener.x + offset.x, listener.y + offset.y, listener.z + offset.z);
}

void Sound3D::Update(float elapsed) {
    if (IsPaused()) {
        return;
    }
    m_params.settings.lastPosition = m_params.settings.position;
    UpdateDelay(elapsed);
    FollowNode();
    UpdateVelocity(elapsed);
    UpdateVolume();
}

bool Sound3D::SetParams(const void* params) {
    if (m_hasParams) {
        return AudioError("Sound object is already initialized");
    }
    m_params = *static_cast<const Sound3DParams*>(params);
    m_hasParams = true;
    return true;
}

void Sound3D::Clear() {
    Shutdown();
    m_hasParams = false;
    m_data = NULL;
    m_sample = -1;
    m_stream = -1;
    m_params.Reset();
    m_paused = false;
    m_playing = false;
    m_playTime = 0.0f;
    m_initialised = false;
}

void Sound3D::Destroy() {
    if (IsInitialised()) {
        Clear();
        g_sound3DPool.Release(this);
    }
}

bool Sound3D::Init(const char* name) {
#ifdef PIRATES_BUGFIX
    // A file played from memory has sound id -2: the original read the define before the table.
    SoundDefine* define = g_audioSystem.GetSoundDefine(m_params.soundId);
    bool compressed = define != NULL && define->compressed;
#else
    bool compressed = g_audioSystem.m_soundDefines[m_params.soundId].compressed;
#endif
    if (compressed || !GetAudioSystem().IsInitialised()) {
        return false;
    }
    if (IsInitialised()) {
        return true;
    }
    return Open(name);
}

bool Sound3D::Open(const char* name) {
    char fileName[MAX_PATH];
    if (g_audioSystem.m_stats.m_useAltVoiceLimit) {
        if (g_audioSystem.m_stats.m_count3D + g_audioSystem.m_stats.m_streams3D >=
            g_audioSystem.m_settings.m_altVoiceLimit) {
            g_audioSystem.StealVoice3D(this);
        }
    } else if (g_audioSystem.m_stats.m_count3D + g_audioSystem.m_stats.m_streams3D >=
               g_audioSystem.m_settings.m_voiceLimit) {
        g_audioSystem.StealVoice3D(this);
    }
    if (name == NULL) {
        strcpy(fileName, g_audioSystem.GetSoundDefine(m_params.soundId)->filename);
    } else {
        strcpy(fileName, name);
    }
    if (m_params.variant == -2) {
        m_params.variant = RandomBelow(&g_audioRandomSeed, CountSoundVariants(fileName));
    } else if (m_params.variant == -1) {
        m_params.variant = 0;
    }
    m_data = g_audioSystem.AcquireSoundData(m_params.soundId, &m_params.variant);
    if (m_data == NULL) {
        return false;
    }
    if (m_data->IsStreamed()) {
        m_stream = m_data->m_stream;
        m_params.streamed = true;
    } else {
        m_params.streamed = false;
    }
    if (!m_params.streamed && !OpenSample()) {
        return false;
    }
    Sound3DSettings& settings = m_params.settings;
    g_audioSystem.m_driver->GetPlaybackRate(GetDriverType(), GetDriverHandle(), &settings.baseRate);
    g_audioSystem.AddSound3D(this);
    ApplyScript();
    // The driver starts at volume 0; Update applies the volume.
    float volume = settings.volume;
    SetPitch(settings.pitch);
    SetPosition3D(settings.position);
    SetSpeed(settings.speed);
    SetDistances(settings.minDistance, settings.maxDistance);
    SetCone(settings.coneInner, settings.coneOuter, settings.coneOuterVolume);
    SetOrientation(settings.front, settings.up);
    SetVolume(0.0f, false);
    settings.volume = volume;
    m_initialised = true;
    return true;
}

float Sound3D::GetListenerDistanceSquared() {
    NiPoint3 listener;
    GetAudioSystem().GetListener()->GetPosition(&listener);
    float z = m_params.settings.position.z - listener.z;
    float y = m_params.settings.position.y - listener.y;
    float x = m_params.settings.position.x - listener.x;
    float distance = x * x + y * y + z * z;
    if (distance < 0.0f) {
        distance *= -1.0f;
    }
    return distance;
}

bool Sound3D::Shutdown() {
    if (!GetAudioSystem().IsInitialised() || !m_initialised) {
        return false;
    }
    g_audioSystem.m_driver->Close(GetDriverType(), GetDriverHandle());
    g_audioSystem.ReleaseSoundData(m_params.soundId, m_data);
    g_audioSystem.RemoveSound3D(this);
    m_initialised = false;
    return true;
}

bool Sound3D::Play() {
    m_playTime = GetAudioSystem().GetTime();
    if (IsPaused()) {
        g_audioSystem.m_driver->SetPaused(GetDriverType(), GetDriverHandle(), false);
        m_paused = false;
        m_playing = true;
        return true;
    }
    if (!IsInitialised()) {
        return Init(NULL);
    }
    if (m_data == NULL) {
        return AudioError("Cannot play sound, buffer and/or handle is NULL.");
    }
    if (!IsPlaying()) {
        if (m_params.loopCount != 0) {
            SetLoop(true, m_params.loopCount);
        }
        g_audioSystem.m_driver->Play(GetDriverType(), GetDriverHandle());
        m_paused = false;
        m_playing = true;
    }
    return true;
}

bool Sound3D::Halt() {
    if (IsPlaying() || IsPaused()) {
        if (m_data == NULL) {
            return AudioError("Cannot play sound, buffer and/or handle is NULL.");
        }
        g_audioSystem.m_driver->Pause(GetDriverType(), GetDriverHandle());
    }
    return true;
}

bool Sound3D::Pause() {
    if (!GetAudioSystem().IsInitialised() || !IsPlaying() || IsPaused()) {
        return false;
    }
    g_audioSystem.m_driver->SetPaused(GetDriverType(), GetDriverHandle(), true);
    m_paused = true;
    return true;
}

bool Sound3D::Restart() {
    if (!GetAudioSystem().IsInitialised()) {
        return false;
    }
    g_audioSystem.m_driver->Restart(GetDriverType(), GetDriverHandle());
    m_paused = false;
    m_playing = true;
    return true;
}

bool Sound3D::ServiceStream() {
    if (m_params.streamed) {
        return g_audioSystem.m_driver->ServiceStream(AVT_Stream3D, m_stream);
    }
    return Pause();
}

void Sound3D::Stop(bool finished) {
    m_params.finished = finished;
    if (finished && m_params.streamed && m_data != NULL) {
        m_data->Release();
        m_data->m_memory.unloadPending = true;
    }
}

void Sound3D::OnEnd() {
    m_playing = false;
    m_params.endTime = GetAudioSystem().GetTime();
    if (!IsFinished() && (m_params.script == NULL || !m_params.script->looping)) {
        Stop(true);
    }
}

bool Sound3D::IsPlaying() {
    if ((!m_params.streamed && m_data != NULL && m_data->GetData(m_params.variant) != NULL && m_playing) ||
        (m_params.streamed && m_playing)) {
        return true;
    }
    return false;
}

bool Sound3D::IsPaused() {
    return m_paused;
}

bool Sound3D::IsLooping() {
    return m_params.loopCount != 0;
}

bool Sound3D::SetLoop(bool loop, int count) {
    int loops = count;
    if (!loop || count == 0) {
        loops = 1;
    } else if (count == -1) {
        loops = 0;
    }
    m_params.loopCount = count;
    return g_audioSystem.m_driver->SetLoopCount(GetDriverType(), GetDriverHandle(), loops);
}

bool Sound3D::GetParams(void* params) {
    *static_cast<Sound3DParams*>(params) = m_params;
    return true;
}

bool Sound3D::SetSettings(const void* settings) {
    const Sound3DSettings* from = static_cast<const Sound3DSettings*>(settings);
    m_params.settings = *from;
    SetPitch(from->pitch);
    SetPosition3D(from->position);
    SetSpeed(from->speed);
    SetDistances(from->minDistance, from->maxDistance);
    SetCone(from->coneInner, m_params.settings.coneOuter, m_params.settings.coneOuterVolume);
    SetOrientation(from->front, from->up);
    SetVolume(from->volume, false);
    return true;
}

bool Sound3D::GetSettings(void* settings) {
    *static_cast<Sound3DSettings*>(settings) = m_params.settings;
    return true;
}

DWORD Sound3D::GetDataSize() {
    if (m_data == NULL) {
        return 0;
    }
    return m_data->GetDataSize(m_params.variant);
}

bool Sound3D::SetVolume(float volume, bool fix) {
    if (fix) {
        m_params.flags |= SPF_Volume;
    }
    if (volume < 0.0f) {
        m_params.settings.volume = 0.0f;
    } else if (volume > 1.0f) {
        m_params.settings.volume = 1.0f;
    } else {
        m_params.settings.volume = volume;
    }
    UpdateVolume();
    return true;
}

bool Sound3D::GetVolume(float* volume) {
    *volume = m_params.settings.volume;
    return true;
}

// Full volume within minDistance, silent beyond maxDistance; between, the volume less the fraction of the way in
// squared distances.
float Sound3D::GetMixVolume() {
    Sound3DSettings& settings = m_params.settings;
    float distance = GetListenerDistanceSquared();
    float minDistance = settings.minDistance * settings.minDistance;
    float maxDistance = settings.maxDistance * settings.maxDistance;
    float volume;
    if (distance > maxDistance) {
        volume = 0.0f;
    } else if (distance > minDistance && maxDistance - minDistance != 0.0f) {
        volume = settings.volume - (distance - minDistance) / (maxDistance - minDistance);
    } else {
        volume = settings.volume;
    }
    if (m_params.script != NULL) {
        int channel = m_params.script->soundType;
        if (channel >= 0 && channel < g_audioSystem.m_channelCount) {
            VolumeChannel* level = &g_audioSystem.m_channels[channel];
            if (level != NULL) {
                return volume * (level->GetVolume() * settings.volumeScale);
            }
        }
    }
    return volume * (1.0f * settings.volumeScale);
}

void Sound3D::UpdateVolume() {
    g_audioSystem.m_driver->SetVolume(GetDriverType(), GetDriverHandle(), GetMixVolume(), false);
}

void Sound3D::SetScript3D(Script3D* script) {
    m_params.script = script;
}

Script3D* Sound3D::GetScript3D() {
    return m_params.script;
}

void Sound3D::ApplyScript() {
    if (m_params.script != NULL) {
        RandomizePlacement();
        RandomizeDistances();
        RandomizeVolume();
        RandomizePitch();
    }
}

void Sound3D::UpdateDelay(float elapsed) {
    if (m_params.script == NULL || IsFinished()) {
        return;
    }
    if (m_params.endTime != 0.0f) {
        g_audioSystem.m_driver->Close(GetDriverType(), GetDriverHandle());
        m_params.variant = RandomBelow(&g_audioRandomSeed, m_data->m_memory.variantCount);
        if (m_params.streamed) {
            m_stream = g_audioSystem.m_driver->Open(AVT_Stream3D, m_data->GetData(m_params.variant),
                                                    m_data->GetDataSize(m_params.variant), false);
        } else {
            m_sample = g_audioSystem.m_driver->Open(AVT_Sample3D, m_data->GetData(m_params.variant),
                                                    m_data->GetDataSize(m_params.variant), false);
        }
        Script3D* script = m_params.script;
        if (script->maxTimeDelay != -1 && script->minTimeDelay != -1) {
            m_params.nextPlayTime =
                ((float)RandomBelow(&g_audioRandomSeed, script->maxTimeDelay - script->minTimeDelay) +
                 script->minTimeDelay) * 0.001f + m_params.endTime;
            ApplyScript();
        } else {
            m_params.nextPlayTime = m_params.endTime;
        }
#ifdef PIRATES_MODERN
        // Miles 9.x's AIL_set_sample_file runs AIL_init_sample: the new voice is 2D, at full volume, with no distances.
        // 6.6's kept the voice's settings. Played below before this frame's FollowNode / UpdateVolume, it popped a
        // distant sound (a fort's cannon, a port's ambience) at full volume for a mixer fragment. Its own settings
        // first, as Open does.
        SetPitch(m_params.settings.pitch);
        SetPosition3D(m_params.settings.position);
        SetDistances(m_params.settings.minDistance, m_params.settings.maxDistance);
        SetCone(m_params.settings.coneInner, m_params.settings.coneOuter, m_params.settings.coneOuterVolume);
        SetOrientation(m_params.settings.front, m_params.settings.up);
        UpdateVolume();
#endif
        m_params.endTime = 0.0f;
    }
    if (m_params.nextPlayTime != 0.0f && GetAudioSystem().GetTime() > m_params.nextPlayTime) {
        m_params.nextPlayTime = 0.0f;
        if (!g_audioSystem.m_settings.m_paused) {
            Play();
        }
    }
    Move(elapsed);
}

void Sound3D::RandomizeVolume() {
    if (!HasFlags(SPF_Volume)) {
        Script3D* script = m_params.script;
        m_params.settings.volume =
            (script->minVolume + RandomBelow(&g_audioRandomSeed, script->maxVolume - script->minVolume)) * 0.01f;
    }
}

void Sound3D::RandomizePitch() {
    if (!HasFlags(SPF_Pitch)) {
        Script3D* script = m_params.script;
        SetPitch(script->pitchChangeDown +
                 RandomBelow(&g_audioRandomSeed, script->pitchChangeUp - script->pitchChangeDown));
    }
}

void Sound3D::RandomizePlacement() {
    if (HasFlags(SPF_Position)) {
        return;
    }
    Script3D* script = m_params.script;
    int distance = script->minDistFromListener +
                   RandomBelow(&g_audioRandomSeed, script->maxDistFromListener - script->minDistFromListener);
    int speed = script->minVelocity + RandomBelow(&g_audioRandomSeed, script->maxVelocity - script->minVelocity);
    NiPoint3 start = GetPlacement(script->startPosition, (float)distance);
    NiPoint3 end = GetPlacement(script->endPosition, (float)distance);
    NiPoint3 direction = end - start;
    direction.Unitize();
    if (GetAudioSystem().GetListener() != NULL) {
        NiPoint3 listener;
        GetAudioSystem().GetListener()->GetPosition(&listener);
        m_params.settings.listenerOffset = start - listener;
    } else {
        m_params.settings.listenerOffset = NiPoint3(0.0f, 0.0f, 0.0f);
    }
    SetPosition3D(start);
    SetSpeed((float)speed);
    SetOrientation(direction, NiPoint3(0.0f, 0.0f, 1.0f));
}

void Sound3D::Move(float elapsed) {
    if (HasFlags(SPF_Position)) {
        return;
    }
    Sound3DSettings& settings = m_params.settings;
    NiPoint3 velocity(settings.speed * settings.front.x, settings.speed * settings.front.y,
                      settings.speed * settings.front.z);
    NiPoint3 position;
    if (GetAudioSystem().GetListener() != NULL) {
        settings.listenerOffset += velocity * elapsed;
        NiPoint3 listener;
        GetAudioSystem().GetListener()->GetPosition(&listener);
        position = listener + settings.listenerOffset;
    } else {
        position = settings.position + velocity * elapsed;
    }
    SetPosition3D(position);
}

void Sound3D::RandomizeDistances() {
    if (HasFlags(SPF_Distances)) {
        return;
    }
    Script3D* script = m_params.script;
    m_params.settings.minDistance =
        (float)(script->minDistForMaxVolume +
                RandomBelow(&g_audioRandomSeed, script->maxDistForMaxVolume - script->minDistForMaxVolume));
    float maxDistance =
        (float)(script->minCutoffDistance +
                RandomBelow(&g_audioRandomSeed, script->maxCutoffDistance - script->minCutoffDistance));
    m_params.settings.maxDistance = maxDistance;
    SetDistances(m_params.settings.minDistance, maxDistance);
}

int Sound3D::GetFadeState() {
    return m_params.settings.fade.state;
}

float Sound3D::UpdateFade(float time) {
    return m_params.settings.fade.Update(time);
}

bool Sound3D::FadeOut(float time, float start, float paused, float level) {
    SoundFade& fade = m_params.settings.fade;
    if (level == -1.0f) {
        level = m_params.settings.volume;
    }
    if (start == -1.0f) {
        start = GetAudioSystem().GetTime();
    }
    fade.start = start;
    fade.duration = time;
    fade.paused = paused;
    fade.state = SoundFade::SFS_Out;
    fade.current = level;
    fade.from = level;
    fade.to = 0.0f;
    fade.sound = this;
    return true;
}

bool Sound3D::FadeIn(float time, float start, float paused, float level) {
    SoundFade& fade = m_params.settings.fade;
    if (level == -1.0f) {
        level = m_params.settings.volume;
    }
    if (start == -1.0f) {
        start = GetAudioSystem().GetTime();
    }
    fade.start = start;
    fade.duration = time;
    fade.current = 0.0f;
    fade.from = 0.0f;
    fade.state = SoundFade::SFS_In;
    fade.to = level;
    fade.paused = paused;
    fade.sound = this;
    return true;
}

bool Sound3D::SetPitch(int pitch) {
    int rate = m_params.settings.baseRate + pitch;
    m_params.settings.pitch = pitch;
    g_audioSystem.m_driver->SetPlaybackRate(GetDriverType(), GetDriverHandle(), rate);
    return true;
}

bool Sound3D::GetPitch(int* pitch) {
    *pitch = m_params.settings.pitch;
    return true;
}

bool Sound3D::GetBaseRate(int* rate) {
    *rate = m_params.settings.baseRate;
    return true;
}

float Sound3D::GetVolumeScale() {
    return m_params.settings.volumeScale;
}

void Sound3D::SetVolumeScale(float scale) {
    m_params.settings.volumeScale = scale;
}

float Sound3D::GetPriority() {
    if (IsPlaying()) {
        return 0.0f;
    }
    return m_playTime;
}

bool Sound3D::SetPosition3D(const NiPoint3& position) {
    m_params.settings.position = position;
    g_audioSystem.m_driver->SetPosition3D(GetDriverType(), GetDriverHandle(), position);
    return true;
}

bool Sound3D::GetPosition3D(NiPoint3* position) {
    *position = m_params.settings.position;
    return true;
}

void Sound3D::FollowNode() {
    if (m_params.node != NULL) {
        SetPosition3D(m_params.node->GetWorldTranslate());
    }
}

bool Sound3D::SetSpeed(float speed) {
    m_params.settings.speed = speed;
    return true;
}

bool Sound3D::GetSpeed(float* speed) {
    *speed = m_params.settings.speed;
    return true;
}

void Sound3D::UpdateVelocity(float elapsed) {
    if (!HasFlags(SPF_Position)) {
        return;
    }
#ifdef PIRATES_BUGFIX
    // Two updates within one millisecond: the original divided by zero, a NaN velocity for a still sound and an
    // infinite one for a moving one, which Miles' Doppler turns into four times the pitch. The last velocity stands.
    if (elapsed <= 0.0f) {
        return;
    }
#endif
    Sound3DSettings& settings = m_params.settings;
    NiPoint3 moved = settings.position - settings.lastPosition;
    float perMillisecond = 1.0f / (elapsed * 1000.0f);
    g_audioSystem.m_driver->SetVelocity(GetDriverType(), GetDriverHandle(), moved * perMillisecond);
}

bool Sound3D::SetDistances(float minDistance, float maxDistance) {
    if (maxDistance != -1.0f) {
        m_params.settings.maxDistance = maxDistance;
    }
    if (minDistance != -1.0f) {
        m_params.settings.minDistance = minDistance;
    }
    g_audioSystem.m_driver->SetDistances(GetDriverType(), GetDriverHandle(), m_params.settings.minDistance,
                                         m_params.settings.maxDistance);
    return true;
}

bool Sound3D::GetDistances(float* maxDistance, float* minDistance) {
    *maxDistance = m_params.settings.maxDistance;
    *minDistance = m_params.settings.minDistance;
    return true;
}

bool Sound3D::SetCone(int inner, int outer, float outerVolume) {
    if (inner != -1.0f) {
        m_params.settings.coneInner = inner;
    }
    if (outer != -1.0f) {
        m_params.settings.coneOuter = outer;
    }
    if (outerVolume != -1.0f) {
        m_params.settings.coneOuterVolume = outerVolume;
    }
    g_audioSystem.m_driver->SetCone(GetDriverType(), GetDriverHandle(), m_params.settings.coneInner,
                                    m_params.settings.coneOuter, m_params.settings.coneOuterVolume);
    return true;
}

bool Sound3D::GetCone(int* inner, int* outer, float* outerVolume) {
    *inner = m_params.settings.coneInner;
    *outer = m_params.settings.coneOuter;
    *outerVolume = m_params.settings.coneOuterVolume;
    return true;
}

bool Sound3D::SetOrientation(const NiPoint3& front, const NiPoint3& up) {
    m_params.settings.front = front;
    m_params.settings.up = up;
    g_audioSystem.m_driver->SetOrientation(GetDriverType(), GetDriverHandle(), m_params.settings.front, up);
    return true;
}

bool Sound3D::GetOrientation(NiPoint3* front, NiPoint3* up) {
    *front = m_params.settings.front;
    *up = m_params.settings.up;
    return true;
}

int Sound3D::GetPosition() {
    U32 position;
    g_audioSystem.m_driver->GetPosition(GetDriverType(), GetDriverHandle(), &position);
    return position;
}

bool Sound3D::SetPosition(int position) {
    return g_audioSystem.m_driver->SetPosition(GetDriverType(), GetDriverHandle(), position);
}

bool Sound3D::GetVolumeFlag() {
    return m_params.volumeFlag;
}

void Sound3D::SetVolumeFlag(bool value) {
    m_params.volumeFlag = value;
}

bool Sound3D::HasFlags(int flags) {
    return (m_params.flags & flags) != 0;
}

void Sound3D::AddFlags(int flags) {
    m_params.flags |= flags;
}

void Sound3D::RemoveFlags(int flags) {
    m_params.flags &= ~flags;
}

// Also by distance: a sound beyond its maximum distance matters less, a nearer one more.
bool Sound3DLess::operator()(Sound3D* a, Sound3D* b) const {
    int order = 0;
    if (a->m_params.priority < b->m_params.priority) {
        order = -1;
    } else if (a->m_params.priority > b->m_params.priority) {
        order = 1;
    }
    if (a->IsPlaying()) {
        order++;
    }
    if (b->IsPlaying()) {
        order--;
    }
    if (a->GetPriority() < b->GetPriority()) {
        order--;
    } else if (a->GetPriority() > b->GetPriority()) {
        order++;
    }
#ifdef PIRATES_BUGFIX
    // The original calls GetPosition on a NULL listener (it drops what GetListener returns): a crash whenever the 3D
    // voices run out.
    AudioListener* listener = GetAudioSystem().GetListener();
#else
    AudioListener* listener = NULL;
    GetAudioSystem().GetListener();
#endif
    NiPoint3 listenerPosition;
    listener->GetPosition(&listenerPosition);
    NiPoint3 positionA;
    a->GetPosition3D(&positionA);
    NiPoint3 positionB;
    b->GetPosition3D(&positionB);
    float distanceA = (listenerPosition - positionA).Length();
    float distanceB = (listenerPosition - positionB).Length();
    float maxDistance;
    float minDistance;
    a->GetDistances(&maxDistance, &minDistance);
    if (!(distanceA < maxDistance)) {
        order -= 2;
    }
    b->GetDistances(&maxDistance, &minDistance);
    if (!(distanceB < maxDistance)) {
        order += 2;
    }
    if (distanceA > distanceB) {
        order--;
    } else {
        order++;
    }
    return order < 0;
}

bool Sound3D::IsFinished() {
    return m_params.finished;
}

bool Sound3D::IsInitialised() {
    return m_initialised;
}

bool Sound3D::HasParams() {
    return m_hasParams;
}

int Sound3D::GetSoundId() {
    return m_params.soundId;
}

bool Sound3D::IsStreamed() {
    return m_params.streamed;
}
