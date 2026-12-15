// Our own HRTF renderer for the headphone audio (docs/features/headphone_audio.md): the positioned voices of one
// mixer cycle (a milesspatial::Block) are convolved with the head-related impulse responses of their directions and
// summed into stereo. Plain C++ with no platform calls: it runs on Linux, and on the Mac where Apple's spatial
// mixer is not wanted or not there. Not thread-safe: one Renderer, one thread (the audio callback's).
#pragma once

#include "spatial_backend.h"

namespace hrtf {

struct Renderer;

// The mixer rate the table is made for.
const int RATE = 22050;
const int TAPS = 128;

Renderer* Create();
void Destroy(Renderer* renderer);

// Adds the block's active voices, each from its azimuth and elevation, to out (interleaved stereo, block->frames
// frames; the buffers of the block are not changed). A voice bus that is not active in the block is forgotten: its
// history is cleared for the next voice to use it. The block's stereo, ambience and reverb are not touched.
void Render(Renderer* renderer, const milesspatial::Block* block, float* out);

// The ears' filters for a direction (azimuth in degrees, 0 ahead and positive to the right; elevation positive above),
// bilinearly interpolated between the four nearest measured directions, with the level calibration applied. The
// taps are in time order: left[0] is the first. For tests.
void Filter(float azimuth, float elevation, float* left, float* right);

// The gain that was applied to the table so that white noise straight ahead carries the energy the stereo pan gives
// it (both ears together: 0.5 + 0.5 of the input's). For the log and the tests.
float Calibration();

}  // namespace hrtf
