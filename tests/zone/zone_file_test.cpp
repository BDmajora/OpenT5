// Loads a retail fastfile (inflated by run_zones.py) through the real zone loader with the asset pools and the renderer
// stubbed out, and checks that the 32-bit image was walked exactly: every file byte consumed, every block's 32-bit
// position at the size the zone header gives, no unresolved pointer left in any expanded record.
#include <database/db_file_load.h>
#include <database/db_layout_tables.h>
#include <database/db_stream.h>
#include <database/db_stream_load.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

static std::vector<unsigned char> g_file;
static size_t g_filePos;
static int g_assetIndex = -1, g_assetType = -1;
static XAssetList g_list;
XAssetList *varXAssetList = &g_list;

static void Fail(const char *kind, const char *fmt, va_list ap)
{
    fprintf(stderr, "%s: ", kind);
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n  at asset %d (type %d), file position %zu of %zu\n", g_assetIndex, g_assetType, g_filePos, g_file.size());
    abort();
}
void DB_LoadXFileData(unsigned char *pos, int size)
{
    if (size < 0 || g_filePos + (size_t)size > g_file.size())
    {
        fprintf(stderr, "read of %d bytes past the end\n  at asset %d (type %d), file position %zu of %zu\n", size, g_assetIndex,
                g_assetType, g_filePos, g_file.size());
        abort();
    }
    memcpy(pos, g_file.data() + g_filePos, size);
    g_filePos += size;
}
unsigned char *DB_LoadXFileDataNullTerminated(unsigned char *pos)
{
    unsigned char *orig = pos;
    do
        DB_LoadXFileData(pos, 1);
    while (*pos++);
    return (unsigned char *)(pos - orig);
}
bool Assert_MyHandler(const char *file, int line, int, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "%s:%d ", file, line);
    Fail("assert", fmt, ap);
    return false;
}
void Com_Error(errorParm_t, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    Fail("Com_Error", fmt, ap);
    abort();
}
unsigned int SL_GetString(char *, unsigned int, scriptInstance_t) { return 1; }

// ---- stubs: an asset leaves the temp block for a "pool" copy, as DB_AddXAsset does ---------------------------------
struct Shell
{
    unsigned char *data;
    const DbLayout *layout;
};
static std::vector<Shell> g_shells;
template <typename T>
static T *Pool(T *temp)
{
    T *copy = (T *)malloc(sizeof(T));
    memcpy((void *)copy, (const void *)temp, sizeof(T));
    g_shells.push_back({(unsigned char *)copy, DB_LayoutOf<T>()});
    return copy;
}
#define ASSET(fn, T)                                                                                                  \
    void fn(XAssetHeader *h)                                                                                          \
    {                                                                                                                 \
        T *p;                                                                                                         \
        memcpy(&p, (void *)h, sizeof(p));                                                                             \
        p = Pool(p);                                                                                                  \
        memcpy((void *)h, &p, sizeof(p));                                                                             \
    }
ASSET(Load_DDLAsset, ddlRoot_t) ASSET(Load_FontAsset, Font_s) ASSET(Load_MenuAsset, menuDef_t) ASSET(Load_XModelAsset, XModel)
ASSET(Load_ClipMapAsset, clipMap_t) ASSET(Load_GlassesAsset, Glasses) ASSET(Load_MapEntsAsset, MapEnts)
ASSET(Load_RawFileAsset, RawFile) ASSET(Load_SndBankAsset, SndBank) ASSET(Load_ComWorldAsset, ComWorld)
ASSET(Load_GfxImageAsset, GfxImage) ASSET(Load_GfxWorldAsset, GfxWorld) ASSET(Load_LightDefAsset, GfxLightDef)
ASSET(Load_MenuListAsset, MenuList) ASSET(Load_SndPatchAsset, SndPatch) ASSET(Load_XGlobalsAsset, XGlobals)
ASSET(Load_EmblemSetAsset, EmblemSet) ASSET(Load_PackIndexAsset, PackIndex) ASSET(Load_PhysPresetAsset, PhysPreset)
ASSET(Load_XAnimPartsAsset, XAnimParts) ASSET(Load_FxEffectDefAsset, FxEffectDef) ASSET(Load_GameWorldMpAsset, GameWorldMp)
ASSET(Load_GameWorldSpAsset, GameWorldSp) ASSET(Load_StringTableAsset, StringTable) ASSET(Load_FxImpactTableAsset, FxImpactTable)
ASSET(Load_LocalizeEntryAsset, LocalizeEntry) ASSET(Load_DestructibleDefAsset, DestructibleDef)
ASSET(Load_PhysConstraintsAsset, PhysConstraints) ASSET(Load_WeaponVariantDefAsset, WeaponVariantDef)
ASSET(Load_MaterialTechniqueSetAsset, MaterialTechniqueSet)
void Load_MaterialAsset(Material **p) { *p = Pool(*p); }
void Load_SndDriverGlobalsAsset(SndDriverGlobals **p) { *p = Pool(*p); }
void Load_Texture(GfxTexture *texture, GfxImage *) { memset((void *)texture, 0, sizeof(void *)); }
void Load_PicmipWater(water_t **) {}
void Load_VertexBuffer(GfxBufferObj **vb, unsigned char *, int) { *vb = nullptr; }
void Load_BuildVertexDecl(MaterialVertexDeclaration **) {}
void Load_CreateMaterialPixelShader(GfxPixelShaderLoadDef *, MaterialPixelShader *) {}
void Load_CreateMaterialVertexShader(GfxVertexShaderLoadDef *, MaterialVertexShader *) {}
void *DB_ModLinkDeferredAlias(void *data) { return data; }
void Load_FxEffectDefFromName(const char **) {}
void Load_ScriptStringCustom(unsigned short *var)
{
    if (*var >= varXAssetList->stringList.count)
    {
        fprintf(stderr, "script string %u of %d\n  at asset %d (type %d)\n", *var, varXAssetList->stringList.count, g_assetIndex, g_assetType);
        abort();
    }
}

