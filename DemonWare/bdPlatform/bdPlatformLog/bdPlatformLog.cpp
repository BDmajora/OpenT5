#include "bdPlatformLog.h"

// Discards the message because no log subscriber is registered.
void bdLogMessage(
    enum bdLogMessageType,
    const char *,
    const char *,
    const char *,
    const char *,
    unsigned int,
    const char *,
    ...)
{
}
