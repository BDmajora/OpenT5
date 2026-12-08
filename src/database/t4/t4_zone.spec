# World at War zone stream spec: what the struct declarations in t4_xasset.h do not say (see tools/t4_load_gen.py).
# Blocks: 0 TEMP, 1 RUNTIME (not in the file), 4 VIRTUAL (default), 5 LARGE, 6 PHYSICAL.

# ---- assets: enum, struct, name
asset ASSET_TYPE_RAWFILE RawFile z.String(p->name)
asset ASSET_TYPE_STRINGTABLE StringTable z.String(p->name)
# WaW streams the string table struct itself into VIRTUAL (the patch zones' block sizes only add up this way)
headblock StringTable BLOCK_VIRTUAL
asset ASSET_TYPE_MATERIAL Material z.String(p->info.name)
asset ASSET_TYPE_TECHNIQUE_SET MaterialTechniqueSet z.String(p->name)
asset ASSET_TYPE_IMAGE GfxImage z.String(p->name)

# ---- rawfile / stringtable
RawFile.buffer count p->len + 1 kind data
StringTable.values count p->columnCount * p->rowCount

# ---- material
Material.textureTable count p->textureCount
Material.constantTable count p->constantCount align 16
Material.stateBitsTable count p->stateBitsCount
MaterialTextureDef.u.water when p->semantic == 11
MaterialTextureDef.u.image when p->semantic != 11
water_t.H0 count p->M * p->N
water_t.wTerm count p->M * p->N

# ---- technique set
MaterialTechniqueSet.remappedTechniqueSet kind skip
MaterialTechniqueSet.techniques kind custom
MaterialPass.vertexDecl kind data
MaterialPass.vertexShader kind data
MaterialPass.pixelShader kind data
MaterialPass.args count p->perPrimArgCount + p->perObjArgCount + p->stableArgCount
MaterialShaderArgument.u.literalConst when p->type == 1 || p->type == 7 count 4
MaterialVertexStreamRouting.decl kind skip
MaterialVertexShaderProgram.vs kind skip
MaterialPixelShaderProgram.ps kind skip
GfxVertexShaderLoadDef.program count p->programSize
GfxPixelShaderLoadDef.program count p->programSize

# ---- image
order GfxImage name texture
GfxImage.texture.loadDef kind custom
asset ASSET_TYPE_XMODEL XModel z.String(p->name)
asset ASSET_TYPE_XANIMPARTS XAnimParts z.String(p->name)
asset ASSET_TYPE_FX FxEffectDef z.String(p->name)
asset ASSET_TYPE_IMPACT_FX FxImpactTable z.String(p->name)
asset ASSET_TYPE_SOUND snd_alias_list_t z.String(p->aliasName)
asset ASSET_TYPE_LOADED_SOUND LoadedSound z.String(p->name)
asset ASSET_TYPE_LOCALIZE_ENTRY LocalizeEntry z.String(p->name)
asset ASSET_TYPE_FONT Font_s z.String(p->fontName)
asset ASSET_TYPE_LIGHT_DEF GfxLightDef z.String(p->name)
asset ASSET_TYPE_PHYSPRESET PhysPreset z.String(p->name)
asset ASSET_TYPE_PHYSCONSTRAINTS PhysConstraints z.String(p->name)
asset ASSET_TYPE_DESTRUCTIBLEDEF DestructibleDef z.String(p->name)
asset ASSET_TYPE_MAP_ENTS MapEnts z.String(p->name)

# ---- xmodel
XModel.boneNames count p->numBones
XModel.parentList count p->numBones - p->numRootBones
XModel.quats count 4 * (p->numBones - p->numRootBones)
XModel.trans count 4 * (p->numBones - p->numRootBones)
XModel.partClassification count p->numBones
XModel.baseMat count p->numBones
XModel.surfs count p->numsurfs
XModel.materialHandles count p->numsurfs
XModel.collSurfs count p->numCollSurfs
XModel.boneInfo count p->numBones
XModelStreamInfo.highMipBounds count cur_XModel->numsurfs
XModelCollSurf_s.collTris count p->numCollTris
order XSurface vertInfo verts0 vertList triIndices
XSurface.triIndices count 3 * p->triCount align 16
XSurfaceVertexInfo.vertsBlend count p->vertCount[0] + 3 * p->vertCount[1] + 5 * p->vertCount[2] + 7 * p->vertCount[3]
XSurface.verts0 count p->vertCount align 16
XSurface.vb0 kind skip
XSurface.indexBuffer kind skip
XSurface.vertList count p->vertListCount
XSurfaceCollisionTree.nodes count p->nodeCount align 16
XSurfaceCollisionTree.leafs count p->leafCount
PhysGeomList.geoms count p->count align 4
BrushWrapper.sides count p->numsides
BrushWrapper.baseAdjacentSide count p->totalEdgeCount
BrushWrapper.verts count p->numverts
BrushWrapper.planes count p->numsides

