// Hand-written WaW stream loaders for members the generator cannot express (included by t4_load_gen.inc).

// MaterialTechnique ends in passArray[passCount]: an 8-byte head, the passes, then the name.
static void Custom_MaterialTechniqueSet_techniques(Zone &z, MaterialTechniqueSet *, T4Ptr<MaterialTechnique> *slot)
{
    if (!slot->v)
        return;
    if (slot->v != 0xFFFFFFFFu && slot->v != 0xFFFFFFFEu)
    {
        z.ConvertOffsetToPointer(&slot->v);
        return;
    }
    uint32_t *ins = slot->v == 0xFFFFFFFEu ? z.InsertPointer() : nullptr;
    constexpr uint32_t head = offsetof(MaterialTechnique, passArray);
    MaterialTechnique tmp;
    z.ReadBytes(&tmp, head);
    if (z.failed())
        return;
    const uint32_t size = head + (uint32_t)sizeof(MaterialPass) * tmp.passCount;
    uint32_t h = 0;
    uint8_t *mem = z.AllocNoRead(size < sizeof(MaterialTechnique) ? (uint32_t)sizeof(MaterialTechnique) : size, T4_ALIGN("MaterialTechnique", 4), &h);
    if (!mem)
    {
        z.Fail("technique allocation failed");
        return;
    }
    memcpy(mem, &tmp, head);
    z.ReadBytes(mem + head, size - head);
    slot->v = h;
    MaterialTechnique *t = (MaterialTechnique *)mem;
    Load_MaterialPass(z, t->passArray, t->passCount);
    z.LoadXString(&t->name);
    if (ins)
        *ins = h;
}

// GfxImageLoadDef: a 16-byte head and resourceSize bytes of pixels, streamed into TEMP.
static void Custom_GfxImage_texture_loadDef(Zone &z, GfxImage *, T4Ptr<GfxImageLoadDef> *slot)
{
    if (!slot->v)
        return;
    if (slot->v != 0xFFFFFFFFu && slot->v != 0xFFFFFFFEu)
    {
        z.ConvertOffsetToPointer(&slot->v);
        return;
    }
    z.Push(BLOCK_TEMP);
    uint32_t *ins = slot->v == 0xFFFFFFFEu ? z.InsertPointer() : nullptr;
    constexpr uint32_t head = offsetof(GfxImageLoadDef, data);
    GfxImageLoadDef def;
    z.ReadBytes(&def, head);
    uint32_t h = 0;
    const uint32_t size = head + (uint32_t)(def.resourceSize > 0 ? def.resourceSize : 0);
    uint8_t *mem = z.failed() ? nullptr : z.AllocNoRead(size + 1, 4, &h);
    if (mem)
    {
        memcpy(mem, &def, head);
        z.ReadBytes(mem + head, size - head);
        slot->v = h;
        if (ins)
            *ins = h;
    }
    z.Pop();
}

// ---- xanim delta parts: a head, an inline variable-length index array, then the frames.
static void Custom_XAnimDeltaPart_trans(Zone &z, XAnimDeltaPart *, T4Ptr<XAnimPartTrans> *slot)
{
    if (!slot->v)
        return;
    if (slot->v != 0xFFFFFFFFu && slot->v != 0xFFFFFFFEu)
    {
        z.ConvertOffsetToPointer(&slot->v);
        return;
    }
    const bool big = cur_XAnimParts && cur_XAnimParts->numframes >= 256;
    struct Head
    {
        uint16_t size;
        char smallTrans;
        char pad;
    } head;
    z.ReadBytes(&head, 4);
    if (z.failed())
        return;
    // head + (size ? mins/size/frames ptr + (size + 1) indices : vec3 frame0)
    constexpr uint32_t framesHead = offsetof(XAnimPartTransFrames, indices);
    const uint32_t idxBytes = head.size ? (head.size + 1u) * (big ? 2u : 1u) : 0;
    const uint32_t body = head.size ? framesHead + idxBytes : 12;
    uint32_t h = 0;
    uint8_t *mem = z.AllocNoRead(4 + body, 4, &h);
    if (!mem)
        return;
    memcpy(mem, &head, 4);
    z.ReadBytes(mem + 4, body);
    slot->v = h;
    if (!head.size)
        return;
    XAnimPartTransFrames *f = (XAnimPartTransFrames *)(mem + 4);
    T4Ptr<uint8_t[3]> *frames = &f->frames._1;
    if (frames->v == 0xFFFFFFFFu || frames->v == 0xFFFFFFFEu)
    {
        const uint32_t elem = head.smallTrans ? 3u : 6u;
        uint32_t fh = 0;
        z.AllocRead(elem * (head.size + 1u), head.smallTrans ? 1u : 4u, &fh);
        frames->v = fh;
    }
    else if (frames->v)
        z.ConvertOffsetToPointer(&frames->v);
}

