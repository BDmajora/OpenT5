#include <physics/physpreset_load_obj.h>
#include <clientscript/cscr_stringlist.h>
#include <database/db_registry.h>
#include <qcommon/common.h>
#include <universal/com_files.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace
{
std::string contents;
size_t cursor = 0;
bool fileOpen = false;
bool shortRead = false;
bool failAlloc = false;
unsigned allocationCount = 0;

void Check(bool ok, const char *what)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

void *Allocate(int size)
{
    Check(size == sizeof(PhysPreset), "allocate the native PhysPreset size");
    ++allocationCount;
    return failAlloc ? nullptr : std::malloc(size);
}

void Reject(std::string data)
{
    contents = std::move(data);
    const unsigned previousAllocations = allocationCount;
    Check(!PhysPresetLoadFile("fixture", Allocate), "reject malformed physics preset");
    Check(!fileOpen && allocationCount == previousAllocations, "close file and avoid allocation on failure");
}
}

unsigned int FS_FOpenFileByMode(char *path, int *file, fsMode_t mode)
{
    Check(!fileOpen && mode == FS_READ, "open for read once");
    Check(!std::strcmp(path, "physic/fixture"), "build the expected virtual file path");
    *file = 1;
    fileOpen = true;
    cursor = 0;
    return contents.size();
}

unsigned int FS_Read(unsigned char *out, unsigned int size, int file)
{
    Check(fileOpen && file == 1, "read the open file");
    const auto available = contents.size() - cursor;
    const auto length = std::min<size_t>(shortRead ? size / 2 : size, available);
    std::memcpy(out, contents.data() + cursor, length);
    cursor += length;
    return length;
}

void FS_FCloseFile(int file)
{
    Check(fileOpen && file == 1, "close the open file exactly once");
    fileOpen = false;
}

void Com_PrintError(int, const char *, ...) {}

// The shared parser handles several other asset types. A fixture that reaches
// any of their lookups has failed to use the physics preset's numeric fields.
const dvar_t *dedicated = nullptr;
const dvar_t *useFastFile = nullptr;
bool Sys_IsMainThread() { return true; }
bool Sys_IsServerThread() { return false; }
bool Sys_IsRenderThread() { return false; }

[[noreturn]] static void UnexpectedLookup()
{
    std::fputs("FAIL: numeric physics preset invoked an unrelated engine dependency\n", stderr);
    std::exit(1);
}

bool Assert_MyHandler(const char *file, int line, int, const char *format, ...)
{
    std::fprintf(stderr, "FAIL: assertion at %s:%d\n", file, line);
    va_list arguments;
    va_start(arguments, format);
    std::vfprintf(stderr, format, arguments);
    va_end(arguments);
    std::exit(1);
}

void Com_Error(errorParm_t, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    std::vfprintf(stderr, format, arguments);
    va_end(arguments);
    std::exit(1);
}

void *Sys_GetValue(int) { UnexpectedLookup(); }
void *Hunk_FindDataForFile(int, const char *) { UnexpectedLookup(); }
char *Hunk_SetDataForFile(int, const char *, void *, void *(*)(int)) { UnexpectedLookup(); }
void *Hunk_AllocPhysPresetPrecache(int) { UnexpectedLookup(); }
XAssetHeader DB_FindXAssetHeader(XAssetType, char *, bool, int) { UnexpectedLookup(); }
const FxEffectDef *FX_Register(char *) { UnexpectedLookup(); }
Material *Material_RegisterHandle(char *, int) { UnexpectedLookup(); }
XModel *R_RegisterModel(char *) { UnexpectedLookup(); }
unsigned int SL_GetLowercaseString(const char *, unsigned int, scriptInstance_t) { UnexpectedLookup(); }

int main()
{
    contents = "PHYSIC\\mass\\5000\\bounce\\0.25\\friction\\0.5"
               "\\bulletForceScale\\2\\explosiveForceScale\\4\\canFloat\\1"
               "\\gravityScale\\-5\\piecesSpreadFraction\\0.125\\piecesUpwardVelocity\\13"
               "\\massOffsetX\\1\\massOffsetY\\2\\massOffsetZ\\3"
               "\\buoyancyMinX\\-4\\buoyancyMinY\\-5\\buoyancyMinZ\\-6"
               "\\buoyancyMaxX\\7\\buoyancyMaxY\\8\\buoyancyMaxZ\\9";
    auto *preset = PhysPresetLoadFile("fixture", Allocate);
    Check(preset && !fileOpen, "load native physics preset");
    Check(!preset->name && !preset->sndAliasPrefix && preset->flags == 0, "initialized native metadata");
    Check(preset->mass == 2.0f && preset->gravityScale == 0.01f && preset->canFloat == 1, "clamp scale and parse flags");
    Check(preset->bounce == 0.25f && preset->friction == 0.5f &&
          preset->bulletForceScale == 2.0f && preset->explosiveForceScale == 4.0f, "read scalar fields");
    Check(preset->piecesSpreadFraction == 0.125f && preset->piecesUpwardVelocity == 13, "read fragment fields");
    const float center[] = {1, 2, 3}, minimum[] = {-4, -5, -6}, maximum[] = {7, 8, 9};
    Check(std::equal(center, center + 3, preset->centerOfMassOffset) &&
          std::equal(minimum, minimum + 3, preset->buoyancyBoxMin) &&
          std::equal(maximum, maximum + 3, preset->buoyancyBoxMax), "read vector fields");
    std::free(preset);

    contents = "PHYSIC\\isFrictionInfinity\\1";
    preset = PhysPresetLoadFile("fixture", Allocate);
    Check(preset && preset->friction == 1.0e10f && preset->mass == 0.001f && preset->gravityScale == 1.0f,
          "legacy infinite friction and default scales");
    std::free(preset);

    Reject("");
    Reject("PHYS");
    Reject("BADHDR\\mass\\1");
    Reject("PHYSIC" + std::string(16384, 'a'));
    Reject("PHYSIC\\mass\\" + std::string(8192, '1'));
    Reject("PHYSIC\\mass\\\"1\"");
    Reject(std::string("PHYSIC\\mass\\1\0tail", 19));
    shortRead = true;
    Reject("PHYSIC\\mass\\1");
    shortRead = false;
    failAlloc = true;
    contents = "PHYSIC\\mass\\1";
    Check(!PhysPresetLoadFile("fixture", Allocate) && !fileOpen, "handle allocation failure after parsing");
    std::puts("PASS: loose physics preset layouts and file boundaries");
}
