// mod (T4 maps): World at War world assets -> engine assets: the collision map (clipMap_t), the common world (lights,
// water, burnables), the path network (GameWorldSp) and the renderer's world (GfxWorld).
//
// Most of these structs are the same in both games apart from pointer width; what Black Ops added is filled the way
// its own linker or loader would (or left for the loader, which computes several arrays when the world loads):
//   - collision brush sides carry their material's contents and surface flags instead of a material index; WaW's
//     brush edge / adjacency data (for its own trace code) has no counterpart
//   - path node types: Black Ops inserted NODE_COVER_PILLAR (0xA), the later types moved up by one
//   - primary lights: Black Ops keeps per-light shading constants (diffuse/specular colour, falloff, attenuation)
//   - GfxWorld: the vertex/index/lightmap/probe data moved into GfxWorldDraw; lightmaps are primary + secondary
//     pairs (a third, secondaryB, Black Ops-only, is the secondary again); the sun settings come from the
//     worldspawn entity as Black Ops' BSP loader reads them (R_ParseSunLight)
//   - script strings (target names) are the zone's list indices, turned into engine script strings

#include <cctype>
#include <cmath>
#include <cstring>
#include <string>

#include "t4_convert_internal.h"

#include <clientscript/cscr_stringlist.h>
#include <database/database.h>
#include <database/db_registry.h>
#include <DynEntity/DynEntity_client.h>
#include <DynEntity/DynEntity_coll.h>
#include <DynEntity/DynEntity_load_obj.h>
#include <game/g_bsp.h>
#include <game/pathnode.h>
#include <gfx_d3d/r_bsp.h>
#include <gfx_d3d/r_bsp_load_obj.h>
#include <gfx_d3d/r_buffers.h>
#include <gfx_d3d/r_gfx.h>
#include <gfx_d3d/r_primarylights.h>
#include <gfx_d3d/r_reflection_probe.h>
#include <gfx_d3d/rb_light.h>
#include <physics/phys_colgeom.h>
#include <physics/phys_traverse.h>
#include <physics/physconstraints_load_obj.h>
#include <qcommon/cm_load_obj.h>
#include <qcommon/cm_staticmodel.h>
#include <qcommon/cm_trace.h>
#include <qcommon/com_bsp.h>
#include <qcommon/common.h>