# ---- xanim (IW3 order)
order XAnimParts name names notify deltaPart dataByte dataShort dataInt randomDataShort randomDataByte randomDataInt indices
XAnimParts.names count p->boneCount[9]
XAnimParts.notify count p->notifyCount
XAnimParts.dataByte count p->dataByteCount
XAnimParts.dataShort count p->dataShortCount
XAnimParts.dataInt count p->dataIntCount
XAnimParts.randomDataShort count p->randomDataShortCount
XAnimParts.randomDataByte count p->randomDataByteCount
XAnimParts.randomDataInt count p->randomDataIntCount
XAnimParts.indices._1 when p->numframes < 256 count p->indexCount kind data
XAnimParts.indices._2 when p->numframes >= 256 count p->indexCount
XAnimDeltaPart.trans kind custom
XAnimDeltaPart.quat kind custom

# ---- fx
FxEffectDef.elemDefs count p->elemDefCountLooping + p->elemDefCountOneShot + p->elemDefCountEmission
FxElemDef.velSamples count p->velIntervalCount + 1
FxElemDef.visSamples count p->visStateIntervalCount + 1
FxElemDef.visuals.markArray when p->elemType == 10 count p->visualCount
FxElemDef.visuals.array when p->elemType != 10 && p->visualCount > 1 kind custom
FxElemDef.visuals.instance when p->elemType != 10 && p->visualCount <= 1 kind custom
FxTrailDef.verts count p->vertCount
FxTrailDef.inds count p->indCount
FxImpactTable.table count 16  # WaW has 16 impact types (CoD4: 12)

# ---- sound
snd_alias_list_t.head count p->count
SoundFile.u.loadSnd when p->type == 1
SoundFile.u.streamSnd when p->type == 2 || p->type == 3
PrimedSound.buffer count p->size block 5 align 2048
snd_asset.data count p->data_size

# ---- ui / misc
Font_s.glyphs count p->glyphCount
MapEnts.entityString count p->numEntityChars
PhysGeomInfo.brush align 4
DestructibleDef.pieces count p->numPieces
DestructibleModel.breakSound kind namestub

# ---- weapon (WaW WeaponDef is the whole weapon: no BO1-style variant split)
asset ASSET_TYPE_WEAPON WeaponDef z.String(p->szInternalName)
WeaponDef.bounceSound count 31
# weapon sounds stream as name stubs (the game looks the aliases up by name)
WeaponDef.@snd_alias_list_t kind namestub
flameTable.@snd_alias_list_t kind namestub
# per graph: its name, then its knots (originalAccuracyGraphKnots point back at those)
WeaponDef.accuracyGraphName kind custom
WeaponDef.accuracyGraphKnots kind none
WeaponDef.originalAccuracyGraphKnots count p->originalAccuracyGraphKnotCount[i0]

# ---- map: ComWorld (primary lights, water / burnable grids)
asset ASSET_TYPE_COMWORLD ComWorld z.String(p->name)
ComWorld.primaryLights count p->primaryLightCount
ComWorld.waterCells count p->numWaterCells
ComWorld.burnableCells count p->numBurnableCells
ComBurnableCell.data count 32

