// Offline check of the real mixer configuration of the Apple back end (macos/miles_spatial.cpp, BuildUnits) with no audio
// device: the mixer is rendered by hand (AudioUnitRender, which runs the back end's notify and cycle). It checks that the
// voice buses have no wet part, that the reverb send bus gives a tail, that the bed bus carries audio, that a scene's
// room is switched behind the fade, and prints the loudness of a voice bus with the blend at 0 and at 30.
//   clang++ -std=c++17 -Wall -Wextra -Ilinux/miles/src macos/tests/audio/miles_spatial_offline.cpp \
//       -framework AudioToolbox -framework CoreAudio -framework CoreFoundation -o /tmp/miles_spatial_offline
// The development switches PIRATES_HP_NO_REVERB, _NO_BEDS and _NO_PERSONAL apply as in the game. Exit 0 when it passes.
#define PIRATES_SPATIAL_TEST 1
#include "../../miles_spatial.cpp"
#include <cstdio>
#include <unistd.h>
using namespace milesspatial;
static unsigned rng = 1;
static float white() { rng = rng * 1664525u + 1013904223u; return ((rng >> 8) / 8388608.0f) - 1.0f; }

struct Scene {
    long burstFrames = 2205;
    float gain = 0.3f;
    // what the render callback puts where
    int voiceBus = -1; float az = 0, el = 0;
    bool reverb = false;      // burst into the reverb send
    bool bed = false, bedLeftOnly = false;
    bool bypass = false, bypassLeftOnly = false;
    int room = -1; float amount = 0;
    long pos = 0;
} g;

static void Render(void*, Block* b) {
    for (int i = 0; i < b->frames; i++) {
        long p = g.pos + i;
        float v = p < g.burstFrames ? g.gain * white() : 0.f;
        if (g.voiceBus >= 0) b->voice[g.voiceBus][i] = v;
        if (g.reverb && b->reverb) b->reverb[i] = v;
        if (g.bed && b->ambience) { b->ambience[i*2] = v; b->ambience[i*2+1] = g.bedLeftOnly ? 0.f : v; }
        if (g.bypass) { b->stereo[i*2] = v; b->stereo[i*2+1] = g.bypassLeftOnly ? 0.f : v; }
    }
    g.pos += b->frames;
    if (g.voiceBus >= 0) { b->active[g.voiceBus] = true; b->azimuth[g.voiceBus] = g.az; b->elevation[g.voiceBus] = g.el; }
    b->reverbActive = g.reverb && b->reverb; b->ambienceActive = g.bed && b->ambience;
    b->room = g.room; b->reverbAmount = g.amount;
}

