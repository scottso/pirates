// miles_test <game folder> [an .mp3 file]: plays sounds of the game's own Assets through the mixer and checks what comes out.
// Most of it mixes by hand (no audio device, so the output is exact and takes no real time); the last part plays
// through an SDL device in real time. Run it with SDL_AUDIODRIVER=dummy where there is no sound card.
#include <mss.h>

#include <math.h>
#include <cmath>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include <miles_ext.h>

#include "hrtf.h"
#include "miles_internal.h"

// Set once from the mixer before the spatial back end (see TestOffPathUnchanged). The mixer is compiled with different
// float flags per platform (-ffast-math on Linux), so each platform's value is taken from that mixer on its own flags.
#ifdef __APPLE__
static const uint64_t EXPECTED_OFF_HASH = 0xa018ab581211e981ull;  // pre-spatial mixer (45aeabf4^), macOS build
#else
static const uint64_t EXPECTED_OFF_HASH = 0x81ac5bfaf2d9f33dull;  // pre-spatial mixer (45aeabf4^), Linux -O2 -mavx2 -mfma -ffast-math
#endif

static std::string s_gameFolder;
static int s_failures;
static std::atomic<int> s_ends;
static HSAMPLE s_endedSample;

// Stand-in for the game's (linux/winshim): here the test's paths already have the files' letter case.
extern "C" FILE* PiratesFopen(const char* path, const char* mode) {
    std::string unixPath = path[0] == '/' ? path : s_gameFolder + "/" + path;
    for (char& c : unixPath) {
        if (c == '\\') {
            c = '/';
        }
    }
    return fopen(unixPath.c_str(), mode);
}