# ---- map: GfxWorld (CoD4 order; counts / alignments / RUNTIME placement from the Black Ops loader's equivalents)
asset ASSET_TYPE_GFXWORLD GfxWorld z.String(p->name)
order GfxWorld name baseName indices skyStartSurfs skyImage skyBoxModel sunLight reflectionProbes reflectionProbeTextures coronas dpvsPlanes cells lightmaps lightGrid lightmapPrimaryTextures lightmapSecondaryTextures models materialMemory vd vld sun outdoorImage cellCasterBits sceneDynModel sceneDynBrush primaryLightEntityShadowVis primaryLightDynEntShadowVis nonSunPrimaryLightForModelDynEnt shadowGeom lightRegion dpvs dpvsDyn worldLodChains worldLodInfos worldLodSurfaces waterBuffers waterMaterial
GfxWorld.indices count p->indexCount align 2
GfxWorld.skyStartSurfs count p->skySurfCount
GfxWorldVertexData.vertices count cur_GfxWorld->vertexCount align 4
GfxWorldVertexLayerData.data count cur_GfxWorld->vertexLayerDataSize align 1
GfxVertexBuffer.data kind skip
GfxWorld.sunLight align 4
GfxWorld.reflectionProbes count p->reflectionProbeCount
GfxWorld.reflectionProbeTextures count p->reflectionProbeCount block 1 align 4
GfxWorld.coronas count p->coronaCount
GfxWorldDpvsPlanes.planes count cur_GfxWorld->planeCount align 4
GfxWorldDpvsPlanes.nodes count cur_GfxWorld->nodeCount align 2
GfxWorldDpvsPlanes.sceneEntCellBits count p->cellCount << 9 block 1 align 4
GfxWorld.cells count p->dpvsPlanes.cellCount
GfxCell.aabbTree count p->aabbTreeCount
GfxCell.portals count p->portalCount
GfxCell.cullGroups count p->cullGroupCount
GfxCell.reflectionProbes count p->reflectionProbeCount align 1
GfxAabbTree.smodelIndexes count p->smodelIndexCount align 2
GfxPortalWritable.hullPoints kind skip
GfxPortalWritable.queuedParent kind skip
GfxPortal.vertices count p->vertexCount align 4
GfxWorld.lightmaps count p->lightmapCount * 2
GfxLightGrid.rowDataStart count p->maxs[p->rowAxis] - p->mins[p->rowAxis] + 1 align 2
GfxLightGrid.rawRowData count p->rawRowDataSize align 4
GfxLightGrid.entries count p->entryCount align 4
GfxLightGrid.colors count p->colorCount align 4
GfxWorld.lightmapPrimaryTextures count p->lightmapCount block 1 align 4
GfxWorld.lightmapSecondaryTextures count p->lightmapCount block 1 align 4
GfxWorld.models count p->modelCount
GfxWorld.materialMemory count p->materialMemoryCount
GfxWorld.cellCasterBits count p->dpvsPlanes.cellCount * ((p->dpvsPlanes.cellCount + 31) >> 5) block 1 align 4
GfxWorld.sceneDynModel count p->dpvsDyn.dynEntClientCount[0] block 1 align 4
GfxWorld.sceneDynBrush count p->dpvsDyn.dynEntClientCount[1] block 1 align 4
GfxWorld.primaryLightEntityShadowVis count (p->primaryLightCount - (p->sunPrimaryLightIndex + 1)) << 13 block 1 align 4
GfxWorld.primaryLightDynEntShadowVis count p->dpvsDyn.dynEntClientCount[i0] * (p->primaryLightCount - (p->sunPrimaryLightIndex + 1)) block 1 align 4
GfxWorld.nonSunPrimaryLightForModelDynEnt count p->dpvsDyn.dynEntClientCount[0] block 1 align 1
GfxWorld.shadowGeom count p->primaryLightCount
GfxShadowGeometry.sortedSurfIndex count p->surfaceCount align 2
GfxShadowGeometry.smodelIndex count p->smodelCount align 2
GfxWorld.lightRegion count p->primaryLightCount
GfxLightRegion.hulls count p->hullCount
GfxLightRegionHull.axis count p->axisCount
GfxWorldDpvsStatic.smodelVisData count p->smodelCount block 1 align 1
GfxWorldDpvsStatic.surfaceVisData count p->staticSurfaceCount block 1 align 1
GfxWorldDpvsStatic.lodData count 2 * p->smodelVisDataCount block 1 align 128
GfxWorldDpvsStatic.sortedSurfIndex count p->staticSurfaceCount align 2
GfxWorldDpvsStatic.smodelInsts count p->smodelCount
GfxWorldDpvsStatic.surfaces count cur_GfxWorld->surfaceCount align 4
GfxWorldDpvsStatic.cullGroups count cur_GfxWorld->cullGroupCount
GfxWorldDpvsStatic.smodelDrawInsts count p->smodelCount
GfxWorldDpvsStatic.surfaceMaterials count p->staticSurfaceCount block 1 align 4
GfxWorldDpvsStatic.surfaceCastsSunShadow count p->surfaceVisDataCount block 1 align 128
GfxWorldDpvsDynamic.dynEntCellBits count cur_GfxWorld->dpvsPlanes.cellCount * p->dynEntClientWordCount[i0] block 1 align 4
GfxWorldDpvsDynamic.dynEntVisData count 32 * p->dynEntClientWordCount[i0] block 1 align 16
GfxWorld.worldLodChains count p->worldLodChainCount
GfxWorld.worldLodInfos count p->worldLodInfoCount
GfxWorld.worldLodSurfaces count p->worldLodSurfaceCount
GfxWaterBuffer.buffer count p->bufferSize >> 4 align 4

