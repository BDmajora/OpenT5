// World at War model and animation import.

#include "t4_convert_internal.h"

#include <algorithm>
#include <cstring>

#include <database/database.h>
#include <database/db_registry.h>
#include <xanim/dobj.h>
#include <xanim/xanim.h>
#include <xanim/xmodel.h>

namespace t4conv
{
namespace
{
XAnimDeltaPart *ConvertDelta(Conv &c, const t4::XAnimParts &parts, const t4::XAnimDeltaPart &src)
{
    auto *dst = c.Alloc<XAnimDeltaPart>();
    const size_t indexWidth = parts.numframes < 256 ? 1 : 2;

    if (const auto *trans = c.Resolve(src.trans))
    {
        const size_t indexBytes = trans->size ? (trans->size + 1u) * indexWidth : 0;
        constexpr size_t indexOffset = offsetof(XAnimPartTrans, u.frames.indices);
        auto *storage = c.Alloc<unsigned char>(std::max(sizeof(XAnimPartTrans), indexOffset + indexBytes));
        auto *out = reinterpret_cast<XAnimPartTrans *>(storage);
        dst->trans = out;
        out->size = trans->size;
        out->smallTrans = trans->smallTrans;
        if (trans->size)
        {
            const auto &frames = trans->u.frames;
            memcpy(out->u.frames.mins, frames.mins, sizeof(frames.mins));
            memcpy(out->u.frames.size, frames.size, sizeof(frames.size));
            if (trans->smallTrans)
                out->u.frames.frames._1 = c.Resolve(frames.frames._1);
            else
                out->u.frames.frames._2 = c.Resolve(frames.frames._2);
            memcpy(storage + indexOffset, &frames.indices, indexBytes);
        }
        else
            memcpy(out->u.frame0, trans->u.frame0, sizeof(out->u.frame0));
    }
    if (const auto *quat = c.Resolve(src.quat))
    {
        const size_t indexBytes = quat->size ? (quat->size + 1u) * indexWidth : 0;
        constexpr size_t indexOffset = offsetof(XAnimDeltaPartQuat, u.frames.indices);
        auto *storage = c.Alloc<unsigned char>(std::max(sizeof(XAnimDeltaPartQuat), indexOffset + indexBytes));
        auto *out = reinterpret_cast<XAnimDeltaPartQuat *>(storage);
        dst->quat = out;
        out->size = quat->size;
        if (quat->size)
        {
            out->u.frames.frames = c.Resolve(quat->u.frames.frames);
            memcpy(storage + indexOffset, &quat->u.frames.indices, indexBytes);
        }
        else
            memcpy(out->u.frame0, quat->u.frame0, sizeof(out->u.frame0));
    }
    return dst;
}

XSurfaceCollisionTree *ConvertCollisionTree(Conv &c, t4::T4Ptr<t4::XSurfaceCollisionTree> ptr)
{
    const auto *src = c.Resolve(ptr);
    if (!src)
        return nullptr;
    if (auto *cached = c.Memo<XSurfaceCollisionTree>(ptr.v))
        return static_cast<XSurfaceCollisionTree *>(cached);
    auto *dst = c.Alloc<XSurfaceCollisionTree>();
    memcpy(dst->trans, src->trans, sizeof(dst->trans));
    memcpy(dst->scale, src->scale, sizeof(dst->scale));
    dst->nodeCount = src->nodeCount;
    dst->nodes = c.Same<XSurfaceCollisionNode>(src->nodes);
    dst->leafCount = src->leafCount;
    dst->leafs = c.Same<XSurfaceCollisionLeaf>(src->leafs);
    return c.Remember(ptr.v, dst);
}

void MarkSurfaceBone(XSurface &surface, unsigned int boneOffset)
{
    const unsigned int bone = boneOffset / sizeof(DObjSkelMat);
    if (bone < DOBJ_MAX_PARTS)
        surface.partBits[bone >> 5] |= 0x80000000u >> (bone & 31);
}

void ConvertSurface(Conv &c, const t4::XSurface &src, XSurface &dst)
{
    dst.tileMode = static_cast<unsigned char>(src.tileMode);
    dst.vertListCount = static_cast<unsigned char>(src.vertListCount);
    if (src.deformed)
        dst.flags = XSURFACE_FLAG_DEFORMED | XSURFACE_FLAG_SKINNED;
    else if (dst.vertListCount != 1)
        dst.flags = XSURFACE_FLAG_SKINNED;
    dst.vertCount = src.vertCount;
    dst.triCount = src.triCount;
    dst.baseTriIndex = src.baseTriIndex;
    dst.baseVertIndex = src.baseVertIndex;
    dst.triIndices = c.Resolve(src.triIndices);
    memcpy(dst.vertInfo.vertCount, src.vertInfo.vertCount, sizeof(src.vertInfo.vertCount));
    dst.vertInfo.vertsBlend = c.Resolve(src.vertInfo.vertsBlend);
    dst.verts0 = c.Same<GfxPackedVertex>(src.verts0);
    if (const auto *lists = c.Resolve(src.vertList))
    {
        dst.vertList = c.Alloc<XRigidVertList>(dst.vertListCount);
        for (unsigned int i = 0; i < dst.vertListCount; ++i)
        {
            const auto &in = lists[i];
            dst.vertList[i] = {in.boneOffset, in.vertCount, in.triOffset, in.triCount,
                               ConvertCollisionTree(c, in.collisionTree)};
            MarkSurfaceBone(dst, in.boneOffset);
        }
    }
    // The imported masks can omit bones used by the vertex weights. The
    // renderer only computes skinning matrices for bones in these masks.
    if (const auto *blend = dst.vertInfo.vertsBlend)
    {
        for (int extraWeights = 0; extraWeights < 4; ++extraWeights)
        {
            const int stride = 1 + 2 * extraWeights;
            for (int vertex = 0; vertex < dst.vertInfo.vertCount[extraWeights]; ++vertex, blend += stride)
            {
                MarkSurfaceBone(dst, blend[0]);
                for (int weight = 0; weight < extraWeights; ++weight)
                    MarkSurfaceBone(dst, blend[1 + 2 * weight]);
            }
        }
    }
}
} // namespace

void ConvertAnim(Conv &c, const t4::XAnimParts &src)
{
    const char *name = c.Str(src.name);
    if (!name || !*name || Conv::Placeholder(name))
        return;

    auto *dst = c.Alloc<XAnimParts>();
    dst->name = name;
    dst->dataByteCount = src.dataByteCount;
    dst->dataShortCount = src.dataShortCount;
    dst->dataIntCount = src.dataIntCount;
    dst->randomDataByteCount = src.randomDataByteCount;
    dst->randomDataShortCount = src.randomDataShortCount;
    dst->randomDataIntCount = src.randomDataIntCount;
    dst->numframes = src.numframes;
    dst->bLoop = src.bLoop;
    dst->bDelta = src.bDelta;
    memcpy(dst->boneCount, src.boneCount, sizeof(dst->boneCount));
    dst->notifyCount = static_cast<unsigned char>(src.notifyCount);
    dst->assetType = static_cast<unsigned char>(src.assetType);
    dst->isDefault = src.isDefault;
    dst->indexCount = src.indexCount;
    dst->framerate = src.framerate;
    dst->frequency = src.frequency;
    dst->dataByte = c.Same<unsigned char>(src.dataByte);
    dst->dataShort = c.Resolve(src.dataShort);
    dst->dataInt = c.Resolve(src.dataInt);
    dst->randomDataShort = c.Resolve(src.randomDataShort);
    dst->randomDataByte = c.Same<unsigned char>(src.randomDataByte);
    dst->randomDataInt = c.Resolve(src.randomDataInt);
    dst->indices.data = c.ResolveRaw(src.numframes < 256 ? src.indices._1.v : src.indices._2.v);

    if (const auto *names = c.Resolve(src.names))
    {
        dst->names = c.Alloc<uint16_t>(dst->boneCount[9]);
        for (unsigned int i = 0; i < dst->boneCount[9]; ++i)
            dst->names[i] = c.ScriptString(names[i]);
    }
    if (const auto *notify = c.Resolve(src.notify))
    {
        dst->notify = c.Alloc<XAnimNotifyInfo>(dst->notifyCount);
        for (unsigned int i = 0; i < dst->notifyCount; ++i)
        {
            dst->notify[i].name = c.ScriptString(notify[i].name);
            dst->notify[i].time = notify[i].time;
        }
    }
    if (const auto *delta = c.Resolve(src.deltaPart))
        dst->deltaPart = ConvertDelta(c, src, *delta);
    c.Link(ASSET_TYPE_XANIMPARTS, dst, name);
}

::XModel *Conv::Model(t4::T4Ptr<t4::XModel> ptr)
{
    if (!ptr.v)
        return nullptr;
    if (void *done = Memo<::XModel>(ptr.v))
        return (::XModel *)done;
    const t4::XModel *src = Resolve(ptr);
    if (!src)
        return nullptr;
    const char *name = Str(src->name);
    if (!name || !*name)
        return nullptr;
    if (const char *real = Placeholder(name))
    {
        auto *found = FindExisting(ASSET_TYPE_XMODEL, real).model;
        if (!found)
        {
            found = FindOrDefault(ASSET_TYPE_XMODEL, real).model;
            pendingDefaults.emplace_back(ASSET_TYPE_XMODEL, real);
        }
        return Remember(ptr.v, found);
    }

    auto *dst = Alloc<::XModel>();
    dst->name = name;
    dst->numBones = static_cast<unsigned char>(src->numBones);
    dst->numRootBones = static_cast<unsigned char>(src->numRootBones);
    dst->numsurfs = static_cast<unsigned char>(src->numsurfs);
    dst->lodRampType = static_cast<unsigned char>(src->lodRampType);
    dst->parentList = Same<unsigned char>(src->parentList);
    dst->quats = Resolve(src->quats);
    dst->trans = Resolve(src->trans);
    dst->partClassification = Same<unsigned char>(src->partClassification);
    dst->baseMat = Same<DObjAnimMat>(src->baseMat);
    dst->numLods = src->numLods;
    dst->collLod = src->collLod;
    dst->contents = src->contents;
    dst->radius = src->radius;
    memcpy(dst->mins, src->mins, sizeof(dst->mins));
    memcpy(dst->maxs, src->maxs, sizeof(dst->maxs));
    dst->memUsage = src->memUsage;
    dst->bad = src->bad;
    dst->physPreset = Preset(src->physPreset);
    for (size_t i = 0; i < std::size(src->lodInfo); ++i)
    {
        const auto &in = src->lodInfo[i];
        auto &out = dst->lodInfo[i];
        out.dist = in.dist;
        out.numsurfs = in.numsurfs;
        out.surfIndex = in.surfIndex;
        out.lod = static_cast<unsigned char>(in.lod);
    }
    if (const auto *names = Resolve(src->boneNames))
    {
        dst->boneNames = Alloc<uint16_t>(dst->numBones);
        for (unsigned int i = 0; i < dst->numBones; ++i)
            dst->boneNames[i] = ScriptString(names[i]);
    }
    if (const auto *bones = Resolve(src->boneInfo))
    {
        dst->boneInfo = Alloc<XBoneInfo>(dst->numBones);
        for (unsigned int i = 0; i < dst->numBones; ++i)
        {
            memcpy(dst->boneInfo[i].bounds, bones[i].bounds, sizeof(bones[i].bounds));
            memcpy(dst->boneInfo[i].offset, bones[i].offset, sizeof(bones[i].offset));
            dst->boneInfo[i].radiusSquared = bones[i].radiusSquared;
        }
    }
    if (const auto *surfaces = Resolve(src->surfs))
    {
        dst->surfs = Alloc<XSurface>(dst->numsurfs);
        for (unsigned int i = 0; i < dst->numsurfs; ++i)
            ConvertSurface(*this, surfaces[i], dst->surfs[i]);
        for (auto &lod : dst->lodInfo)
        {
            const unsigned int end = std::min<unsigned int>(lod.surfIndex + lod.numsurfs, dst->numsurfs);
            for (unsigned int i = lod.surfIndex; i < end; ++i)
                for (size_t word = 0; word < std::size(lod.partBits); ++word)
                    lod.partBits[word] |= dst->surfs[i].partBits[word];
        }
    }
    if (const auto *materials = Resolve(src->materialHandles))
    {
        dst->materialHandles = Alloc<::Material *>(dst->numsurfs);
        for (unsigned int i = 0; i < dst->numsurfs; ++i)
            dst->materialHandles[i] = MaterialPtr(materials[i]);
    }
    if (const auto *surfaces = Resolve(src->collSurfs))
    {
        dst->numCollSurfs = src->numCollSurfs;
        dst->collSurfs = Alloc<XModelCollSurf_s>(dst->numCollSurfs);
        for (int i = 0; i < dst->numCollSurfs; ++i)
        {
            const auto &in = surfaces[i];
            auto &out = dst->collSurfs[i];
            out.collTris = Same<XModelCollTri_s>(in.collTris);
            out.numCollTris = in.numCollTris;
            memcpy(out.mins, in.mins, sizeof(out.mins));
            memcpy(out.maxs, in.maxs, sizeof(out.maxs));
            out.boneIdx = in.boneIdx;
            out.contents = in.contents;
            out.surfFlags = in.surfFlags;
        }
    }
    const auto *bounds = Resolve(src->streamInfo.highMipBounds);
    dst->streamInfo.highMipBounds = Alloc<XModelHighMipBounds>(dst->numsurfs);
    for (unsigned int i = 0; i < dst->numsurfs; ++i)
    {
        auto &out = dst->streamInfo.highMipBounds[i];
        const float *mins = bounds ? bounds[i].mins : dst->mins;
        const float *maxs = bounds ? bounds[i].maxs : dst->maxs;
        for (unsigned int axis = 0; axis < 3; ++axis)
        {
            out.center[axis] = (mins[axis] + maxs[axis]) * 0.5f;
            const float halfSize = maxs[axis] - out.center[axis];
            out.himipRadiusSq += halfSize * halfSize;
        }
    }
    return Remember(ptr.v, Link(ASSET_TYPE_XMODEL, dst, name).model);
}
} // namespace t4conv
