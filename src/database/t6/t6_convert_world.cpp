// mod (T6 maps): Black Ops II world assets -> engine assets: the collision map (clipMap_t), the common world (primary
// lights), the path network (GameWorldMp -> the engine's GameWorldSp: Zombies maps run on the SP game code) and the
// map entities (the map's MapEnts plus a game mode's AddonMapEnts, appended).
//
// What changed between the games, and how it is filled:
//   - Black Ops II grouped planes, materials, brush sides, leaf brushes, brush verts, collision uinds and brushes into
//     ClipInfo (clipMap_t::info; every brush model of the retail maps uses that one); materials became
//     ClipMaterial {name, surfaceFlags, contentFlags} where the engine keeps dmaterial_t {char name[64], ...}
//   - collision partitions lost their borders (CollisionBorder) and the map its leaf surface list: none here
//   - cmodel_t gained a ClipInfo pointer; static models a contents mask; path links a flags byte and a fifth bad
//     place counter; path nodes lost the chain data (chainNodeCount 0: the engine builds no chains then)
//   - node types: Black Ops II replaced NODE_COVER_WIDE_RIGHT/LEFT (8, 9) with NODE_COVER_PILLAR (8), NODE_AMBUSH (9)
//     and NODE_EXPOSED (0xA); the engine has pillar at 0xA and neither ambush nor exposed (both are plain path nodes
//     to its AI)
//   - primary lights: the engine's per-light shading constants as the World at War converter fills them
#include <cstring>
#include <string>

#include "t6_convert_internal.h"

#include <clientscript/cscr_stringlist.h>
#include <DynEntity/DynEntity_client.h>
#include <DynEntity/DynEntity_coll.h>
#include <DynEntity/DynEntity_load_obj.h>
#include <game/g_bsp.h>
#include <game/pathnode.h>
#include <gfx_d3d/r_material.h>
#include <physics/phys_colgeom.h>
#include <physics/physconstraints_load_obj.h>
#include <qcommon/cm_load_obj.h>
#include <qcommon/cm_staticmodel.h>
#include <qcommon/cm_trace.h>
#include <qcommon/com_bsp.h>
#include <qcommon/common.h>

