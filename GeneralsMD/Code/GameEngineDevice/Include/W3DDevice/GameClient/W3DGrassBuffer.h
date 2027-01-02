/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/
// Modified 2026 by Olcay Seygan for Zero Hour Reforged; see the git history.

// FILE: W3DGrassBuffer.h
// The GroundFoliage option: grass tufts and shrubs swaying in the breeze, twigs and pebbles lying on
// the ground, stones on bare ground and boulders on cliffs.  The client's alone.  The map's cells are
// classified once at load into a grid this object owns (FoliagePlacement.h); chunks of 16 by 16 cells
// in the camera's view are baked into reusable buffers on demand and drawn after the
// trees with Trees.vso's own layout, the shader registered for Direct3D 11 as "shaders\\grass.vso".
// Nothing in GameEngine includes this and nothing here writes logic: logic never knows it is there.

#pragma once

#ifndef __W3DGRASS_BUFFER_H_
#define __W3DGRASS_BUFFER_H_

#include "always.h"
#include "dx8vertexbuffer.h"
#include "dx8indexbuffer.h"
#include "Lib/BaseType.h"
#include "Common/GameType.h"
#include "GameLogic/ScriptEngine.h"
#include "W3DDevice/GameClient/CinematicCloud.h"
#include "W3DDevice/GameClient/FoliagePlacement.h"
#include "W3DDevice/GameClient/GrassDetail.h"
#if defined(ZH_RENDERER_SDL_GPU)
#include "Platform/ModernWaterBuild.h"
#include "Vegetation/VegetationEvents.h"
#include "Vegetation/VegetationPlanting.h"
#include "Platform/WeaponMark.h"
#include "Vegetation/VegetationDraw.h"
#endif
#include <memory>
#include <vector>

class BaseHeightMapRenderObjClass;
class WorldHeightMap;
class CameraClass;
class TextureClass;
class Matrix3D;
class MeshClass;
class Vector3;
class AABoxClass;
class Drawable;
class RenderObjClass;
class W3DTreeBuffer;
namespace FloodPhysics { struct Surface; }

class W3DGrassBuffer
{
public:
	W3DGrassBuffer(BaseHeightMapRenderObjClass *terrain);
	~W3DGrassBuffer(void);

	/// A picture that can draw grass, fixed at startup: the Direct3D 11 frame or SDL3, not Classic, not -headless.
	static Bool available(void);
	/// Ground Foliage alone controls the existing tree variety and ground props.
	static Bool wanted(void);
	/// Either option, on ground this terrain object draws subdivided: getDrawnHeight is the ground drawn
	/// only there.  The lower terrain detail and -noTerrainSubdivide draw none.
	Bool drawable(void) const;
	/// Copy the classified terrain and current view when terrain detail changes mid-match.
	void takeGrid(const W3DGrassBuffer &from);

