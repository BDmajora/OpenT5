#pragma once
#include "windows.h"
// DirectSound is not available off Windows: voice chat uses snd_out capture there.
struct IDirectSound8;
struct IDirectSoundBuffer;
struct IDirectSoundBuffer8;
struct IDirectSoundCapture8;
struct IDirectSoundCaptureBuffer;
struct IDirectSoundCaptureBuffer8;
typedef struct IDirectSound8 *LPDIRECTSOUND8;
typedef struct IDirectSoundBuffer *LPDIRECTSOUNDBUFFER;
