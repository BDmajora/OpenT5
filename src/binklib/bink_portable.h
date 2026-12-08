#pragma once

#include "bink.h"

#include <cstdio>

namespace media
{
bool BinkPortableAvailable();
HBINK OpenBinkPortable(FILE *file, U32 flags);
void CloseBinkPortable(HBINK clip);
void GetBinkPortableBuffers(HBINK clip, BINKFRAMEBUFFERS *buffers);
S32 DecodeBinkPortableFrame(HBINK clip);
void AdvanceBinkPortableFrame(HBINK clip);
S32 WaitBinkPortable(HBINK clip);
S32 SkipBinkPortable(HBINK clip);
S32 PauseBinkPortable(HBINK clip, S32 paused);
void SetBinkPortableVolume(HBINK clip, U32 track, S32 volume);
void SetBinkPortableTracks(U32 count, const U32 *tracks);
}
