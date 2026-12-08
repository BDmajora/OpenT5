#include "db_layout.h"

#include "db_load.h"
#include <universal/assertive.h>

#include <cstring>

#include "db_layout_tables.h"

// pass 2: the ops
#define DB_LAYOUT_BEGIN(T, S) static const DbLayoutOp db_layout_ops_##T[] = {
#define DB_LAYOUT_FIELD(T, P, O) DbLayoutLeaf<decltype(((T *)nullptr)->P)>(O, offsetof(T, P)),
#define DB_LAYOUT_END(T)                                                                                              \
    }                                                                                                                 \
    ;                                                                                                                 \
    const DbLayout DbLayoutOf<T>::layout = {#T, DbLayoutOf<T>::size32, (uint32_t)sizeof(T), db_layout_ops_##T,         \
                                            (uint32_t)(sizeof(db_layout_ops_##T) / sizeof(DbLayoutOp))};
#include "db_layout_gen.inc"
#undef DB_LAYOUT_BEGIN
#undef DB_LAYOUT_FIELD
#undef DB_LAYOUT_END

static void DB_ExpandRecord(const DbLayout *layout, unsigned char *dst, const unsigned char *src32, uint32_t limit32)
{
    for (uint32_t k = 0; k < layout->opCount; ++k)
    {
        const DbLayoutOp &op = layout->ops[k];
        if (op.off32 + op.count * op.elem32 > limit32)
            continue;
        switch (op.kind)
        {
        case DB_LAYOUT_COPY:
            if (op.elem32 == op.elem64)
            {
                memcpy(dst + op.off64, src32 + op.off32, (size_t)op.count * op.elem32);
            }
            else
            {
                // MSVC long: 4 bytes on disk, sign-extended into the native long
                for (uint32_t i = 0; i < op.count; ++i)
                {
                    int32_t v;
                    memcpy(&v, src32 + op.off32 + i * op.elem32, sizeof(v));
                    const int64_t wide = v;
                    memcpy(dst + op.off64 + i * op.elem64, &wide, op.elem64 < sizeof(wide) ? op.elem64 : sizeof(wide));
                }
            }
            break;
        case DB_LAYOUT_PTR:
            for (uint32_t i = 0; i < op.count; ++i)
            {
                uint32_t v;
                memcpy(&v, src32 + op.off32 + i * 4, sizeof(v));
                const uintptr_t p = DB_WidenZonePointer(v);
                memcpy(dst + op.off64 + (size_t)i * op.elem64, &p, sizeof(p));
            }
            break;
        case DB_LAYOUT_RECORD:
            DB_ExpandRecords(op.record, dst + op.off64, src32 + op.off32, op.count);
            break;
        }
    }
}

void DB_ExpandRecords(const DbLayout *layout, unsigned char *dst, const unsigned char *src32, uint32_t count)
{
    memset(dst, 0, (size_t)layout->size64 * count);
    for (uint32_t i = 0; i < count; ++i)
        DB_ExpandRecord(layout, dst + (size_t)i * layout->size64, src32 + (size_t)i * layout->size32, layout->size32);
}

void DB_ExpandRecordHead(const DbLayout *layout, unsigned char *dst, const unsigned char *src32, uint32_t headSize32)
{
    DB_ExpandRecord(layout, dst, src32, headSize32);
}

uint32_t DB_MapRecordOffset(const DbLayout *layout, uint32_t off32)
{
    const uint32_t index = off32 / layout->size32;
    const uint32_t rem = off32 % layout->size32;
    const uint32_t base = index * layout->size64;
    for (uint32_t k = 0; k < layout->opCount; ++k)
    {
        const DbLayoutOp &op = layout->ops[k];
        if (rem < op.off32 || rem >= op.off32 + op.count * op.elem32)
            continue;
        const uint32_t elem = (rem - op.off32) / op.elem32;
        const uint32_t inner = (rem - op.off32) % op.elem32;
        if (op.kind == DB_LAYOUT_RECORD)
            return base + op.off64 + elem * op.elem64 + DB_MapRecordOffset(op.record, inner);
        return base + op.off64 + elem * op.elem64 + inner;
    }
    // padding between members: keep the distance from the start of the record
    return base + rem;
}

// every generated table (layout checks in tests/zone)
#define DB_LAYOUT_BEGIN(T, S) &DbLayoutOf<T>::layout,
#define DB_LAYOUT_FIELD(T, P, O)
#define DB_LAYOUT_END(T)
extern const DbLayout *const g_dbLayouts[];
const DbLayout *const g_dbLayouts[] = {
#include "db_layout_gen.inc"
};
#undef DB_LAYOUT_BEGIN
#undef DB_LAYOUT_FIELD
#undef DB_LAYOUT_END
extern const unsigned int g_dbLayoutCount;
const unsigned int g_dbLayoutCount = sizeof(g_dbLayouts) / sizeof(g_dbLayouts[0]);
