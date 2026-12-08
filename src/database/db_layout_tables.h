#pragma once
// DbLayoutOf<T> for every type the zone loader streams (declarations; the tables are in db_layout.cpp).
#include "db_layout.h"
#include "db_layout_types.h"

#define DB_LAYOUT_BEGIN(T, S)                                                                                         \
    template <>                                                                                                       \
    struct DbLayoutOf<T>                                                                                              \
    {                                                                                                                 \
        static constexpr uint32_t size32 = S;                                                                         \
        static const DbLayout layout;                                                                                 \
    };
#define DB_LAYOUT_FIELD(T, P, O)
#define DB_LAYOUT_END(T)
#include "db_layout_gen.inc"
#undef DB_LAYOUT_BEGIN
#undef DB_LAYOUT_FIELD
#undef DB_LAYOUT_END