# ---- map: GameWorldSp (AI path nodes; unlike Black Ops, no +128 runtime nodes in the stream)
asset ASSET_TYPE_GAMEWORLD_SP GameWorldSp z.String(p->name)
PathData.nodes count p->nodeCount
PathData.basenodes count p->nodeCount block 1 align 16
PathData.chainNodeForNode count p->nodeCount align 2
PathData.nodeForChainNode count p->nodeCount align 2
PathData.pathVis count p->visBytes align 1
PathData.nodeTree count p->nodeTreeCount
pathnode_constant_t.Links count p->totalLinkCount
pathnode_transient_t.pNextOpen kind skip
pathnode_transient_t.pPrevOpen kind skip
pathnode_transient_t.pParent kind skip
pathnode_tree_t.u.child when p->axis >= 0
pathnode_tree_t.u.s when p->axis < 0
pathnode_tree_nodes_t.nodes count p->nodeCount align 2

# ---- map: clipMap_t (collision; Black Ops order: leaf brushes before leaf brush nodes)
asset ASSET_TYPE_CLIPMAP clipMap_t z.String(p->name)
order clipMap_t name planes staticModelList materials brushsides brushEdges nodes leafs leafbrushes leafbrushNodes leafsurfaces verts brushVerts uinds triIndices triEdgeIsWalkable borders partitions aabbTrees cmodels brushes visibility mapEnts box_brush dynEntDefList dynEntPoseList dynEntClientList dynEntServerList dynEntCollList constraints
clipMap_t.planes count p->planeCount
clipMap_t.staticModelList count p->numStaticModels
clipMap_t.materials count p->numMaterials
clipMap_t.brushsides count p->numBrushSides
clipMap_t.brushEdges count p->numBrushEdges align 1
clipMap_t.nodes count p->numNodes
clipMap_t.leafs count p->numLeafs
clipMap_t.leafbrushes count p->numLeafBrushes align 2
clipMap_t.leafbrushNodes count p->leafbrushNodesCount
cLeafBrushNode_s.data.leaf when p->leafBrushCount > 0
cLeafBrushNodeLeaf_t.brushes count cur_cLeafBrushNode_s->leafBrushCount align 2
clipMap_t.leafsurfaces count p->numLeafSurfaces
clipMap_t.verts count p->vertCount
clipMap_t.brushVerts count p->numBrushVerts
clipMap_t.uinds count p->nuinds align 2
clipMap_t.triIndices count 3 * p->triCount align 2
clipMap_t.triEdgeIsWalkable count 4 * ((3 * p->triCount + 31) >> 5) align 1
clipMap_t.borders count p->borderCount
clipMap_t.partitions count p->partitionCount
clipMap_t.aabbTrees count p->aabbTreeCount align 16
clipMap_t.cmodels count p->numSubModels
clipMap_t.brushes count p->numBrushes align 16
cbrush_t.baseAdjacentSide align 1
clipMap_t.visibility count p->numClusters * p->clusterBytes align 1
clipMap_t.box_brush align 16
clipMap_t.dynEntDefList count p->dynEntCount[i0]
clipMap_t.dynEntPoseList count p->dynEntCount[i0] block 1 align 4
clipMap_t.dynEntClientList count p->dynEntCount[i0] block 1 align 4
clipMap_t.dynEntServerList count p->dynEntCount[i0 + 2] block 1 align 4
clipMap_t.dynEntCollList count p->dynEntCount[i0] block 1 align 4
clipMap_t.constraints count p->num_constraints
asset ASSET_TYPE_XMODELPIECES XModelPieces z.String(p->name)
XModelPieces.pieces count p->numpieces

# ---- menus (IW3 layout: menus in a MenuList are menu assets; item typeData by item type)
asset ASSET_TYPE_MENULIST MenuList z.String(p->name)
asset ASSET_TYPE_MENU menuDef_t z.String(p->window.name)
MenuList.menus count p->menuCount
menuDef_t.items count p->itemCount
statement_s.entries count p->numEntries
expressionEntry.data.operand when p->type == 1
Operand.internals.string when p->dataType == 2
itemDef_s.parent kind skip
itemDef_s.focusSound kind namestub
itemDef_s.typeData.listBox when p->type == 6
itemDef_s.typeData.editField when p->type == 0 || p->type == 19 || p->type == 4 || p->type == 9 || p->type == 10 || p->type == 11 || p->type == 14 || p->type == 16 || p->type == 17 || p->type == 18
itemDef_s.typeData.multi when p->type == 12
itemDef_s.typeData.enumDvarName when p->type == 13
itemDef_s.typeData.data kind skip
