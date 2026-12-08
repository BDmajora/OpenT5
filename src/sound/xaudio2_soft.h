// xaudio2_soft.h - hooks of the software XAudio2 engine (xaudio2_soft.cpp) for tests and tools.
#pragma once
#include "snd_out_xaudio2_api.h"

#include <cstddef>

// Manual mode: the engine opens no output stream and starts no thread; the caller pulls audio instead. Must be called
// before CreateMasteringVoice. The mastering voice's channel count and sample rate define the pulled format.
void XAudio2Soft_UseManualClock(IXAudio2 *xa2);

// Mixes `frames` frames of interleaved float audio (master channel count x frames values) into `out`. Manual mode only.
// Returns the number of frames written (always `frames`, silence where nothing plays).
size_t XAudio2Soft_Render(IXAudio2 *xa2, float *out, size_t frames);