	/// Prepare the terrain once, at load or when the option is switched on mid-match.
	void classifyIfWanted(WorldHeightMap *map, const W3DTreeBuffer *trees);
	/// Classify a map's cells, roads, bridge ramps and the groves its trees stand in.  Nothing
	/// for the map already classified, so a device reset keeps the grid.
	void classify(WorldHeightMap *map, const W3DTreeBuffer *trees);
	/// Forget the map: the next classify builds the grid again.
	void clear(void);
	/// At render sync, after the viewer's shroud and stealth looks are current.
	void addStructureFootprint(const Coord3D &pos, Real major, Real minor, Real angle, Bool box);
	void addBackdropPanels(RenderObjClass *model);
	void applyStructureFootprints(void);
	/// The breeze and the pause, at the render's sync point (W3DTreeBuffer::stepTrees does the same).
#if defined(ZH_RENDERER_SDL_GPU)
	// Called with current observation and water data, before the next logic tick.
	void beginInteractions(std::unique_ptr<veg::Motion> &resume);
#if ZH_VULKAN_WATER
	void takeFloodForDraw(const FloodPhysics::Surface &water);
#endif
	bool takingUnits() const { return m_takeUnits; }
	bool takingInfantry() const { return m_takeUnits && !m_instanceFailed && m_field->surface.bends.samplingUnits(); }
	void visibleUnit(Drawable &draw);
	void blast(const Coord3D &at, Real radius);
	void vegetationHit(const Coord3D &at, const VegetationEffects::Hit &hit);
	void weaponGroundHit(const WeaponMark &mark, unsigned source, bool visible);
	veg::Battlefield *interactions() const { return m_field.get(); }
	bool snowy(float x, float y) const;
	bool fireGround(float x,float y,float radius) const;
#endif
	void takeBreezeForDraw(void);
	/// Draw visible ground cover. contentVersion is the terrain's: a change rebakes the chunks.
	/// world is the terrain's transform, set only when something is drawn.
	void drawGrass(CameraClass *camera, Int contentVersion, const Matrix3D &world);
	/// Only pieces with baked lighting need a refill when the light alone moves.
	void lightingChanged(void);
	/// Into the sun's map, from renderTreeShadowCasters with the sun's camera applied: every upright
	/// piece of the chunks the screen drew last, as it drew them (same sway, same thinning, the atlas's
	/// alpha cut), the flat cards left out.  Builds nothing.  Returns the pieces cast.
	Int drawGrassCasters(CameraClass *sunCamera, const Matrix3D &world);
	/// Device reset: everything the device holds goes; the next draw makes it again.
	void freeGrassBuffers(void);

private:
	enum {
		CHUNK_CELLS = 16,
		BLADE_CELLS = FoliagePlacement::BladeShade::CELLS,
		BLADE_SLOTS = FoliagePlacement::GrassDetail::DETAIL_SLOTS,
		FIELD_SLOTS = FoliagePlacement::GrassDetail::FIELD_SLOTS,
		// The native path caches compact instances instead of complete clump meshes.
		NATIVE_SLOTS = 512,
		// Both offsets in Slot::ends are 16-bit. Leave room for buffer rounding.
		MAX_CHUNK_VERTICES = 32768,
		MAX_CHUNK_INDICES = 63488,
		BUFFER_STEP = 2048,					///< a slot's buffers grow in these
		BUILDS_PER_FRAME = 2,				///< bakes a frame, dirty slots included; missing chunks take more while BUILD_BUDGET_MS lasts
		BUILD_BUDGET_MS = 3,				///< missing chunks only: after a minimap jump the far props fill in a few frames, not 1 to 2 s
		MAX_DRAWN_THIN = 25000			///< cards (tufts, twigs, pebbles) drawn in a frame at most
	};

	/** One chunk's pieces, in its own buffers, by FoliagePlacement::PieceGroup: the big trees, the rest
		that never thin, their flat ones, then the upright and the flat cards in rank order.  ends[i] is
		where piece i stops, indices in the low half, vertices in the high. */
	struct Slot
	{
		DX8VertexBufferClass *vb = NULL;
		DX8IndexBufferClass *ib = NULL;
		Int vbCapacity = 0;
		Int ibCapacity = 0;
		Int key = -1;							///< chunk index, -1 while free
		Int groups[FoliagePlacement::PIECE_GROUPS] = {};	///< pieces in each group
		Int drawnThin = 0;				///< upright cards the screen's last draw of it took, which the sun's map takes too
		Int leafCount = 0, drawnLeaves = 0;  ///< shuffled leaf quads after the ordinary pieces
#if defined(ZH_RENDERER_SDL_GPU)
		std::vector<veg::Plant> plants;
		veg::GrassFade fade;
		uint64_t revision = 0;
#endif
		struct PropSite { Real x, y, ground, top; bool canBurn, burned; };
		std::vector<PropSite> propSites; ///< include suppressed props so moving panels can uncover them
		std::vector<UnsignedInt> ends;
		UnsignedInt lastUsed = 0;	///< m_drawFrame it was last drawn on
		Bool dirty = FALSE;
		Bool footprintChanged = FALSE; ///< stale clearings must not survive the usual lighting rebuild budget
		TextureClass *contact = NULL;	///< blade slots only, rebuilt with the clumps
		Int contactCells = 0;			///< terrain cells appended after the final clump
	};