namespace t4conv
{
namespace
{
const char *const kT4TypeNames[t4::ASSET_TYPE_COUNT] = {
    "xmodelpieces", "physpreset", "physconstraints", "destructibledef", "xanim", "xmodel", "material", "techset",
    "image", "sound", "loaded_sound", "clipmap", "clipmap_pvs", "comworld", "gameworld_sp", "gameworld_mp",
    "map_ents", "gfxworld", "lightdef", "ui_map", "font", "menulist", "menu", "localize", "weapon", "snddriverglobals",
    "fx", "impactfx", "aitype", "mptype", "character", "xmodelalias", "rawfile", "stringtable", "packindex",
};
int g_skipped[t4::ASSET_TYPE_COUNT];

// The map's entity string, for the sun settings: the clip map holds it, and comes after the GfxWorld in the zone.
const char *EntityString(Conv &c)
{
    for (const t4::ZoneAsset &a : c.z.assets())
    {
        if (a.type != t4::ASSET_TYPE_CLIPMAP && a.type != t4::ASSET_TYPE_CLIPMAP_PVS)
            continue;
        const t4::clipMap_t *cm = (const t4::clipMap_t *)c.ResolveRaw(a.header);
        const t4::MapEnts *ents = cm ? c.Resolve(cm->mapEnts) : nullptr;
        return ents ? c.Str(ents->entityString) : nullptr;
    }
    return nullptr;
}

template <typename T>
T *Zeroed(Conv &c, size_t count)
{
    return count ? c.Alloc<T>(count) : nullptr;
}

// ---------------------------------------------------------------------------------------------------------------
// collision

DynEntityDef *ConvertDynEntDefs(Conv &c, t4::T4Ptr<t4::DynEntityDef> ptr, unsigned int count)
{
    const t4::DynEntityDef *src = c.Resolve(ptr);
    if (!src || !count)
        return nullptr;
    auto *dst = c.Alloc<DynEntityDef>(count);
    for (unsigned int i = 0; i < count; ++i)
    {
        const t4::DynEntityDef &s = src[i];
        DynEntityDef &d = dst[i];
        d.type = (DynEntityType)s.type;
        memcpy(&d.pose, &s.pose, sizeof(d.pose));
        d.xModel = c.Model(s.xModel);
        d.brushModel = s.brushModel;
        d.physicsBrushModel = s.physicsBrushModel;
        d.destroyFx = c.Fx(s.destroyFx);
        d.destroyPieces = nullptr; // XModelPieces: none in the user's maps
        d.physPreset = c.Preset(s.physPreset);
        for (int k = 0; k < 4; ++k)
            d.physConstraints[k] = s.physConstraints[k] == 0xFF ? -1 : s.physConstraints[k];
        d.health = s.health;
        d.flags = s.flags;
        d.contents = s.contents;
        d.targetname = c.ScriptString(s.targetname);
    }
    return dst;
}

PhysConstraint *ConvertConstraints(Conv &c, t4::T4Ptr<t4::PhysConstraint> ptr, int count)
{
    const t4::PhysConstraint *src = c.Resolve(ptr);
    if (!src || count <= 0)
        return nullptr;
    auto *dst = c.Alloc<PhysConstraint>(count);
    for (int i = 0; i < count; ++i)
    {
        const t4::PhysConstraint &s = src[i];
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
        memcpy(d.offset, s.offset, sizeof(float) * 12); // offset, pos, pos2, dir
        d.flags = s.flags;
        d.timeout = s.timeout;
        d.min_health = s.min_health;
        d.max_health = s.max_health;
        d.distance = s.distance;
        d.damp = s.damp;
        d.power = s.power;
        memcpy(d.scale, s.scale, sizeof(d.scale));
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

void ConvertClipMap(Conv &c, const t4::clipMap_t *src)
{
    auto *dst = c.Alloc<clipMap_t>();
    dst->name = c.Str(src->name);
    dst->isInUse = src->isInUse;
    dst->planeCount = src->planeCount;
    dst->planes = c.Same<cplane_s>(src->planes);

    dst->numStaticModels = src->numStaticModels;
    if (const t4::cStaticModel_s *sm = c.Resolve(src->staticModelList))
    {
        dst->staticModelList = c.Alloc<cStaticModel_s>(src->numStaticModels);
        for (unsigned int i = 0; i < src->numStaticModels; ++i)
        {
            cStaticModel_s &d = dst->staticModelList[i];
            d.writable.nextModelInWorldSector = sm[i].writable.nextModelInWorldSector;
            d.xmodel = c.Model(sm[i].xmodel);
            memcpy(d.origin, sm[i].origin, sizeof(float) * (3 + 9 + 3 + 3));
        }
    }

    dst->numMaterials = src->numMaterials;
    const t4::dmaterial_t *mats = c.Resolve(src->materials);
    dst->materials = c.Same<dmaterial_t>(src->materials);

    // brush sides: their material's flags
    dst->numBrushSides = src->numBrushSides;
    const t4::cbrushside_t *sides = c.Resolve(src->brushsides);
    if (sides)
    {
        dst->brushsides = c.Alloc<cbrushside_t>(src->numBrushSides);
        for (unsigned int i = 0; i < src->numBrushSides; ++i)
        {
            cbrushside_t &d = dst->brushsides[i];
            d.plane = (cplane_s *)c.ResolveRaw(sides[i].plane.v);
            const unsigned int m = sides[i].materialNum;
            d.cflags = mats && m < src->numMaterials ? mats[m].contentFlags : 0;
            d.sflags = mats && m < src->numMaterials ? mats[m].surfaceFlags : 0;
        }
    }

    dst->numNodes = src->numNodes;
    if (const t4::cNode_t *nodes = c.Resolve(src->nodes))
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

    dst->leafbrushNodesCount = src->leafbrushNodesCount;
    if (const t4::cLeafBrushNode_s *lbn = c.Resolve(src->leafbrushNodes))
    {
        dst->leafbrushNodes = c.Alloc<cLeafBrushNode_s>(src->leafbrushNodesCount);
        for (unsigned int i = 0; i < src->leafbrushNodesCount; ++i)
        {
            cLeafBrushNode_s &d = dst->leafbrushNodes[i];
            d.axis = lbn[i].axis;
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
    dst->numLeafBrushes = src->numLeafBrushes;
    dst->leafbrushes = (unsigned __int16 *)c.ResolveRaw(src->leafbrushes.v);
    dst->numLeafSurfaces = src->numLeafSurfaces;
    dst->leafsurfaces = (unsigned int *)c.ResolveRaw(src->leafsurfaces.v);
    dst->vertCount = src->vertCount;
    dst->verts = (float(*)[3])c.ResolveRaw(src->verts.v);
    dst->numBrushVerts = src->numBrushVerts;
    dst->brushVerts = (float(*)[3])c.ResolveRaw(src->brushVerts.v);
    dst->nuinds = src->nuinds;
    dst->uinds = (unsigned __int16 *)c.ResolveRaw(src->uinds.v);
    dst->triCount = src->triCount;
    dst->triIndices = (unsigned __int16 *)c.ResolveRaw(src->triIndices.v);
    dst->triEdgeIsWalkable = (unsigned __int8 *)c.ResolveRaw(src->triEdgeIsWalkable.v);
    dst->borderCount = src->borderCount;
    dst->borders = c.Same<CollisionBorder>(src->borders);
    dst->partitionCount = src->partitionCount;
    if (const t4::CollisionPartition *parts = c.Resolve(src->partitions))
    {
        dst->partitions = c.Alloc<CollisionPartition>(src->partitionCount);
        for (int i = 0; i < src->partitionCount; ++i)
        {
            CollisionPartition &d = dst->partitions[i];
            d.triCount = parts[i].triCount;
            d.borderCount = parts[i].borderCount;
            d.firstTri = parts[i].firstTri;
            d.nuinds = parts[i].nuinds;
            d.fuind = parts[i].fuind;
            d.borders = (CollisionBorder *)c.ResolveRaw(parts[i].borders.v);
        }
    }
    dst->aabbTreeCount = src->aabbTreeCount;
    dst->aabbTrees = c.Same<CollisionAabbTree>(src->aabbTrees);
    dst->numSubModels = src->numSubModels;
    dst->cmodels = c.Same<cmodel_t>(src->cmodels);

    // brushes: sides point into the side array; axial sides take their material's flags
    dst->numBrushes = src->numBrushes;
    if (const t4::cbrush_t *brushes = c.Resolve(src->brushes))
    {
        dst->brushes = c.Alloc<cbrush_t>(src->numBrushes);
        for (unsigned int i = 0; i < src->numBrushes; ++i)
        {
            const t4::cbrush_t &s = brushes[i];
            cbrush_t &d = dst->brushes[i];
            memcpy(d.mins, s.mins, sizeof(d.mins));
            d.contents = s.contents;
            memcpy(d.maxs, s.maxs, sizeof(d.maxs));
            d.numsides = s.numsides;
            const long side = c.IndexIn<t4::cbrushside_t>(s.sides.v, src->brushsides.v, src->numBrushSides);
            d.sides = side >= 0 ? &dst->brushsides[side] : nullptr;
            if (s.numsides && side < 0)
                c.Warn("clipmap: brush %u sides are outside the side array", i);
            for (int a = 0; a < 2; ++a)
                for (int k = 0; k < 3; ++k)
                {
                    const int m = s.axialMaterialNum[a][k];
                    d.axial_cflags[a][k] = mats && m >= 0 && (unsigned)m < src->numMaterials ? mats[m].contentFlags : 0;
                    d.axial_sflags[a][k] = mats && m >= 0 && (unsigned)m < src->numMaterials ? mats[m].surfaceFlags : 0;
                }
            d.numverts = s.numverts;
            d.verts = (float(*)[3])c.ResolveRaw(s.verts.v);
        }
    }
    dst->numClusters = src->numClusters;
    dst->clusterBytes = src->clusterBytes;
    dst->visibility = (unsigned __int8 *)c.ResolveRaw(src->visibility.v);
    dst->vised = src->vised;
    dst->mapEnts = c.MapEntsPtr(src->mapEnts); // WaW keeps it inside the clip map, not as an asset of its own
    if (src->box_brush.v)
    {
        const long b = c.IndexIn<t4::cbrush_t>(src->box_brush.v, src->brushes.v, src->numBrushes);
        if (b >= 0)
            dst->box_brush = &dst->brushes[b];
        else
        {
            // its own brush (the loader's box): a copy with no sides
            const t4::cbrush_t *bb = c.Resolve(src->box_brush);
            dst->box_brush = c.Alloc<cbrush_t>();
            memcpy(dst->box_brush->mins, bb->mins, sizeof(bb->mins));
            dst->box_brush->contents = bb->contents;
            memcpy(dst->box_brush->maxs, bb->maxs, sizeof(bb->maxs));
        }
    }
    static_assert(sizeof(cmodel_t) == sizeof(t4::cmodel_t), "cmodel");
    memcpy(&dst->box_model, &src->box_model, sizeof(dst->box_model));

    dst->originalDynEntCount = src->originalDynEntCount;
    for (int k = 0; k < 4; ++k)
        dst->dynEntCount[k] = src->dynEntCount[k];
    for (int k = 0; k < 2; ++k)
    {
        const unsigned int n = src->dynEntCount[k];
        dst->dynEntDefList[k] = ConvertDynEntDefs(c, src->dynEntDefList[k], n);
        dst->dynEntPoseList[k] = c.Same<DynEntityPose>(src->dynEntPoseList[k]);
        if (const t4::DynEntityClient *cl = c.Resolve(src->dynEntClientList[k]))
        {
            dst->dynEntClientList[k] = c.Alloc<DynEntityClient>(n);
            for (unsigned int i = 0; i < n; ++i)
            {
                DynEntityClient &d = dst->dynEntClientList[k][i];
                d.physObjId = cl[i].physObjId;
                d.flags = cl[i].flags;
                d.lightingHandle = cl[i].lightingHandle;
                d.health = cl[i].health;
                d.burnTime = cl[i].burnTime;
                d.fadeTime = cl[i].fadeTime;
            }
        }
        dst->dynEntServerList[k] = c.Same<DynEntityServer>(src->dynEntServerList[k]);
    }
    for (int k = 0; k < 4; ++k)
        dst->dynEntCollList[k] = c.Same<DynEntityColl>(src->dynEntCollList[k]);
    dst->num_constraints = src->num_constraints;
    dst->constraints = ConvertConstraints(c, src->constraints, src->num_constraints);
    dst->max_ropes = 0;
    dst->ropes = nullptr;
    dst->checksum = src->checksum;
    c.Link(ASSET_TYPE_CLIPMAP_PVS, dst, dst->name); // the engine finds the map as col_map_mp (cm_load.cpp)
}

// ---------------------------------------------------------------------------------------------------------------
// common world

void ConvertComWorld(Conv &c, const t4::ComWorld *src)
{
    auto *dst = c.Alloc<ComWorld>();
    dst->name = c.Str(src->name);
    dst->isInUse = src->isInUse;
    dst->primaryLightCount = src->primaryLightCount;
    if (const t4::ComPrimaryLight *pl = c.Resolve(src->primaryLights))
    {
        dst->primaryLights = c.Alloc<ComPrimaryLight>(src->primaryLightCount);
        for (unsigned int i = 0; i < src->primaryLightCount; ++i)
        {
            const t4::ComPrimaryLight &s = pl[i];
            ComPrimaryLight &d = dst->primaryLights[i];
            d.type = s.type;
            d.canUseShadowMap = s.canUseShadowMap;
            d.exponent = s.exponent;
            d.priority = s.priority;
            d.cullDist = s.cullDist;
            memcpy(d.color, s.color, sizeof(d.color));
            memcpy(d.dir, s.dir, sizeof(d.dir));
            memcpy(d.origin, s.origin, sizeof(d.origin));
            d.radius = s.radius;
            d.cosHalfFovOuter = s.cosHalfFovOuter;
            d.cosHalfFovInner = s.cosHalfFovInner;
            d.cosHalfFovExpanded = s.cosHalfFovExpanded;
            d.rotationLimit = s.rotationLimit;
            d.translationLimit = s.translationLimit;
            d.defName = c.Str(s.defName);
            // Black Ops' per-light shading constants, as its runtime spot lights set them (r_scene.cpp)
            d.mipDistance = s.radius;
            for (int k = 0; k < 3; ++k)
            {
                d.diffuseColor[k] = s.color[k];
                d.specularColor[k] = s.color[k];
            }
            d.diffuseColor[3] = 1.0f;
            d.specularColor[3] = 1.0f;
            d.attenuation[0] = 1.0f;
            d.attenuation[3] = 1.0f;
            d.falloff[1] = s.radius;
            d.aAbB[0] = 0.75f;
            d.aAbB[1] = 1.0f;
            d.aAbB[2] = 0.75f;
            d.aAbB[3] = 1.0f;
            d.angle[3] = 1.0f; // read as attenuation[3] (R_InitPrimaryLights)
        }
    }
    static_assert(sizeof(ComWaterHeader) == sizeof(t4::ComWaterHeader), "water header");
    memcpy(&dst->waterHeader, &src->waterHeader, sizeof(dst->waterHeader));
    dst->numWaterCells = src->numWaterCells;
    dst->waterCells = c.Same<ComWaterCell>(src->waterCells);
    static_assert(sizeof(ComBurnableHeader) == sizeof(t4::ComBurnableHeader), "burnable header");
    memcpy(&dst->burnableHeader, &src->burnableHeader, sizeof(dst->burnableHeader));
    dst->numBurnableCells = src->numBurnableCells;
    if (const t4::ComBurnableCell *bc = c.Resolve(src->burnableCells))
    {
        dst->burnableCells = c.Alloc<ComBurnableCell>(src->numBurnableCells);
        for (unsigned int i = 0; i < src->numBurnableCells; ++i)
        {
            dst->burnableCells[i].x = bc[i].x;
            dst->burnableCells[i].y = bc[i].y;
            dst->burnableCells[i].data = (ComBurnableSample *)c.ResolveRaw(bc[i].data.v);
        }
    }
    c.Link(ASSET_TYPE_COMWORLD, dst, dst->name);
}

// ---------------------------------------------------------------------------------------------------------------
// path network

int NodeType(int t4Type)
{
    return t4Type >= 0xA ? t4Type + 1 : t4Type; // NODE_COVER_PILLAR (0xA) is Black Ops-only
}

pathnode_tree_t *ConvertNodeTree(Conv &c, const t4::PathData &src, t4::T4Ptr<t4::pathnode_tree_t> ptr,
    pathnode_tree_t *all)
{
    const long i = c.IndexIn<t4::pathnode_tree_t>(ptr.v, src.nodeTree.v, src.nodeTreeCount);
    return i >= 0 ? &all[i] : nullptr;
}

void ConvertGameWorldSp(Conv &c, const t4::GameWorldSp *src)
{
    auto *dst = c.Alloc<GameWorldSp>();
    dst->name = c.Str(src->name);
    const t4::PathData &sp = src->path;
    PathData &dp = dst->path;
    dp.nodeCount = sp.nodeCount;
    if (const t4::pathnode_t *nodes = c.Resolve(sp.nodes))
    {
        dp.nodes = c.Alloc<pathnode_t>(sp.nodeCount);
        for (unsigned int i = 0; i < sp.nodeCount; ++i)
        {
            const t4::pathnode_constant_t &s = nodes[i].constant;
            pathnode_constant_t &d = dp.nodes[i].constant;
            d.type = (nodeType)NodeType(s.type);
            d.spawnflags = s.spawnflags;
            d.targetname = c.ScriptString(s.targetname);
            d.script_linkName = c.ScriptString(s.script_linkName);
            d.script_noteworthy = c.ScriptString(s.script_noteworthy);
            d.target = c.ScriptString(s.target);
            d.animscript = c.ScriptString(s.animscript);
            d.animscriptfunc = s.animscriptfunc;
            memcpy(d.vOrigin, s.vOrigin, sizeof(d.vOrigin));
            d.fAngle = s.fAngle;
            memcpy(d.forward, s.forward, sizeof(d.forward));
            d.fRadius = s.fRadius;
            d.minUseDistSq = s.minUseDistSq;
            d.wOverlapNode[0] = s.wOverlapNode[0];
            d.wOverlapNode[1] = s.wOverlapNode[1];
            d.wChainId = s.wChainId;
            d.wChainDepth = s.wChainDepth;
            d.wChainParent = s.wChainParent;
            d.totalLinkCount = s.totalLinkCount;
            d.Links = (pathlink_s *)c.ResolveRaw(s.Links.v);
            static_assert(sizeof(pathlink_s) == sizeof(t4::pathlink_s), "path link");
            // dynamic / transient state: the game sets it up when the level starts (Path_Init)
            const t4::pathnode_dynamic_t &sd = nodes[i].dynamic;
            dp.nodes[i].dynamic.wLinkCount = sd.wLinkCount;
            dp.nodes[i].dynamic.wOverlapCount = sd.wOverlapCount;
            dp.nodes[i].dynamic.turretEntNumber = sd.turretEntNumber;
            dp.nodes[i].dynamic.userCount = sd.userCount;
        }
    }
    if (const t4::pathbasenode_t *base = c.Resolve(sp.basenodes))
    {
        dp.basenodes = c.Alloc<pathbasenode_t>(sp.nodeCount);
        for (unsigned int i = 0; i < sp.nodeCount; ++i)
        {
            memcpy(dp.basenodes[i].vOrigin, base[i].vOrigin, sizeof(base[i].vOrigin));
            // The base type mask also carries a flag, whose bit moves with the native node types.
            constexpr unsigned int legacyTypes = (1u << t4::NODE_NUMTYPES) - 1;
            constexpr unsigned int beforePillar = (1u << NODE_COVER_PILLAR) - 1;
            const unsigned int types = base[i].type & legacyTypes;
            dp.basenodes[i].type = (types & beforePillar) | ((types & ~beforePillar) << 1);
            if (dp.nodes && (dp.nodes[i].constant.spawnflags & 1))
                dp.basenodes[i].type |= 1u << NODE_NUMTYPES;
        }
    }
    dp.chainNodeCount = sp.chainNodeCount;
    dp.chainNodeForNode = (unsigned __int16 *)c.ResolveRaw(sp.chainNodeForNode.v);
    dp.nodeForChainNode = (unsigned __int16 *)c.ResolveRaw(sp.nodeForChainNode.v);
    dp.visBytes = sp.visBytes;
    dp.pathVis = (unsigned __int8 *)c.ResolveRaw(sp.pathVis.v);
    dp.nodeTreeCount = sp.nodeTreeCount;
    if (const t4::pathnode_tree_t *tree = c.Resolve(sp.nodeTree))
    {
        dp.nodeTree = c.Alloc<pathnode_tree_t>(sp.nodeTreeCount);
        for (int i = 0; i < sp.nodeTreeCount; ++i)
        {
            pathnode_tree_t &d = dp.nodeTree[i];
            d.axis = tree[i].axis;
            d.dist = tree[i].dist;
            if (tree[i].axis >= 0)
            {
                d.u.child[0] = ConvertNodeTree(c, sp, tree[i].u.child[0], dp.nodeTree);
                d.u.child[1] = ConvertNodeTree(c, sp, tree[i].u.child[1], dp.nodeTree);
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
// renderer world

GfxCell *g_cells; // the converted cell array, for portals

void ConvertAabbTrees(Conv &c, GfxAabbTree *dst, const t4::GfxAabbTree *src, int count)
{
    for (int i = 0; i < count; ++i)
    {
        memcpy(dst[i].mins, src[i].mins, sizeof(float) * 6);
        dst[i].childCount = src[i].childCount;
        dst[i].surfaceCount = src[i].surfaceCount;
        dst[i].startSurfIndex = src[i].startSurfIndex;
        dst[i].smodelIndexCount = src[i].smodelIndexCount;
        dst[i].smodelIndexes = (unsigned __int16 *)c.ResolveRaw(src[i].smodelIndexes.v);
        dst[i].childrenOffset = src[i].childrenOffset; // a byte offset between tree nodes
    }
}

void ConvertCells(Conv &c, const t4::GfxWorld *src, GfxWorld *dst)
{
    const int count = src->dpvsPlanes.cellCount;
    const t4::GfxCell *cells = c.Resolve(src->cells);
    if (!cells || count <= 0)
        return;
    g_cells = c.Alloc<GfxCell>(count);
    dst->cells = g_cells;
    for (int i = 0; i < count; ++i)
    {
        const t4::GfxCell &s = cells[i];
        GfxCell &d = g_cells[i];
        memcpy(d.mins, s.mins, sizeof(float) * 6);
        d.aabbTreeCount = s.aabbTreeCount;
        if (const t4::GfxAabbTree *trees = c.Resolve(s.aabbTree))
        {
            static_assert(sizeof(GfxAabbTree) >= sizeof(t4::GfxAabbTree), "aabb tree");
            d.aabbTree = c.Alloc<GfxAabbTree>(s.aabbTreeCount);
            ConvertAabbTrees(c, d.aabbTree, trees, s.aabbTreeCount);
            // childrenOffset is a byte distance between nodes of this array: rescale it to the engine's node size
            for (int k = 0; k < s.aabbTreeCount; ++k)
                if (d.aabbTree[k].childCount)
                    d.aabbTree[k].childrenOffset =
                        (int)(trees[k].childrenOffset / (int)sizeof(t4::GfxAabbTree) * (int)sizeof(GfxAabbTree));
        }
        d.portalCount = s.portalCount;
        if (const t4::GfxPortal *portals = c.Resolve(s.portals))
        {
            d.portals = c.Alloc<GfxPortal>(s.portalCount);
            for (int k = 0; k < s.portalCount; ++k)
            {
                const t4::GfxPortal &sp = portals[k];
                GfxPortal &dp = d.portals[k];
                static_assert(sizeof(DpvsPlane) == sizeof(t4::DpvsPlane), "dpvs plane");
                memcpy(&dp.plane, &sp.plane, sizeof(dp.plane));
                const long cell = c.IndexIn<t4::GfxCell>(sp.cell.v, src->cells.v, count);
                dp.cell = cell >= 0 ? &g_cells[cell] : nullptr;
                dp.vertices = (float(*)[3])c.ResolveRaw(sp.vertices.v);
                dp.vertexCount = sp.vertexCount;
                memcpy(dp.hullAxis, sp.hullAxis, sizeof(dp.hullAxis));
            }
        }
        d.cullGroupCount = s.cullGroupCount;
        d.cullGroups = (int *)c.ResolveRaw(s.cullGroups.v);
        d.reflectionProbeCount = s.reflectionProbeCount;
        d.reflectionProbes = (unsigned __int8 *)c.ResolveRaw(s.reflectionProbes.v);
    }
}

void ConvertGfxWorld(Conv &c, const t4::GfxWorld *src)
{
    auto *dst = c.Alloc<GfxWorld>();
    dst->name = c.Str(src->name);
    dst->baseName = c.Str(src->baseName);
    dst->planeCount = src->planeCount;
    dst->nodeCount = src->nodeCount;
    dst->surfaceCount = src->surfaceCount;
    dst->skySurfCount = src->skySurfCount;
    dst->skyStartSurfs = (int *)c.ResolveRaw(src->skyStartSurfs.v);
    dst->skyImage = c.Image(src->skyImage);
    dst->skySamplerState = src->skySamplerState;
    dst->skyBoxModel = c.Str(src->skyBoxModel);

    // sun: the worldspawn settings, read as Black Ops' own BSP loader does
    memset(&dst->sunParse, 0, sizeof(dst->sunParse));
    I_strncpyz(dst->sunParse.name, src->sunParse.name, sizeof(dst->sunParse.name));
    dst->sunParse.treeScatterIntensity = src->sunParse.treeScatterIntensity;
    dst->sunParse.treeScatterAmount = src->sunParse.treeScatterAmount;
    if (const char *ents = EntityString(c))
    {
        std::string text = ents;
        // Some fastfiles only name their skybox in worldspawn. Keep it in the imported zone.
        char skyboxName[256] = {};
        R_ParseSunLight(&dst->sunParse, text.data(), skyboxName, sizeof(skyboxName));
        if (skyboxName[0])
            dst->skyBoxModel = c.CopyString(skyboxName);
        Com_Printf(16, "t4: sun parsed: exposure %g name '%s' text starts '%.40s'\n", dst->sunParse.sunSettings[0].exposure, dst->sunParse.name, text.c_str());
    }
    else
    {
        // no entity string: WaW's parsed values
        GfxWorldSunColor &sun = dst->sunParse.sunSettings[0];
        memcpy(sun.angles, src->sunParse.angles, sizeof(sun.angles));
        for (int k = 0; k < 3; ++k)
        {
            sun.ambientColor[k] = src->sunParse.ambientColor[k] * src->sunParse.ambientScale;
            sun.sunDiffuseColor[k] = src->sunParse.diffuseColor[k];
            sun.sunSpecularColor[k] = src->sunParse.sunColor[k];
        }
        sun.ambientColor[3] = src->sunParse.ambientScale;
        sun.sunDiffuseColor[3] = src->sunParse.sunLight;
        sun.sunSpecularColor[3] = src->sunParse.sunLight;
        sun.exposure = 8.0f;
        sun.sunShadowSampleSizeNear = 0.25f;
        sun.skyboxHDRScale = 1.0f;
    }
    dst->sunLight = c.Alloc<GfxLight>();
    if (const t4::GfxLight *sl = c.Resolve(src->sunLight))
    {
        dst->sunLight->type = sl->type;
        dst->sunLight->canUseShadowMap = sl->canUseShadowMap;
        dst->sunLight->cullDist = sl->cullDist;
        memcpy(dst->sunLight->color, sl->color, sizeof(float) * 9);
        dst->sunLight->radius = sl->radius;
        dst->sunLight->cosHalfFovOuter = sl->cosHalfFovOuter;
        dst->sunLight->cosHalfFovInner = sl->cosHalfFovInner;
        dst->sunLight->exponent = sl->exponent;
    }
    R_InterpretSunLightParseParamsIntoLights(&dst->sunParse, dst->sunLight);
    {
        const GfxWorldSunColor &sc = dst->sunParse.sunSettings[0];
        Com_Printf(16, "t4: sun: ambient %g %g %g %g diffuse %g %g %g %g sky %g %g %g ground %g %g %g exposure %g hdrScale %g\n",
                   sc.ambientColor[0], sc.ambientColor[1], sc.ambientColor[2], sc.ambientColor[3], sc.sunDiffuseColor[0],
                   sc.sunDiffuseColor[1], sc.sunDiffuseColor[2], sc.sunDiffuseColor[3], sc.skyColor[0], sc.skyColor[1],
                   sc.skyColor[2], sc.groundColor[0], sc.groundColor[1], sc.groundColor[2], sc.exposure, sc.skyboxHDRScale);
    }
    memcpy(dst->sunColorFromBsp, src->sunColorFromBsp, sizeof(dst->sunColorFromBsp));
    dst->sunPrimaryLightIndex = src->sunPrimaryLightIndex;
    dst->primaryLightCount = src->primaryLightCount;
    dst->cullGroupCount = src->cullGroupCount;
    dst->coronaCount = src->coronaCount;
    dst->coronas = c.Same<GfxLightCorona>(src->coronas);

    // visibility planes and cells
    dst->dpvsPlanes.cellCount = src->dpvsPlanes.cellCount;
    dst->dpvsPlanes.planes = c.Same<cplane_s>(src->dpvsPlanes.planes);
    dst->dpvsPlanes.nodes = (unsigned __int16 *)c.ResolveRaw(src->dpvsPlanes.nodes.v);
    dst->dpvsPlanes.sceneEntCellBits = Zeroed<unsigned int>(c, (size_t)src->dpvsPlanes.cellCount << 9);
    dst->cellBitsCount = src->cellBitsCount;
    ConvertCells(c, src, dst);

    // draw data
    GfxWorldDraw &draw = dst->draw;
    draw.reflectionProbeCount = src->reflectionProbeCount;
    if (const t4::GfxReflectionProbe *probes = c.Resolve(src->reflectionProbes))
    {
        draw.reflectionProbes = c.Alloc<GfxReflectionProbe>(src->reflectionProbeCount);
        for (unsigned int i = 0; i < src->reflectionProbeCount; ++i)
        {
            memcpy(draw.reflectionProbes[i].origin, probes[i].origin, sizeof(float) * 3);
            draw.reflectionProbes[i].reflectionImage = c.Image(probes[i].reflectionImage);
        }
    }
    draw.reflectionProbeTextures = Zeroed<GfxTexture>(c, src->reflectionProbeCount);
    draw.lightmapCount = src->lightmapCount;
    if (const t4::T4Ptr<t4::GfxImage> *lm = (const t4::T4Ptr<t4::GfxImage> *)c.ResolveRaw(src->lightmaps.v))
    {
        draw.lightmaps = c.Alloc<GfxLightmapArray>(src->lightmapCount);
        for (int i = 0; i < src->lightmapCount; ++i)
        {
            draw.lightmaps[i].primary = c.Image(lm[2 * i]);
            draw.lightmaps[i].secondary = c.Image(lm[2 * i + 1]);
            draw.lightmaps[i].secondaryB = draw.lightmaps[i].secondary;
            for (const GfxImage *img : {draw.lightmaps[i].primary, draw.lightmaps[i].secondary})
                if (img && i == 0)
                    Com_Printf(16, "t4: lightmap image '%s' %dx%d map %d fmt %d levels %d basemap %p\n", img->name, img->width,
                               img->height, img->mapType, img->texture.loadDef ? 0 : -1, img->levelCount, (void *)img->texture.basemap);
        }
    }
    // terrain scorch textures per surface type (WaW's are made at run time by its flame code): unburnt, the white
    // the renderer itself falls back to (R_SetTerrainScorchTextures)
    GfxImage *white = Conv::FindExisting(ASSET_TYPE_IMAGE, "$white").image;
    for (GfxImage *&scorch : draw.terrainScorchImages)
        scorch = white;
    draw.lightmapPrimaryTextures = Zeroed<GfxTexture>(c, src->lightmapCount);
    draw.lightmapSecondaryTextures = Zeroed<GfxTexture>(c, src->lightmapCount);
    draw.lightmapSecondaryTexturesB = Zeroed<GfxTexture>(c, src->lightmapCount);
    draw.vertexCount = src->vertexCount;
    static_assert(sizeof(GfxWorldVertex) == sizeof(t4::GfxWorldVertex), "world vertex");
    draw.vd.vertices = c.Same<GfxWorldVertex>(src->vd.vertices);
    Load_VertexBuffer(&draw.vd.worldVb, (unsigned __int8 *)draw.vd.vertices, sizeof(GfxWorldVertex) * draw.vertexCount);
    draw.vertexLayerDataSize = src->vertexLayerDataSize;
    draw.vld.data = (unsigned __int8 *)c.ResolveRaw(src->vld.data.v);
    Load_VertexBuffer(&draw.vld.layerVb, draw.vld.data, draw.vertexLayerDataSize);
    draw.vertexStream2DataSize = 0;
    draw.indexCount = src->indexCount;
    draw.indices = (unsigned __int16 *)c.ResolveRaw(src->indices.v);

    // light grid
    static_assert(sizeof(GfxLightGridEntry) == sizeof(t4::GfxLightGridEntry), "light grid entry");
    const t4::GfxLightGrid &lg = src->lightGrid;
    dst->lightGrid.hasLightRegions = lg.hasLightRegions;
    dst->lightGrid.sunPrimaryLightIndex = lg.sunPrimaryLightIndex;
    memcpy(dst->lightGrid.mins, lg.mins, sizeof(lg.mins));
    memcpy(dst->lightGrid.maxs, lg.maxs, sizeof(lg.maxs));
    dst->lightGrid.rowAxis = lg.rowAxis;
    dst->lightGrid.colAxis = lg.colAxis;
    dst->lightGrid.rowDataStart = (unsigned __int16 *)c.ResolveRaw(lg.rowDataStart.v);
    dst->lightGrid.rawRowDataSize = lg.rawRowDataSize;
    dst->lightGrid.rawRowData = (unsigned __int8 *)c.ResolveRaw(lg.rawRowData.v);
    dst->lightGrid.entryCount = lg.entryCount;
    dst->lightGrid.entries = c.Same<GfxLightGridEntry>(lg.entries);
    dst->lightGrid.colorCount = lg.colorCount;
    if (const auto *colors = c.Resolve(lg.colors))
    {
        // WaW shaders use the model-lighting texture's RGB channels directly.
        // BO1 writes sqrt(light / 31.875) to that texture. Encode the grid in
        // BO1's light units so its upload reproduces the legacy RGB samples.
        dst->lightGrid.colors = c.Alloc<GfxCompressedLightGridColors>(lg.colorCount);
        constexpr float lightScale = 31.875f / (255.0f * 255.0f);
        for (unsigned int index = 0; index < lg.colorCount; ++index)
        {
            for (size_t sample = 0; sample < ARRAY_COUNT(colors[index].rgb); ++sample)
            {
                const auto &rgb = colors[index].rgb[sample];
                const float redLight = rgb[0] * rgb[0] * lightScale;
                const float greenLight = rgb[1] * rgb[1] * lightScale;
                const float blueLight = rgb[2] * rgb[2] * lightScale;
                const float total = redLight + 2.0f * greenLight + blueLight;
                if (total == 0.0f)
                    continue;
                const unsigned int red = (unsigned int)roundf(redLight * 63.0f / total);
                const unsigned int blue = (unsigned int)roundf(blueLight * 63.0f / total);
                const float luminance = total * 0.25f;
                const unsigned int brightness = (unsigned int)roundf(sqrtf(luminance / 31.875f) * 4095.0f);
                const unsigned int packed = blue | (red << 6) | (brightness << 12);
                auto &out = dst->lightGrid.colors[index].rgb[sample];
                out[0] = (unsigned char)packed;
                out[1] = (unsigned char)(packed >> 8);
                out[2] = (unsigned char)(packed >> 16);
            }
        }
    }

    {
        // Light grid summary (diagnostics): mean sample value and the share of points lit by the sun.
        double sum = 0.0;
        size_t samples = 0;
        if (const auto *colors = c.Resolve(lg.colors))
            for (unsigned int index = 0; index < lg.colorCount; ++index)
                for (const auto &rgb : colors[index].rgb)
                {
                    sum += rgb[0] + rgb[1] + rgb[2];
                    samples += 3;
                }
        unsigned int sunPoints = 0, tracePoints = 0;
        if (const t4::GfxLightGridEntry *entries = c.Resolve(lg.entries))
            for (unsigned int i = 0; i < lg.entryCount; ++i)
            {
                sunPoints += entries[i].primaryLightIndex == lg.sunPrimaryLightIndex;
                tracePoints += entries[i].needsTrace != 0;
            }
        Com_Printf(16, "t4: light grid: %u entries (%u sun, %u trace), %u colors, mean sample %.1f, sun light index %u, "
                   "regions %d, primary lights %u\n", lg.entryCount, sunPoints, tracePoints, lg.colorCount,
                   samples ? sum / samples : 0.0, lg.sunPrimaryLightIndex, lg.hasLightRegions, src->primaryLightCount);
    }

    // brush models (model 0 is the world)
    dst->modelCount = src->modelCount;
    if (const t4::GfxBrushModel *models = c.Resolve(src->models))
    {
        dst->models = c.Alloc<GfxBrushModel>(src->modelCount);
        for (int i = 0; i < src->modelCount; ++i)
        {
            memcpy(dst->models[i].writable.mins, models[i].writable.mins, sizeof(float) * 6);
            dst->models[i].writable.mip1radiusSq = 1000000.0f; // as glass_client.cpp sets it
            memcpy(dst->models[i].bounds, models[i].bounds, sizeof(models[i].bounds));
            dst->models[i].surfaceCount = models[i].surfaceCount;
            dst->models[i].startSurfIndex = models[i].startSurfIndex;
        }
    }
    memcpy(dst->mins, src->mins, sizeof(float) * 6);
    dst->checksum = src->checksum;
    dst->materialMemoryCount = src->materialMemoryCount;
    if (const t4::MaterialMemory *mm = c.Resolve(src->materialMemory))
    {
        dst->materialMemory = c.Alloc<MaterialMemory>(src->materialMemoryCount);
        for (int i = 0; i < src->materialMemoryCount; ++i)
        {
            dst->materialMemory[i].material = c.MaterialPtr(mm[i].material);
            dst->materialMemory[i].memory = mm[i].memory;
        }
    }
    static_assert(sizeof(sunflare_t) >= sizeof(t4::sunflare_t), "sunflare");
    dst->sun.hasValidData = src->sun.hasValidData;
    dst->sun.spriteMaterial = c.MaterialPtr(src->sun.spriteMaterial);
    dst->sun.flareMaterial = c.MaterialPtr(src->sun.flareMaterial);
    memcpy(&dst->sun.spriteSize, &src->sun.spriteSize,
        sizeof(t4::sunflare_t) - offsetof(t4::sunflare_t, spriteSize));
    memcpy(dst->outdoorLookupMatrix, src->outdoorLookupMatrix, sizeof(dst->outdoorLookupMatrix));
    dst->outdoorImage = c.Image(src->outdoorImage);

    // runtime arrays, sized as the engine's loader sizes them (Load_GfxWorld)
    const unsigned int cellCount = src->dpvsPlanes.cellCount;
    const unsigned int nonSunLights = src->primaryLightCount - (src->sunPrimaryLightIndex + 1);
    dst->cellCasterBits = Zeroed<unsigned int>(c, cellCount * ((cellCount + 31) >> 5));
    dst->dpvsDyn.dynEntClientWordCount[0] = src->dpvsDyn.dynEntClientWordCount[0];
    dst->dpvsDyn.dynEntClientWordCount[1] = src->dpvsDyn.dynEntClientWordCount[1];
    dst->dpvsDyn.dynEntClientCount[0] = src->dpvsDyn.dynEntClientCount[0];
    dst->dpvsDyn.dynEntClientCount[1] = src->dpvsDyn.dynEntClientCount[1];
    for (int k = 0; k < 2; ++k)
    {
        const unsigned int words = dst->dpvsDyn.dynEntClientWordCount[k];
        dst->dpvsDyn.dynEntCellBits[k] = Zeroed<unsigned int>(c, cellCount * words);
        for (int v = 0; v < 3; ++v)
            dst->dpvsDyn.dynEntVisData[k][v] = Zeroed<unsigned __int8>(c, 32 * words);
        dst->primaryLightDynEntShadowVis[k] = Zeroed<unsigned int>(c, dst->dpvsDyn.dynEntClientCount[k] * nonSunLights);
    }
    dst->sceneDynModel = Zeroed<GfxSceneDynModel>(c, dst->dpvsDyn.dynEntClientCount[0]);
    dst->sceneDynBrush = Zeroed<GfxSceneDynBrush>(c, dst->dpvsDyn.dynEntClientCount[1]);
    dst->primaryLightEntityShadowVis = Zeroed<unsigned int>(c, (size_t)nonSunLights << 13);
    dst->nonSunPrimaryLightForModelDynEnt = Zeroed<unsigned __int8>(c, dst->dpvsDyn.dynEntClientCount[0]);
    if (const t4::GfxShadowGeometry *sg = c.Resolve(src->shadowGeom))
    {
        dst->shadowGeom = c.Alloc<GfxShadowGeometry>(src->primaryLightCount);
        for (unsigned int i = 0; i < src->primaryLightCount; ++i)
        {
            dst->shadowGeom[i].surfaceCount = sg[i].surfaceCount;
            dst->shadowGeom[i].smodelCount = sg[i].smodelCount;
            dst->shadowGeom[i].sortedSurfIndex = (unsigned __int16 *)c.ResolveRaw(sg[i].sortedSurfIndex.v);
            dst->shadowGeom[i].smodelIndex = (unsigned __int16 *)c.ResolveRaw(sg[i].smodelIndex.v);
        }
    }
    if (const t4::GfxLightRegion *lr = c.Resolve(src->lightRegion))
    {
        dst->lightRegion = c.Alloc<GfxLightRegion>(src->primaryLightCount);
        for (unsigned int i = 0; i < src->primaryLightCount; ++i)
        {
            dst->lightRegion[i].hullCount = lr[i].hullCount;
            const t4::GfxLightRegionHull *hulls = c.Resolve(lr[i].hulls);
            if (!hulls)
                continue;
            dst->lightRegion[i].hulls = c.Alloc<GfxLightRegionHull>(lr[i].hullCount);
            for (unsigned int h = 0; h < lr[i].hullCount; ++h)
            {
                GfxLightRegionHull &d = dst->lightRegion[i].hulls[h];
                memcpy(d.kdopMidPoint, hulls[h].kdopMidPoint, sizeof(float) * 18);
                d.axisCount = hulls[h].axisCount;
                d.axis = c.Same<GfxLightRegionAxis>(hulls[h].axis);
            }
        }
    }

    // static visibility: surfaces and static models
    const t4::GfxWorldDpvsStatic &sd = src->dpvs;
    GfxWorldDpvsStatic &dd = dst->dpvs;
    dd.smodelCount = sd.smodelCount;
    dd.dynamicSModelCount = 0;
    dd.staticSurfaceCount = sd.staticSurfaceCount;
    dd.litSurfsBegin = sd.litSurfsBegin;
    dd.litSurfsEnd = sd.litSurfsEnd;
    dd.decalSurfsBegin = sd.decalSurfsBegin;
    dd.decalSurfsEnd = sd.decalSurfsEnd;
    dd.emissiveSurfsBegin = sd.emissiveSurfsBegin;
    dd.emissiveSurfsEnd = sd.emissiveSurfsEnd;
    dd.smodelVisDataCount = sd.smodelVisDataCount;
    dd.surfaceVisDataCount = sd.surfaceVisDataCount;
    for (int v = 0; v < 3; ++v)
    {
        dd.smodelVisData[v] = Zeroed<unsigned __int8>(c, sd.smodelCount);
        dd.surfaceVisData[v] = Zeroed<unsigned __int8>(c, sd.staticSurfaceCount);
    }
    dd.smodelVisDataCameraSaved = Zeroed<unsigned __int8>(c, sd.smodelCount);
    dd.surfaceVisDataCameraSaved = Zeroed<unsigned __int8>(c, sd.staticSurfaceCount);
    dd.lodData = (unsigned int *)Zeroed<unsigned __int8>(c, 2 * 16 * (size_t)sd.smodelVisDataCount);
    dd.sortedSurfIndex = (unsigned __int16 *)c.ResolveRaw(sd.sortedSurfIndex.v);
    if (const t4::GfxStaticModelInst *si = c.Resolve(sd.smodelInsts))
    {
        dd.smodelInsts = c.Alloc<GfxStaticModelInst>(sd.smodelCount);
        for (unsigned int i = 0; i < sd.smodelCount; ++i)
        {
            GfxStaticModelInst &d = dd.smodelInsts[i];
            memcpy(d.mins, si[i].mins, sizeof(float) * 6);
            for (int k = 0; k < 3; ++k)
                d.lightingOrigin[k] = 0.5f * (si[i].mins[k] + si[i].maxs[k]);
            d.groundLighting.packed = si[i].groundLighting.packed;
        }
    }
    if (const t4::GfxSurface *surfs = c.Resolve(sd.surfaces))
    {
        dd.surfaces = c.Alloc<GfxSurface>(src->surfaceCount);
        for (int i = 0; i < src->surfaceCount; ++i)
        {
            const t4::GfxSurface &s = surfs[i];
            GfxSurface &d = dd.surfaces[i];
            memcpy(d.tris.mins, s.bounds[0], sizeof(d.tris.mins));
            memcpy(d.tris.maxs, s.bounds[1], sizeof(d.tris.maxs));
            d.tris.vertexLayerData = s.tris.vertexLayerData;
            d.tris.firstVertex = s.tris.firstVertex;
            d.tris.vertexCount = s.tris.vertexCount;
            d.tris.triCount = s.tris.triCount;
            d.tris.baseIndex = s.tris.baseIndex;
            float r2 = 0.0f;
            for (int k = 0; k < 3; ++k)
            {
                const float e = 0.5f * (s.bounds[1][k] - s.bounds[0][k]);
                r2 += e * e;
            }
            d.tris.himipRadiusSq = r2;
            d.tris.stream2ByteOffset = -1; // no second stream (bg_fire.cpp skips these)
            d.material = c.MaterialPtr(s.material);
            d.lightmapIndex = (unsigned __int8)s.lightmapIndex;
            d.reflectionProbeIndex = (unsigned __int8)s.reflectionProbeIndex;
            d.primaryLightIndex = (unsigned __int8)s.primaryLightIndex;
            d.flags = (unsigned __int8)s.flags;
            memcpy(d.bounds, s.bounds, sizeof(d.bounds));
        }
        // T4's sky list is authoritative. Mark those surfaces with the native sky bit so the
        // background brush is skipped when the map draws an eye-centered skybox model.
        for (int i = 0; dst->skyStartSurfs && i < dst->skySurfCount; ++i)
        {
            const int surface = dst->skyStartSurfs[i];
            if (surface >= 0 && surface < src->surfaceCount)
                dd.surfaces[surface].flags |= 4;
        }
    }
    dd.cullGroups = c.Same<GfxCullGroup>(sd.cullGroups);
    if (const t4::GfxStaticModelDrawInst *di = c.Resolve(sd.smodelDrawInsts))
    {
        dd.smodelDrawInsts = c.Alloc<GfxStaticModelDrawInst>(sd.smodelCount);
        for (unsigned int i = 0; i < sd.smodelCount; ++i)
        {
            GfxStaticModelDrawInst &d = dd.smodelDrawInsts[i];
            d.cullDist = di[i].cullDist;
            static_assert(sizeof(GfxPackedPlacement) == sizeof(t4::GfxPackedPlacement), "placement");
            memcpy(&d.placement, &di[i].placement, sizeof(d.placement));
            d.model = c.Model(di[i].model);
            d.flags = di[i].flags;
            d.reflectionProbeIndex = di[i].reflectionProbeIndex;
            d.primaryLightIndex = di[i].primaryLightIndex;
        }
    }
    dd.surfaceMaterials = Zeroed<GfxDrawSurf>(c, src->surfaceCount); // R_InitDrawSurfListInfo... fills it
    dd.surfaceCastsSunShadow = Zeroed<unsigned int>(c, ((size_t)src->surfaceCount + 31) / 32 + 1);
    dd.usageCount = 0;

    dst->worldLodChainCount = src->worldLodChainCount;
    dst->worldLodChains = c.Same<GfxWorldLodChain>(src->worldLodChains);
    dst->worldLodInfoCount = src->worldLodInfoCount;
    dst->worldLodInfos = c.Same<GfxWorldLodInfo>(src->worldLodInfos);
    dst->worldLodSurfaceCount = src->worldLodSurfaceCount;
    dst->worldLodSurfaces = (unsigned int *)c.ResolveRaw(src->worldLodSurfaces.v);
    dst->waterDirection = src->waterDirection;
    for (int k = 0; k < 2; ++k)
    {
        dst->waterBuffers[k].bufferSize = src->waterBuffers[k].bufferSize;
        dst->waterBuffers[k].buffer = (float(*)[4])c.ResolveRaw(src->waterBuffers[k].buffer.v);
    }
    dst->waterMaterial = c.MaterialPtr(src->waterMaterial);
    Com_Printf(16, "t4: world '%s': bounds (%g %g %g)-(%g %g %g), %d surfaces (%d static), %d cells, %u smodels\n",
               dst->name, dst->mins[0], dst->mins[1], dst->mins[2], dst->maxs[0], dst->maxs[1], dst->maxs[2], dst->surfaceCount,
               dst->dpvs.staticSurfaceCount, dst->dpvsPlanes.cellCount, dst->dpvs.smodelCount);
    const auto *linked = c.Link(ASSET_TYPE_GFXWORLD, dst, dst->name).gfxWorld;
    if (linked && linked->shadowGeom == dst->shadowGeom)
        c.store->world = linked;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------
// referenced assets the world needs before their own converters exist: an earlier zone's of that name, else a
// named default entry (a later asset of the name replaces it)

uint16_t Conv::ScriptString(uint16_t index)
{
    if (!index)
        return 0;
    if (scriptStrings.size() != z.scriptStrings().size())
        scriptStrings.assign(z.scriptStrings().size(), -1);
    if (index >= scriptStrings.size())
        return 0;
    if (scriptStrings[index] < 0)
    {
        const char *s = z.ScriptString(index);
        scriptStrings[index] = *s ? (int)SL_GetString((char *)s, 4u, SCRIPTINSTANCE_SERVER) : 0;
    }
    return (uint16_t)scriptStrings[index];
}

PhysPreset *Conv::Preset(t4::T4Ptr<t4::PhysPreset> ptr)
{
    const t4::PhysPreset *src = Resolve(ptr);
    if (!src)
        return nullptr;
    return FindOrDefault(ASSET_TYPE_PHYSPRESET, NameOf(src->name)).physPreset;
}

GfxLightDef *Conv::LightDef(t4::T4Ptr<t4::GfxLightDef> ptr)
{
    if (void *converted = Memo<GfxLightDef>(ptr.v))
        return static_cast<GfxLightDef *>(converted);
    const t4::GfxLightDef *src = Resolve(ptr);
    if (!src)
        return nullptr;
    const char *name = Str(src->name);
    if (!name || !*name)
        return nullptr;
    if (const char *ref = Placeholder(name))
        return Remember<GfxLightDef>(ptr.v, FindOrDefault(ASSET_TYPE_LIGHT_DEF, ref).lightDef);
    if (auto *existing = FindInZone(ASSET_TYPE_LIGHT_DEF, name).lightDef)
        return Remember<GfxLightDef>(ptr.v, existing);

    auto *dst = Alloc<GfxLightDef>();
    dst->name = name;
    dst->attenuation.image = Image(src->attenuation.image);
    dst->attenuation.samplerState = src->attenuation.samplerState;
    if (!dst->attenuation.image)
    {
        if (const auto *fallback = FindExisting(ASSET_TYPE_LIGHT_DEF, "light_dynamic").lightDef)
            dst->attenuation = fallback->attenuation;
        if (!dst->attenuation.image)
        {
            Warn("light '%s' has no attenuation image", name);
            return nullptr;
        }
    }
    dst->lmapLookupStart = src->lmapLookupStart;
    return Remember<GfxLightDef>(ptr.v, Link(ASSET_TYPE_LIGHT_DEF, dst, name).lightDef);
}

void ConvertWorldAsset(Conv &c, const t4::ZoneAsset &asset)
{
    void *header = c.ResolveRaw(asset.header);
    switch (asset.type)
    {
    case t4::ASSET_TYPE_CLIPMAP:
    case t4::ASSET_TYPE_CLIPMAP_PVS:
        ConvertClipMap(c, (const t4::clipMap_t *)header);
        return;
    case t4::ASSET_TYPE_COMWORLD:
        ConvertComWorld(c, (const t4::ComWorld *)header);
        return;
    case t4::ASSET_TYPE_GAMEWORLD_SP:
        ConvertGameWorldSp(c, (const t4::GameWorldSp *)header);
        return;
    case t4::ASSET_TYPE_GFXWORLD:
        ConvertGfxWorld(c, (const t4::GfxWorld *)header);
        return;
    case t4::ASSET_TYPE_XMODEL:
        c.Model(t4::T4Ptr<t4::XModel>{asset.header});
        return;
    case t4::ASSET_TYPE_LIGHT_DEF:
        c.LightDef(t4::T4Ptr<t4::GfxLightDef>{asset.header});
        return;
    case t4::ASSET_TYPE_FX:
        c.Fx(t4::T4Ptr<t4::FxEffectDef>{asset.header});
        return;
    default:
        break;
    }
    if (asset.type >= 0 && asset.type < t4::ASSET_TYPE_COUNT)
        ++g_skipped[asset.type];
}

void FinishZone(Conv &c)
{
    for (const auto &[type, name] : c.pendingDefaults)
    {
        XAssetEntryPoolEntry *entry = DB_FindXAssetEntry(type, name.c_str());
        if (!entry || !entry->entry.zoneIndex)
            c.Warn("%s '%s' is not in this map's zones (a World at War base asset): using the default",
                type == ASSET_TYPE_MATERIAL ? "material" : type == ASSET_TYPE_IMAGE ? "image"
                    : type == ASSET_TYPE_XMODEL ? "model" : "asset", name.c_str());
    }
    for (int t = 0; t < t4::ASSET_TYPE_COUNT; ++t)
    {
        if (g_skipped[t])
            c.Warn("%d %s assets not converted yet", g_skipped[t], kT4TypeNames[t]);
        g_skipped[t] = 0;
    }
}
} // namespace t4conv