// ---- pointer check -------------------------------------------------------------------------------------------------
static std::map<std::string, int> g_bad;
static size_t g_pointers;
static void CheckRecord(const DbLayout *layout, const unsigned char *native)
{
    for (uint32_t k = 0; k < layout->opCount; ++k)
    {
        const DbLayoutOp &op = layout->ops[k];
        for (uint32_t i = 0; i < op.count; ++i)
        {
            if (op.kind == DB_LAYOUT_RECORD)
                CheckRecord(op.record, native + op.off64 + i * op.elem64);
            if (op.kind != DB_LAYOUT_PTR)
                continue;
            uintptr_t p;
            memcpy(&p, native + op.off64 + i * op.elem64, sizeof(p));
            ++g_pointers;
            if (p && (p < 0x10000000000ull || p >= 0x800000000000ull)) // neither null nor a heap / mmap address
            {
                char what[160];
                snprintf(what, sizeof(what), "%s member @%u", layout->name, op.off32);
                if (!g_bad[what]++)
                    printf("    %s = %#zx\n", what, (size_t)p);
            }
        }
    }
}
static void Visit(unsigned int, unsigned int size32, unsigned char *native, const DbLayout *layout)
{
    if (layout)
        for (uint32_t i = 0; i < size32 / layout->size32; ++i)
            CheckRecord(layout, native + (size_t)i * layout->size64);
}

extern XAsset *varXAsset;
extern ScriptStringList *varScriptStringList;
void __cdecl Load_XAsset(bool atStreamStart);
void __cdecl Load_ScriptStringList(bool atStreamStart);

int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb");
    fseek(f, 0, SEEK_END);
    g_file.resize(ftell(f));
    rewind(f);
    if (fread(g_file.data(), 1, g_file.size(), f) != g_file.size())
        return 2;
    fclose(f);
    XFile file;
    DB_LoadXFileData((unsigned char *)&file, 36);
    XBlock blocks[7];
    for (int i = 0; i < 7; ++i)
    {
        blocks[i].size = DB_NativeBlockSize(i, file.blockSize[i]); // as DB_AllocXBlocks
        blocks[i].data = (unsigned char *)aligned_alloc(4096, (blocks[i].size + 4095) & ~4095u);
    }
    DB_InitStreams(blocks, file.blockSize);
    unsigned char header[16];
    DB_LoadXFileData(header, 16);
    DB_ExpandRecords(DB_LayoutOf<XAssetList>(), (unsigned char *)&g_list, header, 1);
    DB_PushStreamPos(4);
    varScriptStringList = &g_list.stringList;
    Load_ScriptStringList(0);
    DB_PopStreamPos();
    DB_PushStreamPos(4);
    if (g_list.assets)
    {
        XAsset *assets = g_list.assets = (XAsset *)DB_AllocStreamPos(3);
        DB_LoadStream(1, assets, 8 * g_list.assetCount);
        for (int i = 0; i < g_list.assetCount; ++i)
        {
            g_assetIndex = i;
            g_assetType = assets[i].type;
            if (getenv("ZONE_TRACE"))
                fprintf(stderr, "asset %d type %d file %zu\n", i, g_assetType, g_filePos);
            varXAsset = &assets[i];
            Load_XAsset(0);
        }
    }
    DB_PopStreamPos();
    Load_DelayStream();
    int bad = 0;
    if (g_filePos != g_file.size())
        printf("    consumed %zu of %zu bytes\n", g_filePos, g_file.size()), ++bad;
    for (int i = 0; i < 7; ++i)
    {
        DB_SetStreamIndex(i);
        if (i && DB_GetStreamPos32() != file.blockSize[i])
            printf("    block %d ends at 0x%x, header says 0x%x\n", i, DB_GetStreamPos32(), file.blockSize[i]), ++bad;
        if (i && file.blockSize[i])
            fprintf(stderr, "block %d: 32-bit %u native %zu (%.2fx)\n", i, file.blockSize[i], (size_t)(DB_GetStreamPos() - blocks[i].data),
                    (double)(DB_GetStreamPos() - blocks[i].data) / file.blockSize[i]);
    }
    DB_VisitStreamRecords(Visit);
    for (const Shell &s : g_shells)
        CheckRecord(s.layout, s.data);
    for (auto &b : g_bad)
        printf("    %s: %d unresolved\n", b.first.c_str(), b.second);
    printf("%s: %d assets, %zu pointers, %zu suspicious members\n", bad ? "FAIL" : "OK", g_list.assetCount, g_pointers, g_bad.size());
    return bad ? 1 : 0;
}