	struct ChunkPiece
	{
		UnsignedInt rank;
		Short x, y;
		UnsignedByte piece;		///< FoliagePlacement::Piece
		UnsignedByte k;				///< a tuft's slot
		UnsignedByte group;		///< FoliagePlacement::PieceGroup
	};

#if defined(ZH_RENDERER_SDL_GPU)
	std::unique_ptr<veg::Battlefield> m_field;
	uint64_t m_propAshVersion = 0;
	bool m_takeUnits = false;
	bool m_instanced = false, m_instanceFailed = false;
	veg::SceneGrass m_sceneGrass;
	TextureClass *m_flood = nullptr;
	int m_floodFrame = -1, m_floodViewer = -1;
	FoliagePlacement::GrassDetail::ZoomBlend m_fieldCoverage, m_fieldSpread;
	veg::Marks m_marks;
	std::vector<int> m_visiblePages, m_lastPages;
	Int m_marksTerrain = -1;
	void resetInteractiveGrass();
	void gatherMarks(CameraClass *camera);
	void queueGrass(Slot &slot, unsigned id, unsigned wanted);
	bool drawInstances(CameraClass *camera, const Matrix3D &world, const FoliagePlacement::GrassDetail::DenseLevel &lod);
#endif
	BaseHeightMapRenderObjClass *m_terrain;
	const WorldHeightMap *m_classifiedMap;	///< compared, never dereferenced
	Bool m_anyFoliage;											///< a map with nothing to draw builds nothing
	std::vector<UnsignedByte> m_cells;			///< FoliagePlacement::CELL_BYTES a cell, whole map, border included
	std::vector<UnsignedByte> m_openGround; ///< one byte per cell, zero under a building the viewer sees
	std::vector<FoliagePlacement::Footprint> m_footprints, m_nextFootprints;
	struct Mountain;
	struct Backdrops
	{
		std::vector<CinematicCloud::Panel> panels;
		std::vector<std::shared_ptr<const Mountain>> mountains;
		void clear() { panels.clear(); mountains.clear(); }
		bool intersects(Int key, Real x, Real y, Real ground, Real top) const;
	};
	Backdrops m_backdrops, m_nextBackdrops;
	std::vector<FoliagePlacement::BladeStyle> m_bladeStyles;	///< one per source tile
	// Local bounds keep grass on a plateau from making the whole height
	// of the map count against the visible blade budget.
	struct GrassPatch {
		Int cells = 0;
		Real low = 0, high = 0;
		void include(Real bottom, Real top);
	};
	struct GrassChunks {
		std::vector<GrassPatch> blades, field;
		void include(Int x, Int y, Int width, Int height, Real low, Real high);
	};
	GrassChunks m_grassChunks;
	const GrassChunks& grassChunks() const;
#if defined(ZH_RENDERER_SDL_GPU)
	// A much tighter frustum test than the tall tree and rock chunks.
	static constexpr Int COVER_CELLS = 8;
	struct CoverChunk {
		GrassPatch bounds;
		std::vector<veg::Plant> roots, visible;
		float largest=0;
		uint64_t revision = 0;
		bool dirty = true;
	};
	veg::planting::Biome m_biome = veg::planting::Biome::Grassland;
	// Dormant stands use the same open-ground mask as regular grass. Keep
	// their expanded bounds separate so the fallback uses the original grid.
	GrassChunks m_seasonalChunks;
	enum : UnsignedByte { COVER_ROOT = 1, DORMANT_GRASS = 2 };
	std::vector<UnsignedByte> m_coverCells; ///< roots which can bend under a passing unit
	std::vector<CoverChunk> m_coverChunks;
	uint64_t m_coverRevision = 0;
	void prepareCover(WorldHeightMap *map);
	void gatherCover(CameraClass *camera);
#endif
	std::vector<UnsignedByte> m_propChunks; ///< has non-tuft props, including shrubs
	Int m_width;
	Int m_height;
	Int m_border;
	Int m_chunksX;
	Int m_chunksY;

