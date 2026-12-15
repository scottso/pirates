// See hrtf.h. The impulse responses are the SADIE II database's subject D1 (hrtf_sadie2_d1_22k.h).
#include "hrtf.h"

#include <math.h>
#include <string.h>

#include "sadie2_d1/hrtf_sadie2_d1_22k.h"

namespace hrtf {

namespace {

using namespace hrtfdata;

static_assert(kHrtfTaps == TAPS, "the table and the renderer disagree on the length");

const int HISTORY = TAPS - 1;
// The most frames convolved at a time; a longer block is done in pieces.
const int CHUNK = 1024;
// Outputs computed together, in registers.
const int TILE = 16;
// A voice's direction must move this far (degrees, in azimuth or elevation) before its filter is changed: well under
// what the 4.5 degree grid and its interpolation resolve, and it keeps a slow source from crossfading every block.
const float MOVE_THRESHOLD = 0.5f;
// A change of filter ramps over this many frames (11.6 ms), whatever the size of the cycles asking for them.
const int FADE = 256;

// The energy white noise straight ahead should carry, both ears together: the constant-power pan's 0.5 + 0.5.
const float FRONT_ENERGY = 1.0f;

float s_calibration = 0.0f;

float WrapDegrees(float degrees) {
    degrees = fmodf(degrees, 360.0f);
    return degrees < 0.0f ? degrees + 360.0f : degrees;
}

// One direction's two responses into the weighted sum.
void AddDirection(int direction, float weight, float* left, float* right) {
    if (weight <= 0.0f) {
        return;
    }
    const int16_t* l = kHrtfIr[direction][0];
    const int16_t* r = kHrtfIr[direction][1];
    float w = weight * kHrtfScale;
    for (int k = 0; k < TAPS; k++) {
        left[k] += w * (float)l[k];
        right[k] += w * (float)r[k];
    }
}

// The interpolated filter, time order, without the calibration.
void RawFilter(float azimuth, float elevation, float* left, float* right) {
    memset(left, 0, sizeof(float) * TAPS);
    memset(right, 0, sizeof(float) * TAPS);
    // The table's azimuth is counter-clockwise (positive to the left); ours is positive to the right.
    float u = WrapDegrees(-azimuth) / kHrtfAzimuthStep;
    int a0 = (int)u;
    float ta = u - (float)a0;
    a0 %= kHrtfAzimuths;
    int a1 = (a0 + 1) % kHrtfAzimuths;

    const float lowest = kHrtfRingElevation[0];
    const float highest = kHrtfRingElevation[kHrtfRings - 1];
    // Below the lowest ring there is nothing measured; above the highest ring the only direction is the pole.
    float e = elevation < lowest ? lowest : elevation > 90.0f ? 90.0f : elevation;
    if (e >= highest) {
        float tp = (e - highest) / (90.0f - highest);
        int ring = (kHrtfRings - 1) * kHrtfAzimuths;
        AddDirection(ring + a0, (1.0f - tp) * (1.0f - ta), left, right);
        AddDirection(ring + a1, (1.0f - tp) * ta, left, right);
        AddDirection(kHrtfDirections - 1, tp, left, right);
        return;
    }
    int r0 = 0;
    while (r0 + 1 < kHrtfRings - 1 && kHrtfRingElevation[r0 + 1] <= e) {
        r0++;
    }
    int r1 = r0 + 1;
    float te = (e - kHrtfRingElevation[r0]) / (kHrtfRingElevation[r1] - kHrtfRingElevation[r0]);
    AddDirection(r0 * kHrtfAzimuths + a0, (1.0f - te) * (1.0f - ta), left, right);
    AddDirection(r0 * kHrtfAzimuths + a1, (1.0f - te) * ta, left, right);
    AddDirection(r1 * kHrtfAzimuths + a0, te * (1.0f - ta), left, right);
    AddDirection(r1 * kHrtfAzimuths + a1, te * ta, left, right);
}

float Energy(const float* h) {
    float sum = 0.0f;
    for (int k = 0; k < TAPS; k++) {
        sum += h[k] * h[k];
    }
    return sum;
}

float ComputeCalibration() {
    float left[TAPS], right[TAPS];
    RawFilter(0.0f, 0.0f, left, right);
    float energy = Energy(left) + Energy(right);
    return energy > 0.0f ? sqrtf(FRONT_ENERGY / energy) : 1.0f;
}

}  // namespace

// A filter in the order the convolution reads it: tap j of the reversed filter meets the input j frames after the
// output's first.
struct Pair {
    float left[TAPS];
    float right[TAPS];
};

struct Voice {
    bool started = false;
    // The start of the sample this voice is (Block::start); another one on the same bus is a new voice.
    uint32_t id = 0;
    // Draining: the bus went quiet, and the last HISTORY frames still ring out of the filter on zero input.
    bool draining = false;
    int drainLeft = 0;
    // The direction the filter in use (cur) was made for.
    float azimuth = 0.0f;
    float elevation = 0.0f;
    Pair cur;
    // While fadeLeft > 0 the output moves from old to cur, a linear ramp of FADE frames, carried across calls.
    Pair old;
    int fadeLeft = 0;
    // The last HISTORY input frames of the voice.
    float history[HISTORY];
};

struct Renderer {
    Voice voices[milesspatial::VOICE_BUSES];
    // The history, then the chunk's input, then zeros up to a whole tile.
    float work[HISTORY + CHUNK + TILE];
    // The chunk's output of the old and of the current filter, per ear.
    float oldLeft[CHUNK + TILE];
    float oldRight[CHUNK + TILE];
    float newLeft[CHUNK + TILE];
    float newRight[CHUNK + TILE];
};

namespace {

// The filter for the convolution: calibrated and reversed.
void MakePair(float azimuth, float elevation, Pair* pair) {
    float left[TAPS], right[TAPS];
    Filter(azimuth, elevation, left, right);
    for (int j = 0; j < TAPS; j++) {
        pair->left[j] = left[TAPS - 1 - j];
        pair->right[j] = right[TAPS - 1 - j];
    }
}

// outLeft[i], outRight[i] = the work buffer convolved with the pair, for i < frames. The input reaches TILE frames
// past the last output (the work buffer is zero there).
void Convolve(const float* work, const Pair& pair, int frames, float* outLeft, float* outRight) {
    for (int base = 0; base < frames; base += TILE) {
        float accLeft[TILE] = {};
        float accRight[TILE] = {};
        const float* x = work + base;
        for (int j = 0; j < TAPS; j++) {
            float hl = pair.left[j];
            float hr = pair.right[j];
            for (int t = 0; t < TILE; t++) {
                float v = x[j + t];
                accLeft[t] += hl * v;
                accRight[t] += hr * v;
            }
        }
        for (int t = 0; t < TILE; t++) {
            outLeft[base + t] = accLeft[t];
            outRight[base + t] = accRight[t];
        }
    }
}

float AngleDifference(float a, float b) {
    float d = fabsf(a - b);
    return d > 180.0f ? 360.0f - d : d;
}

void ResetVoice(Voice* v) {
    v->started = false;
    v->draining = false;
    v->drainLeft = 0;
    v->fadeLeft = 0;
    memset(v->history, 0, sizeof(v->history));
}

// One voice's chunk (n <= CHUNK frames of its input; NULL is silence, for the tail) into out. A voice whose direction
// moved gets a new filter, and the output ramps from the filter it had to the new one over FADE frames, however the
// frames are split into calls; a direction that changes in the middle of a ramp starts the next one from what the
// ramp had reached.
void RenderVoice(Renderer* r, Voice* v, const float* input, float azimuth, float elevation, int n, float* out) {
    if (!v->started) {
        MakePair(azimuth, elevation, &v->cur);
        v->azimuth = azimuth;
        v->elevation = elevation;
        v->fadeLeft = 0;
        v->started = true;
    } else if (input != NULL && (AngleDifference(azimuth, v->azimuth) >= MOVE_THRESHOLD ||
                                 fabsf(elevation - v->elevation) >= MOVE_THRESHOLD)) {
        if (v->fadeLeft > 0) {
            float w = 1.0f - (float)v->fadeLeft / (float)FADE;
            for (int k = 0; k < TAPS; k++) {
                v->old.left[k] += (v->cur.left[k] - v->old.left[k]) * w;
                v->old.right[k] += (v->cur.right[k] - v->old.right[k]) * w;
            }
        } else {
            v->old = v->cur;
        }
        MakePair(azimuth, elevation, &v->cur);
        v->azimuth = azimuth;
        v->elevation = elevation;
        v->fadeLeft = FADE;
    }

    float* work = r->work;
    memcpy(work, v->history, sizeof(float) * HISTORY);
    if (input != NULL) {
        memcpy(work + HISTORY, input, sizeof(float) * (size_t)n);
    } else {
        memset(work + HISTORY, 0, sizeof(float) * (size_t)n);
    }
    int padded = (n + TILE - 1) / TILE * TILE;
    memset(work + HISTORY + n, 0, sizeof(float) * (size_t)(padded - n + TILE));

    int ramp = v->fadeLeft < n ? v->fadeLeft : n;
    if (ramp == 0) {
        Convolve(work, v->cur, n, r->newLeft, r->newRight);
        for (int i = 0; i < n; i++) {
            out[i * 2] += r->newLeft[i];
            out[i * 2 + 1] += r->newRight[i];
        }
    } else {
        Convolve(work, v->old, ramp, r->oldLeft, r->oldRight);
        Convolve(work, v->cur, n, r->newLeft, r->newRight);
        float step = 1.0f / (float)FADE;
        float w = (float)(FADE - v->fadeLeft + 1) * step;
        for (int i = 0; i < ramp; i++) {
            out[i * 2] += r->oldLeft[i] + (r->newLeft[i] - r->oldLeft[i]) * w;
            out[i * 2 + 1] += r->oldRight[i] + (r->newRight[i] - r->oldRight[i]) * w;
            w += step;
        }
        for (int i = ramp; i < n; i++) {
            out[i * 2] += r->newLeft[i];
            out[i * 2 + 1] += r->newRight[i];
        }
        v->fadeLeft -= ramp;
    }
    // The next chunk's history: the last HISTORY frames of history + input.
    memcpy(v->history, work + n, sizeof(float) * HISTORY);
}

}  // namespace

float Calibration() {
    if (s_calibration == 0.0f) {
        s_calibration = ComputeCalibration();
    }
    return s_calibration;
}

void Filter(float azimuth, float elevation, float* left, float* right) {
    RawFilter(azimuth, elevation, left, right);
    float gain = Calibration();
    for (int k = 0; k < TAPS; k++) {
        left[k] *= gain;
        right[k] *= gain;
    }
}

Renderer* Create() {
    Calibration();
    Renderer* r = new Renderer;
    memset(r->work, 0, sizeof(r->work));
    return r;
}

void Destroy(Renderer* renderer) {
    delete renderer;
}

void Render(Renderer* renderer, const milesspatial::Block* block, float* out) {
    for (int bus = 0; bus < milesspatial::VOICE_BUSES; bus++) {
        Voice* v = &renderer->voices[bus];
        if (!block->active[bus]) {
            if (!v->started) {
                continue;
            }
            if (!v->draining) {
                // The sound stopped (or was cut): what the filter still holds rings out on silence, so it does not
                // end in a step.
                v->draining = true;
                v->drainLeft = HISTORY;
            }
            int n = block->frames < v->drainLeft ? block->frames : v->drainLeft;
            RenderVoice(renderer, v, NULL, v->azimuth, v->elevation, n, out);
            v->drainLeft -= n;
            if (v->drainLeft <= 0) {
                ResetVoice(v);
            }
            continue;
        }
        if (!v->started || v->id != block->start[bus]) {
            // A new voice (another start of the handle, or the bus' first): nothing of the last one is kept.
            ResetVoice(v);
            v->id = block->start[bus];
        }
        v->draining = false;
        for (int done = 0; done < block->frames; done += CHUNK) {
            int n = block->frames - done < CHUNK ? block->frames - done : CHUNK;
            RenderVoice(renderer, v, block->voice[bus] + done, block->azimuth[bus], block->elevation[bus], n,
                        out + done * 2);
        }
    }
}

}  // namespace hrtf