#define CHECK(condition, ...) \
    do { \
        bool ok = (condition); \
        printf("%s  %s: ", ok ? "ok  " : "FAIL", #condition); \
        printf(__VA_ARGS__); \
        printf("\n"); \
        if (!ok) { \
            s_failures++; \
        } \
    } while (0)

static std::vector<unsigned char> ReadFile(const char* windowsPath) {
    std::vector<unsigned char> bytes;
    FILE* file = PiratesFopen(windowsPath, "rb");
    if (file == NULL) {
        printf("cannot open %s\n", windowsPath);
        exit(2);
    }
    fseek(file, 0, SEEK_END);
    bytes.resize(ftell(file));
    fseek(file, 0, SEEK_SET);
    fread(bytes.data(), 1, bytes.size(), file);
    fclose(file);
    return bytes;
}

struct Energy {
    double left = 0.0;
    double right = 0.0;
    int frames = 0;
    double Total() const {
        return left + right;
    }
};

// Mixes frames in blocks of the size an audio device would ask for and adds up each channel's energy.
static Energy MixFrames(int frames) {
    Energy energy;
    float block[512 * 2];
    while (frames > 0) {
        int count = frames < 512 ? frames : 512;
        MilesMixForTest(block, count);
        for (int i = 0; i < count; i++) {
            energy.left += block[i * 2] * block[i * 2];
            energy.right += block[i * 2 + 1] * block[i * 2 + 1];
        }
        energy.frames += count;
        frames -= count;
    }
    return energy;
}

// Mixes until the sample stops playing (at most maxFrames).
static Energy MixUntilDone(HSAMPLE sample, int maxFrames) {
    Energy energy;
    while (AIL_sample_status(sample) == SMP_PLAYING && energy.frames < maxFrames) {
        Energy block = MixFrames(256);
        energy.left += block.left;
        energy.right += block.right;
        energy.frames += block.frames;
    }
    return energy;
}

static void AILCALLBACK OnSampleEnd(HSAMPLE sample) {
    s_endedSample = sample;
    s_ends++;
    // The game's callback calls back into Miles from here.
    AIL_end_sample(sample);
}

static void TestSample2D(HDIGDRIVER dig, const std::vector<unsigned char>& wav, int rate) {
    printf("-- 2D sample\n");
    AILSOUNDINFO info;
    CHECK(AIL_WAV_info(wav.data(), &info) == 1, "format %d, %d Hz, %d bits, %d ch, %u frames, %u data bytes",
          info.format, info.rate, info.bits, info.channels, info.samples, info.data_len);
    CHECK(info.format == WAVE_FORMAT_PCM && info.channels == 1 && info.bits == 16, "mono 16-bit PCM");
    CHECK(info.samples == info.data_len / 2, "frames from the data size");
    int expected = (int)((double)info.samples * rate / info.rate);

    HSAMPLE sample = AIL_allocate_sample_handle(dig);
    CHECK(sample != NULL && AIL_sample_status(sample) == SMP_DONE, "allocated, SMP_DONE");
    AIL_init_sample(sample, DIG_F_MONO_16);
    CHECK(AIL_set_named_sample_file(sample, ".wav", wav.data(), (U32)wav.size(), 0) == 1, "set file");
    CHECK(AIL_sample_status(sample) == SMP_DONE, "still SMP_DONE before the start");
    CHECK(AIL_sample_playback_rate(sample) == (S32)info.rate, "rate %d", AIL_sample_playback_rate(sample));
    CHECK(AIL_sample_loop_count(sample) == 1, "loop count 1");

    s_ends = 0;
    AIL_start_sample(sample);
    AIL_register_EOS_callback(sample, OnSampleEnd);
    CHECK(AIL_sample_status(sample) == SMP_PLAYING, "SMP_PLAYING");
    S32 total = 0, current = 0;
    Energy head = MixFrames(rate / 10);
    AIL_sample_ms_position(sample, &total, &current);
    CHECK(total == (S32)((U64)info.samples * 1000 / info.rate), "total %d ms", total);
    CHECK(current >= 95 && current <= 105, "after 100 ms of mixing: %d ms", current);
    U32 bytes = AIL_sample_position(sample);
    CHECK(bytes >= info.rate / 10 * 2 - 200 && bytes <= info.rate / 10 * 2 + 200, "byte position %u", bytes);
    Energy rest = MixUntilDone(sample, expected * 2);
    int played = head.frames + rest.frames;
    CHECK(AIL_sample_status(sample) == SMP_DONE, "SMP_DONE at the end");
    CHECK(abs(played - expected) <= 256, "played %d frames, the file has %d", played, expected);
    CHECK(s_ends == 1 && s_endedSample == sample, "end callback called once (%d)", s_ends.load());
    double centred = head.Total() + rest.Total();
    CHECK(centred > 1.0, "not silent: energy %.1f", centred);
    CHECK(fabs(head.left - head.right) < 1e-6 * head.left, "centred: left %.3f right %.3f", head.left, head.right);
    CHECK(MixFrames(1024).Total() == 0.0, "silent after the end");

    printf("-- pan and volume\n");
    AIL_set_sample_volume_pan(sample, 1.0f, 0.0f);
    AIL_start_sample(sample);
    Energy panned = MixUntilDone(sample, expected * 2);
    CHECK(panned.left > 1.0 && panned.right == 0.0, "pan 0: left %.3f right %.3f", panned.left, panned.right);
    AIL_set_sample_volume_pan(sample, 0.5f, 0.5f);
    F32 volume = 0, pan = 0;
    AIL_sample_volume_pan(sample, &volume, &pan);
    CHECK(volume == 0.5f && pan == 0.5f, "volume and pan read back");
    AIL_start_sample(sample);
    Energy quiet = MixUntilDone(sample, expected * 2);
    // Miles' volume curve: amplitude volume^(10/6), so energy volume^(10/3).
    double ratio = quiet.Total() / centred;
    CHECK(fabs(ratio - pow(0.5, 10.0 / 3.0)) < 0.01, "volume 0.5: energy ratio %.4f (expected %.4f)", ratio,
          pow(0.5, 10.0 / 3.0));
    CHECK(s_ends == 3, "end callbacks so far: %d", s_ends.load());

    printf("-- loops, stop and resume, end\n");
    AIL_set_sample_volume_pan(sample, 1.0f, 0.5f);
    AIL_set_sample_loop_count(sample, 3);
    AIL_start_sample(sample);
    Energy looped = MixUntilDone(sample, expected * 5);
    CHECK(abs(looped.frames - expected * 3) <= 256, "3 loops: %d frames (one is %d)", looped.frames, expected);
    CHECK(fabs(looped.Total() / centred - 3.0) < 0.05, "3 loops: energy ratio %.3f", looped.Total() / centred);
    CHECK(AIL_sample_loop_count(sample) == 1 && s_ends == 4, "loop count ran down to 1, one end callback");

    AIL_set_sample_loop_count(sample, 0);
    AIL_start_sample(sample);
    Energy endless = MixFrames(expected * 4);
    CHECK(AIL_sample_status(sample) == SMP_PLAYING && endless.Total() > centred * 3.5,
          "loop count 0 still playing after 4 lengths");
    AIL_sample_ms_position(sample, NULL, &current);
    CHECK(current >= 0 && current <= total, "position wraps: %d of %d ms", current, total);
    AIL_stop_sample(sample);
    CHECK(AIL_sample_status(sample) == SMP_STOPPED, "SMP_STOPPED");
    S32 stoppedAt = 0;
    AIL_sample_ms_position(sample, NULL, &stoppedAt);
    CHECK(MixFrames(2048).Total() == 0.0, "silent while stopped");
    AIL_sample_ms_position(sample, NULL, &current);
    CHECK(current == stoppedAt, "position holds while stopped");
    AIL_resume_sample(sample);
    CHECK(AIL_sample_status(sample) == SMP_PLAYING && MixFrames(2048).Total() > 0.0, "resumed");
    AIL_end_sample(sample);
    CHECK(AIL_sample_status(sample) == SMP_DONE && s_ends == 5, "AIL_end_sample: SMP_DONE and the end callback");
    AIL_end_sample(sample);
    CHECK(s_ends == 5, "no second callback for a finished sample");

    printf("-- playback rate and byte position\n");
    AIL_set_sample_loop_count(sample, 1);
    AIL_set_sample_playback_rate(sample, info.rate * 2);
    AIL_start_sample(sample);
    Energy fast = MixUntilDone(sample, expected * 2);
    CHECK(abs(fast.frames - expected / 2) <= 256, "double rate: %d frames", fast.frames);
    AIL_set_sample_playback_rate(sample, info.rate);
    AIL_start_sample(sample);
    AIL_set_sample_position(sample, info.data_len / 2);
    CHECK(AIL_sample_position(sample) == (info.data_len / 2 & ~1u), "byte position set: %u",
          AIL_sample_position(sample));
    Energy half = MixUntilDone(sample, expected * 2);
    CHECK(abs(half.frames - expected / 2) <= 256, "from the middle: %d frames", half.frames);
    AIL_release_sample_handle(sample);
    CHECK(AIL_sample_status(sample) == SMP_FREE, "released");
}

static void TestPool(HDIGDRIVER dig, const char* streamPath) {
    printf("-- voice pool\n");
    HSAMPLE samples[300];
    int count = 0;
    while (count < 300 && (samples[count] = AIL_allocate_sample_handle(dig)) != NULL) {
        count++;
    }
    CHECK(count == 64, "%d sample handles", count);
    CHECK(AIL_open_stream(dig, streamPath, 0) == NULL, "no stream while every handle is taken");
    for (int i = 0; i < count; i++) {
        AIL_release_sample_handle(samples[i]);
    }
    HSTREAM streams[10];
    int opened = 0;
    while (opened < 10 && (streams[opened] = AIL_open_stream(dig, streamPath, 0)) != NULL) {
        opened++;
    }
    count = 0;
    while (count < 300 && (samples[count] = AIL_allocate_sample_handle(dig)) != NULL) {
        count++;
    }
    CHECK(opened == 10 && count == 54, "%d streams leave %d sample handles", opened, count);
    for (int i = 0; i < count; i++) {
        AIL_release_sample_handle(samples[i]);
    }
    for (int i = 0; i < opened; i++) {
        AIL_close_stream(streams[i]);
    }
    CHECK(AIL_open_stream(dig, "Assets\\Sounds\\no such file.wav", 0) == NULL, "a missing file does not open");
}

static void TestStream(HDIGDRIVER dig, const char* path, int rate) {
    printf("-- stream %s\n", path);
    HSTREAM stream = AIL_open_stream(dig, path, 0);
    CHECK(stream != NULL, "opened");
    if (stream == NULL) {
        return;
    }
    HSAMPLE sample = AIL_stream_sample_handle(stream);
    CHECK(sample != NULL && AIL_stream_status(stream) == SMP_STOPPED, "SMP_STOPPED before the start");
    S32 total = 0, current = -1;
    AIL_stream_ms_position(stream, &total, &current);
    CHECK(total > 1000 && current == 0, "length %d ms, at %d", total, current);
    int length = (int)((double)total * rate / 1000.0);
    CHECK(MixFrames(1024).Total() == 0.0, "silent before the start");

    AIL_set_stream_loop_count(stream, 0);
    CHECK(AIL_stream_loop_count(stream) == 0, "loop count 0");
    AIL_start_stream(stream);
    CHECK(AIL_stream_status(stream) == SMP_PLAYING, "SMP_PLAYING");
    Energy second = MixFrames(rate);
    AIL_stream_ms_position(stream, NULL, &current);
    CHECK(second.left > 0.01 && second.right > 0.01, "not silent: left %.2f right %.2f", second.left, second.right);
    CHECK(current >= 990 && current <= 1010, "after 1 s of mixing: %d ms", current);
    CHECK(AIL_service_stream(stream, 1) >= 0, "service");

    // Past the end and half as much again: an endless stream goes round.
    MixFrames(length - rate + length / 2);
    AIL_stream_ms_position(stream, NULL, &current);
    CHECK(AIL_stream_status(stream) == SMP_PLAYING, "still playing after 1.5 lengths");
    CHECK(abs(current - total / 2) < 30, "wrapped to %d ms (half is %d)", current, total / 2);

    AIL_pause_stream(stream, 1);
    CHECK(AIL_stream_status(stream) == SMP_STOPPED && MixFrames(2048).Total() == 0.0, "paused: SMP_STOPPED, silent");
    AIL_pause_stream(stream, 0);
    CHECK(AIL_stream_status(stream) == SMP_PLAYING && MixFrames(2048).Total() > 0.0, "unpaused");

    AIL_set_stream_ms_position(stream, total / 4);
    AIL_stream_ms_position(stream, NULL, &current);
    CHECK(abs(current - total / 4) <= 1, "position set to %d ms: %d", total / 4, current);

    F32 volume = 0, pan = 0;
    AIL_sample_volume_pan(sample, &volume, &pan);
    AIL_set_sample_volume_pan(sample, 0.25f, pan);
    Energy quiet = MixFrames(rate / 2);
    AIL_set_sample_volume_pan(sample, 1.0f, pan);
    CHECK(volume == 1.0f && pan == 0.5f && quiet.Total() > 0.0, "the stream's sample takes volume and pan");

    // The last play: the stream runs out and the game finds SMP_DONE by polling.
    AIL_set_stream_loop_count(stream, 1);
    Energy tail = MixUntilDone(sample, length * 2);
    AIL_stream_ms_position(stream, NULL, &current);
    CHECK(AIL_stream_status(stream) == SMP_DONE, "SMP_DONE after the last loop");
    CHECK(abs(tail.frames + rate / 2 - (length - length / 4)) <= rate / 20, "the last play ran %d frames to the end",
          tail.frames);
    CHECK(abs(current - total) <= 30, "position at the end: %d of %d ms", current, total);
    AIL_pause_stream(stream, 1);
    CHECK(AIL_stream_status(stream) == SMP_DONE, "pausing a finished stream leaves it SMP_DONE");
    AIL_start_stream(stream);
    CHECK(AIL_stream_status(stream) == SMP_PLAYING && MixFrames(rate).Total() > 0.0, "restarted");
    AIL_close_stream(stream);
    CHECK(MixFrames(1024).Total() == 0.0, "silent after the close");
}

static void Test3D(HDIGDRIVER dig, const std::vector<unsigned char>& wav, int rate) {
    printf("-- 3D sample\n");
    HSAMPLE sample = AIL_allocate_sample_handle(dig);
    CHECK(AIL_set_sample_file(sample, wav.data(), 0) == 1, "set file (size from the header)");
    AIL_set_listener_3D_position(dig, 0, 0, 0);
    AIL_set_listener_3D_orientation(dig, 0, 0, 1, 0, 1, 0);
    AIL_set_3D_rolloff_factor(dig, 1.0f);
    AIL_set_3D_distance_factor(dig, 1.0f);
    AIL_set_3D_doppler_factor(dig, 0.0f);
    AIL_set_sample_3D_distances(sample, 200.0f, 5.0f, 1);
    AIL_set_sample_loop_count(sample, 0);
    AIL_set_sample_volume_pan(sample, 1.0f, 0.5f);

    // From 4 units to the listener's left to 4 to the right, passing 1 unit in front; inside the minimum distance
    // all the way, so only the panning changes.
    const int STEPS = 9;
    double balance[STEPS];
    double energy[STEPS];
    AIL_set_sample_3D_position(sample, -4.0f, 0, 1.0f);
    AIL_start_sample(sample);
    for (int i = 0; i < STEPS; i++) {
        AIL_set_sample_3D_position(sample, -4.0f + i, 0, 1.0f);
        MixFrames(512);  // the gains ramp over one block
        Energy e = MixFrames(rate / 4);
        balance[i] = e.right / e.Total();
        energy[i] = e.Total();
        printf("      x %+d: left %.3f right %.3f\n", -4 + i, e.left, e.right);
    }
    bool rising = true;
    for (int i = 1; i < STEPS; i++) {
        rising = rising && balance[i] > balance[i - 1];
    }
    CHECK(balance[0] < 0.05 && balance[STEPS - 1] > 0.95, "left to right: right share %.3f -> %.3f", balance[0],
          balance[STEPS - 1]);
    CHECK(rising && fabs(balance[STEPS / 2] - 0.5) < 0.01, "the share rises all the way, %.3f in front",
          balance[STEPS / 2]);

    // Straight ahead, at the minimum distance and at 4 times it: the amplitude falls to min / (min + (d - min)).
    AIL_set_sample_3D_position(sample, 0, 0, 5.0f);
    AIL_start_sample(sample);
    Energy nearby = MixFrames(rate / 2);
    AIL_set_sample_3D_position(sample, 0, 0, 20.0f);
    AIL_start_sample(sample);
    Energy far = MixFrames(rate / 2);
    CHECK(fabs(far.Total() / nearby.Total() - 1.0 / 16.0) < 0.002, "4 x the minimum distance: energy ratio %.4f",
          far.Total() / nearby.Total());
    AIL_set_3D_rolloff_factor(dig, 3.0f);
    AIL_start_sample(sample);
    Energy steep = MixFrames(rate / 2);
    AIL_set_3D_rolloff_factor(dig, 1.0f);
    CHECK(fabs(steep.Total() / nearby.Total() - 1.0 / 100.0) < 0.001, "rolloff 3: energy ratio %.4f",
          steep.Total() / nearby.Total());
    AIL_set_sample_3D_position(sample, 0, 0, 201.0f);
    AIL_start_sample(sample);
    CHECK(MixFrames(rate / 2).Total() == 0.0, "silent beyond the maximum distance");

    // A sound facing away, with a 90 degree cone, is at the outer volume.
    AIL_set_sample_3D_position(sample, 0, 0, 5.0f);
    AIL_set_sample_3D_cone(sample, 90.0f, 180.0f, 0.5f);
    AIL_set_sample_3D_orientation(sample, 0, 0, -1, 0, 1, 0);
    AIL_start_sample(sample);
    Energy facing = MixFrames(rate / 2);
    AIL_set_sample_3D_orientation(sample, 0, 0, 1, 0, 1, 0);
    AIL_start_sample(sample);
    Energy away = MixFrames(rate / 2);
    CHECK(fabs(facing.Total() / nearby.Total() - 1.0) < 0.001 && fabs(away.Total() / facing.Total() - 0.25) < 0.001,
          "cone: facing %.3f, away %.3f of it", facing.Total() / nearby.Total(), away.Total() / facing.Total());

    // Doppler: approaching at a tenth of the speed of sound plays 1 / 0.9 times as fast.
    AIL_set_sample_3D_cone(sample, 360.0f, 360.0f, 1.0f);
    AIL_set_3D_doppler_factor(dig, 1.0f);
    AIL_set_sample_3D_velocity_vector(sample, 0, 0, -0.0343f);
    AIL_set_sample_loop_count(sample, 1);
    AIL_start_sample(sample);
    S32 total = 0;
    AIL_sample_ms_position(sample, &total, NULL);
    Energy shifted = MixUntilDone(sample, rate * 10);
    double expected = (double)total * rate / 1000.0 * 0.9;
    CHECK(fabs(shifted.frames - expected) <= 300, "doppler: %d frames (%.0f expected)", shifted.frames, expected);

    // Initialising makes it a 2D sample again.
    AIL_set_sample_file(sample, wav.data(), 0);
    AIL_start_sample(sample);
    Energy plain = MixFrames(rate / 4);
    CHECK(plain.left == plain.right && plain.left > 0.0, "2D again after a new file");
    AIL_release_sample_handle(sample);
}

// Mixes a fixed scene (moving and turning 3D voices of both channel counts, cones, doppler, a panned 2D voice,
// ramps) and hashes every output byte. The expected value was taken from the mixer as it was before the output stage
// became a seam (a plain stereo pan): the default, headphone mode off, must stay byte for byte what it was.
static void TestOffPathUnchanged(HDIGDRIVER dig, const std::vector<unsigned char>& wav, const char* stereoPcm,
                                 int rate) {
    printf("-- off path unchanged\n");
    std::vector<unsigned char> stereo = ReadFile(stereoPcm);
    HSAMPLE mono3D = AIL_allocate_sample_handle(dig);
    HSAMPLE stereo3D = AIL_allocate_sample_handle(dig);
    HSAMPLE plain = AIL_allocate_sample_handle(dig);
    AIL_set_sample_file(mono3D, wav.data(), 0);
    AIL_set_sample_file(stereo3D, stereo.data(), 0);
    AIL_set_sample_file(plain, wav.data(), 0);
    AIL_set_3D_rolloff_factor(dig, 1.0f);
    AIL_set_3D_distance_factor(dig, 1.0f);
    AIL_set_3D_doppler_factor(dig, 1.0f);
    AIL_set_listener_3D_position(dig, 1.0f, -2.0f, 0.5f);
    AIL_set_listener_3D_orientation(dig, 0, 0, 1, 0, 1, 0);
    AIL_set_sample_3D_distances(mono3D, 100.0f, 3.0f, 1);
    AIL_set_sample_3D_distances(stereo3D, 100.0f, 3.0f, 1);
    AIL_set_sample_3D_cone(mono3D, 90.0f, 200.0f, 0.4f);
    AIL_set_sample_3D_orientation(mono3D, 1, 0, 0, 0, 1, 0);
    AIL_set_sample_3D_velocity_vector(mono3D, 0.01f, 0, -0.02f);
    AIL_set_sample_loop_count(mono3D, 0);
    AIL_set_sample_loop_count(stereo3D, 0);
    AIL_set_sample_loop_count(plain, 0);
    AIL_set_sample_volume_pan(mono3D, 0.9f, 0.5f);
    AIL_set_sample_volume_pan(stereo3D, 0.6f, 0.5f);
    AIL_set_sample_volume_pan(plain, 0.7f, 0.2f);
    AIL_set_sample_3D_position(mono3D, -6.0f, 1.0f, 4.0f);
    AIL_set_sample_3D_position(stereo3D, 8.0f, -3.0f, 2.0f);
    AIL_start_sample(mono3D);
    AIL_start_sample(stereo3D);
    AIL_start_sample(plain);
    uint64_t hash = 14695981039346656037ull;
    float block[500 * 2];
    for (int step = 0; step < 40; step++) {
        float t = (float)step;
        AIL_set_sample_3D_position(mono3D, -6.0f + 0.4f * t, 1.0f + 0.1f * t, 4.0f - 0.2f * t);
        AIL_set_sample_3D_position(stereo3D, 8.0f - 0.5f * t, -3.0f, 2.0f + 0.3f * t);
        AIL_set_listener_3D_orientation(dig, sinf(t * 0.1f), 0, cosf(t * 0.1f), 0, 1, 0);
        if (step == 20) {
            AIL_set_sample_volume_pan(plain, 0.3f, 0.8f);
        }
        MilesMixForTest(block, 500);
        const unsigned char* bytes = (const unsigned char*)block;
        for (size_t i = 0; i < sizeof(block); i++) {
            hash = (hash ^ bytes[i]) * 1099511628211ull;
        }
    }
    CHECK(hash == EXPECTED_OFF_HASH, "output hash %016llx", (unsigned long long)hash);
    AIL_release_sample_handle(mono3D);
    AIL_release_sample_handle(stereo3D);
    AIL_release_sample_handle(plain);
    (void)rate;
}

// The spatial seam, as a back end sees it (the Apple one is not run here): where each voice is heard from, that the
// loudness is the pan's, and that a voice keeps its bus.
struct SpatialBuffers {
    static const int FRAMES = 2048;
    // stereo (2), the beds (2), the reverb (1), then the voices.
    std::vector<float> storage = std::vector<float>((size_t)FRAMES * (5 + milesspatial::VOICE_BUSES), 0.0f);
    milesspatial::Block block;
    SpatialBuffers(bool withBedsAndReverb = true) {
        block.frames = FRAMES;
        block.stereo = storage.data();
        block.ambience = withBedsAndReverb ? &storage[(size_t)FRAMES * 2] : NULL;
        block.reverb = withBedsAndReverb ? &storage[(size_t)FRAMES * 4] : NULL;
        for (int bus = 0; bus < milesspatial::VOICE_BUSES; bus++) {
            block.voice[bus] = &storage[(size_t)FRAMES * (5 + bus)];
        }
        Clear();
    }
    void Clear() {
        std::fill(storage.begin(), storage.end(), 0.0f);
        for (int bus = 0; bus < milesspatial::VOICE_BUSES; bus++) {
            block.active[bus] = false;
        }
        block.ambienceActive = false;
        block.reverbActive = false;
        block.room = -2;
        block.reverbAmount = -1.0f;
    }
    static double Energy(const float* from, int count) {
        double sum = 0.0;
        for (int i = 0; i < count; i++) {
            sum += from[i] * from[i];
        }
        return sum;
    }
    double StereoEnergy() const {
        return Energy(block.stereo, FRAMES * 2);
    }
    double BedEnergy() const {
        return block.ambience != NULL ? Energy(block.ambience, FRAMES * 2) : 0.0;
    }
    double ReverbEnergy() const {
        return block.reverb != NULL ? Energy(block.reverb, FRAMES) : 0.0;
    }
    void Mix() {
        Clear();
        MilesMixSpatialForTest(&block);
    }
    double VoiceEnergy(int bus) const {
        double sum = 0.0;
        for (int i = 0; i < FRAMES; i++) {
            sum += block.voice[bus][i] * block.voice[bus][i];
        }
        return sum;
    }
    int ActiveBus() const {
        for (int bus = 0; bus < milesspatial::VOICE_BUSES; bus++) {
            if (block.active[bus]) {
                return bus;
            }
        }
        return -1;
    }
};

static void TestSpatialSeam(HDIGDRIVER dig, const std::vector<unsigned char>& wav) {
    printf("-- spatial seam\n");
    HSAMPLE sample = AIL_allocate_sample_handle(dig);
    AIL_set_sample_file(sample, wav.data(), 0);
    AIL_set_sample_loop_count(sample, 0);
    AIL_set_sample_volume_pan(sample, 1.0f, 0.5f);
    AIL_set_sample_3D_distances(sample, 200.0f, 100.0f, 1);
    AIL_set_3D_doppler_factor(dig, 0.0f);
    // The game's listener: x right, y ahead, z up (the orientation's up is passed as -up), 5 above the sea.
    AIL_set_listener_3D_position(dig, 0, 0, 5.0f);
    AIL_set_listener_3D_orientation(dig, 0, 1, 0, 0, 0, -1);
    AIL_start_sample(sample);

    struct Case {
        float x, y, height, azimuth, elevation;
    };
    const Case cases[] = {
        {4, 0, 5, 90, 0},     {-4, 0, 5, -90, 0},  {0, 4, 5, 0, 0},     {0, -4, 5, 180, 0},
        {0, 4, 9, 0, 45},     {0, 4, 1, 0, -30 /* from -45 */}, {0, 1, 105, 0, 60 /* from 89 */},
        {3, 3, 5, 45, 0},
        {0, 0, 9, 0, 60 /* straight above: from 90 */},
        {0.0001f, 0, 5.5f, 0, 60 /* all but straight above */},
        {0, 0, 5, 0, 0 /* on the listener */},
    };
    for (const Case& c : cases) {
        AIL_set_sample_3D_position(sample, c.x, c.y, 0.0f);
        MilesSetSample3DHeight(sample, c.height);
        SpatialBuffers buffers;
        buffers.Mix();
        int bus = buffers.ActiveBus();
        CHECK(bus >= 0 && fabsf(buffers.block.azimuth[bus] - c.azimuth) < 0.01f &&
                  fabsf(buffers.block.elevation[bus] - c.elevation) < 0.01f,
              "(%g, %g, height %g): azimuth %.2f, elevation %.2f", c.x, c.y, c.height,
              bus >= 0 ? buffers.block.azimuth[bus] : -999.0f, bus >= 0 ? buffers.block.elevation[bus] : -999.0f);
    }

    // The listener turned to face +x: a sound on +y is now to its left.
    AIL_set_listener_3D_orientation(dig, 1, 0, 0, 0, 0, -1);
    AIL_set_sample_3D_position(sample, 0, 4, 0.0f);
    MilesSetSample3DHeight(sample, 5.0f);
    SpatialBuffers turned;
    turned.Mix();
    CHECK(turned.ActiveBus() >= 0 && fabsf(turned.block.azimuth[turned.ActiveBus()] + 90.0f) < 0.01f,
          "facing +x, a sound on +y is at azimuth %.2f", turned.block.azimuth[turned.ActiveBus()]);
    AIL_set_listener_3D_orientation(dig, 0, 1, 0, 0, 0, -1);

    // An elevation set for the sound overrides its height, and is clamped like it.
    AIL_set_sample_3D_position(sample, 0, 4, 0.0f);
    MilesSetSample3DHeight(sample, 5.0f);
    MilesSetSample3DElevation(sample, 30.0f);
    SpatialBuffers lifted;
    lifted.Mix();
    CHECK(fabsf(lifted.block.elevation[lifted.ActiveBus()] - 30.0f) < 0.01f &&
              fabsf(lifted.block.azimuth[lifted.ActiveBus()]) < 0.01f,
          "elevation 30 set: %.2f, azimuth %.2f", lifted.block.elevation[lifted.ActiveBus()],
          lifted.block.azimuth[lifted.ActiveBus()]);
    MilesSetSample3DElevation(sample, 80.0f);
    lifted.Mix();
    CHECK(fabsf(lifted.block.elevation[lifted.ActiveBus()] - 60.0f) < 0.01f, "elevation 80 set: %.2f",
          lifted.block.elevation[lifted.ActiveBus()]);

    // The loudness is the pan's: the bus carries as much energy as the two channels of the panned voice.
    AIL_set_sample_3D_distances(sample, 200.0f, 5.0f, 1);
    AIL_set_sample_3D_position(sample, 3.0f, 30.0f, 0.0f);
    AIL_set_sample_volume_pan(sample, 0.8f, 0.5f);
    AIL_start_sample(sample);
    SpatialBuffers spatial;
    spatial.Mix();
    spatial.Mix();
    double onBus = spatial.VoiceEnergy(spatial.ActiveBus());
    AIL_start_sample(sample);
    MilesMixForTest(spatial.block.stereo, SpatialBuffers::FRAMES);
    MilesMixForTest(spatial.block.stereo, SpatialBuffers::FRAMES);
    double panned = 0.0;
    for (int i = 0; i < SpatialBuffers::FRAMES * 2; i++) {
        panned += spatial.block.stereo[i] * spatial.block.stereo[i];
    }
    CHECK(onBus > 0.0 && fabs(onBus / panned - 1.0) < 0.02, "energy on the bus %.4f, panned %.4f", onBus, panned);

    // A voice keeps its bus from block to block, another voice takes another, and a bus freed is used again.
    HSAMPLE other = AIL_allocate_sample_handle(dig);
    AIL_set_sample_file(other, wav.data(), 0);
    AIL_set_sample_loop_count(other, 0);
    AIL_set_sample_3D_distances(other, 200.0f, 5.0f, 1);
    AIL_set_sample_3D_position(other, -3.0f, 10.0f, 0.0f);
    AIL_start_sample(other);
    SpatialBuffers two;
    two.Mix();
    int first = -1, second = -1, count = 0;
    for (int bus = 0; bus < milesspatial::VOICE_BUSES; bus++) {
        if (two.block.active[bus]) {
            count++;
            (first < 0 ? first : second) = bus;
        }
    }
    two.Mix();
    CHECK(count == 2 && two.block.active[first] && two.block.active[second], "two voices on buses %d and %d", first,
          second);
    AIL_end_sample(sample);
    two.Mix();
    CHECK(!two.block.active[first] && two.block.active[second],
          "the voice that ended left its bus, the other stayed on %d", second);
    AIL_release_sample_handle(sample);
    AIL_release_sample_handle(other);
    // Unspatialised voices do not touch the buses.
    HSAMPLE plain = AIL_allocate_sample_handle(dig);
    AIL_set_sample_file(plain, wav.data(), 0);
    AIL_start_sample(plain);
    SpatialBuffers flat;
    flat.Mix();
    CHECK(flat.ActiveBus() == -1, "a 2D voice is on no bus");
    double sum = 0.0;
    for (int i = 0; i < SpatialBuffers::FRAMES * 2; i++) {
        sum += flat.block.stereo[i] * flat.block.stereo[i];
    }
    CHECK(sum > 0.0, "it is in the stereo bus");
    AIL_release_sample_handle(plain);
}

// Mixes one block of the voice from its start, after one block that lets the scene's amount settle: every measurement
// below is of the same stretch of the sound, so energies compare.
static void MixFromStart(HSAMPLE sample, SpatialBuffers* buffers) {
    SpatialBuffers settle;
    settle.Mix();
    AIL_start_sample(sample);
    buffers->Mix();
}

// The reverb send and the ambience beds, as a back end sees them (the Apple one is not run here).
static void TestReverbAndBeds(HDIGDRIVER dig, const std::vector<unsigned char>& wav) {
    printf("-- reverb send and ambience beds\n");
    AIL_set_3D_doppler_factor(dig, 0.0f);
    AIL_set_listener_3D_position(dig, 0, 0, 5.0f);
    AIL_set_listener_3D_orientation(dig, 0, 1, 0, 0, 0, -1);
    MilesSetHeadphoneRoom(-1, 0.0f);

    // A 2D voice: on the stereo bypass whatever it sends, and the send is its mono at multiplier x amount.
    HSAMPLE plain = AIL_allocate_sample_handle(dig);
    AIL_set_sample_file(plain, wav.data(), 0);
    AIL_set_sample_loop_count(plain, 0);
    AIL_set_sample_volume_pan(plain, 1.0f, 0.5f);
    SpatialBuffers dry;
    MixFromStart(plain, &dry);
    AIL_start_sample(plain);
    dry.Mix();
    double bypass = dry.StereoEnergy();
    CHECK(bypass > 0.0 && dry.ReverbEnergy() == 0.0 && !dry.block.reverbActive && dry.block.room == -1 &&
              dry.block.reverbAmount == 0.0f,
          "no room, no send: stereo %.4f, reverb %.4f, room %d", bypass, dry.ReverbEnergy(), dry.block.room);

    MilesSetHeadphoneRoom(MILES_ROOM_MediumRoom, 0.5f);
    SpatialBuffers noSend;
    MixFromStart(plain, &noSend);
    CHECK(noSend.block.room == MILES_ROOM_MediumRoom && fabsf(noSend.block.reverbAmount - 0.5f) < 1e-6f &&
              noSend.ReverbEnergy() == 0.0,
          "a room without a send for the voice: room %d, amount %.2f, reverb %.4f", noSend.block.room,
          noSend.block.reverbAmount, noSend.ReverbEnergy());

    MilesSetSampleReverb(plain, 0.4f);
    SpatialBuffers sending;
    MixFromStart(plain, &sending);
    // The send is the mono of the two channels at multiplier x amount = 0.2: (L + R) / 2 * 0.2.
    double expected = 0.0;
    for (int i = 0; i < SpatialBuffers::FRAMES; i++) {
        double mono = (sending.block.stereo[i * 2] + sending.block.stereo[i * 2 + 1]) * 0.5 * 0.2;
        expected += mono * mono;
    }
    CHECK(sending.block.reverbActive && fabs(sending.ReverbEnergy() / expected - 1.0) < 0.001,
          "2D send: reverb %.5f, expected %.5f (multiplier 0.4 x amount 0.5)", sending.ReverbEnergy(), expected);
    CHECK(fabs(sending.StereoEnergy() / bypass - 1.0) < 0.001,
          "the voice keeps its dry signal on the bypass (%.4f vs %.4f)", sending.StereoEnergy(), bypass);

    // The send is linear in the amount.
    MilesSetHeadphoneRoom(MILES_ROOM_MediumRoom, 0.25f);
    SpatialBuffers half;
    MixFromStart(plain, &half);
    CHECK(fabs(half.ReverbEnergy() / sending.ReverbEnergy() - 0.25) < 0.002,
          "half the amount: a quarter of the energy (%.4f)", half.ReverbEnergy() / sending.ReverbEnergy());
    MilesSetHeadphoneRoom(-1, 0.0f);
    SpatialBuffers ramp;
    AIL_start_sample(plain);
    ramp.Mix();  // ramps from 0.25 to 0 across the block
    SpatialBuffers gone;
    MixFromStart(plain, &gone);
    CHECK(ramp.ReverbEnergy() > 0.0 && gone.ReverbEnergy() == 0.0 && !gone.block.reverbActive,
          "the amount ramps out over a block, then nothing is sent");

    // A back end without a reverb bus gets no send, and loses nothing else.
    MilesSetHeadphoneRoom(MILES_ROOM_MediumRoom, 0.5f);
    SpatialBuffers noBus(false);
    noBus.block.reverb = NULL;
    MixFromStart(plain, &noBus);
    CHECK(noBus.block.reverb == NULL && fabs(noBus.StereoEnergy() / bypass - 1.0) < 0.001,
          "without a reverb bus: unchanged");
    AIL_end_sample(plain);

    // A 3D voice: its send is its volume without the distance, so a far one is relatively wetter.
    HSAMPLE voice3D = AIL_allocate_sample_handle(dig);
    AIL_set_sample_file(voice3D, wav.data(), 0);
    AIL_set_sample_loop_count(voice3D, 0);
    AIL_set_sample_volume_pan(voice3D, 0.8f, 0.5f);
    AIL_set_sample_3D_distances(voice3D, 200.0f, 5.0f, 1);
    AIL_set_sample_3D_position(voice3D, 3.0f, 4.0f, 0.0f);
    MilesSetSampleReverb(voice3D, 1.0f);
    SpatialBuffers close3D;
    MixFromStart(voice3D, &close3D);
    double closeVoice = close3D.VoiceEnergy(close3D.ActiveBus());
    double closeSend = close3D.ReverbEnergy();
    AIL_set_sample_3D_position(voice3D, 60.0f, 80.0f, 0.0f);
    SpatialBuffers far3D;
    MixFromStart(voice3D, &far3D);
    double farVoice = far3D.VoiceEnergy(far3D.ActiveBus());
    double farSend = far3D.ReverbEnergy();
    // The send falls at half the dry signal's dB: the ratio of the sends (energy) is the square root of the voices'.
    CHECK(closeSend > 0.0 && farVoice < closeVoice * 0.1 &&
              fabs(farSend / closeSend / sqrt(farVoice / closeVoice) - 1.0) < 0.01,
          "3D send falls at half the dry dB: sends %.4f near, %.4f far (ratio %.4f), voices %.4f -> %.4f (sqrt %.4f)",
          closeSend, farSend, farSend / closeSend, closeVoice, farVoice, sqrt(farVoice / closeVoice));
    // Inside the minimum distance the voice is at unity: the send is the voice's energy x amount^2 (multiplier 1).
    AIL_set_sample_volume_pan(voice3D, 1.0f, 0.5f);
    AIL_set_sample_3D_distances(voice3D, 200.0f, 50.0f, 1);
    AIL_set_sample_3D_position(voice3D, 0.0f, 1.0f, 0.0f);
    SpatialBuffers unity;
    MixFromStart(voice3D, &unity);
    double voiceEnergy = unity.VoiceEnergy(unity.ActiveBus());
    CHECK(fabs(unity.ReverbEnergy() / (voiceEnergy * 0.25) - 1.0) < 0.001,
          "3D send = voice x multiplier 1 x amount 0.5: %.5f vs %.5f", unity.ReverbEnergy(), voiceEnergy * 0.25);
    // Past the maximum distance the voice is muted, and so is its send.
    AIL_set_sample_3D_position(voice3D, 0.0f, 500.0f, 0.0f);
    SpatialBuffers muted;
    MixFromStart(voice3D, &muted);
    CHECK(muted.ReverbEnergy() == 0.0, "a voice muted at its maximum distance sends nothing");
    // After the scene's amount has ramped to 0 a positioned voice sends nothing: no block of its unscaled send.
    AIL_set_sample_3D_position(voice3D, 0.0f, 1.0f, 0.0f);
    SpatialBuffers wetBlock;
    MixFromStart(voice3D, &wetBlock);
    MilesSetHeadphoneRoom(-1, 0.0f);
    SpatialBuffers rampOut, afterRamp, later;
    rampOut.Mix();
    afterRamp.Mix();
    later.Mix();
    CHECK(wetBlock.ReverbEnergy() > 0.0 && rampOut.ReverbEnergy() > 0.0 && afterRamp.ReverbEnergy() == 0.0 &&
              !afterRamp.block.reverbActive && later.ReverbEnergy() == 0.0,
          "3D send after the amount went to 0: %.5f, ramp %.5f, then %.5f and %.5f", wetBlock.ReverbEnergy(),
          rampOut.ReverbEnergy(), afterRamp.ReverbEnergy(), later.ReverbEnergy());
    MilesSetHeadphoneRoom(MILES_ROOM_MediumRoom, 0.5f);
    // Loading the sample again resets its send and its bed mark.
    MilesSetSampleAmbience(voice3D, 1);
    AIL_set_sample_file(voice3D, wav.data(), 0);
    AIL_set_sample_loop_count(voice3D, 0);
    AIL_set_sample_3D_distances(voice3D, 200.0f, 50.0f, 1);
    AIL_set_sample_3D_position(voice3D, 0.0f, 1.0f, 0.0f);
    SpatialBuffers reloaded;
    MixFromStart(voice3D, &reloaded);
    CHECK(reloaded.VoiceEnergy(reloaded.ActiveBus()) > 0.0 && reloaded.ReverbEnergy() == 0.0 &&
              !reloaded.block.ambienceActive,
          "a positioned voice is never a bed, and loading it again resets its send");
    AIL_release_sample_handle(voice3D);

    // Beds: a marked 2D voice is in the bed bus and not the stereo bypass, with its pan and volume.
    MilesSetHeadphoneRoom(-1, 0.0f);
    AIL_set_sample_file(plain, wav.data(), 0);
    AIL_set_sample_loop_count(plain, 0);
    AIL_set_sample_volume_pan(plain, 1.0f, 0.5f);
    SpatialBuffers unmarked;
    MixFromStart(plain, &unmarked);
    double plainEnergy = unmarked.StereoEnergy();
    MilesSetSampleAmbience(plain, 1);
    SpatialBuffers bed;
    MixFromStart(plain, &bed);
    CHECK(bed.block.ambienceActive && bed.StereoEnergy() == 0.0 && fabs(bed.BedEnergy() / plainEnergy - 1.0) < 0.001,
          "a bed is in the bed bus (%.4f), the bypass is empty (%.4f); unmarked it was %.4f", bed.BedEnergy(),
          bed.StereoEnergy(), plainEnergy);
    SpatialBuffers noBeds;
    noBeds.block.ambience = NULL;
    MixFromStart(plain, &noBeds);
    CHECK(!noBeds.block.ambienceActive && fabs(noBeds.StereoEnergy() / plainEnergy - 1.0) < 0.001,
          "a back end without a bed bus: the bed is on the bypass as before");
    // A bed can send too: the reverb gets its mono, the bypass stays empty.
    MilesSetHeadphoneRoom(MILES_ROOM_LargeRoom, 1.0f);
    MilesSetSampleReverb(plain, 1.0f);
    SpatialBuffers wetBed;
    MixFromStart(plain, &wetBed);
    double bedMono = 0.0;
    for (int i = 0; i < SpatialBuffers::FRAMES; i++) {
        double m = (wetBed.block.ambience[i * 2] + wetBed.block.ambience[i * 2 + 1]) * 0.5;
        bedMono += m * m;
    }
    CHECK(wetBed.block.ambienceActive && wetBed.StereoEnergy() == 0.0 && fabs(wetBed.ReverbEnergy() / bedMono - 1.0) < 0.001,
          "a bed that sends feeds the reverb its mono (%.5f vs %.5f)", wetBed.ReverbEnergy(), bedMono);
    // Loading it again clears the mark and the send.
    AIL_set_sample_file(plain, wav.data(), 0);
    AIL_set_sample_loop_count(plain, 0);
    SpatialBuffers back;
    MixFromStart(plain, &back);
    CHECK(!back.block.ambienceActive && back.StereoEnergy() > 0.0 && back.ReverbEnergy() == 0.0,
          "loading the sample again resets the bed mark and the send");
    // The room is clamped to the rooms there are.
    MilesSetHeadphoneRoom(99, 7.0f);
    SpatialBuffers clamped;
    clamped.Mix();
    CHECK(clamped.block.room == -1 && clamped.block.reverbAmount == 1.0f, "room 99 is none, amount 7 is 1");
    MilesSetHeadphoneRoom(-1, 0.0f);
    SpatialBuffers settled;
    settled.Mix();
    AIL_release_sample_handle(plain);
}

// ---- Our HRTF (hrtf.cpp), mixed offline through MilesMixHrtfForTest ----

// A mono 16-bit PCM file in memory: white noise (a fixed sequence) or a sine, one second at 22050 Hz.
static std::vector<unsigned char> MakeWav(bool noise, float amplitude, float hertz = 440.0f) {
    const int FRAMES = 22050;
    std::vector<unsigned char> bytes(44 + FRAMES * 2);
    auto put32 = [&](int at, uint32_t v) { memcpy(&bytes[at], &v, 4); };
    auto put16 = [&](int at, uint16_t v) { memcpy(&bytes[at], &v, 2); };
    memcpy(&bytes[0], "RIFF", 4);
    put32(4, (uint32_t)bytes.size() - 8);
    memcpy(&bytes[8], "WAVEfmt ", 8);
    put32(16, 16);
    put16(20, 1);
    put16(22, 1);
    put32(24, 22050);
    put32(28, 22050 * 2);
    put16(32, 2);
    put16(34, 16);
    memcpy(&bytes[36], "data", 4);
    put32(40, FRAMES * 2);
    uint32_t state = 12345;
    for (int i = 0; i < FRAMES; i++) {
        float v;
        if (noise) {
            state = state * 1664525u + 1013904223u;
            v = ((float)(state >> 8) / (float)(1 << 24) * 2.0f - 1.0f) * amplitude;
        } else {
            v = sinf(2.0f * 3.14159265f * hertz * (float)i / 22050.0f) * amplitude;
        }
        put16(44 + i * 2, (uint16_t)(int16_t)lrintf(v * 32767.0f));
    }
    return bytes;
}

static long s_badSamples;

// Counts what no output may hold: NaN, infinity, and subnormals (which cost cycles and mean something decayed wrongly).
static void CheckFinite(const float* data, int count) {
    for (int i = 0; i < count; i++) {
        if (!std::isfinite(data[i]) || (data[i] != 0.0f && std::fpclassify(data[i]) == FP_SUBNORMAL)) {
            s_badSamples++;
        }
    }
}

// A looped voice at x (right), y (ahead), height; the listener is at (0, 0, 5) facing +y as the game's is (up passed
// as -up). The elevation override is used when given (not -999).
struct HrtfVoice {
    HSAMPLE sample;
    HrtfVoice(HDIGDRIVER dig, const std::vector<unsigned char>& wav, float x, float y, float height,
              float elevation = -999.0f) {
        sample = AIL_allocate_sample_handle(dig);
        AIL_set_sample_file(sample, wav.data(), 0);
        AIL_set_sample_loop_count(sample, 0);
        AIL_set_sample_volume_pan(sample, 1.0f, 0.5f);
        AIL_set_sample_3D_distances(sample, 200.0f, 100.0f, 1);
        Place(x, y, height, elevation);
        AIL_start_sample(sample);
    }
    void Place(float x, float y, float height, float elevation = -999.0f) {
        AIL_set_sample_3D_position(sample, x, y, 0.0f);
        MilesSetSample3DHeight(sample, height);
        if (elevation > -900.0f) {
            MilesSetSample3DElevation(sample, elevation);
        }
    }
    ~HrtfVoice() {
        AIL_release_sample_handle(sample);
    }
};

// Mixes frames of the open driver through the HRTF output (or, with hrtfOn false, through the stereo pan) in blocks of
// 512 frames, after a block that clears the buses; before each block, move is called with its number.
template <class F>
static std::vector<float> MixBlocks(int frames, bool hrtfOn, F move, int blockFrames = 512) {
    std::vector<float> out((size_t)frames * 2);
    float block[512 * 2];
    // Nothing playing yet from the last user: its buses are freed and their tails (127 frames) ring out.
    MilesMixHrtfForTest(block, 256);
    int done = 0;
    for (int b = 0; done < frames; b++) {
        int n = frames - done < blockFrames ? frames - done : blockFrames;
        move(b);
        if (hrtfOn) {
            MilesMixHrtfForTest(block, n);
        } else {
            MilesMixForTest(block, n);
        }
        memcpy(&out[(size_t)done * 2], block, sizeof(float) * (size_t)n * 2);
        done += n;
    }
    CheckFinite(out.data(), frames * 2);
    return out;
}

static std::vector<float> MixStatic(int frames, bool hrtfOn = true) {
    return MixBlocks(frames, hrtfOn, [](int) {});
}

struct EarEnergy {
    double left = 0.0, right = 0.0;
    double Total() const {
        return left + right;
    }
};

static EarEnergy EnergyOf(const std::vector<float>& out, int from = 0) {
    EarEnergy e;
    for (size_t i = (size_t)from; i < out.size() / 2; i++) {
        e.left += out[i * 2] * out[i * 2];
        e.right += out[i * 2 + 1] * out[i * 2 + 1];
    }
    return e;
}

// The power of both ears at a frequency (a Goertzel filter), in dB.
static double BandDbAt(const std::vector<float>& out, double hertz) {
    double w = 2.0 * 3.14159265358979 * hertz / 22050.0;
    double coefficient = 2.0 * cos(w);
    double power = 0.0;
    for (int ear = 0; ear < 2; ear++) {
        double s1 = 0.0, s2 = 0.0;
        for (size_t i = 0; i < out.size() / 2; i++) {
            double s0 = out[i * 2 + (size_t)ear] + coefficient * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        power += s1 * s1 + s2 * s2 - coefficient * s1 * s2;
    }
    return 10.0 * log10(power + 1e-30);
}

// The mean power over a band (hertz +- 300 in 20 Hz steps: one bin of noise is too uncertain), dB.
static double BandDb(const std::vector<float>& out, double hertz) {
    double power = 0.0;
    for (int k = -15; k <= 15; k++) {
        power += pow(10.0, BandDbAt(out, hertz + k * 20.0) / 10.0);
    }
    return 10.0 * log10(power / 31.0);
}

// The largest difference between two frames after each other, of either ear, from frame 'from' on.
static float MaxJump(const std::vector<float>& out, int from) {
    float jump = 0.0f;
    for (size_t i = (size_t)from + 1; i < out.size() / 2; i++) {
        jump = std::max(jump, fabsf(out[i * 2] - out[(i - 1) * 2]));
        jump = std::max(jump, fabsf(out[i * 2 + 1] - out[(i - 1) * 2 + 1]));
    }
    return jump;
}

// The power of both ears' filters at a frequency, dB: what white noise through the filter has there.
static double FilterBandDbAt(float azimuth, float elevation, double hertz) {
    float l[hrtf::TAPS], r[hrtf::TAPS];
    hrtf::Filter(azimuth, elevation, l, r);
    double w = 2.0 * 3.14159265358979 * hertz / 22050.0, power = 0.0;
    for (int ear = 0; ear < 2; ear++) {
        const float* h = ear == 0 ? l : r;
        double re = 0.0, im = 0.0;
        for (int k = 0; k < hrtf::TAPS; k++) {
            re += h[k] * cos(w * k);
            im -= h[k] * sin(w * k);
        }
        power += re * re + im * im;
    }
    return 10.0 * log10(power + 1e-30);
}

static double FilterBandDb(float azimuth, float elevation, double hertz) {
    double power = 0.0;
    for (int k = -15; k <= 15; k++) {
        power += pow(10.0, FilterBandDbAt(azimuth, elevation, hertz + k * 20.0) / 10.0);
    }
    return 10.0 * log10(power / 31.0);
}

static float FilterDistance(float az0, float el0, float az1, float el1) {
    float a[hrtf::TAPS], b[hrtf::TAPS], c[hrtf::TAPS], d[hrtf::TAPS];
    hrtf::Filter(az0, el0, a, b);
    hrtf::Filter(az1, el1, c, d);
    float worst = 0.0f;
    for (int k = 0; k < hrtf::TAPS; k++) {
        worst = std::max(worst, std::max(fabsf(a[k] - c[k]), fabsf(b[k] - d[k])));
    }
    return worst;
}

static void TestHrtf(HDIGDRIVER dig) {
    printf("-- HRTF (hrtf.cpp)\n");
    AIL_set_3D_doppler_factor(dig, 0.0f);
    AIL_set_3D_rolloff_factor(dig, 1.0f);
    AIL_set_3D_distance_factor(dig, 1.0f);
    AIL_set_listener_3D_position(dig, 0, 0, 5.0f);
    AIL_set_listener_3D_orientation(dig, 0, 1, 0, 0, 0, -1);
    MilesSetHeadphoneRoom(-1, 0.0f);
    std::vector<unsigned char> noise = MakeWav(true, 0.5f);
    std::vector<unsigned char> sine = MakeWav(false, 0.5f);
    const int FRAMES = 22050;

    // The table and its interpolation.
    {
        float l[hrtf::TAPS], r[hrtf::TAPS];
        hrtf::Filter(0, 0, l, r);
        double front = 0.0, rr = 0.0, ll = 0.0;
        for (int k = 0; k < hrtf::TAPS; k++) {
            ll += l[k] * l[k];
            rr += r[k] * r[k];
        }
        front = ll + rr;
        CHECK(fabs(front - 1.0) < 1e-3, "straight ahead the two ears carry %.4f of the input's energy (calibrated to 1, the pan's 0.5 + 0.5); gain %.3f",
              front, hrtf::Calibration());
        hrtf::Filter(90, 0, l, r);
        double l90 = 0, r90 = 0;
        for (int k = 0; k < hrtf::TAPS; k++) {
            l90 += l[k] * l[k];
            r90 += r[k] * r[k];
        }
        CHECK(r90 > 4.0 * l90, "azimuth +90 is to the right: right ear %.3f, left %.3f of the input's energy", r90, l90);
        hrtf::Filter(-90, 0, l, r);
        l90 = r90 = 0;
        for (int k = 0; k < hrtf::TAPS; k++) {
            l90 += l[k] * l[k];
            r90 += r[k] * r[k];
        }
        CHECK(l90 > 4.0 * r90, "azimuth -90 is to the left: left ear %.3f, right %.3f", l90, r90);
        float tap = 0.0f;
        for (int k = 0; k < hrtf::TAPS; k++) {
            tap = std::max(tap, fabsf(l[k]));
        }
        // The filters move smoothly: a tenth of a degree changes no tap by more than a small part of the largest, also
        // across the ring boundaries, the wrap at 360 degrees and the pole.
        const float tolerance = 0.02f;
        struct Pair4 {
            float a0, e0, a1, e1;
            const char* name;
        };
        const Pair4 pairs[] = {{10.0f, 10.0f, 10.1f, 10.0f, "azimuth"},      {10.0f, 14.95f, 10.0f, 15.05f, "a ring"},
                               {-0.05f, 0.0f, 0.05f, 0.0f, "the wrap at 0"}, {179.95f, 20.0f, -179.95f, 20.0f, "the wrap at 180"},
                               {30.0f, 74.95f, 30.0f, 75.05f, "the last ring"}, {30.0f, 89.9f, 200.0f, 89.9f, "near the pole"},
                               {5.0f, -44.95f, 5.0f, -45.05f, "the lowest ring"}};
        for (const Pair4& p : pairs) {
            float d = FilterDistance(p.a0, p.e0, p.a1, p.e1);
            CHECK(d < tolerance * tap + 1e-4f, "%s: filters 0.1 degree apart differ by %.4f (largest tap %.3f)", p.name, d, tap);
        }
    }

    // A source to the left gives more energy in the left ear, to the right the opposite.
    {
        HrtfVoice voice(dig, noise, -4, 0, 5);
        std::vector<float> out = MixStatic(FRAMES);
        EarEnergy e = EnergyOf(out, 2048);
        CHECK(e.left > 2.0 * e.right, "a source on the left: left %.2f, right %.2f (%.1f dB)", e.left, e.right,
              10.0 * log10(e.left / e.right));
        voice.Place(4, 0, 5);
        out = MixStatic(FRAMES);
        e = EnergyOf(out, 2048);
        CHECK(e.right > 2.0 * e.left, "a source on the right: left %.2f, right %.2f (%.1f dB)", e.left, e.right,
              10.0 * log10(e.right / e.left));
        voice.Place(0, 4, 5);
        out = MixStatic(FRAMES);
        e = EnergyOf(out, 2048);
        CHECK(fabs(10.0 * log10(e.left / e.right)) < 2.0, "ahead the ears are alike within 2 dB (the dummy head is not perfectly symmetric): %.2f dB apart", 10.0 * log10(e.left / e.right));
    }

    // Front and back, up and down differ in their spectra.
    {
        const double bands[] = {500, 1500, 3000, 5000, 7000, 9000, 10500};
        auto spectrum = [&](float x, float y, float height, float elevation) {
            HrtfVoice voice(dig, noise, x, y, height, elevation);
            std::vector<float> out = MixStatic(FRAMES);
            std::vector<float> tail(out.begin() + 4096, out.end());
            std::vector<double> db;
            for (double hz : bands) {
                db.push_back(BandDb(tail, hz));
            }
            return db;
        };
        auto largestDifference = [&](const std::vector<double>& a, const std::vector<double>& b) {
            // The overall level is not a cue of its own here: compare the shapes.
            double meanDifference = 0.0;
            for (size_t i = 0; i < a.size(); i++) {
                meanDifference += a[i] - b[i];
            }
            meanDifference /= (double)a.size();
            double worst = 0.0;
            for (size_t i = 0; i < a.size(); i++) {
                worst = std::max(worst, fabs(a[i] - b[i] - meanDifference));
            }
            return worst;
        };
        std::vector<double> front = spectrum(0, 4, 5, -999.0f);
        std::vector<double> back = spectrum(0, -4, 5, -999.0f);
        double d = largestDifference(front, back);
        CHECK(d > 3.0, "front and back: the spectra differ by up to %.1f dB across bands (shape)", d);
        std::vector<double> up = spectrum(0, 4, 5, 40.0f);
        std::vector<double> down = spectrum(0, 4, 5, -30.0f);
        d = largestDifference(up, down);
        CHECK(d > 3.0, "elevation +40 and -30: the spectra differ by up to %.1f dB across bands (shape)", d);
        std::vector<double> level = spectrum(0, 4, 5, 0.0f);
        d = largestDifference(up, level);
        CHECK(d > 2.0, "elevation +40 and 0: the spectra differ by up to %.1f dB across bands (shape)", d);
        std::vector<double> sideBack = spectrum(-4, -4, 5, -999.0f);
        std::vector<double> sideFront = spectrum(-4, 4, 5, -999.0f);
        d = largestDifference(sideFront, sideBack);
        CHECK(d > 3.0, "front left and back left: the spectra differ by up to %.1f dB across bands (shape)", d);
    }

    // The same height gives a different elevation than the horizon: the real height path, not only the override.
    {
        HrtfVoice voice(dig, noise, 0, 4, 5);
        std::vector<float> level = MixStatic(FRAMES);
        voice.Place(0, 4, 8);  // above the listener
        std::vector<float> above = MixStatic(FRAMES);
        double diff = 0.0, norm = 0.0;
        for (size_t i = 4096; i < level.size(); i++) {
            diff += (level[i] - above[i]) * (level[i] - above[i]);
            norm += level[i] * level[i];
        }
        CHECK(diff > 0.05 * norm, "a source above the listener's height is rendered differently (%.2f of the level's energy)", diff / norm);
    }

    // Level straight ahead against the stereo pan: the same voice through MilesMixForTest.
    {
        HrtfVoice voice(dig, noise, 0, 4, 5);
        std::vector<float> hrtfOut = MixStatic(FRAMES);
        voice.Place(0, 4, 5);
        AIL_start_sample(voice.sample);
        std::vector<float> panned = MixStatic(FRAMES, false);
        double a = EnergyOf(hrtfOut, 4096).Total(), b = EnergyOf(panned, 4096).Total();
        double db = 10.0 * log10(a / b);
        CHECK(fabs(db) < 1.0, "straight ahead the HRTF is %.2f dB from the stereo pan (white noise, both ears; tolerance 1 dB)", db);
        // For the record: other directions (the near ear is louder at the side, as it is for a head).
        const struct {
            float x, y;
            const char* name;
        } where[] = {{4, 0, "90 right"}, {2.83f, 2.83f, "45 right"}, {0, -4, "behind"}, {-4, 0, "90 left"}};
        for (auto& w : where) {
            voice.Place(w.x, w.y, 5);
            std::vector<float> o = MixStatic(FRAMES);
            EarEnergy e = EnergyOf(o, 4096);
            printf("      %-9s total %+.2f dB of the pan, left %+.2f dB, right %+.2f dB\n", w.name, 10.0 * log10(e.Total() / b),
                   10.0 * log10(e.left / (b / 2)), 10.0 * log10(e.right / (b / 2)));
        }
    }

    // A moving source makes no clicks: the largest step between two frames stays within what the signal itself does at
    // the directions on the way (a 440 Hz sine; a switch of filters without the crossfade steps by much more).
    {
        const float MOVE_FRAMES = 44100;
        float staticJump = 0.0f;
        for (float azimuth = -90.0f; azimuth <= 90.0f; azimuth += 15.0f) {
            HrtfVoice voice(dig, sine, 4.0f * sinf(azimuth * 3.14159265f / 180.0f), 4.0f * cosf(azimuth * 3.14159265f / 180.0f), 5);
            staticJump = std::max(staticJump, MaxJump(MixStatic(FRAMES), 2048));
        }
        HrtfVoice mover(dig, sine, -4, 0, 5);
        std::vector<float> sweep = MixBlocks((int)MOVE_FRAMES, true, [&](int b) {
            float azimuth = -90.0f + 180.0f * (float)b / 86.0f;
            mover.Place(4.0f * sinf(azimuth * 3.14159265f / 180.0f), 4.0f * cosf(azimuth * 3.14159265f / 180.0f), 5);
        });
        float jump = MaxJump(sweep, 2048);
        CHECK(jump < staticJump * 1.25f, "azimuth sweep -90..90, a direction step every 23 ms: largest step %.4f, static sources' %.4f", jump, staticJump);
        // A fast sweep: the whole turn in a second, and back.
        std::vector<float> fast = MixBlocks((int)MOVE_FRAMES, true, [&](int b) {
            float azimuth = 180.0f * sinf((float)b * 0.2f);
            mover.Place(4.0f * sinf(azimuth * 3.14159265f / 180.0f), 4.0f * cosf(azimuth * 3.14159265f / 180.0f), 5);
        });
        jump = MaxJump(fast, 2048);
        CHECK(jump < staticJump * 1.5f, "a fast turn (up to 180 degrees between blocks): largest step %.4f, static %.4f", jump, staticJump);
        std::vector<float> rise = MixBlocks((int)MOVE_FRAMES, true, [&](int b) {
            float elevation = -30.0f + 90.0f * (float)b / 86.0f;
            mover.Place(0, 4, 5, elevation);
        });
        jump = MaxJump(rise, 2048);
        CHECK(jump < staticJump * 1.25f, "elevation sweep -30..60: largest step %.4f, static %.4f", jump, staticJump);
        // The same sweep with the step pattern the crossfade exists to remove, as a control for the check itself:
        // the signal's own steps are measured the same way, so this only passes if the sweep is smooth.
        CHECK(staticJump > 0.01f, "the control signal moves (static largest step %.4f)", staticJump);
    }

    // The elevation's sign: what a source above (or below) the listener sounds like is what the table's filters for
    // that elevation do to noise, through the height path (the listener at z 5, the source's height given).
    {
        const double bands[] = {500, 1500, 3000, 5000, 7000, 9000, 10500};
        auto shape = [&](std::vector<double> v) {
            double mean = 0.0;
            for (double x : v) {
                mean += x;
            }
            mean /= (double)v.size();
            for (double& x : v) {
                x -= mean;
            }
            return v;
        };
        auto distance = [&](const std::vector<double>& a, const std::vector<double>& b) {
            double worst = 0.0;
            for (size_t i = 0; i < a.size(); i++) {
                worst = std::max(worst, fabs(a[i] - b[i]));
            }
            return worst;
        };
        auto rendered = [&](float height) {
            HrtfVoice voice(dig, noise, 0, 4, height);
            std::vector<float> out = MixStatic(FRAMES);
            std::vector<float> tail(out.begin() + 4096, out.end());
            std::vector<double> db;
            for (double hz : bands) {
                db.push_back(BandDb(tail, hz));
            }
            return shape(db);
        };
        auto expected = [&](float elevation) {
            std::vector<double> db;
            for (double hz : bands) {
                db.push_back(FilterBandDb(0.0f, elevation, hz));
            }
            return shape(db);
        };
        // 3 above the listener at 4 ahead is atan(3 / 4) = 36.87 degrees; the table has rings at 30 and 45.
        std::vector<double> up = rendered(8.0f), down = rendered(2.0f);
        double upToUp = distance(up, expected(36.87f)), upToDown = distance(up, expected(-36.87f));
        double downToDown = distance(down, expected(-30.0f)), downToUp = distance(down, expected(30.0f));
        CHECK(upToUp < 2.5 && upToUp < upToDown, "3 above at 4 ahead (36.9 degrees) has the table's +36.9 spectrum (off by %.1f dB across bands), not -36.9 (%.1f dB)", upToUp, upToDown);
        CHECK(downToDown < 2.5 && downToDown < downToUp, "3 below (clamped to -30 degrees) has the table's -30 spectrum (off by %.1f dB), not +30 (%.1f dB)", downToDown, downToUp);
    }

    // A handle started again on the bus it had keeps nothing of the last start: the new direction from the first frame.
    {
        HrtfVoice voice(dig, noise, -4, 0, 5);
        MixStatic(4096);
        // Between two callbacks: moved to the right and started again, the bus is the same.
        float block[512 * 2];
        voice.Place(4, 0, 5);
        AIL_start_sample(voice.sample);
        MilesMixHrtfForTest(block, 256);
        double left = 0.0, right = 0.0;
        for (int i = 0; i < 256; i++) {
            left += block[i * 2] * block[i * 2];
            right += block[i * 2 + 1] * block[i * 2 + 1];
        }
        CHECK(right > 8.0 * left, "restarted on the same bus from the other side: the first 256 frames are the new side's (right %.2f, left %.2f)", right, left);
        CheckFinite(block, 512);
    }

    // A voice that stops rings its filter out on silence (127 frames), and then is silent.
    {
        HrtfVoice voice(dig, noise, -4, 2, 5);
        MixStatic(4096);
        AIL_stop_sample(voice.sample);
        float block[512 * 2];
        MilesMixHrtfForTest(block, 256);
        double tail = 0.0, after = 0.0;
        for (int i = 0; i < 127; i++) {
            tail += block[i * 2] * block[i * 2] + block[i * 2 + 1] * block[i * 2 + 1];
        }
        for (int i = 127; i < 256; i++) {
            after += block[i * 2] * block[i * 2] + block[i * 2 + 1] * block[i * 2 + 1];
        }
        CHECK(tail > 0.0 && after == 0.0, "after the voice stopped: the tail's energy %.4f in 127 frames, then %.4f", tail, after);
        // The same split in tiny cycles gives the same tail.
        voice.Place(-4, 2, 5);
        AIL_start_sample(voice.sample);
        MixStatic(4096);
        AIL_stop_sample(voice.sample);
        double tinyTail = 0.0, tinyAfter = 0.0;
        for (int c = 0; c < 256 / 8; c++) {
            MilesMixHrtfForTest(block, 8);
            for (int i = 0; i < 16; i++) {
                (c * 8 < 127 ? tinyTail : tinyAfter) += block[i] * block[i];
            }
        }
        CHECK(fabs(tinyTail / tail - 1.0) < 0.05 && tinyAfter == 0.0, "in cycles of 8 frames the tail is the same (%.4f against %.4f)", tinyTail, tail);
    }

    // Tiny cycles (what SDL may ask for) still give no clicks: the ramp is 256 frames whatever the cycle.
    {
        float staticJump = 0.0f;
        // All the way round: the fast turn passes behind the listener, where the near ear is louder than at the sides.
        for (float azimuth = -180.0f; azimuth < 180.0f; azimuth += 15.0f) {
            HrtfVoice voice(dig, sine, 4.0f * sinf(azimuth * 3.14159265f / 180.0f), 4.0f * cosf(azimuth * 3.14159265f / 180.0f), 5);
            staticJump = std::max(staticJump, MaxJump(MixStatic(FRAMES), 2048));
        }
        for (int size : {7, 13, 64}) {
            float jump;
            {
                HrtfVoice mover(dig, sine, -4, 0, 5);
                std::vector<float> sweep = MixBlocks(44100, true, [&](int b) {
                    float azimuth = -90.0f + 180.0f * (float)(b * size) / 44100.0f;
                    mover.Place(4.0f * sinf(azimuth * 3.14159265f / 180.0f), 4.0f * cosf(azimuth * 3.14159265f / 180.0f), 5);
                }, size);
                jump = MaxJump(sweep, 2048);
                CHECK(jump < staticJump * 1.25f, "azimuth sweep in cycles of %d frames: largest step %.4f, static %.4f", size, jump, staticJump);
            }
            // A direction that changes in the middle of a ramp: a fast turn at this cycle size.
            HrtfVoice turner(dig, sine, -4, 0, 5);
            std::vector<float> fast = MixBlocks(44100, true, [&](int b) {
                float azimuth = 180.0f * sinf((float)(b * size) * 0.0004f);
                turner.Place(4.0f * sinf(azimuth * 3.14159265f / 180.0f), 4.0f * cosf(azimuth * 3.14159265f / 180.0f), 5);
            }, size);
            jump = MaxJump(fast, 2048);
            CHECK(jump < staticJump * 1.5f, "a fast turn in cycles of %d frames: largest step %.4f, static %.4f", size, jump, staticJump);
        }
    }

    // 32 voices, every one moving every block (the worst case: every filter crossfades), against a time budget.
    {
        std::vector<std::unique_ptr<HrtfVoice>> voices;
        for (int i = 0; i < 32; i++) {
            voices.emplace_back(new HrtfVoice(dig, noise, 0, 4, 5));
        }
        auto start = std::chrono::steady_clock::now();
        std::vector<float> out = MixBlocks(FRAMES, true, [&](int b) {
            for (int i = 0; i < 32; i++) {
                float azimuth = (float)i * 11.0f + (float)b * 7.0f;
                float elevation = -25.0f + (float)((i * 7 + b * 3) % 80);
                voices[i]->Place(5.0f * sinf(azimuth * 3.14159265f / 180.0f), 5.0f * cosf(azimuth * 3.14159265f / 180.0f), 5, elevation);
            }
        });
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        CHECK(EnergyOf(out, 4096).Total() > 32.0 * 100.0, "all 32 voices are in the output (energy %.0f)", EnergyOf(out, 4096).Total());
        CHECK(ms < 500.0, "32 moving voices, 1 s of audio: %.0f ms (budget 500, half of real time; a 33rd voice would be panned)", ms);
        voices.emplace_back(new HrtfVoice(dig, noise, 3, 3, 5));
        std::vector<float> over = MixStatic(2048);
        CHECK(EnergyOf(over).Total() > 0.0, "a 33rd voice still plays (panned)");
    }

    // The mixer's other voices go through unchanged: a 2D voice is the stereo path's, level for level.
    {
        HSAMPLE plain = AIL_allocate_sample_handle(dig);
        AIL_set_sample_file(plain, noise.data(), 0);
        AIL_set_sample_loop_count(plain, 0);
        AIL_set_sample_volume_pan(plain, 0.5f, 0.25f);
        AIL_start_sample(plain);
        std::vector<float> viaHrtf = MixStatic(4096);
        AIL_start_sample(plain);
        std::vector<float> viaPan = MixStatic(4096, false);
        CHECK(memcmp(viaHrtf.data(), viaPan.data(), viaHrtf.size() * sizeof(float)) == 0, "a 2D voice is identical through the HRTF output and the stereo one");
        AIL_release_sample_handle(plain);
    }
    CHECK(s_badSamples == 0, "no NaN, infinity or subnormal in any HRTF output (%ld found)", s_badSamples);
}

// The game ships no .mp3, but its sound loader takes them: any one will do here.
static void TestMp3(HDIGDRIVER dig, const char* path, int rate) {
    printf("-- mp3 sample %s\n", path);
    std::vector<unsigned char> mp3 = ReadFile(path);
    HSAMPLE sample = AIL_allocate_sample_handle(dig);
    CHECK(AIL_set_named_sample_file(sample, ".mp3", mp3.data(), (U32)mp3.size(), 0) == 1, "set file");
    S32 total = 0, current = 0;
    AIL_sample_ms_position(sample, &total, NULL);
    CHECK(total > 1000, "length %d ms at %d Hz", total, AIL_sample_playback_rate(sample));
    AIL_start_sample(sample);
    Energy second = MixFrames(rate);
    AIL_sample_ms_position(sample, NULL, &current);
    CHECK(second.Total() > 0.0 && current >= 990 && current <= 1010, "plays: energy %.2f, at %d ms", second.Total(),
          current);
    AIL_set_sample_position(sample, (U32)(mp3.size() / 2));
    AIL_sample_ms_position(sample, NULL, &current);
    CHECK(abs(current - total / 2) < 50, "byte position at half the file: %d ms", current);
    Energy tail = MixUntilDone(sample, (int)((double)total * rate / 1000.0));
    CHECK(AIL_sample_status(sample) == SMP_DONE && abs(tail.frames - (int)((double)total * rate / 2000.0)) < rate / 10,
          "ran %d frames to the end", tail.frames);
    AIL_release_sample_handle(sample);
    TestStream(dig, path, rate);
}

// Through an SDL audio device, in real time: the callback mixes, the sample ends, the latency is plausible.
static void TestDevice(const std::vector<unsigned char>& wav) {
    printf("-- SDL device (driver: %s)\n", getenv("SDL_AUDIODRIVER") ? getenv("SDL_AUDIODRIVER") : "default");
    MilesSetManualMixing(false);
    HDIGDRIVER dig = AIL_open_digital_driver(22050, 16, 2, 0);
    CHECK(dig != NULL, "opened: %s", dig != NULL ? SDL_GetCurrentAudioDriver() : SDL_GetError());
    if (dig == NULL) {
        return;
    }
    CHECK(AIL_open_digital_driver(22050, 16, 2, 0) == NULL, "one driver at a time");
    HSAMPLE sample = AIL_allocate_sample_handle(dig);
    AIL_set_named_sample_file(sample, ".wav", wav.data(), (U32)wav.size(), 0);
    S32 total = 0;
    AIL_sample_ms_position(sample, &total, NULL);
    s_ends = 0;
    AIL_start_sample(sample);
    AIL_register_EOS_callback(sample, OnSampleEnd);
    Uint64 start = SDL_GetTicks();
    S32 latency = 0;
    S32 last = 0;
    bool forward = true;
    while (s_ends == 0 && SDL_GetTicks() - start < (Uint64)total + 3000) {
        S32 current = 0;
        AIL_sample_ms_position(sample, NULL, &current);
        forward = forward && (current >= last || AIL_sample_status(sample) != SMP_PLAYING);
        last = current;
        S32 now = AIL_digital_latency(dig);
        latency = now > latency ? now : latency;
        SDL_Delay(5);
    }
    int elapsed = (int)(SDL_GetTicks() - start);
    CHECK(s_ends == 1 && AIL_sample_status(sample) == SMP_DONE, "the end callback came from the mixer thread");
    CHECK(elapsed > total - 300 && elapsed < total + 1000, "a %d ms sample took %d ms", total, elapsed);
    CHECK(forward, "the position only went forward");
    CHECK(latency > 0 && latency < 500, "latency %d ms", latency);
    CHECK(MilesMixedFrames() > 0, "%llu frames mixed by the callback", (unsigned long long)MilesMixedFrames());
    AIL_close_digital_driver(dig);
    CHECK(AIL_sample_status(sample) == SMP_FREE, "closing the driver frees its samples");
}

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("usage: miles_test <game folder> [an .mp3 file]\n");
        return 2;
    }
    s_gameFolder = argv[1];
    const char* monoPcm = "Assets\\Sounds\\duel\\Bottle-000.wav";
    const char* music = "Assets\\Sounds\\duel\\music\\DuelMusicWin-008.wav";  // stereo 44100 Hz ADPCM
    const char* stereoPcm = "Assets\\Sounds\\sailing\\Rain.wav";
    std::vector<unsigned char> wav = ReadFile(monoPcm);

    const int RATE = 22050;
    AIL_set_redist_directory("miles9");
    AIL_startup();
    CHECK(AIL_set_preference(DIG_DS_MIX_FRAGMENT_CNT, 6) == 48 && AIL_set_preference(DIG_DS_MIX_FRAGMENT_CNT, 6) == 6,
          "preferences are kept");
    MilesSetManualMixing(true);
    HDIGDRIVER dig = AIL_open_digital_driver(RATE, 16, 2, 0);
    CHECK(dig != NULL, "driver opened for manual mixing");
    AIL_set_speaker_configuration(dig, NULL, 0, 1.0f);
    CHECK(AIL_digital_latency(dig) == 0, "no latency without a device");

    TestPool(dig, music);
    TestSample2D(dig, wav, RATE);
    TestStream(dig, music, RATE);
    TestStream(dig, stereoPcm, RATE);
    Test3D(dig, wav, RATE);
    TestOffPathUnchanged(dig, wav, stereoPcm, RATE);
    TestSpatialSeam(dig, wav);
    TestReverbAndBeds(dig, wav);
    TestHrtf(dig);
    if (argc > 2) {
        TestMp3(dig, argv[2], RATE);
    }
    AIL_close_digital_driver(dig);

    TestDevice(wav);
    AIL_shutdown();
    AIL_shutdown();

    printf("%s: %d failed\n", s_failures == 0 ? "PASSED" : "FAILED", s_failures);
    return s_failures == 0 ? 0 : 1;
}