	struct VisibleChunk { Int key; Real dist; };
	std::vector<VisibleChunk> m_visible;
	std::vector<Int> m_visibleIndex; ///< chunk key to position in this layer's draw list
	std::vector<Slot *> m_drawSlots;
	std::vector<Slot> m_slots; ///< grow to the largest visible set, reuse on camera moves
	std::vector<Slot> m_bladeSlots = std::vector<Slot>(BLADE_SLOTS);
	Slot m_fieldSlots[FIELD_SLOTS];
	Bool m_replacedTufts;
	Bool m_bladesWithProps;
	Bool m_treeLighting = FALSE; ///< baked into the snow shrubs
	Bool m_leafLighting = FALSE; ///< leaf effects on the juniper needles
	std::vector<ChunkPiece> m_scratch;
	std::vector<VertexFormatXYZNDUV1> m_vertices;	///< a chunk baked here, then copied into its slot
	std::vector<UnsignedShort> m_indices;
	Real m_rockCorners[8][12][3];						///< FoliagePlacement::rockCorners, ROCK_VARIANTS of them
	std::vector<VertexFormatXYZNDUV1> m_leafVertices; ///< scratch space for optional leaf detail
	std::vector<unsigned> m_leafStarts;
	FoliagePlacement::TreeMesh m_dryGrass[FoliagePlacement::CLUMP_VARIANTS];
	FoliagePlacement::TreeMesh m_wintergreen[FoliagePlacement::CLUMP_VARIANTS];
	FoliagePlacement::TreeMesh m_snowShrubs[FoliagePlacement::SNOW_SHRUB_VARIANTS];
	IDirect3DVertexShader9 *m_vertexShader;
	IDirect3DVertexDeclaration9 *m_vertexDeclaration;
	Bool m_deviceFailed;		///< the shader would not load; tried again after a device reset
	TextureClass *m_texture;
	TextureClass *m_bladeAtlas = NULL;
	TextureClass *m_tufts = NULL;
	TextureClass *m_shrubLeaf = NULL;
	Bool m_textureMissing;

	UnsignedInt m_drawFrame;
	UnsignedInt m_grassTime = 0;
	FoliagePlacement::GrassDetail::ZoomBlend m_grassZoom;
	Int m_contentVersion;
	BreezeInfo m_breezeForDraw;
	Real m_stormForDraw = 0.f;
	Bool m_pauseForDraw;
	Real m_swayDirX;			///< the wind the chunks were baked for: the sway types follow it
	Real m_swayDirY;
	Real m_phase;
	UnsignedInt m_lastPhaseFrame;

	Bool makeDeviceObjects(Bool foliage, Bool blades);
	enum Layer { PROPS, FIELD_GRASS, DETAIL_GRASS };
	void drawChunks(CameraClass *camera, const Matrix3D &world, const Coord3D &focus, Layer layer, long long deadline,
		FoliagePlacement::GrassDetail::DenseLevel &lod, Real leafDetail = 0.f);
	void buildBlades(Slot &slot, Int key, Bool field);
	Bool uploadContacts(Slot &slot, const FoliagePlacement::BladeShade &shade);
	Coord3D drawFocus(CameraClass *camera) const;
	AABoxClass chunkBox(Int key) const;
	void addMountain(MeshClass *part);
	bool nearBackdrop(Int key, const Backdrops &backdrops) const;
	/// The tree pass's states, the shader and its constants, for the screen or the sun's map.
	void beginDraw(const Matrix3D &world, Bool sunPass, Layer layer = PROPS,
		Real coverage = 1.f, Real spread = 0.f, Real farField = 0.f);
	void endDraw(void);
	/// pieces first .. first + count - 1 of a slot, one draw
	void drawPieces(const Slot &slot, Int first, Int count);
	void drawShrubLeaves(const std::vector<Slot *> &slots);
	void drawRange(const Slot &slot, Int startIndex, Int indices, Int firstVertex, Int vertices);
	void dirtyAll(void);
	void dirtyScenery(void);
	void buildChunk(Slot &slot, Int key);
	Bool uploadChunk(Slot &slot);
	void clearRoadsAndBridges(void);
	void flagNeighbours(WorldHeightMap *map);
	void addGroves(const W3DTreeBuffer *trees);
	void logCounts(void);
	// one piece into m_vertices / m_indices; FALSE when the chunk is full
	Bool addCards(Real x, Real y, Real yaw, Int planes, Real height, Real halfWidth, Real sink,
		Int atlasCell, Bool mirror, Real sway, UnsignedInt top, UnsignedInt root);
	Bool addFlat(Real x, Real y, Real yaw, Real half, Int atlasCell, UnsignedInt colour);
	Bool addBush(const FoliagePlacement::ShrubSite &site, Bool arid, UnsignedInt light);
	void appendShrubLeaves(Slot &slot);
	Bool addPlantMesh(const FoliagePlacement::TreeMesh &mesh, Real x, Real y, Real ground, Real yaw, Real height,
		const Vector3 &tint, Bool juniper);
	void releaseSlot(Slot &slot);	///< its buffers gone, the slot free
	Bool addRock(Real x, Real y, Real yaw, Real radius, Real stretch, Int variant, Int atlasCell,
		Bool detailed, Real sink, const Vector3 &tint);
};

#endif  // end __W3DGRASS_BUFFER_H_
