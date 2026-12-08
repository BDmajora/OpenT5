// snd_out_voice.h - voice chat capture and playback on the portable audio layer (src/snd_out), the counterpart of
// play_dsound.cpp / record_dsound.cpp for non-Windows builds. Same entry points (play_dsound.h, record_dsound.h); the
// dsound_sample_t handles stay the pool entries record_snd_out.cpp owns, with the audio stream kept beside them.
#pragma once
#include "directsound.h"

// Drops the playback stream attached to a sample (called when the sample is destroyed).
void SndOutVoice_ReleasePlayback(dsound_sample_t *sample);