static void Custom_XAnimDeltaPart_quat(Zone &z, XAnimDeltaPart *, T4Ptr<XAnimDeltaPartQuat> *slot)
{
    if (!slot->v)
        return;
    if (slot->v != 0xFFFFFFFFu && slot->v != 0xFFFFFFFEu)
    {
        z.ConvertOffsetToPointer(&slot->v);
        return;
    }
    const bool big = cur_XAnimParts && cur_XAnimParts->numframes >= 256;
    uint32_t head = 0; // uint16 size + pad
    z.ReadBytes(&head, 4);
    if (z.failed())
        return;
    const uint32_t size = head & 0xFFFF;
    const uint32_t idxBytes = size ? (size + 1u) * (big ? 2u : 1u) : 0;
    const uint32_t body = size ? 4 + idxBytes : 4; // frames ptr + indices, or int16 frame0[2]
    uint32_t h = 0;
    uint8_t *mem = z.AllocNoRead(4 + body, 4, &h);
    if (!mem)
        return;
    memcpy(mem, &head, 4);
    z.ReadBytes(mem + 4, body);
    slot->v = h;
    if (!size)
        return;
    uint32_t *frames = (uint32_t *)(mem + 4);
    if (*frames == 0xFFFFFFFFu || *frames == 0xFFFFFFFEu)
    {
        uint32_t fh = 0;
        z.AllocRead(4 * (size + 1u), 4, &fh);
        *frames = fh;
    }
    else if (*frames)
        z.ConvertOffsetToPointer(frames);
}

// ---- fx visuals: what an element draws depends on its type
static void LoadFxElemVisuals(Zone &z, int elemType, FxElemVisuals *v)
{
#ifdef T4ZONE_TRACE
    {
        char key[48];
        snprintf(key, sizeof(key), "FxElemVisuals.type%d", elemType);
        T4_TRACE(z, key, v->material.v);
    }
#endif
    switch (elemType)
    {
    // WaW numbering (one past CoD4 from the trail on): 0 billboard, 1 oriented, 2 rotated, 3 tail, 4 trail, 5 cloud,
    // 6 model, 7 omni light, 8 spot light, 9 sound, 10 decal (markArray, handled by the spec), 11 runner
    case 6: // model
    {
        T4Ptr<XModel> *s = &v->model;
        XModel *p = nullptr;
        (void)p;
        if (s->v == 0xFFFFFFFFu || s->v == 0xFFFFFFFEu)
        {
            z.Push(BLOCK_TEMP);
            uint32_t *ins = s->v == 0xFFFFFFFEu ? z.InsertPointer() : nullptr;
            uint32_t h = 0;
            XModel *d = (XModel *)z.AllocRead(sizeof(XModel), 4, &h);
            s->v = h;
            z.Push(BLOCK_VIRTUAL);
            if (d)
                Load_XModel(z, d, 1);
            z.Pop();
            if (ins)
                *ins = h;
            z.Pop();
        }
        else if (s->v)
            z.ConvertOffsetToAlias(&s->v);
        z.RegisterAliasSlot(s);
        break;
    }
    case 7: // omni light
    case 8: // spot light
        break;
    case 9: // sound
        z.LoadXString(&v->soundName);
        break;
    case 11: // runner
        z.LoadXString(&v->effectDef.name);
        break;
    default: // material
    {
        T4Ptr<Material> *s = &v->material;
        if (s->v == 0xFFFFFFFFu || s->v == 0xFFFFFFFEu)
        {
            z.Push(BLOCK_TEMP);
            uint32_t *ins = s->v == 0xFFFFFFFEu ? z.InsertPointer() : nullptr;
            uint32_t h = 0;
            Material *d = (Material *)z.AllocRead(sizeof(Material), 4, &h);
            s->v = h;
            z.Push(BLOCK_VIRTUAL);
            if (d)
                Load_Material(z, d, 1);
            z.Pop();
            if (ins)
                *ins = h;
            z.Pop();
        }
        else if (s->v)
            z.ConvertOffsetToAlias(&s->v);
        z.RegisterAliasSlot(s);
        break;
    }
    }
}

static void Custom_FxElemDef_visuals_array(Zone &z, FxElemDef *p, T4Ptr<FxElemVisuals> *slot)
{
    if (!slot->v)
        return;
    if (slot->v != 0xFFFFFFFFu && slot->v != 0xFFFFFFFEu)
    {
        z.ConvertOffsetToPointer(&slot->v);
        return;
    }
    uint32_t h = 0;
    FxElemVisuals *arr = (FxElemVisuals *)z.AllocRead(sizeof(FxElemVisuals) * p->visualCount, 4, &h);
    slot->v = h;
    for (int i = 0; arr && i < p->visualCount && !z.failed(); ++i)
        LoadFxElemVisuals(z, p->elemType, &arr[i]);
}

static void Custom_FxElemDef_visuals_instance(Zone &z, FxElemDef *p, FxElemVisuals *v)
{
    LoadFxElemVisuals(z, p->elemType, v);
}

// WaW streams each accuracy graph as its name followed by its knots (graph 0, then graph 1), not all names first.
static void Custom_WeaponDef_accuracyGraphName(Zone &z, WeaponDef *p, T4Ptr<const char> *slot)
{
    const int i = (int)(slot - p->accuracyGraphName);
    z.LoadXString(slot);
    T4Ptr<float[2]> *k = &p->accuracyGraphKnots[i];
    if (k->v == 0xFFFFFFFFu || k->v == 0xFFFFFFFEu)
    {
        uint32_t *ins = k->v == 0xFFFFFFFEu ? z.InsertPointer() : nullptr;
        uint32_t h = 0;
        const uint32_t n = (uint32_t)p->accuracyGraphKnotCount[i];
        T4_TRACE(z, "WeaponDef.accuracyGraphKnots", n);
        z.AllocRead(8 * n, T4_ALIGN("WeaponDef.accuracyGraphKnots", 4), &h);
        k->v = h;
        if (ins)
            *ins = h;
    }
    else if (k->v)
        z.ConvertOffsetToPointer(&k->v);
}
