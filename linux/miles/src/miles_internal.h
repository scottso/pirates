// Hooks for linux/miles/test: mixing without an audio device, so a test can read exactly what the mixer produced.
#pragma once

#include <stdint.h>

#include "spatial_backend.h"

// Before AIL_open_digital_driver: with manual mixing on, the driver opens no SDL device and mixes only when
// MilesMixForTest is called.
void MilesSetManualMixing(bool manual);
// Mixes the next frames of the open driver into interleaved stereo floats, as the audio callback does.
void MilesMixForTest(float* stereoFrames, int frames);
// The same for a spatial back end's cycle: positioned voices go to the block's buses with their directions, the rest to
// its stereo. The block's buffers are the test's (frames each) and must be zeroed.
void MilesMixSpatialForTest(milesspatial::Block* block);
// The mix our HRTF produces (headphone mode 2 with a device): positioned voices rendered from their directions into
// interleaved stereo floats, clamped. The first call makes the HRTF output of the open driver, so a test can use it
// with manual mixing; do not mix the same voices through both this and MilesMixForTest.
void MilesMixHrtfForTest(float* stereoFrames, int frames);
// Frames mixed since the driver was opened, by the audio callback or by MilesMixForTest.
uint64_t MilesMixedFrames();