namespace t6conv
{
namespace
{
DynEntityDef *ConvertDynEntDefs(Conv &c, t6::T6Ptr<t6::DynEntityDef> ptr, unsigned int count)
{
    const t6::DynEntityDef *src = c.Resolve(ptr);
    if (!src || !count)
        return nullptr;
    auto *dst = c.Alloc<DynEntityDef>(count);
    for (unsigned int i = 0; i < count; ++i)
    {
        const t6::DynEntityDef &s = src[i];
        DynEntityDef &d = dst[i];
        d.type = (DynEntityType)s.type;
        static_assert(sizeof(d.pose) == sizeof(s.pose), "placement");
        memcpy(&d.pose, &s.pose, sizeof(d.pose));
        d.xModel = c.Model(s.xModel);
        d.destroyedxModel = c.Model(s.destroyedxModel);
        d.brushModel = s.brushModel;
        d.physicsBrushModel = s.physicsBrushModel;
        d.destroyFx = c.Fx(s.destroyFx);
        d.destroySound = s.destroySound;
        d.destroyPieces = nullptr;
        d.physPreset = c.Preset(s.physPreset);
        for (int k = 0; k < 4; ++k)
            d.physConstraints[k] = s.physConstraints[k];
        d.health = s.health;
        d.flags = s.flags;
        d.contents = s.contents;
        d.targetname = c.ScriptString(s.targetname);
        d.target = c.ScriptString(s.target);
    }
    return dst;
}

PhysConstraint *ConvertConstraints(Conv &c, t6::T6Ptr<t6::PhysConstraint> ptr, int count)
{
    const t6::PhysConstraint *src = c.Resolve(ptr);
    if (!src || count <= 0)
        return nullptr;
    auto *dst = c.Alloc<PhysConstraint>(count);
    for (int i = 0; i < count; ++i)
    {
        const t6::PhysConstraint &s = src[i];
        PhysConstraint &d = dst[i];
        d.targetname = c.ScriptString(s.targetname);
        d.type = (ConstraintType)s.type;
        d.attach_point_type1 = (AttachPointType)s.attach_point_type1;
        d.target_index1 = s.target_index1;
        d.target_ent1 = s.target_ent1;
        d.target_bone1 = c.Str(s.target_bone1);
        d.attach_point_type2 = (AttachPointType)s.attach_point_type2;
        d.target_index2 = s.target_index2;
        d.target_ent2 = s.target_ent2;
        d.target_bone2 = c.Str(s.target_bone2);
        memcpy(d.offset, &s.offset, sizeof(float) * 12); // offset, pos, pos2, dir
        d.flags = s.flags;
        d.timeout = s.timeout;
        d.min_health = s.min_health;
        d.max_health = s.max_health;
        d.distance = s.distance;
        d.damp = s.damp;
        d.power = s.power;
        memcpy(d.scale, &s.scale, sizeof(d.scale));
        d.spin_scale = s.spin_scale;
        d.minAngle = s.minAngle;
        d.maxAngle = s.maxAngle;
        d.material = c.MaterialPtr(s.material);
        d.constraintHandle = 0;
        d.rope_index = -1;
        for (int k = 0; k < 4; ++k)
            d.centity_num[k] = -1;
    }
    return dst;
}

int NodeType(int t6Type)
{
    switch (t6Type)
    {
    case 8: return NODE_COVER_PILLAR;
    case 9:  // ambush
    case 10: // exposed
        return NODE_PATHNODE;
    default: return t6Type;
    }
}

unsigned int NodeTypeMask(unsigned int t6Mask)
{
    unsigned int out = 0;
    for (int t = 0; t < 0x15; ++t)
        if (t6Mask & (1u << t))
            out |= 1u << NodeType(t);
    return out | (t6Mask & ~((1u << 0x15) - 1)); // flags above the types stay
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------
// collision

void ConvertClipMap(Conv &c, const t6::clipMap_t *src)
{
    const t6::ClipInfo &info = src->info;
    if (src->pInfo.v && src->pInfo.v != 0)
        if (const t6::ClipInfo *p = c.Resolve(src->pInfo); p && p != &info && p->numBrushes)
            c.Warn("clipmap: a second ClipInfo (%u brushes) is ignored", p->numBrushes);
    for (unsigned int i = 0; i < src->numSubModels; ++i)
        if (const t6::cmodel_t *cm = c.Resolve(src->cmodels))
            if (cm[i].info.v && c.Resolve(cm[i].info) != &info)
            {
                c.Warn("clipmap: brush model %u has its own ClipInfo; its brushes are not converted", i);
                break;
            }

    auto *dst = c.Alloc<clipMap_t>();
    dst->name = c.BspName();
    dst->isInUse = src->isInUse;
    dst->planeCount = info.planeCount;
    dst->planes = c.Same<cplane_s>(info.planes);

    dst->numStaticModels = src->numStaticModels;
    if (const t6::cStaticModel_s *sm = c.Resolve(src->staticModelList))
    {
        dst->staticModelList = c.Alloc<cStaticModel_s>(src->numStaticModels);
        for (unsigned int i = 0; i < src->numStaticModels; ++i)
        {
            cStaticModel_s &d = dst->staticModelList[i];
            d.writable.nextModelInWorldSector = sm[i].writable.nextModelInWorldSector;
            d.xmodel = c.Model(sm[i].xmodel);
            memcpy(d.origin, &sm[i].origin, sizeof(float) * (3 + 9 + 3 + 3)); // origin, invScaledAxis, absmin, absmax
        }
    }

    // materials: name inline
    dst->numMaterials = info.numMaterials;
    if (const t6::ClipMaterial *mats = c.Resolve(info.materials))
    {
        dst->materials = c.Alloc<dmaterial_t>(info.numMaterials);
        for (unsigned int i = 0; i < info.numMaterials; ++i)
        {
            const char *name = c.Str(mats[i].name);
            strncpy(dst->materials[i].material, name ? name : "", sizeof(dst->materials[i].material) - 1);
            dst->materials[i].surfaceFlags = mats[i].surfaceFlags;
            dst->materials[i].contentFlags = mats[i].contentFlags;
        }
    }

    dst->numBrushSides = info.numBrushSides;
    if (const t6::cbrushside_t *sides = c.Resolve(info.brushsides))
    {
        dst->brushsides = c.Alloc<cbrushside_t>(info.numBrushSides);
        for (unsigned int i = 0; i < info.numBrushSides; ++i)
        {
            dst->brushsides[i].plane = (cplane_s *)c.ResolveRaw(sides[i].plane.v);
            dst->brushsides[i].cflags = sides[i].cflags;
            dst->brushsides[i].sflags = sides[i].sflags;
        }
    }

    dst->numNodes = src->numNodes;
    if (const t6::cNode_t *nodes = c.Resolve(src->nodes))
    {
        dst->nodes = c.Alloc<cNode_t>(src->numNodes);
        for (unsigned int i = 0; i < src->numNodes; ++i)
        {
            dst->nodes[i].plane = (cplane_s *)c.ResolveRaw(nodes[i].plane.v);
            dst->nodes[i].children[0] = nodes[i].children[0];
            dst->nodes[i].children[1] = nodes[i].children[1];
        }
    }
    dst->numLeafs = src->numLeafs;
    dst->leafs = c.Same<cLeaf_s>(src->leafs);

    dst->leafbrushNodesCount = info.leafbrushNodesCount;
    if (const t6::cLeafBrushNode_s *lbn = c.Resolve(info.leafbrushNodes))
    {
        dst->leafbrushNodes = c.Alloc<cLeafBrushNode_s>(info.leafbrushNodesCount);
        for (unsigned int i = 0; i < info.leafbrushNodesCount; ++i)
        {
            cLeafBrushNode_s &d = dst->leafbrushNodes[i];
            d.axis = (unsigned char)lbn[i].axis;
            d.leafBrushCount = lbn[i].leafBrushCount;
            d.contents = lbn[i].contents;
            if (lbn[i].leafBrushCount > 0)
                d.data.leaf.brushes = (unsigned __int16 *)c.ResolveRaw(lbn[i].data.leaf.brushes.v);
            else
            {
                d.data.children.dist = lbn[i].data.children.dist;
                d.data.children.range = lbn[i].data.children.range;
                d.data.children.childOffset[0] = lbn[i].data.children.childOffset[0];
                d.data.children.childOffset[1] = lbn[i].data.children.childOffset[1];
            }
        }
    }
    dst->numLeafBrushes = info.numLeafBrushes;
    dst->leafbrushes = (unsigned __int16 *)c.ResolveRaw(info.leafbrushes.v);
    dst->numLeafSurfaces = 0;
    dst->leafsurfaces = nullptr;
    dst->vertCount = src->vertCount;
    dst->verts = (float(*)[3])c.ResolveRaw(src->verts.v);
    dst->numBrushVerts = info.numBrushVerts;
    dst->brushVerts = (float(*)[3])c.ResolveRaw(info.brushVerts.v);
    dst->nuinds = info.nuinds;
    dst->uinds = (unsigned __int16 *)c.ResolveRaw(info.uinds.v);
    dst->triCount = src->triCount;
    dst->triIndices = (unsigned __int16 *)c.ResolveRaw(src->triIndices.v);
    dst->triEdgeIsWalkable = (unsigned __int8 *)c.ResolveRaw(src->triEdgeIsWalkable.v);
    dst->borderCount = 0;
    dst->borders = nullptr;
    dst->partitionCount = src->partitionCount;
    if (const t6::CollisionPartition *parts = c.Resolve(src->partitions))
    {
        dst->partitions = c.Alloc<CollisionPartition>(src->partitionCount);
        for (int i = 0; i < src->partitionCount; ++i)
        {
            CollisionPartition &d = dst->partitions[i];
            d.triCount = (unsigned char)parts[i].triCount;
            d.borderCount = 0;
            d.firstTri = parts[i].firstTri;
            d.nuinds = parts[i].nuinds;
            d.fuind = parts[i].fuind;
            d.borders = nullptr;
        }
    }
    dst->aabbTreeCount = src->aabbTreeCount;
    dst->aabbTrees = c.Same<CollisionAabbTree>(src->aabbTrees);

    dst->numSubModels = src->numSubModels;
    if (const t6::cmodel_t *cm = c.Resolve(src->cmodels))
    {
        dst->cmodels = c.Alloc<cmodel_t>(src->numSubModels);
        for (unsigned int i = 0; i < src->numSubModels; ++i)
        {
            memcpy(dst->cmodels[i].mins, &cm[i].mins, sizeof(float) * 7); // mins, maxs, radius
            static_assert(sizeof(cLeaf_s) == sizeof(t6::cLeaf_s), "leaf");
            memcpy(&dst->cmodels[i].leaf, &cm[i].leaf, sizeof(cLeaf_s));
        }
    }

    dst->numBrushes = info.numBrushes;
    if (const t6::cbrush_t *brushes = (const t6::cbrush_t *)c.ResolveRaw(info.brushes.v))
    {
        dst->brushes = c.Alloc<cbrush_t>(info.numBrushes);
        for (unsigned int i = 0; i < info.numBrushes; ++i)
        {
            const t6::cbrush_t &s = brushes[i];
            cbrush_t &d = dst->brushes[i];
            memcpy(d.mins, &s.mins, sizeof(d.mins));
            d.contents = s.contents;
            memcpy(d.maxs, &s.maxs, sizeof(d.maxs));
            d.numsides = s.numsides;
            const long side = c.IndexIn<t6::cbrushside_t>(s.sides.v, info.brushsides.v, info.numBrushSides);
            d.sides = side >= 0 ? &dst->brushsides[side] : nullptr;
            if (s.numsides && side < 0)
                c.Warn("clipmap: brush %u sides are outside the side array", i);
            memcpy(d.axial_cflags, s.axial_cflags, sizeof(d.axial_cflags));
            memcpy(d.axial_sflags, s.axial_sflags, sizeof(d.axial_sflags));
            d.numverts = s.numverts;
            d.verts = (float(*)[3])c.ResolveRaw(s.verts.v);
        }
    }
    dst->numClusters = src->numClusters;
    dst->clusterBytes = src->clusterBytes;
    dst->visibility = (unsigned __int8 *)c.ResolveRaw(src->visibility.v);
    dst->vised = src->vised;
    if (const t6::MapEnts *ents = c.Resolve(src->mapEnts))
    {
        auto *me = c.Alloc<MapEnts>();
        me->name = c.BspName();
        me->entityString = (char *)c.Str(ents->entityString);
        me->numEntityChars = ents->numEntityChars;
        dst->mapEnts = me;
        c.Link(ASSET_TYPE_MAP_ENTS, me, me->name);
    }
    if (src->box_brush.v)
    {
        const long b = c.IndexIn<t6::cbrush_t>(src->box_brush.v, info.brushes.v, info.numBrushes);
        if (b >= 0)
            dst->box_brush = &dst->brushes[b];
        else if (const t6::cbrush_t *bb = c.Resolve(src->box_brush))
        {
            dst->box_brush = c.Alloc<cbrush_t>();
            memcpy(dst->box_brush->mins, &bb->mins, sizeof(bb->mins));
            dst->box_brush->contents = bb->contents;
            memcpy(dst->box_brush->maxs, &bb->maxs, sizeof(bb->maxs));
        }
    }
    memcpy(dst->box_model.mins, &src->box_model.mins, sizeof(float) * 7);
    memcpy(&dst->box_model.leaf, &src->box_model.leaf, sizeof(cLeaf_s));

    dst->originalDynEntCount = src->originalDynEntCount;
    for (int k = 0; k < 4; ++k)
        dst->dynEntCount[k] = src->dynEntCount[k];
    for (int k = 0; k < 2; ++k)
    {
        const unsigned int n = src->dynEntCount[k];
        dst->dynEntDefList[k] = ConvertDynEntDefs(c, src->dynEntDefList[k], n);
        dst->dynEntPoseList[k] = c.Same<DynEntityPose>(src->dynEntPoseList[k]);
        dst->dynEntClientList[k] = c.Same<DynEntityClient>(src->dynEntClientList[k]);
        dst->dynEntServerList[k] = c.Same<DynEntityServer>(src->dynEntServerList[k]);
    }
    for (int k = 0; k < 4; ++k)
        dst->dynEntCollList[k] = c.Same<DynEntityColl>(src->dynEntCollList[k]);
    dst->num_constraints = src->num_constraints;
    dst->constraints = ConvertConstraints(c, src->constraints, src->num_constraints);
    // ropes are runtime state the engine builds from the constraints (rope_t has the same layout)
    dst->max_ropes = src->max_ropes;
    dst->ropes = src->max_ropes ? c.Alloc<rope_t>(src->max_ropes) : nullptr;
    dst->checksum = src->checksum;
    c.Link(ASSET_TYPE_CLIPMAP_PVS, dst, dst->name);
}

// ---------------------------------------------------------------------------------------------------------------
// common world

void ConvertComWorld(Conv &c, const t6::ComWorld *src)
{
    auto *dst = c.Alloc<ComWorld>();
    dst->name = c.BspName();
    dst->isInUse = src->isInUse;
    dst->primaryLightCount = src->primaryLightCount;
    if (const t6::ComPrimaryLight *pl = c.Resolve(src->primaryLights))
    {
        dst->primaryLights = c.Alloc<ComPrimaryLight>(src->primaryLightCount);
        for (unsigned int i = 0; i < src->primaryLightCount; ++i)
        {
            const t6::ComPrimaryLight &s = pl[i];
            ComPrimaryLight &d = dst->primaryLights[i];
            d.type = (unsigned char)s.type;
            d.canUseShadowMap = (unsigned char)s.canUseShadowMap;
            d.exponent = (unsigned char)s.exponent;
            d.priority = s.priority;
            d.cullDist = s.cullDist;
            memcpy(d.color, &s.color, sizeof(d.color));
            memcpy(d.dir, &s.dir, sizeof(d.dir));
            memcpy(d.origin, &s.origin, sizeof(d.origin));
            d.radius = s.radius;
            d.cosHalfFovOuter = s.cosHalfFovOuter;
            d.cosHalfFovInner = s.cosHalfFovInner;
            d.cosHalfFovExpanded = s.cosHalfFovExpanded;
            d.rotationLimit = s.rotationLimit;
            d.translationLimit = s.translationLimit;
            d.mipDistance = s.mipDistance;
            memcpy(d.diffuseColor, &s.diffuseColor, sizeof(d.diffuseColor));
            memcpy(d.specularColor, &s.diffuseColor, sizeof(d.specularColor)); // one colour in Black Ops II
            d.attenuation[0] = s.dAttenuation > 0.0f ? s.dAttenuation : 1.0f;
            d.attenuation[3] = 1.0f;
            memcpy(d.falloff, &s.falloff, sizeof(d.falloff));
            memcpy(d.angle, &s.angle, sizeof(d.angle));
            memcpy(d.aAbB, &s.aAbB, sizeof(d.aAbB));
            memcpy(d.cookieControl0, &s.cookieControl0, sizeof(d.cookieControl0));
            memcpy(d.cookieControl1, &s.cookieControl1, sizeof(d.cookieControl1));
            memcpy(d.cookieControl2, &s.cookieControl2, sizeof(d.cookieControl2));
            d.defName = c.Str(s.defName);
        }
    }
    c.Link(ASSET_TYPE_COMWORLD, dst, dst->name);
}

// ---------------------------------------------------------------------------------------------------------------
// path network

void ConvertGameWorld(Conv &c, const t6::PathData &sp, const char *)
{
    auto *dst = c.Alloc<GameWorldSp>();
    dst->name = c.BspName();
    PathData &dp = dst->path;
    dp.nodeCount = sp.nodeCount;
    const unsigned int allocated = sp.nodeCount + 128; // the zone's spare nodes (G_SpawnPathnodeDynamic)
    if (const t6::pathnode_t *nodes = c.Resolve(sp.nodes))
    {
        dp.nodes = c.Alloc<pathnode_t>(allocated);
        for (unsigned int i = 0; i < sp.nodeCount; ++i)
        {
            const t6::pathnode_constant_t &s = nodes[i].constant;
            pathnode_constant_t &d = dp.nodes[i].constant;
            d.type = (nodeType)NodeType(s.type);
            d.spawnflags = (unsigned short)s.spawnflags;
            d.targetname = c.ScriptString(s.targetname);
            d.script_linkName = c.ScriptString(s.script_linkName);
            d.script_noteworthy = c.ScriptString(s.script_noteworthy);
            d.target = c.ScriptString(s.target);
            d.animscript = c.ScriptString(s.animscript);
            d.animscriptfunc = s.animscriptfunc;
            memcpy(d.vOrigin, &s.vOrigin, sizeof(d.vOrigin));
            d.fAngle = s.fAngle;
            memcpy(d.forward, &s.forward, sizeof(d.forward));
            d.fRadius = s.fRadius;
            d.minUseDistSq = s.minUseDistSq;
            d.wOverlapNode[0] = s.wOverlapNode[0];
            d.wOverlapNode[1] = s.wOverlapNode[1];
            d.wChainId = -1;
            d.wChainDepth = 0;
            d.wChainParent = -1;
            d.totalLinkCount = s.totalLinkCount;
            if (const t6::pathlink_s *links = c.Resolve(s.Links))
            {
                d.Links = c.Alloc<pathlink_s>(s.totalLinkCount);
                for (unsigned int k = 0; k < s.totalLinkCount; ++k)
                {
                    d.Links[k].fDist = links[k].fDist;
                    d.Links[k].nodeNum = links[k].nodeNum;
                    d.Links[k].disconnectCount = (unsigned char)links[k].disconnectCount;
                    d.Links[k].negotiationLink = (unsigned char)links[k].negotiationLink;
                    memcpy(d.Links[k].ubBadPlaceCount, links[k].ubBadPlaceCount, sizeof(d.Links[k].ubBadPlaceCount));
                }
            }
            const t6::pathnode_dynamic_t &sd = nodes[i].dynamic;
            dp.nodes[i].dynamic.wLinkCount = sd.wLinkCount;
            dp.nodes[i].dynamic.wOverlapCount = sd.wOverlapCount;
            dp.nodes[i].dynamic.turretEntNumber = sd.turretEntNumber;
            dp.nodes[i].dynamic.userCount = sd.userCount;
        }
    }
    if (const t6::pathbasenode_t *base = c.Resolve(sp.basenodes))
    {
        dp.basenodes = c.Alloc<pathbasenode_t>(allocated);
        for (unsigned int i = 0; i < sp.nodeCount; ++i)
        {
            memcpy(dp.basenodes[i].vOrigin, &base[i].vOrigin, sizeof(base[i].vOrigin));
            dp.basenodes[i].type = NodeTypeMask(base[i].type);
        }
    }
    else if (dp.nodes)
    {
        // a runtime block in Black Ops II (filled by its loader): the origins and type bits of the nodes
        dp.basenodes = c.Alloc<pathbasenode_t>(allocated);
        for (unsigned int i = 0; i < sp.nodeCount; ++i)
        {
            memcpy(dp.basenodes[i].vOrigin, dp.nodes[i].constant.vOrigin, sizeof(float) * 3);
            dp.basenodes[i].type = (1u << dp.nodes[i].constant.type) |
                                   ((dp.nodes[i].constant.spawnflags & 1) ? 1u << NODE_NUMTYPES : 0u);
        }
    }
    dp.chainNodeCount = 0;
    dp.chainNodeForNode = nullptr;
    dp.nodeForChainNode = nullptr;
    dp.visBytes = sp.visBytes;
    dp.pathVis = (unsigned __int8 *)c.ResolveRaw(sp.pathVis.v);
    dp.nodeTreeCount = sp.nodeTreeCount;
    if (const t6::pathnode_tree_t *tree = c.Resolve(sp.nodeTree))
    {
        dp.nodeTree = c.Alloc<pathnode_tree_t>(sp.nodeTreeCount);
        for (int i = 0; i < sp.nodeTreeCount; ++i)
        {
            pathnode_tree_t &d = dp.nodeTree[i];
            d.axis = tree[i].axis;
            d.dist = tree[i].dist;
            if (tree[i].axis >= 0)
                for (int k = 0; k < 2; ++k)
                {
                    const long ch = c.IndexIn<t6::pathnode_tree_t>(tree[i].u.child[k].v, sp.nodeTree.v, sp.nodeTreeCount);
                    d.u.child[k] = ch >= 0 ? &dp.nodeTree[ch] : nullptr;
                    if (ch < 0 && tree[i].u.child[k].v)
                        c.Warn("path tree node %d child %d is outside the tree", i, k);
                }
            else
            {
                d.u.s.nodeCount = tree[i].u.s.nodeCount;
                d.u.s.nodes = (unsigned __int16 *)c.ResolveRaw(tree[i].u.s.nodes.v);
            }
        }
    }
    c.Link(ASSET_TYPE_GAMEWORLD_SP, dst, dst->name);
}

// ---------------------------------------------------------------------------------------------------------------
// map entities

void ConvertAddonMapEnts(Conv &c, const t6::AddonMapEnts *src)
{
    // a game mode's entities go after the map's own (its brush models are not merged yet: an entity using one of
    // them is kept, its model reference stays as written)
    const char *text = c.Str(src->entityString);
    if (!text)
        return;
    if (src->numSubModels)
        c.Warn("addon map ents: %u brush models of their own are not merged into the collision map yet",
               src->numSubModels);
    XAssetHeader existing = Conv::FindExisting(ASSET_TYPE_MAP_ENTS, c.BspName());
    std::string merged;
    if (existing.data)
        merged = ((MapEnts *)existing.data)->entityString;
    merged += text;
    char *copy = c.Alloc<char>(merged.size() + 1);
    memcpy(copy, merged.c_str(), merged.size() + 1);
    if (existing.data)
    {
        // the clip map points at this asset: change it in place
        ((MapEnts *)existing.data)->entityString = copy;
        ((MapEnts *)existing.data)->numEntityChars = (int)merged.size() + 1;
        return;
    }
    auto *me = c.Alloc<MapEnts>();
    me->name = c.BspName();
    me->entityString = copy;
    me->numEntityChars = (int)merged.size() + 1;
    c.Link(ASSET_TYPE_MAP_ENTS, me, me->name);
}
} // namespace t6conv