struct Result { double inE, earlyL, earlyR, tailL, tailR; int room; };
static int sleepUs = 0;
static Result Run(const Scene& s, int blocks = 86, float blend = -1, int voiceBlendBus = 0) {
    g = s; g.pos = 0; rng = 1;
    Backend* b = OpenOfflineForTest(22050, Render, NULL);
    if (!b) { printf("open failed\n"); exit(1); }
    static bool said = false;
    if (!said) {
        said = true;
        printf("personalized HRTF after init: %s; reverb %s\n", PersonalizedText(b->personalized), b->reverbWorks ? "on" : "off");
    }
    if (blend >= 0) SetMixerBlendForTest(b, voiceBlendBus, blend);
    Result r = {};
    const int N = 512; Float64 t = 0;
    static float L[N], R[N];
    for (int blk = 0; blk < blocks; blk++) {
        if (!RenderOfflineForTest(b, t, N, L, R)) { printf("render failed\n"); exit(1); }
        for (int i = 0; i < N; i++) {
            long p = (long)t + i;
            double l = L[i]*L[i], rr = R[i]*R[i];
            if (p < s.burstFrames + 1100) { r.earlyL += l; r.earlyR += rr; } else { r.tailL += l; r.tailR += rr; }
        }
        t += N;
        usleep(sleepUs);
    }
    r.inE = 0; rng = 1; for (long p = 0; p < s.burstFrames; p++) { float v = s.gain*white(); r.inE += v*v; }
    r.room = CurrentRoomForTest(b);
    DisposeOfflineForTest(b);
    return r;
}
static double dB(double x) { return 10*log10(x); }
static int failures = 0;
#define EXPECT(c, ...) do { bool ok_ = (c); printf("%s  ", ok_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) failures++; } while (0)
int main() {
    printf("== A. loudness of a voice bus (white noise, per ear and total vs input energy), blend 0 vs 30\n");
    struct P { float az, el; } ps[] = {{0,0},{90,0},{-90,0},{180,0},{0,-30},{0,45}};
    for (P p : ps) {
        Scene s; s.voiceBus = 0; s.az = p.az; s.el = p.el;
        Result a = Run(s, 40, 0.f), c = Run(s, 40, 30.f);
        // each ear's energy against the input energy; per-ear dB and the 2-ear sum (power)
        printf("az %4.0f el %3.0f: blend0 L %6.2f R %6.2f  both %6.2f dB | blend30 both %6.2f dB | diff %5.2f dB | tail(blend0) %.5f\n",
               p.az, p.el, dB((a.earlyL)/a.inE), dB(a.earlyR/a.inE), dB((a.earlyL+a.earlyR)/a.inE), dB((c.earlyL+c.earlyR)/c.inE),
               dB((a.earlyL+a.earlyR)/(c.earlyL+c.earlyR)), a.tailL + a.tailR);
    }
    printf("== B. reverb send bus: burst into the send (room MediumRoom)\n");
    {
        Scene s; s.reverb = true; s.room = 1; s.amount = 1;
        Result r = Run(s);
        printf("send: early %.3f tail %.3f (input %.3f) tail/input %.1f dB, room %d\n", r.earlyL + r.earlyR, r.tailL + r.tailR, r.inE, dB((r.tailL+r.tailR)/r.inE), r.room);
        Scene d; d.voiceBus = 0; d.room = 1; d.amount = 1;
        Result v = Run(d);
        printf("voice bus (no send): tail %.6f\n", v.tailL + v.tailR);
        EXPECT(r.tailL + r.tailR > 0.01 * r.inE, "the send bus gives a tail (%.1f dB of the input)", dB((r.tailL+r.tailR)/r.inE));
        EXPECT(v.tailL + v.tailR < 1e-6, "a voice bus has no wet tail (%.8f)", v.tailL + v.tailR);
        Scene none; none.room = 1; none.amount = 1;  // nothing playing
        Result n = Run(none);
        printf("nothing playing: energy %.8f\n", n.earlyL+n.earlyR+n.tailL+n.tailR);
    }
    printf("== C. beds: ambience bus vs stereo bypass, stereo noise (and left only)\n");
    {
        Scene bed; bed.bed = true; Scene byp; byp.bypass = true;
        Result a = Run(bed), c = Run(byp);
        printf("bed  L %.3f R %.3f | bypass L %.3f R %.3f | input per channel %.3f | bed/bypass %.2f dB\n", a.earlyL+a.tailL, a.earlyR+a.tailR, c.earlyL+c.tailL, c.earlyR+c.tailR, a.inE, dB((a.earlyL+a.earlyR+a.tailL+a.tailR)/(c.earlyL+c.earlyR+c.tailL+c.tailR)));
        bed.bedLeftOnly = true; byp.bypassLeftOnly = true;
        Result a2 = Run(bed), c2 = Run(byp);
        EXPECT(a.earlyL + a.tailL > 0.5 * a.inE && c.earlyL + c.tailL > 0.5 * c.inE, "the bed bus carries the audio");
        printf("left-only: bed L %.3f R %.3f | bypass L %.3f R %.3f\n", a2.earlyL+a2.tailL, a2.earlyR+a2.tailR, c2.earlyL+c2.tailL, c2.earlyR+c2.tailR);
    }
    printf("== D. room switch: the scene wants room 4 (LargeHall) with the mixer in room 1; send burst repeated\n");
    {
        sleepUs = 3000;
        Scene s; s.reverb = true; s.room = 4; s.amount = 1; s.burstFrames = 400000; s.gain = 0.1f;
        Result r = Run(s, 120);
        printf("after 120 blocks the mixer's room is %d (wanted 4)\n", r.room);
        EXPECT(r.room == 4, "the room was switched to the scene's");
        Scene t = s; t.room = 1; Result r1 = Run(t, 120);
        printf("scene wanting room 1 (the mixer's): room %d, energy %.3f vs %.3f with the switch\n", r1.room, r1.earlyL+r1.earlyR, r.earlyL+r.earlyR);
        Scene u = s; u.room = -1; Result r2 = Run(u, 120);
        printf("scene with no room (-1): room stays %d\n", r2.room);
        EXPECT(r1.room == 1 && r2.room == 1, "no switch for the mixer's own room or for no room");
    }
    printf("%s: %d failed\n", failures == 0 ? "PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
