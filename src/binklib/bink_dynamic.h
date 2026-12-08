#pragma once
#include <cstddef>
#include "bink.h"

bool BinkRuntimeAvailable();
bool BinkUsingPortableDecoder();
HBINK BinkOpenMemory(const char *data, size_t size, U32 flags);
