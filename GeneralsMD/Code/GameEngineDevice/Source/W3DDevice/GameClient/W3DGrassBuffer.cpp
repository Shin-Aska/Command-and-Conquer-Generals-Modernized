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
// Modified 2026 by İlyas Akın for the macOS/Linux port; see NOTICE.md and the git history.
// Modified 2026 by Olcay Seygan for Zero Hour Reforged; see the git history.

// FILE: W3DGrassBuffer.cpp
// Ground Foliage and Enhanced Grass share a placement grid, chunk cache logic and wind shader. See
// W3DGrassBuffer.h and FoliagePlacement.h.

#include "W3DDevice/GameClient/W3DGrassBuffer.h"
#include "W3DDevice/GameClient/GrassArt.h"
#include "W3DDevice/GameClient/ShrubArt.h"
#include "W3DDevice/GameClient/FoliagePlacement.h"
#include "W3DDevice/GameClient/TerrainSubdivide.h"
#include "W3DDevice/GameClient/BaseHeightMap.h"
#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/W3DShroud.h"
#include "W3DDevice/GameClient/W3DTreeBuffer.h"
#include "W3DDevice/GameClient/Module/W3DTreeDraw.h"

#include "Common/FileSystem.h"
#include "Common/GameCommon.h"
#include "Common/Geometry.h"
#include "Common/GlobalData.h"
#include "Common/OptionsCatalog.h"
#include "Common/GameEngine.h"
#if defined(ZH_RENDERER_SDL_GPU)
#include "Common/file.h"
#include "GameClient/Drawable.h"
#include "GameClient/TerrainVisual.h"
#include "GameClient/WaterInteractions.h"
#include "GameLogic/PartitionManager.h"
#include "Platform/WaterFlood.h"
#include "W3DDevice/GameClient/FloodPhysics.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "W3DDevice/GameClient/W3DSmoothMotion.h"
#include "Vegetation/VegetationCover.h"
#endif
#include "Lib/Clock.h"
#include "Common/MapObject.h"
#include "Common/Recorder.h"
#include "Common/TerrainTypes.h"
#include "Common/ThingTemplate.h"
#include "GameClient/GameClient.h"
#include "GameClient/ObserverCamera.h"
#include "GameClient/Snow.h"
#include "GameClient/TerrainRoads.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/TerrainLogic.h"

#include <assetmgr.h>
#include <texture.h>
#include <surfaceclass.h>
#include "WW3D2/camera.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/hlod.h"
#include "WW3D2/mesh.h"
#include "WW3D2/meshmdl.h"
#include "Platform/EngineShaderName.h"
#include "WW3D2/dx11runtime.h"
#include "WW3D2/shader.h"
#include "wwmath.h"
#include "d3dx9runtime.h"
#include "d3d8shadertranslate.h"
#include "Platform/RenderTypes.h"

#include <algorithm>
#include <string>
#include <string.h>

using namespace FoliagePlacement;

static_assert(ROCK_VARIANTS == 8 && ROCK_CORNERS == 12, "W3DGrassBuffer::m_rockCorners is sized for these");

// Sizes are world units.  Infantry stand about twelve tall; a tuft comes to the knee.
#define GRASS_TEXTURE				"ReforgedFoliage.tga"
#define GRASS_TEXTURE_PATH	"Art/Textures/ReforgedFoliage.tga"
#define GRASS_SHADER_NAME		"shaders\\grass.vso"	///< shared native/DX11 foliage program
#define ATLAS_ROOT_ROW			246.0f	///< of a 256 cell: where a rooted card's roots are painted
#define TUFT_HEIGHT					5.5f		///< at scale one
#define TUFT_HALF_WIDTH			0.52f		///< of the height: an atlas cell is 256 wide and 246 to the root
#define TUFT_SINK						0.6f		///< a card's foot under the ground at each corner, so its cut edge never shows
#define FERN_HEIGHT					8.0f		///< big enough to read as a thicket under the trees
#define STUMP_HEIGHT				3.5f
#define LITTER_HALF					3.5f		///< at the largest; a patch is 0.6 to 1 of it
#define LITTER_TINT					0.65f		///< how far litter goes toward the ground's own colour, darkened: shaded ground, not a spot
#define LITTER_SHADE				0.7f		///< that colour's darkening
#define LITTER_GREY					0.4f		///< and how much of its saturation it loses
#define LOG_HALF						6.0f		///< the log lies corner to corner, so about seventeen long
#define BUSH_TINT						0.5f		///< how far a green bush takes the grass's hue under it
#define BUSH_BRIGHT					1.12f		///< and how much brighter it is for it
#define TWIG_HALF						3.5f		///< half the side of the flat card, at scale one
#define PEBBLE_HALF					2.3f
#define FLAT_LIFT						0.5f		///< a flat card over the drawn ground: what bends between its samples stays under it
#define FLAT_GRID						5				///< a flat card's vertices a side: under two units apart, inside the drawn half cells
#define STONE_RADIUS				2.2f		///< at scale one: about two units showing, under a soldier's knee
#define BOULDER_RADIUS			4.0f
#define BOULDER_BURY				0.3f		///< of the radius, further under for the quarter of the boulders half buried
#define FOOT_RISE						2.0f		///< how much higher a cliff or steep neighbour's middle stands for a cell to be its foot
#define ROCK_DROP						0.5f		///< of the radius: the most a rock's ground goes under the ground at its middle
#define ROCK_SINK						0.1f		///< of the radius, under the lowest ground beneath the rock
#define ROCK_CONTACT				0.6f		///< the light a rock keeps where it meets the ground
#define ROCK_DARK						0.45f		///< the light its side away from the sun keeps, of the lit side's
#define GROUND_TINT					0.6f		///< how far rocks and pebbles take the colour of the ground they lie on
#define ROOT_SHADE					0.65f		///< the roots' share of the light
#define NORMAL_TO_UP				0.5f		///< how far a card's normal goes from the ground's toward straight up
#define EDGE_FADE_CELLS			12			///< the heightmap's last cells, over which the cover thins to nothing
#define BIG_MESH_REACH			16.0f		///< how far branches reach past a chunk
#define PROP_CHUNK_HEADROOM	73.5f		///< preserve the original view and shadow culling bounds as the plants change
#define GUST_WAVE						220.0f	///< length of one gust across the field
#define SWAY_GAIN						2.5f		///< of the breeze's intensity: grass gives more than a tree
#define SWAY_MAX						0.7f		///< radians
#define SWAY_PERIOD_SHARE		0.6f		///< of the breeze's period: grass flutters faster than a tree sways
#define ROAD_MARGIN					5.0f
#define FOOTPRINT_MARGIN		3.0f
#define BRIDGE_RAMP_GAP			10.0f		///< ground this close under a bridge's deck is under its ends or ramps
#define DEFAULT_ROAD_WIDTH	30.0f
#define GRASS_ALPHAREF			0x80		///< the atlas is straight alpha cut at a half
#define GRASS_SUN_ALPHAREF	0x40		///< and in the sun's map, a quarter: endDraw invalidates the cached states, so the next draw sets its own

// The tree pass's shader: opaque, alpha tested, both faces, writes depth.
#define SC_GRASS ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE, ShaderClass::SRCBLEND_ONE, \
	ShaderClass::DSTBLEND_ZERO, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, ShaderClass::TEXTURING_ENABLE, \
	ShaderClass::ALPHATEST_ENABLE, ShaderClass::CULL_MODE_DISABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

static ShaderClass grassShader(SC_GRASS);

// Multiply the destination by one minus the shrouded coverage. Leave the terrain's
// depth intact. This blend is also excluded from sun receivers on both renderers.
static ShaderClass contactShader(SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_DISABLE,
	ShaderClass::COLOR_WRITE_ENABLE, ShaderClass::SRCBLEND_ZERO, ShaderClass::DSTBLEND_ONE_MINUS_SRC_COLOR,
	ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE,
	ShaderClass::TEXTURING_ENABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_DISABLE,
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE));

namespace
{
	Kind kindOf(TerrainClass terrainClass)
	{
		switch (terrainClass)
		{
		case TERRAIN_GRASS:
		case TERRAIN_ACCENT_GRASS:
		case TERRAIN_FIELD:
			return KIND_FULL;
		case TERRAIN_SWISS_1:
		case TERRAIN_SWISS_2:
		case TERRAIN_SWISS_3:
		case TERRAIN_EASTERN_EUROPE_1:
		case TERRAIN_EASTERN_EUROPE_2:
		case TERRAIN_EASTERN_EUROPE_3:
			return KIND_REGION;
		case TERRAIN_COBBLESTONE_GRASS:
		case TERRAIN_BEACH_PARK:
			return KIND_SPARSE;
		default:
			return KIND_NONE;
		}
	}

	/// What bare ground a class is; the vague ones are read by name.
	Bare bareOf(TerrainClass terrainClass, const char *name, Bool grassy)
	{
		switch (terrainClass)
		{
		case TERRAIN_DESERT_1:
		case TERRAIN_DESERT_2:
		case TERRAIN_DESERT_3:
		case TERRAIN_LIVE_DESERT:
		case TERRAIN_DRY_DESERT:
		case TERRAIN_SAND:
		case TERRAIN_ACCENT_SAND:
		case TERRAIN_TROPICAL_BEACH:
			return BARE_DESERT;
		case TERRAIN_DIRT:
			return BARE_DIRT;
		case TERRAIN_ROCK:
		case TERRAIN_ACCENT_ROCK:
		case TERRAIN_RUGGED_MOUNTAIN:
		case TERRAIN_CLIFF:
			return BARE_ROCKY;
		case TERRAIN_SNOW_1:
		case TERRAIN_SNOW_2:
		case TERRAIN_SNOW_3:
		case TERRAIN_RUGGED_SNOW:
		case TERRAIN_FLAT_SNOW:
			return BARE_SNOW;
		case TERRAIN_GRASS:
		case TERRAIN_ACCENT_GRASS:
		case TERRAIN_FIELD:
		case TERRAIN_COBBLESTONE_GRASS:
		case TERRAIN_BEACH_PARK:
			return BARE_NONE;
		case TERRAIN_ASPHALT:
		case TERRAIN_CONCRETE:
		case TERRAIN_URBAN:
		case TERRAIN_RESIDENTIAL:
		case TERRAIN_CHINA:
		case TERRAIN_WOOD:
		case TERRAIN_BLEND_EDGES:
			return BARE_PAVED;
		case TERRAIN_TRANSITION:
			return bareByName(name, BARE_DIRT);
		default:
			// the Swiss and Eastern Europe sets, and anything the table does not name
			return grassy ? BARE_NONE : bareByName(name, terrainClass == TERRAIN_NONE ? BARE_NONE : BARE_DIRT);
		}
	}

	/// A bridge's footprint: the box its four corners make, FOOTPRINT_MARGIN wider each way (a model need not
	/// be centred on the line it was drawn along), cleared only where the ground comes within BRIDGE_RAMP_GAP
	/// of the deck, which is its ends and ramps resting on it.  A valley floor far under the span keeps its cover.
	void clearBridge(Grid &grid, Bridge *bridge)
	{
		BridgeInfo info;
		bridge->getBridgeInfo(&info);
		const Real cx = (info.fromLeft.x + info.fromRight.x + info.toLeft.x + info.toRight.x) * 0.25f;
		const Real cy = (info.fromLeft.y + info.fromRight.y + info.toLeft.y + info.toRight.y) * 0.25f;
		const Real alongX = (info.toLeft.x + info.toRight.x - info.fromLeft.x - info.fromRight.x) * 0.5f;
		const Real alongY = (info.toLeft.y + info.toRight.y - info.fromLeft.y - info.fromRight.y) * 0.5f;
		const Real acrossX = info.fromLeft.x - info.fromRight.x, acrossY = info.fromLeft.y - info.fromRight.y;
		const Real length = sqrtf(alongX * alongX + alongY * alongY);
		const Real width = sqrtf(acrossX * acrossX + acrossY * acrossY);
		if (length <= 0.0f || width <= 0.0f || TheTerrainLogic == NULL) {
			return;
		}
		const Real c = alongX / length, s = alongY / length;
		const Real halfX = length * 0.5f + FOOTPRINT_MARGIN, halfY = width * 0.5f + FOOTPRINT_MARGIN;
		const Real ex = fabsf(c) * halfX + fabsf(s) * halfY, ey = fabsf(s) * halfX + fabsf(c) * halfY;
		const Range r = cellRange(grid, cx - ex, cy - ey, cx + ex, cy + ey);
		for (Int j = r.loY; j <= r.hiY; ++j) {
			for (Int i = r.loX; i <= r.hiX; ++i) {
				Coord3D at;
				at.x = grid.originX + (i + 0.5f) * grid.cellSize;
				at.y = grid.originY + (j + 0.5f) * grid.cellSize;
				at.z = 0.0f;
				const Real u = (at.x - cx) * c + (at.y - cy) * s, v = -(at.x - cx) * s + (at.y - cy) * c;
				if (fabsf(u) <= halfX && fabsf(v) <= halfY
						&& bridge->getBridgeHeight(&at, NULL) - TheTerrainLogic->getGroundHeight(at.x, at.y) <= BRIDGE_RAMP_GAP) {
					clearCell(grid, i, j);
				}
			}
		}
	}

	/// W3DTreeBuffer::doLighting without the vertex colour: the map's terrain lights on one normal.
	UnsignedInt lightOn(const Vector3 &normal, Real scale)
	{
		const GlobalData::TerrainLighting *lights = TheGlobalData->m_terrainLighting[TheGlobalData->m_timeOfDay];
		Real r = lights[0].ambient.red, g = lights[0].ambient.green, b = lights[0].ambient.blue;
		for (Int i = 0; i < MAX_GLOBAL_LIGHTS; i++) {
			Vector3 dir(lights[i].lightPos.x, lights[i].lightPos.y, lights[i].lightPos.z);
			dir.Normalize();
			Real shade = -Vector3::Dot_Product(dir, normal);
			if (shade > 1.0f) shade = 1.0f;
			if (shade < 0.0f) shade = 0.0f;
			r += shade * lights[i].diffuse.red;
			g += shade * lights[i].diffuse.green;
			b += shade * lights[i].diffuse.blue;
		}
		r = WWMath::Clamp(r * scale, 0.0f, 1.0f);
		g = WWMath::Clamp(g * scale, 0.0f, 1.0f);
		b = WWMath::Clamp(b * scale, 0.0f, 1.0f);
		return 0xFF000000u | (REAL_TO_UNSIGNEDINT(r * 255.0f) << 16) | (REAL_TO_UNSIGNEDINT(g * 255.0f) << 8) | REAL_TO_UNSIGNEDINT(b * 255.0f);
	}

	/// A lit colour times a tint, each channel.
	UnsignedInt tinted(UnsignedInt colour, const Vector3 &tint)
	{
		const Real r = WWMath::Clamp(((colour >> 16) & 0xFF) * tint.X, 0.0f, 255.0f);
		const Real g = WWMath::Clamp(((colour >> 8) & 0xFF) * tint.Y, 0.0f, 255.0f);
		const Real b = WWMath::Clamp((colour & 0xFF) * tint.Z, 0.0f, 255.0f);
		return 0xFF000000u | (REAL_TO_UNSIGNEDINT(r) << 16) | (REAL_TO_UNSIGNEDINT(g) << 8) | REAL_TO_UNSIGNEDINT(b);
	}

	/// The ground's colour where a rock or pebble lies (its tile's average), as a tint: the ground's
	/// hue, some of its darkness, GROUND_TINT of the way from white.  Grey stone on warm sand read as a
	/// stain; tinted it belongs to the map.
	Vector3 groundTint(WorldHeightMap *map, Real x, Real y)
	{
		RGBColor c;
		map->getTerrainColorAt(x, y, &c);
		Real top = c.red > c.green ? c.red : c.green;
		if (c.blue > top) top = c.blue;
		if (top < 0.05f) {
			return Vector3(1.0f, 1.0f, 1.0f);
		}
		const Real level = (0.55f + 0.45f * top) / top;
		const Vector3 hue(c.red * level, c.green * level, c.blue * level);
		return Vector3(1.0f, 1.0f, 1.0f) * (1.0f - GROUND_TINT) + hue * GROUND_TINT;
	}

	/// A green bush's tint: the grass's hue under it at full brightness, BUSH_TINT of the way from
	/// white, a little brighter, so it reads as living green and not as a dead patch.
	Vector3 bushTint(WorldHeightMap *map, Real x, Real y)
	{
		RGBColor c;
		map->getTerrainColorAt(x, y, &c);
		Real top = c.red > c.green ? c.red : c.green;
		if (c.blue > top) top = c.blue;
		if (top < 0.05f) {
			return Vector3(1.0f, 1.0f, 1.0f);
		}
		const Vector3 hue(c.red / top, c.green / top, c.blue / top);
		return (Vector3(1.0f, 1.0f, 1.0f) * (1.0f - BUSH_TINT) + hue * BUSH_TINT) * BUSH_BRIGHT;
	}

	/// Leaf and needle litter's tint: LITTER_TINT of the way toward the ground's own colour, darkened
	/// and greyed, so a grove's floor reads as the same ground in shade.  Taken raw, the painted
	/// red-brown leaves were rust spots at the default camera.
	Vector3 litterTint(WorldHeightMap *map, Real x, Real y)
	{
		RGBColor c;
		map->getTerrainColorAt(x, y, &c);
		const Real grey = 0.3f * c.red + 0.59f * c.green + 0.11f * c.blue;
		const Vector3 ground((c.red + (grey - c.red) * LITTER_GREY) * LITTER_SHADE,
			(c.green + (grey - c.green) * LITTER_GREY) * LITTER_SHADE, (c.blue + (grey - c.blue) * LITTER_GREY) * LITTER_SHADE);
		return Vector3(1.0f, 1.0f, 1.0f) * (1.0f - LITTER_TINT) + ground * LITTER_TINT;
	}

	/// A rock face: the ground's own light, falling to ROCK_DARK of it on the side away from the sun,
	/// so a stone has a shadowed side instead of the ambient-flat grey it was; then tint and shade.
	UnsignedInt lightRock(const Vector3 &normal, const Vector3 &tint, Real shade, Real dark = ROCK_DARK, Real *exposure = NULL)
	{
		const GlobalData::TerrainLighting *lights = TheGlobalData->m_terrainLighting[TheGlobalData->m_timeOfDay];
		Vector3 sun(lights[0].lightPos.x, lights[0].lightPos.y, lights[0].lightPos.z);
		sun.Normalize();
		const Real facing = WWMath::Clamp(-Vector3::Dot_Product(sun, normal), 0.0f, 1.0f);
		if (exposure) *exposure = facing;
		const Real light = (dark + (1.0f - dark) * facing) * shade;
		return tinted(lightOn(Vector3(0.0f, 0.0f, 1.0f), 1.0f), tint * light);
	}

	/// The cell's slope from the drawn map's corners, bent upShare of the way toward straight up.
	Vector3 cellNormal(WorldHeightMap *map, Int x, Int y, Real upShare)
	{
		const Real h00 = map->getHeight(x, y) * MAP_HEIGHT_SCALE, h10 = map->getHeight(x + 1, y) * MAP_HEIGHT_SCALE;
		const Real h01 = map->getHeight(x, y + 1) * MAP_HEIGHT_SCALE, h11 = map->getHeight(x + 1, y + 1) * MAP_HEIGHT_SCALE;
		Vector3 normal(-((h10 - h00) + (h11 - h01)) * 0.5f, -((h01 - h00) + (h11 - h10)) * 0.5f, MAP_XY_FACTOR);
		normal.Normalize();
		normal = normal * (1.0f - upShare) + Vector3(0.0f, 0.0f, upShare);
		normal.Normalize();
		return normal;
	}

	/// An atlas cell's corners in texture space, half a texel in.
	void atlasCorners(Int cell, Real &u0, Real &v0, Real &u1, Real &v1)
	{
		const Real atlasU = 1.0f / (256.0f * ATLAS_COLUMNS), atlasV = 1.0f / (256.0f * ATLAS_ROWS);
		const Int col = cell % ATLAS_COLUMNS, row = cell / ATLAS_COLUMNS;
		u0 = (col * 256 + 0.5f) * atlasU;
		u1 = (col * 256 + 255.5f) * atlasU;
		v0 = (row * 256 + 0.5f) * atlasV;
		v1 = (row * 256 + 255.5f) * atlasV;
	}

	void putVertex(VertexFormatXYZNDUV1 &v, Real x, Real y, Real z, Real sway, Real root, UnsignedInt colour, Real u, Real t)
	{
		v.x = x;
		v.y = y;
		v.z = z;
		v.nx = sway;		// Trees.vso: c[8 + type], c8 being still
		v.ny = 1.0f;		// the colour factor
		v.nz = root;		// z - root is the vertex's sway amplitude
		v.diffuse = colour;
		v.u1 = u;
		v.v1 = t;
	}
}

W3DGrassBuffer::W3DGrassBuffer(BaseHeightMapRenderObjClass *terrain) :
	m_terrain(terrain),
	m_classifiedMap(NULL),
	m_anyFoliage(FALSE),
	m_width(0),
	m_height(0),
	m_border(0),
	m_chunksX(0),
	m_chunksY(0),
	m_replacedTufts(FALSE),
	m_bladesWithProps(FALSE),
	m_vertexShader(NULL),
	m_vertexDeclaration(NULL),
	m_deviceFailed(FALSE),
	m_texture(NULL),
	m_textureMissing(FALSE),
	m_drawFrame(0),
	m_contentVersion(-1),
	m_breezeForDraw(),
	m_pauseForDraw(FALSE),
	m_swayDirX(1.0f),
	m_swayDirY(0.0f),
	m_phase(0.0f),
	m_lastPhaseFrame(0)
{
	for (Int v = 0; v < ROCK_VARIANTS; v++) {
		rockCorners(v, m_rockCorners[v]);
	}
	for (Int v = 0; v < CLUMP_VARIANTS; v++) {
		clumpMesh(PIECE_DRY_GRASS, v, m_dryGrass[v]);
		clumpMesh(PIECE_WINTERGREEN, v, m_wintergreen[v]);
	}
	for (Int v = 0; v < SNOW_SHRUB_VARIANTS; v++) {
		snowShrubMesh(v, m_snowShrubs[v]);
	}
}

W3DGrassBuffer::~W3DGrassBuffer(void)
{
	freeGrassBuffers();
	REF_PTR_RELEASE(m_texture);
}

/** Use the same renderer capability as the Ground Foliage option, including SDL GPU on Windows. */
Bool W3DGrassBuffer::available(void)
{
	if (TheGlobalData == NULL || TheGlobalData->m_headless || TheGlobalData->m_classicGraphics) {
		return FALSE;
	}
	return DX8Wrapper::Supports_Renderer_Feature(RendererFeature::GroundFoliage);
}

Bool W3DGrassBuffer::wanted(void)
{
	return available() && TheGlobalData->m_groundFoliage;
}

static bool interactiveGrassWanted()
{
#if defined(ZH_RENDERER_SDL_GPU)
	return TheGlobalData->m_interactiveVegetation &&
		DX8Wrapper::Supports_Renderer_Feature(RendererFeature::InteractiveVegetation);
#else
	return false;
#endif
}

Bool W3DGrassBuffer::drawable(void) const
{
	return available() && (TheGlobalData->m_groundFoliage || TheGlobalData->m_grassQuality != GRASS_OFF || interactiveGrassWanted())
		&& m_terrain != NULL && m_terrain->terrainSubdivided();
}

void W3DGrassBuffer::classifyIfWanted(WorldHeightMap *map, const W3DTreeBuffer *trees)
{
	if (map == NULL || !drawable()) {
		return;
	}
	if (map != m_classifiedMap) {
		classify(map, trees);
	}
	// The terrain census also records which chunks need props with 3D grass on.
	if (TheGlobalData->m_groundFoliage && m_propChunks.empty() && !m_cells.empty()) logCounts();
}

void W3DGrassBuffer::takeGrid(const W3DGrassBuffer &from)
{
	clear();
	m_classifiedMap = from.m_classifiedMap;
	m_anyFoliage = from.m_anyFoliage;
	m_cells = from.m_cells;
	m_openGround = from.m_openGround;
	m_footprints = from.m_footprints;
	m_backdrops = from.m_backdrops;
	m_propChunks = from.m_propChunks;
	m_bladeStyles = from.m_bladeStyles;
	m_grassChunks = from.m_grassChunks;
	m_width = from.m_width;
	m_height = from.m_height;
	m_border = from.m_border;
	m_chunksX = from.m_chunksX;
	m_chunksY = from.m_chunksY;
}

void W3DGrassBuffer::clear(void)
{
	m_grassZoom = {};
#if defined(ZH_RENDERER_SDL_GPU)
	m_sceneGrass.flood = nullptr;
	REF_PTR_RELEASE(m_flood);
	if (m_field) resetInteractiveGrass();
#endif
	m_classifiedMap = NULL;
	m_anyFoliage = FALSE;
	m_cells.clear();
	m_openGround.clear();
	m_footprints.clear();
	m_nextFootprints.clear();
	m_backdrops.clear();
	m_nextBackdrops.clear();
	m_propChunks.clear();
	m_bladeStyles.clear();
	m_grassChunks = {};
	for (Slot &slot : m_fieldSlots) releaseSlot(slot);
	for (Slot &slot : m_bladeSlots) releaseSlot(slot);
	m_width = m_height = m_border = m_chunksX = m_chunksY = 0;
	for (Slot &slot : m_slots) releaseSlot(slot);
	m_slots.clear();
	m_drawSlots.clear();
}

void W3DGrassBuffer::releaseSlot(Slot &slot)
{
#if defined(ZH_RENDERER_SDL_GPU)
	std::vector<veg::Plant>().swap(slot.plants);
	slot.fade = {};
#endif
	std::vector<Slot::PropSite>().swap(slot.propSites);
	REF_PTR_RELEASE(slot.contact);
	slot.contactCells = 0;
	REF_PTR_RELEASE(slot.vb);
	REF_PTR_RELEASE(slot.ib);
	slot.vbCapacity = 0;
	slot.ibCapacity = 0;
	slot.key = -1;
	memset(slot.groups, 0, sizeof(slot.groups));
	slot.ends.clear();
}

void W3DGrassBuffer::freeGrassBuffers(void)
{
#if defined(ZH_RENDERER_SDL_GPU)
	// The terrain survives a display change. Release only native resources
	// here so its track and scorch history can be uploaded on the new device.
	if (m_field) veg::releaseScene(DX8Wrapper::_Get_D3D_Device());
	m_sceneGrass.flood = nullptr;
	REF_PTR_RELEASE(m_flood);
	m_instanceFailed = false;
#endif
	for (Slot &slot : m_slots) releaseSlot(slot);
	REF_PTR_RELEASE(m_shrubLeaf);
	for (Slot &slot : m_bladeSlots) releaseSlot(slot);
	for (Slot &slot : m_fieldSlots) releaseSlot(slot);
	REF_PTR_RELEASE(m_bladeAtlas);
	REF_PTR_RELEASE(m_tufts);
	if (m_vertexShader) {
		m_vertexShader->Release();
		m_vertexShader = NULL;
	}
	if (m_vertexDeclaration) {
		m_vertexDeclaration->Release();
		m_vertexDeclaration = NULL;
	}
	m_deviceFailed = FALSE;
}

void W3DGrassBuffer::GrassPatch::include(Real bottom, Real top)
{
	if (!cells || bottom < low) low = bottom;
	if (!cells || top > high) high = top;
	++cells;
}

void W3DGrassBuffer::GrassChunks::include(Int x, Int y, Int width, Int height, Real low, Real high)
{
	auto mark = [&](std::vector<GrassPatch>& patches, Int side) {
		const Int across = (width + side - 1) / side;
		if (patches.empty()) patches.resize(across * ((height + side - 1) / side));
		patches[(y / side) * across + x / side].include(low,high);
	};
	mark(blades, BLADE_CELLS);
	mark(field, GrassDetail::PATCH_CELLS);
}

const W3DGrassBuffer::GrassChunks& W3DGrassBuffer::grassChunks() const
{
#if defined(ZH_RENDERER_SDL_GPU)
	if (m_instanced && !m_seasonalChunks.blades.empty()) return m_seasonalChunks;
#endif
	return m_grassChunks;
}

//-------------------------------------------------------------------------------------------------
/** The grid.  Once a map, at its load, so TheTerrainLogic's water is read while no tick runs. */
//-------------------------------------------------------------------------------------------------
void W3DGrassBuffer::classify(WorldHeightMap *map, const W3DTreeBuffer *trees)
{
	if (map == NULL || map == m_classifiedMap || !available()) {
		return;	// a picture that never draws grass (-headless, Classic, -d3d9) never pays for the grid
	}
	clear();
	m_classifiedMap = map;
	m_width = map->getXExtent();
	m_height = map->getYExtent();
	m_border = map->getBorderSizeInline();
	m_chunksX = (m_width + CHUNK_CELLS - 1) / CHUNK_CELLS;
	m_chunksY = (m_height + CHUNK_CELLS - 1) / CHUNK_CELLS;
	m_cells.assign((size_t)m_width * m_height * CELL_BYTES, 0);
	m_openGround.assign((size_t)m_width * m_height, 1);

	// WorldHeightMap names this class a friend for these
	const Short *tiles = map->m_tileNdxes;
	const Short *blends = map->m_blendTileNdxes;
	const Short *extraBlends = map->m_extraBlendTileNdxes;
	const Short *cliffInfo = map->m_cliffInfoNdxes;
	const TBlendTileInfo *blendTiles = map->m_blendedTiles;
	const TBlendTileInfo *extraBlendTiles = map->m_extraBlendedTiles;
	if (tiles == NULL || m_width < 2 || m_height < 2) {
		return;
	}

	// tile -> what grows on it, through the tile's Terrain.ini class
	struct TileInfo { UnsignedByte grass, stones, twigs, rock, known, bare, light; };
	TileInfo tileInfo[NUM_SOURCE_TILES];
	memset(tileInfo, 0, sizeof(tileInfo));
	m_bladeStyles.assign(NUM_SOURCE_TILES, NO_BLADES);
	const Int numClasses = min(map->m_numTextureClasses, (Int)NUM_TEXTURE_CLASSES);
	const TXTextureClass *classes = map->m_textureClasses;
	for (Int i = 0; i < numClasses; i++) {
		if (classes[i].firstTile < 0) {
			continue;
		}
		TerrainType *terrain = TheTerrainTypes ? TheTerrainTypes->findTerrain(classes[i].name) : NULL;	// a map may name one its data lacks
		const char *name = classes[i].name.str();
		const Bool named = nameHasGrass(name);
		const bool cropRows = cropRowPaint(name);
		const TerrainClass terrainClass = terrain != NULL ? terrain->getClass() : TERRAIN_NONE;
		TileInfo info = {};
		info.grass = terrain != NULL ? kindDensity(kindOf(terrainClass), named) : (named ? 255 : 0);
		const Bare bare = bareOf(terrainClass, name, info.grass == 255);
		info.stones = stoneDensity(bare);
		info.twigs = twigDensity(info.grass, bare);
		info.rock = (UnsignedByte)rockOf(bare, name);
		info.known = 1;
		info.bare = (UnsignedByte)bare;
		const Int end = min(classes[i].firstTile + classes[i].numTiles, (Int)NUM_SOURCE_TILES);
		Int samples = 0, red = 0, green = 0, blue = 0;
		for (Int t = classes[i].firstTile; t < end; t++) {
			tileInfo[t] = info;
			if (cropRows) m_bladeStyles[t] = ROW_CROP;
			// the tile's painting mipped to one texel, as getTerrainColorAt reads it: its brightness
			TileData *tile = map->getSourceTile(t);
			const UnsignedByte *texel = tile ? tile->getRGBDataForWidth(1) : NULL;
			tileInfo[t].light = texel ? (UnsignedByte)((texel[2] * 77 + texel[1] * 150 + texel[0] * 29) >> 8) : 0;	// BGRA
			if (named && texel) {
				red += texel[2];
				green += texel[1];
				blue += texel[0];
				++samples;
			}
		}
		if (samples) {
			const Real scale = 1.0f / (255 * samples);
			const BladeStyle style = bladeStyle(name, red * scale, green * scale, blue * scale);
			std::fill(m_bladeStyles.begin() + classes[i].firstTile, m_bladeStyles.begin() + end, style);
		}
	}
	TileInfo none;
	memset(&none, 0, sizeof(none));

	for (Int y = 0; y < m_height - 1; y++) {
		for (Int x = 0; x < m_width - 1; x++) {
			const Int ndx = y * m_width + x;
			// the heightmap's last EDGE_FADE_CELLS lose more cells the nearer the edge, everything a cell
			// grows with them (the border's bunchgrass and snow shrubs too), so the cover ends in a ragged fringe and
			// not a straight line where the land past the edge carries on bare
			const Int edgeCells = min(min(x, y), min(m_width - 2 - x, m_height - 2 - y));
			if (edgeCells < EDGE_FADE_CELLS
					&& unit(hash(x, y, SALT_KIND + 0x42)) * EDGE_FADE_CELLS >= edgeCells + 0.5f) {
				continue;
			}
			const Int baseTile = tiles[ndx] >> 2;
			const TileInfo &base = (baseTile >= 0 && baseTile < NUM_SOURCE_TILES) ? tileInfo[baseTile] : none;
			const Short b = blends ? blends[ndx] : 0;
			const Bool hasOverlay = b > 0 && b < NUM_BLEND_TILES;
			const Int overlayTile = hasOverlay ? blendTiles[b].blendNdx >> 2 : -1;
			const TileInfo &overlay = (overlayTile >= 0 && overlayTile < NUM_SOURCE_TILES) ? tileInfo[overlayTile] : none;
			const Short e = extraBlends ? extraBlends[ndx] : 0;
			const Bool hasExtra = e > 0 && e < NUM_BLEND_TILES;
			const Int extraTile = hasExtra ? extraBlendTiles[e].blendNdx >> 2 : -1;
			const TileInfo &extra = (extraTile >= 0 && extraTile < NUM_SOURCE_TILES) ? tileInfo[extraTile] : none;

			// Both alpha passes index the same blend table in WorldHeightMap::getExtraAlphaUVData.
			const Int third = hasExtra && e < map->m_numBlendedTiles ? blendTiles[e].blendNdx >> 2 : -1;
			const Bool blades = (baseTile >= 0 && baseTile < NUM_SOURCE_TILES && m_bladeStyles[baseTile])
				|| (overlayTile >= 0 && overlayTile < NUM_SOURCE_TILES && m_bladeStyles[overlayTile])
				|| (third >= 0 && third < NUM_SOURCE_TILES && m_bladeStyles[third]);
			UnsignedByte *cell = &m_cells[(size_t)ndx * CELL_BYTES];
			const UnsignedByte grass = blendMean(base.grass, hasOverlay, overlay.grass, hasExtra, extra.grass);
			const UnsignedByte stones = blendMean(base.stones, hasOverlay, overlay.stones, hasExtra, extra.stones);
			const UnsignedByte twigs = blendMean(base.twigs, hasOverlay, overlay.twigs, hasExtra, extra.twigs);
			const UnsignedByte rock = base.known ? base.rock : overlay.rock;
			const UnsignedByte light = blendMean(base.light, hasOverlay, overlay.light, hasExtra, extra.light);
			const Bool cliff = map->getCliffState(x, y);
			const Real h00 = map->getHeight(x, y) * MAP_HEIGHT_SCALE, h10 = map->getHeight(x + 1, y) * MAP_HEIGHT_SCALE;
			const Real h01 = map->getHeight(x, y + 1) * MAP_HEIGHT_SCALE, h11 = map->getHeight(x + 1, y + 1) * MAP_HEIGHT_SCALE;
			// a face the pathfinder still lets units onto (a cliff texture, or a slope under its 9.8
			// units a cell): nothing on it, and its foot is where the open ground starts below it
			const Bool steep = !cliff && ((cliffInfo && cliffInfo[ndx] != 0) || tooSteep(h00, h10, h01, h11, MAP_XY_FACTOR));
			// the base tile's bare ground, and the border strip outside the playable map
			const Bool border = x < m_border || y < m_border || x >= m_width - 1 - m_border || y >= m_height - 1 - m_border;
			UnsignedByte kind = (UnsignedByte)((base.known ? base.bare : overlay.bare) | (border ? KIND_BORDER : 0));
			if (!blades && grass == 0 && stones == 0 && twigs == 0 && !cliff && !steep) {
				if (border && TheTerrainLogic
					&& TheTerrainLogic->isUnderwater((x - m_border + 0.5f) * MAP_XY_FACTOR, (y - m_border + 0.5f) * MAP_XY_FACTOR)) {
					continue;	// no tree on the sea bed past the map's edge
				}
				cell[BYTE_FLAGS] = rock;	// a cliff's foot may still gather stones of it
				cell[BYTE_KIND] = kind;
				cell[BYTE_LIGHT] = light;
				continue;
			}
			if (TheTerrainLogic
				&& TheTerrainLogic->isUnderwater((x - m_border + 0.5f) * MAP_XY_FACTOR, (y - m_border + 0.5f) * MAP_XY_FACTOR)) {
				continue;
			}
			cell[BYTE_FLAGS] = rock;
			cell[BYTE_KIND] = kind;
			cell[BYTE_LIGHT] = light;
			if (cliff) {
				// impassable: nothing grows, and the boulders gather at its foot; a gentle ledge
				// holds the odd small stone
				cell[BYTE_FLAGS] |= CF_CLIFF;
				if (!tooSteep(h00, h10, h01, h11, MAP_XY_FACTOR * LEDGE_SPAN / MAX_SLOPE)) {
					cell[BYTE_FLAGS] |= CF_LEDGE;
				}
				continue;
			}
			if (steep) {
				cell[BYTE_FLAGS] |= CF_STEEP;
				continue;
			}
			if (blades) {
				cell[BYTE_KIND] |= KIND_BLADES;
				const Real lo = min(min(h00,h01),min(h10,h11)), hi = max(max(h00,h01),max(h10,h11));
				m_grassChunks.include(x,y,m_width,m_height,lo,hi);
			}
			cell[BYTE_GRASS] = grass;
			cell[BYTE_STONES] = stones;
			cell[BYTE_TWIGS] = twigs;
		}
	}
	flagNeighbours(map);
	addGroves(trees);
	clearRoadsAndBridges();
}

//-------------------------------------------------------------------------------------------------
/** The flags a cell takes from its neighbours: the foot of a cliff, and where grass meets bare ground.
	A foot is open ground beside a cliff or a steep cell, never a steep cell itself: a scree band
	under a cliff pushes the foot out to where the ground levels, and nothing sits on the face.  And
	only below it: the open ground at a cliff's top edge is no foot, since a rock there would be
	sunk to the ground at the bottom of the drop. */
//-------------------------------------------------------------------------------------------------
void W3DGrassBuffer::flagNeighbours(WorldHeightMap *map)
{
	// a cell's middle height, the mean of its corners
	#define CELL_MEAN(cx, cy) ((map->getHeight(cx, cy) + map->getHeight((cx) + 1, cy) + map->getHeight(cx, (cy) + 1) \
		+ map->getHeight((cx) + 1, (cy) + 1)) * (MAP_HEIGHT_SCALE * 0.25f))
	for (Int y = 0; y < m_height - 1; y++) {
		for (Int x = 0; x < m_width - 1; x++) {
			UnsignedByte *cell = &m_cells[((size_t)y * m_width + x) * CELL_BYTES];
			if (cell[BYTE_FLAGS] & (CF_CLIFF | CF_STEEP)) {
				continue;
			}
			const Real here = CELL_MEAN(x, y);
			const Bool grassy = cell[BYTE_GRASS] != 0;
			Bool foot = FALSE, edge = FALSE, hug = FALSE;
			for (Int dy = -1; dy <= 1; dy++) {
				for (Int dx = -1; dx <= 1; dx++) {
					const Int nx = x + dx, ny = y + dy;
					if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 || nx >= m_width - 1 || ny >= m_height - 1) {
						continue;
					}
					const UnsignedByte *other = &m_cells[((size_t)ny * m_width + nx) * CELL_BYTES];
					if (other[BYTE_FLAGS] & CF_CLIFF) {
						hug = TRUE;	// hard against ground no unit can take, its top or its foot
					}
					if (other[BYTE_FLAGS] & (CF_CLIFF | CF_STEEP)) {
						if (CELL_MEAN(nx, ny) > here + FOOT_RISE) {
							foot = TRUE;	// the face rises from here
						}
					} else if ((dx == 0 || dy == 0) && (other[BYTE_GRASS] != 0) != grassy) {
						edge = TRUE;
					}
				}
			}
			const Bool empty = cell[BYTE_GRASS] == 0 && cell[BYTE_STONES] == 0 && cell[BYTE_TWIGS] == 0;
			if ((foot || hug) && empty && TheTerrainLogic
				&& TheTerrainLogic->isUnderwater((x - m_border + 0.5f) * MAP_XY_FACTOR, (y - m_border + 0.5f) * MAP_XY_FACTOR)) {
				foot = hug = FALSE;	// a cliff standing in the water keeps its stones and trees out of it
			}
			if (foot) {
				cell[BYTE_FLAGS] |= CF_CLIFF_FOOT;
			}
			if (hug) {
				cell[BYTE_KIND] |= KIND_HUG;
			}
			if (edge) {
				cell[BYTE_FLAGS] |= CF_EDGE;
			}
		}
	}
	// what nothing will ever stand on keeps no rock either, so a clear's count means something
	for (size_t i = 0; i < m_cells.size(); i += CELL_BYTES) {
		if ((m_cells[i + BYTE_FLAGS] & (CF_CLIFF | CF_CLIFF_FOOT | CF_STEEP)) == 0 && m_cells[i + BYTE_GRASS] == 0
			&& m_cells[i + BYTE_STONES] == 0 && m_cells[i + BYTE_TWIGS] == 0
			&& (m_cells[i + BYTE_KIND] & (KIND_HUG | KIND_BORDER)) == 0) {
			m_cells[i + BYTE_FLAGS] = 0;
		}
	}
	#undef CELL_MEAN
}

//-------------------------------------------------------------------------------------------------
/** The trees over every cell: how many of the map's trees stand within GROVE_RADIUS of its middle,
	and whether most of them are conifers.  That is what a grove's floor grows from (FoliagePlacement's
	litter, ferns, wintergreen, logs and stumps, and the thinner grass under the canopy). */
//-------------------------------------------------------------------------------------------------
void W3DGrassBuffer::addGroves(const W3DTreeBuffer *trees)
{
	if (trees == NULL || m_cells.empty()) {
		return;
	}
	std::vector<UnsignedByte> conifers((size_t)m_width * m_height, 0);
	const Int reach = (Int)ceilf(GROVE_RADIUS / MAP_XY_FACTOR);
	Int counted = 0;
	auto countTree = [&](const Vector3 &at, Bool conifer) {
		++counted;
		const Int tx = (Int)floorf(at.X / MAP_XY_FACTOR) + m_border, ty = (Int)floorf(at.Y / MAP_XY_FACTOR) + m_border;
		for (Int y = ty - reach; y <= ty + reach; y++) {
			for (Int x = tx - reach; x <= tx + reach; x++) {
				if (x < 0 || y < 0 || x >= m_width - 1 || y >= m_height - 1) {
					continue;
				}
				const Real dx = (x - m_border + 0.5f) * MAP_XY_FACTOR - at.X, dy = (y - m_border + 0.5f) * MAP_XY_FACTOR - at.Y;
				if (dx * dx + dy * dy > GROVE_RADIUS * GROVE_RADIUS) {
					continue;
				}
				UnsignedByte *cell = &m_cells[((size_t)y * m_width + x) * CELL_BYTES];
				if (cell[BYTE_CANOPY] < 255) {
					cell[BYTE_CANOPY]++;
					if (conifer) {
						conifers[(size_t)y * m_width + x]++;
					}
				}
			}
		}
	};
	// The grove grid is built once. A reload must sample the same canopy
	// as map start, even if a blast has removed trees or created stumps.
	if (MapObject::getFirstMapObject()) {
		const Bool useTrees = TheGlobalData->m_useTrees || (TheRecorder && TheRecorder->isMultiplayer());
		for (MapObject *obj = MapObject::getFirstMapObject(); obj; obj = obj->getNext()) {
			if (obj->getFlag(FLAG_BRIDGE_FLAGS) || obj->getFlag(FLAG_ROAD_FLAGS)) continue;
			const ThingTemplate *tmpl = finalOverrideOf(obj->getThingTemplate());
			if (!tmpl || (!useTrees && tmpl->isKindOf(KINDOF_SHRUBBERY))) continue;
			const ModuleInfo &draw = tmpl->getDrawModuleInfo();
			for (Int i = 0; i < draw.getCount(); ++i) {
				const ModuleData *module = draw.getNthData(i);
				const auto *tree = module ? module->getAsW3DTreeDrawModuleData() : NULL;
				if (!tree) continue;
				const Coord3D &p = *obj->getLocation();
				countTree(Vector3(p.x, p.y, p.z), coniferName(tree->m_modelName.str()));
				break;
			}
		}
	} else {
		// A preview without a map object list can still supply a tree buffer.
		for (Int i = 0; i < trees->getNumTrees(); ++i) {
			Vector3 at;
			Bool conifer = FALSE;
			if (trees->getTreeForFoliage(i, &at, &conifer)) countTree(at, conifer);
		}
	}
	for (size_t i = 0; i < conifers.size(); i++) {
		UnsignedByte *cell = &m_cells[i * CELL_BYTES];
		if (cell[BYTE_CANOPY] != 0 && conifers[i] * 2 > cell[BYTE_CANOPY]) {
			cell[BYTE_FLAGS] |= CF_CONIFER;
		}
	}
	DEBUG_LOG(("GROUNDFOLIAGE %d trees make the groves\n", counted));
}

//-------------------------------------------------------------------------------------------------
/** What the map grows, per kind, for the log, and whether there is anything to draw at all. */
//-------------------------------------------------------------------------------------------------
void W3DGrassBuffer::logCounts(void)
{
	Int counts[PIECE_KINDS];
	memset(counts, 0, sizeof(counts));
	Int cells = 0;
	m_propChunks.assign((size_t)m_chunksX * m_chunksY, 0);
	for (Int y = 0; y < m_height - 1; y++) {
		for (Int x = 0; x < m_width - 1; x++) {
			const UnsignedByte *cell = &m_cells[((size_t)y * m_width + x) * CELL_BYTES];
			if (cell[BYTE_GRASS] == 0 && cell[BYTE_STONES] == 0 && cell[BYTE_TWIGS] == 0 && cell[BYTE_FLAGS] == 0
				&& cell[BYTE_KIND] == 0) {
				continue;
			}
			++cells;
			for (Int k = 0; k < MAX_TUFTS_PER_CELL; k++) {
				counts[PIECE_TUFT] += tuftPresent(x, y, k, groveGrass(cell)) ? 1 : 0;
			}
			for (Int p = PIECE_SHRUB; p < PIECE_KINDS; p++) {
				const Int offset = p == PIECE_SHRUB ? m_border : 0;
				if (piecePresent(x - offset, y - offset, (Piece)p, cell)) {
					counts[p]++;
					m_propChunks[(size_t)(y / CHUNK_CELLS) * m_chunksX + x / CHUNK_CELLS] = 1;
				}
			}
		}
	}
	Int total = 0;
	for (Int p = 0; p < PIECE_KINDS; p++) {
		total += counts[p];
	}
	m_anyFoliage = total > 0;
	DEBUG_LOG(("GROUNDFOLIAGE %d of %d cells: %d tufts, %d shrubs, %d twigs, %d pebbles, %d stones, %d boulders, "
		"%d litter, %d ferns, %d wintergreen, %d logs, %d stumps, %d dry tussocks, %d snow shrubs\n",
		cells, m_width * m_height, counts[PIECE_TUFT], counts[PIECE_SHRUB], counts[PIECE_TWIGS],
		counts[PIECE_PEBBLES], counts[PIECE_STONE], counts[PIECE_BOULDER], counts[PIECE_LITTER],
		counts[PIECE_FERN], counts[PIECE_WINTERGREEN], counts[PIECE_LOG], counts[PIECE_STUMP],
		counts[PIECE_DRY_GRASS], counts[PIECE_SNOW_SHRUB]));
}

//-------------------------------------------------------------------------------------------------
/** Only roads and bridge ramps permanently clear terrain. Even map-placed buildings can cloak. */
//-------------------------------------------------------------------------------------------------
void W3DGrassBuffer::clearRoadsAndBridges(void)
{
	Grid grid = { &m_cells[0], m_width, m_height, MAP_XY_FACTOR, -m_border * MAP_XY_FACTOR, -m_border * MAP_XY_FACTOR, CELL_BYTES };
	for (MapObject *obj = MapObject::getFirstMapObject(); obj; obj = obj->getNext()) {
		if (obj->getFlag(FLAG_ROAD_POINT1)) {
			MapObject *obj2 = obj->getNext();
			if (obj2 == NULL) {
				break;
			}
			if (!obj2->getFlag(FLAG_ROAD_POINT2)) {
				continue;
			}
			Real width = DEFAULT_ROAD_WIDTH;
			TerrainRoadType *road = TheTerrainRoads ? TheTerrainRoads->findRoad(obj->getName()) : NULL;
			if (road) {
				width = road->getRoadWidth();
			}
			clearCapsule(grid, obj->getLocation()->x, obj->getLocation()->y, obj2->getLocation()->x, obj2->getLocation()->y,
				width * 0.5f + ROAD_MARGIN);
		}
	}
	// a bridge's ends and ramps rest on the ground, and tufts and stones came up through their stone
	for (Bridge *bridge = TheTerrainLogic ? TheTerrainLogic->getFirstBridge() : NULL; bridge; bridge = bridge->getNext()) {
		clearBridge(grid, bridge);
	}
}

void W3DGrassBuffer::addStructureFootprint(const Coord3D &pos, Real major, Real minor, Real angle, Bool box)
{
	m_nextFootprints.push_back({pos.x, pos.y, major + FOOTPRINT_MARGIN, minor + FOOTPRINT_MARGIN,
		angle, box != FALSE});
}

// Keep a posed copy of the slope, never a pointer into a drawable that the
// cinematic can replace. Each root only tests faces in its own terrain chunk.
struct W3DGrassBuffer::Mountain
{
	std::string name;
	Matrix3D pose;
	std::vector<std::vector<CinematicCloud::Triangle>> chunks;
};

void W3DGrassBuffer::addMountain(MeshClass *part)
{
	const Matrix3D &pose = part->Get_Transform();
	if (!part->Is_Not_Hidden_At_All() || !m_chunksX || !m_chunksY) return;
	for (const auto &cached : m_backdrops.mountains) {
		if (cached->name == part->Get_Name() && cached->pose == pose) {
			m_nextBackdrops.mountains.push_back(cached);
			return;
		}
	}

	auto *mesh = part->Peek_Model();
	if (mesh->Get_Vertex_Count() <= 0 || mesh->Get_Polygon_Count() <= 0) return;
	auto mountain = std::make_shared<Mountain>();
	mountain->name = part->Get_Name();
	mountain->pose = pose;
	mountain->chunks.resize(m_chunksX * m_chunksY);
	const auto *vertices = mesh->Get_Vertex_Array();
	const auto *faces = mesh->Get_Polygon_Array();
	std::vector<CinematicCloud::Triangle::Point> points(mesh->Get_Vertex_Count());
	for (Int i = 0; i < mesh->Get_Vertex_Count(); ++i) {
		Vector3 p;
		Matrix3D::Transform_Vector(pose, vertices[i], &p);
		points[i] = {p.X, p.Y, p.Z};
	}
	auto chunk = [&](Real value) { return Int(std::floor((value / MAP_XY_FACTOR + m_border) / CHUNK_CELLS)); };
	for (Int i = 0; i < mesh->Get_Polygon_Count(); ++i) {
		const auto &f = faces[i];
		if (size_t(f[0]) >= points.size() || size_t(f[1]) >= points.size() || size_t(f[2]) >= points.size()) continue;
		const auto &a = points[f[0]], &b = points[f[1]], &c = points[f[2]];
		const Int x0 = max(0, chunk(min(a[0], min(b[0], c[0]))));
		const Int y0 = max(0, chunk(min(a[1], min(b[1], c[1]))));
		const Int x1 = min(m_chunksX - 1, chunk(max(a[0], max(b[0], c[0]))));
		const Int y1 = min(m_chunksY - 1, chunk(max(a[1], max(b[1], c[1]))));
		for (Int y = y0; y <= y1; ++y)
			for (Int x = x0; x <= x1; ++x)
				mountain->chunks[y * m_chunksX + x].push_back({a, b, c});
	}
	m_nextBackdrops.mountains.push_back(mountain);
}

void W3DGrassBuffer::addBackdropPanels(RenderObjClass *model)
{
	if (!model || !model->Is_Not_Hidden_At_All() || model->Class_ID() != RenderObjClass::CLASSID_HLOD) return;
	auto *hlod = static_cast<HLodClass *>(model);
	const Int lod = hlod->Get_LOD_Level();
	if (lod < 0 || lod >= hlod->Get_Lod_Count()) return;
	const Int count = hlod->Get_Lod_Model_Count(lod);
	for (Int i = 0; i < count; ++i) {
		auto *part = hlod->Peek_Lod_Model(lod, i);
		if (!part || part->Class_ID() != RenderObjClass::CLASSID_MESH) continue;
		const auto *mesh = static_cast<MeshClass *>(part)->Peek_Model();
		if (!mesh) continue;
		if (CinematicCloud::mountainMesh(part->Get_Name())) {
			addMountain(static_cast<MeshClass *>(part));
			continue;
		}
		if (mesh->Get_Vertex_Count() != 4 || mesh->Get_Polygon_Count() != 2) continue;
		if (mesh->Has_Texture_Array(0, 0)) continue;
		const auto *texture = mesh->Peek_Single_Texture();
		const char *path = texture ? texture->Get_Texture_Name().Peek_Buffer() : "";
		if (!CinematicCloud::matches(part->Get_Name(), path)) continue;

		// BIAK01 animates this bone and its local centre is offset from the pivot.
		const Matrix3D &tm = part->Get_Transform();
		if (!part->Is_Not_Hidden_At_All()) continue;
		AABoxClass box;
		part->Get_Obj_Space_Bounding_Box(box);
		if (box.Extent.Z > 0.001f) continue;
		Vector3 c;
		Matrix3D::Transform_Vector(tm, box.Center, &c);
		const Vector3 u = tm.Get_X_Vector() * box.Extent.X;
		const Vector3 v = tm.Get_Y_Vector() * box.Extent.Y;
		m_nextBackdrops.panels.push_back({{c.X,c.Y,c.Z}, {u.X,u.Y,u.Z}, {v.X,v.Y,v.Z}});
	}
}

bool W3DGrassBuffer::Backdrops::intersects(Int key, Real x, Real y, Real ground, Real top) const
{
	if (CinematicCloud::intersects(panels, x, y, ground, top)) return true;
	for (const auto &m : mountains)
		if (CinematicCloud::crossesMountain(m->chunks[key], x, y, ground, top)) return true;
	return false;
}

bool W3DGrassBuffer::nearBackdrop(Int key, const Backdrops &backdrops) const
{
	for (const auto &m : backdrops.mountains)
		if (!m->chunks[key].empty()) return true;
	if (backdrops.panels.empty()) return false;
	const AABoxClass box = chunkBox(key);
	for (const auto &panel : backdrops.panels)
		if (panel.overlapsChunk(box.Center.X, box.Center.Y, CHUNK_CELLS * MAP_XY_FACTOR * 0.5f)) return true;
	return false;
}

void W3DGrassBuffer::applyStructureFootprints(void)
{
	// A newly covered chunk needs its small props checked once. After that
	// only rebuild when a prop starts or stops piercing a visible backdrop.
	if (m_nextBackdrops.panels != m_backdrops.panels || m_nextBackdrops.mountains != m_backdrops.mountains) {
		for (Slot &slot : m_slots) {
			if (slot.key < 0 || slot.footprintChanged) continue;
			if (!nearBackdrop(slot.key, m_backdrops)) {
				slot.footprintChanged = nearBackdrop(slot.key, m_nextBackdrops);
				continue;
			}
			for (const auto &p : slot.propSites) {
				if (m_backdrops.intersects(slot.key, p.x, p.y, p.ground, p.top) !=
					m_nextBackdrops.intersects(slot.key, p.x, p.y, p.ground, p.top)) {
					slot.footprintChanged = TRUE;
					break;
				}
			}
		}
		std::swap(m_backdrops, m_nextBackdrops);
	}
	m_nextBackdrops.clear();

	if (m_nextFootprints == m_footprints) {
		m_nextFootprints.clear();
		return;
	}
	m_footprints.swap(m_nextFootprints);
	m_nextFootprints.clear();
	if (m_cells.empty()) return;

	// Rebuild the union only when the visible set changes. Removing a footprint then
	// restores the original tiles without undoing a road or another building's clearing.
	std::vector<UnsignedByte> open((size_t)m_width * m_height, 1);
	Grid mask = { open.data(), m_width, m_height, MAP_XY_FACTOR, -m_border * MAP_XY_FACTOR, -m_border * MAP_XY_FACTOR, 1 };
	for (const Footprint &footprint : m_footprints)
		footprint.clear(mask);

	auto invalidate = [&](auto &slots, Int side) {
		for (Slot &slot : slots)
			if (slot.key >= 0 && footprintChanged(mask, m_openGround.data(), slot.key, side))
				slot.footprintChanged = TRUE;
	};
	invalidate(m_slots, CHUNK_CELLS);
	invalidate(m_bladeSlots, BLADE_CELLS);
	invalidate(m_fieldSlots, GrassDetail::PATCH_CELLS);
#if defined(ZH_RENDERER_SDL_GPU)
	for (Int key=0; key<Int(m_coverChunks.size()); ++key)
		if (!m_coverChunks[key].dirty && footprintChanged(mask,m_openGround.data(),key,COVER_CELLS))
			m_coverChunks[key].dirty=true;
#endif
	m_openGround.swap(open);
}

void W3DGrassBuffer::lightingChanged(void)
{
#if defined(ZH_RENDERER_SDL_GPU)
	// Instanced blades and tufts take their light at draw time. The other
	// chunks, including shrubs and ferns, still bake it into their colours.
	if (m_instanced) {
		dirtyScenery();
		return;
	}
#endif
	dirtyAll();
}

void W3DGrassBuffer::dirtyAll(void)
{
	for (Slot &slot : m_bladeSlots) slot.dirty = TRUE;
	for (Slot &slot : m_fieldSlots) slot.dirty = TRUE;
	dirtyScenery();
}

void W3DGrassBuffer::dirtyScenery(void)
{
	for (Slot &slot : m_slots) if (slot.key >= 0) slot.dirty = TRUE;
#if defined(ZH_RENDERER_SDL_GPU)
	for (auto &chunk : m_coverChunks) chunk.dirty=true;
#endif
}

#if defined(ZH_RENDERER_SDL_GPU)
void W3DGrassBuffer::resetInteractiveGrass()
{
	veg::releaseScene(DX8Wrapper::_Get_D3D_Device());
	m_field.reset();
	m_propAshVersion = 0;
	m_takeUnits = m_instanced = m_instanceFailed = false;
	m_coverCells.clear();
	m_coverChunks.clear();
	m_seasonalChunks = {};
	for (Slot &slot : m_slots) slot.key=-1;
	m_marksTerrain = -1;
	m_sceneGrass = {};
	m_fieldCoverage = {};
	m_fieldSpread = {};
	m_marks = {};
	m_visiblePages.clear();
	m_lastPages.clear();
	for (Slot &slot : m_bladeSlots) releaseSlot(slot);
	m_bladeSlots.resize(BLADE_SLOTS);
	for (Slot &slot : m_fieldSlots) releaseSlot(slot);
}

// A planting plan only selects species. Always start from the ordinary placement
// grid, including its road, bridge, cliff and water cuts. Buildings are reversible
// and are applied later, when grounding the visible instances.
void W3DGrassBuffer::prepareCover(WorldHeightMap *map)
{
	using namespace veg::artwork;
	using namespace veg::planting;
	m_coverCells.assign(m_cells.size()/CELL_BYTES,0);
	const Int across=(m_width+COVER_CELLS-1)/COVER_CELLS;
	m_coverChunks.resize(across*((m_height+COVER_CELLS-1)/COVER_CELLS));
	if (!map || !map->m_tileNdxes || m_bladeStyles.empty()) return;

	Plan plan;
	if (File *file=TheFileSystem->openFile("Data\\INI\\VegetationPlanting.ini",File::READ|File::BINARY)) {
		const Int size=file->size();
		if (size>0 && size<=1024*1024) {
			std::string data(size,'\0');
			if (file->read(data.data(),size)==size)
				plan.read(data,TheGlobalData->m_mapName.str(),m_width,m_height,m_border);
		}
		file->close();
	}
	if (!plan.authored()) {
		Landscape landscape;
		std::vector<unsigned> uses(NUM_SOURCE_TILES);
		for (Int j=m_border; j<m_height-1-m_border; ++j) {
			for (Int i=m_border; i<m_width-1-m_border; ++i) {
				const Int n=j*m_width+i, tile=map->m_tileNdxes[n]>>2;
				if (tile>=0 && tile<NUM_SOURCE_TILES) ++uses[tile];
				if (m_field->surface.wet(n)) ++landscape.water;
			}
		}
		for (Int i=0; i<min(map->m_numTextureClasses,(Int)NUM_TEXTURE_CLASSES); ++i) {
			const auto &paint=map->m_textureClasses[i];
			if (paint.firstTile<0 || paint.firstTile>=NUM_SOURCE_TILES) continue;
			const Int end=min(paint.firstTile+paint.numTiles,(Int)NUM_SOURCE_TILES);
			unsigned area=0;
			for (Int t=paint.firstTile; t<end; ++t) area+=uses[t];
			if (area) landscape.paint(paint.name.str(),m_bladeStyles[paint.firstTile],area);
		}
		plan.biome=landscape.classify();
	}
	m_biome=plan.biome;
	const bool waterfront=warm(m_biome) && m_biome!=Biome::Desert;
	const bool dormant=winter(m_biome) || m_biome==Biome::Desert;
	auto styleAt=[&](Int n) {
		const Int tile=map->m_tileNdxes[n]>>2;
		return tile>=0 && tile<NUM_SOURCE_TILES ? m_bladeStyles[tile] : NO_BLADES;
	};
	Int ordinary=0,substitutions=0;
	for (Int j=0; j<m_height-1; ++j) for (Int i=0; i<m_width-1; ++i) {
		const Int n=j*m_width+i, x=i-m_border, y=j-m_border;
		const auto *cell=&m_cells[n*CELL_BYTES];
		if (dormant && dormantCell(m_biome,i,j,cell,m_field->surface.wet(n))) {
			if (m_seasonalChunks.blades.empty()) m_seasonalChunks=m_grassChunks;
			const float z=MAP_HEIGHT_SCALE*map->getHeight(i,j);
			m_seasonalChunks.include(i,j,m_width,m_height,z-5.f,z+5.f);
			m_coverCells[n]|=DORMANT_GRASS;
		}
		// Shrubs use world cells. The fern and wintergreen hashes
		// include the border, just like the non-instanced prop pass.
		const bool shrub=piecePresent(x,y,PIECE_SHRUB,cell);
		const bool fern=piecePresent(i,j,PIECE_FERN,cell);
		const bool palm=warm(m_biome) && piecePresent(i,j,PIECE_WINTERGREEN,cell);
		if (!shrub && !fern && !palm) continue;

		auto &chunk=m_coverChunks[(j/COVER_CELLS)*across+i/COVER_CELLS];
		auto add=[&](const Tuft &t,Planting plant) {
			const veg::Vec pos={(x+t.fx)*MAP_XY_FACTOR,(y+t.fy)*MAP_XY_FACTOR,0};
			const uint32_t yaw=uint8_t(unsigned(t.yaw*(1024/GrassArt::Tau)));
			const uint32_t seed=yaw|((t.rank>>24)<<8);
			chunk.roots.push_back({pos,plant.size,0,unsigned(n),seed,coverShape(plant.model,plant.alternate)});
			chunk.largest=max(chunk.largest,plant.size);
			m_coverCells[n]|=COVER_ROOT;
		};
		if (shrub || fern) {
			const auto style=styleAt(n);
			int water2=101;
			if (waterfront) {
				const int radius=plan.authored() ? (m_biome==Biome::Coast?7:5) : 10;
				for (Int v=max(-radius,-j); v<=min(radius,m_height-1-j); ++v)
				for (Int u=max(-radius,-i); u<=min(radius,m_width-1-i); ++u) {
					const int d=u*u+v*v;
					if (d<water2 && m_field->surface.wet(n+u+v*m_width)) water2=d;
				}
			}
			bool field=style==TALL_FIELD;
			if (m_biome==Biome::Farmland && !plan.authored()) {
				Int grain=0;
				for (Int v=max(0,j-4); v<=min(m_height-2,j+4); ++v)
				for (Int u=max(0,i-4); u<=min(m_width-2,i+4); ++u)
					if (styleAt(v*m_width+u)==TALL_FIELD) ++grain;
				field=grain>11;
			}
			const ShrubSite site(x,y,cell);
			auto place=[&](const Tuft &t,bool frond) {
				const auto plant=plan.choose(site,cell,style,frond,t,water2,field);
				if (plant.model>=SeaGrape && plant.model<Fern) ++substitutions;
				++ordinary;
				add(t,plant);
			};
			if (shrub) place(site.tuft,false);
			if (fern) place(placeTuft(i,j,pieceSlot(PIECE_FERN)),true);
		}
		if (palm) {
			const auto t=placeTuft(i,j,pieceSlot(PIECE_WINTERGREEN));
			if (m_biome==Biome::Desert) add(t,{Sagebrush,8.4f*t.scale});
			else add(t,{m_biome==Biome::Oasis?DatePalm:FanPalm,9.1f*t.scale});
		}
	}
	DEBUG_LOG(("GROUNDFOLIAGE %d shrub and fern roots, %d %s substitutions (%s)\n",
		ordinary,substitutions,plan.authored()?"authored":"automatic",plan.name()));
}

// The terrain's bounded crater ring is separate from the vegetation mask.
// Rebuild the same decals on load, without replaying explosions or tree hits.
static void addWeaponCrater(BaseHeightMapRenderObjClass *terrain, const WeaponMark &mark)
{
	// A partial scar can reach the bank even when its centre is wet.
	// Keep the dry texels, but never place a whole debris decal on the bed.
	if (mark.kind==WeaponMark::Beam || mark.kind==WeaponMark::Heat ||
		(TheTerrainLogic && TheTerrainLogic->isUnderwater(mark.x,mark.y))) return;
	const float radius=mark.kind==WeaponMark::Heavy ? std::clamp(mark.radius*.55f,6.f,42.f)
		: mark.kind==WeaponMark::Demolition ? 36.f : 24.f;
	terrain->addCrater(Vector3(mark.x,mark.y,0),radius);
}

void W3DGrassBuffer::beginInteractions(std::unique_ptr<veg::Motion> &resume)
{
	m_takeUnits = false;
	if (!interactiveGrassWanted() || !drawable() || m_cells.empty() ||
		!TheGameLogic || !TheTerrainLogic || !TheTerrainVisual) {
		if (m_field) resetInteractiveGrass();
		return;
	}
	const Int viewer = TheObserverCamera.getShroudPlayerIndex();
	auto &scars = TheTerrainVisual->nuclearScars;
	auto &weapons = TheTerrainVisual->weaponScars;
	auto &areas = TheTerrainVisual->areaScars;
	if (resume && m_field) resetInteractiveGrass();
	const bool rewind = m_field && Int(TheGameLogic->getFrame())<m_field->tick;
	if (viewer!=scars.observer || rewind) {
		scars.clear();
		scars.observer=viewer;
	}
	for (auto *block : {&weapons, &areas}) {
		if (viewer!=block->observer || rewind) {
			block->clear();
			block->observer=viewer;
		}
	}
	if (!m_field) {
		std::vector<uint8_t> water(size_t(m_width)*m_height);
		const bool bedMarks=WaterInteractions::enabled();
		for (Int y=0; y<m_height; ++y)
			for (Int x=0; x<m_width; ++x) {
				Real level=0,bed=0;
				if (TheTerrainLogic->isUnderwater((x-m_border+.5f)*MAP_XY_FACTOR,
					(y-m_border+.5f)*MAP_XY_FACTOR,&level,&bed))
					water[y*m_width+x] = bedMarks ? veg::Surface::seabed(level-bed) : 1;
			}
		m_field = std::make_unique<veg::Battlefield>(m_width, m_height, m_border, std::move(water), viewer);
		// Replay only cold damage. A restored remnant still has to be
		// validated by the particle manager before a flame can appear.
		for (const auto &strike : scars.strikes)
			m_field->surface.fallout({strike.x,strike.y,0},strike.radius);
		for (const auto *block : {&weapons, &areas}) {
			for (size_t i=0; i<block->marks.size(); ++i) {
				const auto &mark=block->marks[i];
				if (!m_field->surface.contains(mark.x,mark.y)) continue;
				m_field->restore(mark,i,TheGameLogic->getFrame(),LOGICFRAMES_PER_GAME_SECOND_REAL);
				addWeaponCrater(m_terrain,mark);
			}
		}
	}
	if (resume && !m_field->resume(*resume,TheGameLogic->getFrame(),LOGICFRAMES_PER_GAME_SECOND_REAL))
		resume.reset();
	if (m_coverCells.empty()) prepareCover(m_terrain->getMap());
	m_takeUnits = m_field->advance(TheGameLogic->getFrame(), viewer, LOGICFRAMES_PER_GAME_SECOND_REAL);
	// Capture the blend once per picture, before logic can run alongside
	// rendering. Repeated draws and paused views keep the same pose.
	if (!m_pauseForDraw) {
		const Real fraction = TheSmoothMotionActive ? TheSmoothMotionAlpha : GameEngine_logicTickFraction();
		m_sceneGrass.bendMix = m_field->clock.bendMix(m_field->tick,fraction);
	}
}

#if ZH_VULKAN_WATER
// Capture flow once at render sync. The planted meshes, their shadows and
// all grass detail levels share it without rebuilding any terrain chunks.
void W3DGrassBuffer::takeFloodForDraw(const FloodPhysics::Surface &water)
{
	if (!water.field || !water.field->flowing() || !water.mesh || !WaterInteractions::enabled() ||
		!TheGlobalData->m_floodPhysics || !TheGameLogic || !ThePartitionManager || !drawable() || m_cells.empty()) {
		m_sceneGrass.flood = nullptr;
		REF_PTR_RELEASE(m_flood);
		return;
	}
	const int now = int(TheGameLogic->getFrame());
	const int viewer = TheObserverCamera.getShroudPlayerIndex();
	if (m_sceneGrass.flood && m_floodFrame == now && m_floodViewer == viewer) return;
	m_sceneGrass.flood = nullptr;
	const auto grid = water.field->foliageGrid();
	if (m_flood && (m_flood->Get_Width()!=grid.width || m_flood->Get_Height()!=grid.height))
		REF_PTR_RELEASE(m_flood);
	if (!m_flood)
		m_flood = MSGNEW("TextureClass") TextureClass(grid.width,grid.height,WW3D_FORMAT_A8R8G8B8,MIP_LEVELS_1);
	if (!m_flood->Peek_D3D_Base_Texture()) return;
	SurfaceClass *surface = m_flood->Get_Surface_Level();
	if (!surface) return;
	Int pitch;
	if (auto *pixels = static_cast<unsigned *>(surface->Lock(&pitch))) {
		water.field->foliage(water.mesh,pixels,pitch/sizeof(unsigned),[viewer](WaterFlood::Vec p) {
			const Coord3D at = {p.x,p.y,0.f};
			return ThePartitionManager->getShroudStatusForPlayer(viewer,&at)==CELLSHROUD_CLEAR;
		});
		surface->Unlock();
		memcpy(m_sceneGrass.floodRows,grid.rows,sizeof(grid.rows));
		m_sceneGrass.flood = m_flood->Peek_D3D_Base_Texture();
		m_floodFrame = now;
		m_floodViewer = viewer;
	}
	REF_PTR_RELEASE(surface);
}
#endif

bool W3DGrassBuffer::fireGround(float x,float y,float radius) const
{
	if (!m_field) return false;
	const auto &s=m_field->surface;
	if (!s.contains(x-radius,y-radius) || !s.contains(x+radius,y+radius)) return false;
	// Do not put the body of a flame through a structure or over the shoreline.
	for (Int j=s.cell(y-radius); j<=s.cell(y+radius); ++j)
	for (Int i=s.cell(x-radius); i<=s.cell(x+radius); ++i) {
		const Int cell=j*m_width+i;
		if (!m_openGround[cell] || s.wet(cell)) return false;
	}
	return true;
}

bool W3DGrassBuffer::snowy(float x, float y) const
{
	if (!m_field || veg::planting::warm(m_biome) || !m_field->surface.contains(x,y)) return false;
	const auto &surface = m_field->surface;
	const size_t cell = size_t(surface.cell(y))*m_width + surface.cell(x);
	return (m_cells[cell*CELL_BYTES+BYTE_KIND] & KIND_BARE_MASK) == BARE_SNOW;
}

void W3DGrassBuffer::visibleUnit(Drawable &draw)
{
	const Object *unit=draw.getObject();
	if (!unit) return;
	const bool vehicle=draw.isKindOf(KINDOF_VEHICLE);
	const uint32_t id=uint32_t(unit->getID());
	auto &surface=m_field->surface;
	// Skip extra movers before probing terrain. Existing tire tracks have
	// their own budget and continue outside the camera's view.
	const PhysicsBehavior *physics=!m_instanceFailed && surface.bends.accepts(id) ? unit->getPhysics() : nullptr;
	const Coord3D *v=physics ? physics->getVelocity() : nullptr;
	const bool moving=v && veg::UnitBends::moving(v->x,v->y) && draw.isVisible();
	if (!vehicle && !moving) return;
	if (unit->isEffectivelyDead() || unit->isAirborneTarget() ||
			unit->getContainedBy() || unit->isKindOf(KINDOF_AIRCRAFT)) return;
	const Coord3D &pos=*unit->getPosition();
	if (!surface.contains(pos.x,pos.y)) return;
	if (TheTerrainLogic->isUnderwater(pos.x,pos.y) ||
			fabsf(pos.z-TheTerrainLogic->getGroundHeight(pos.x,pos.y))>3.f) return;
	const veg::Vec at{pos.x,pos.y,pos.z};
	Real halfWidth=0;
	if (vehicle) {
		const GeometryInfo &geometry=unit->getGeometryInfo();
		halfWidth=geometry.getGeomType()==GEOMETRY_BOX ? geometry.getMinorRadius() : geometry.getMajorRadius();
		m_field->vehicle(id,at,halfWidth,snowy(pos.x,pos.y));
	}
	if (!moving) return;
	// A road or bare patch only needs a slot near planted cells, including
	// fern and shrub sites with no grass beneath them.
	const float reach=veg::UnitBends::reach(halfWidth);
	for (Int j=max(0,surface.cell(pos.y-reach)); j<=min(m_height-2,surface.cell(pos.y+reach)); ++j)
	for (Int i=max(0,surface.cell(pos.x-reach)); i<=min(m_width-2,surface.cell(pos.x+reach)); ++i) {
		const Int n=j*m_width+i;
		if (!m_openGround[n] || (!(m_cells[n*CELL_BYTES+BYTE_KIND]&KIND_BLADES) && !m_coverCells[n])) continue;
		surface.bends.move(id,at,{v->x,v->y,0},halfWidth);
		return;
	}
}

void W3DGrassBuffer::blast(const Coord3D &at, Real radius)
{
	if (m_field && TheGlobalData->m_interactiveVegetation &&
			m_field->observer==TheObserverCamera.getShroudPlayerIndex())
		m_field->fallbackBlast({at.x,at.y,at.z}, radius);
}

// These callbacks are flushed after GameLogic advances to the next tick.
// The last vegetation draw can be several ticks older on a slow renderer.
static int completedWeaponFrame()
{
	return TheGameLogic ? int(TheGameLogic->getFrame())-1 : -1;
}

void W3DGrassBuffer::vegetationHit(const Coord3D &at, const VegetationEffects::Hit &hit)
{
	if (!m_field || !TheTerrainVisual || m_field->observer!=TheObserverCamera.getShroudPlayerIndex()) return;
	auto &marks=hit.kind>=WeaponMark::Heavy ? TheTerrainVisual->areaScars.marks : TheTerrainVisual->weaponScars.marks;
	const int frame=completedWeaponFrame();
	const bool added=m_field->strike({at.x,at.y,at.z},hit,marks,frame);
	if (added) addWeaponCrater(m_terrain,{at.x,at.y,hit.scar,hit.kind});
	static const bool report = std::getenv("ZH_VEGETATION_REPORT")!=nullptr;
	if (report)
		std::fprintf(stderr,"Vegetation hit: tick=%d x=%.1f y=%.1f type=%d radius=%.1f wave=%.1f scar=%.1f stored=%d\n",
			frame,at.x,at.y,int(hit.effect),hit.radius,hit.wave,hit.scar,int(added));
}

void W3DGrassBuffer::weaponGroundHit(const WeaponMark &mark, unsigned source, bool visible)
{
	if (!m_field || !TheTerrainVisual || m_field->observer!=TheObserverCamera.getShroudPlayerIndex()) return;
	m_field->impact(mark,source,visible,TheTerrainVisual->weaponScars.marks,completedWeaponFrame());
	// Register these before the stock FX requests a normal crater. The
	// ground-mark buffer already coalesces overlapping requests.
	if (visible && m_field->surface.contains(mark.x,mark.y))
		addWeaponCrater(m_terrain,mark);
}
#endif

void W3DGrassBuffer::takeBreezeForDraw(void)
{
	// Sample the camera clock at render sync, before logic can advance.
	// Panning and zooming also work while the simulated breeze is paused.
	const bool recording = GameEngine_isVideoFrame() || GameEngine_isShadowCaptureClock();
	m_grassTime = recording ? GameEngine_pictureMilliseconds() : Clock_Milliseconds();
	Bool pause = TheScriptEngine && (TheScriptEngine->isTimeFrozenScript() || TheScriptEngine->isTimeFrozenDebug());
	if (TheGameLogic && TheGameLogic->isGamePaused()) {
		pause = TRUE;
	}
	if (TheScriptEngine) {
		m_breezeForDraw = weatherBreezeInfo();
		// Keep direction, phase and gust timing in sync. Only soften the
		// grass and ground cover's private copy, never the map breeze.
		if (TheTerrainVisual && !TheGlobalData->m_classicGraphics && TheTerrainVisual->treeWind().lightBreeze()) {
			constexpr float lightBreezeScale = .25f;
			m_breezeForDraw.m_intensity *= lightBreezeScale;
			m_breezeForDraw.m_lean *= lightBreezeScale;
		}
	}
	const auto &wind = weatherVegetationWind();
	m_stormForDraw = wind.storm;
	m_pauseForDraw = pause;
	// the sway's phase walks here, once a client frame like the trees' (W3DTreeBuffer::drawTrees),
	// before the sun's map and the screen both draw: the two take the same bend
	const UnsignedInt now = TheGameClient ? TheGameClient->getFrame() : 0;
	if (!pause && now != m_lastPhaseFrame) {
		m_lastPhaseFrame = now;
		const BreezeInfo &info = m_breezeForDraw;
		const Real period = info.m_breezePeriod > 0 ? info.m_breezePeriod * SWAY_PERIOD_SHARE : (Real)LOGICFRAMES_PER_SECOND;
		m_phase += (2.0f * PI / period) * wind.rate;
		// A one-tick map breeze can advance more than two grass cycles in a gust.
		while (m_phase > 2.0f * PI) {
			m_phase -= 2.0f * PI;
		}
	}
}

//-------------------------------------------------------------------------------------------------
/** The shader (Trees.vso, under its own name for Direct3D 11) and the atlas. */
//-------------------------------------------------------------------------------------------------
static TextureClass *uploadCutout(std::vector<unsigned> &pixels, Int side, bool premultiplied)
{
	TextureClass *texture = MSGNEW("TextureClass") TextureClass(side,side,WW3D_FORMAT_A8R8G8B8,MIP_LEVELS_5);
	texture->Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
	texture->Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
	texture->Get_Filter().Set_Mip_Mapping(TextureFilterClass::FILTER_TYPE_BEST);
	// Tufts use premultiplied colours for filtering. The leaves and blades
	// have pigment beyond their outlines and already use straight alpha.
	for (int level=0,w=side; level<5; ++level,w/=2) {
		SurfaceClass *surface = texture->Get_Surface_Level(level);
		Int pitch;
		auto *data = surface ? (UnsignedByte *)surface->Lock(&pitch) : NULL;
		if (!data) {
			REF_PTR_RELEASE(surface);
			REF_PTR_RELEASE(texture);
			return NULL;
		}
		for (int y=0; y<w; ++y) {
			auto *row = (unsigned *)(data+y*pitch);
			for (int x=0; x<w; ++x) {
				const unsigned p = pixels[y*w+x], alpha = p>>24;
				auto channel = [&](int shift) { return ((p>>shift)&255u)*255u/alpha; };
				row[x] = !premultiplied ? p : alpha ? (alpha<<24)|(channel(16)<<16)|(channel(8)<<8)|channel(0) : 0;
			}
		}
		surface->Unlock();
		REF_PTR_RELEASE(surface);
		if (level==4) break;
		for (int y=0; y<w; y+=2) for (int x=0; x<w; x+=2) {
			const unsigned *p = &pixels[y*w+x];
			unsigned avg = 0;
			for (int shift=0; shift<=24; shift+=8) {
				auto channel = [shift](unsigned c) { return (c>>shift)&255u; };
				const unsigned sum = channel(p[0])+channel(p[1])+channel(p[w])+channel(p[w+1]);
				avg |= ((sum+2)/4)<<shift;
			}
			pixels[(y/2)*(w/2)+x/2] = avg;
		}
	}
	return texture;
}


// The preview stores one texture slice per tuft. The game uses a single
// atlas and its existing modulate / alpha-test path on both backends.
static TextureClass *makeTuftAtlas()
{
	using namespace GrassArt::Tufts;
	constexpr Int side = variants * size;
	static_assert(layers <= variants*variants);
	std::vector<unsigned> pixels(side * side);
	for (int layer=0; layer<layers; ++layer) {
		const auto tile = bake(layer);
		const int start = (layer/variants*side + layer%variants)*size;
		for (int y=0; y<size; ++y)
			memcpy(&pixels[start + y*side], &tile[y*size], size*sizeof(unsigned));
	}
	return uploadCutout(pixels,side,true);
}

static TextureClass *makeShrubLeaf()
{
	constexpr Int side = 256;
	std::vector<unsigned> pixels(side*side);
	ShrubArt::bakeLeaf(pixels.data(),side);
	return uploadCutout(pixels,side,false);
}

Bool W3DGrassBuffer::makeDeviceObjects(Bool foliage, Bool blades)
{
	if (m_deviceFailed) return FALSE;
	if (blades && !m_bladeAtlas) {
		auto pixels = GrassArt::bladeAtlas();
		m_bladeAtlas = uploadCutout(pixels,GrassArt::atlasSide,false);
		if (m_bladeAtlas) m_tufts = makeTuftAtlas();
		if (!m_tufts) DEBUG_LOG(("GROUNDFOLIAGE grass atlas unavailable, retaining ground cover\n"));
	}
	if (foliage && !m_textureMissing && m_texture == NULL) {
		if (TheFileSystem == NULL || !TheFileSystem->doesFileExist(GRASS_TEXTURE_PATH)) {
			DEBUG_LOG(("GROUNDFOLIAGE %s is missing, skipping atlas pieces\n", GRASS_TEXTURE_PATH));
		} else {
			m_texture = WW3DAssetManager::Get_Instance()->Get_Texture(GRASS_TEXTURE);
		}
		m_textureMissing = m_texture == NULL;
	}
	if (foliage && m_texture && !m_shrubLeaf) m_shrubLeaf = makeShrubLeaf();
	if ((!foliage || !m_texture) && (!blades || !m_bladeAtlas || !m_tufts)) return FALSE;
	if (m_vertexShader == NULL) {
		// DX8_FVF_XYZNDUV1, the tree buffer's layout: the normal carries the sway type, the colour
		// factor and the root's height (W3DTreeBuffer::allocateTreeBuffers)
		RenderUInt32 declaration[] =
		{
			D3DVSD_STREAM( 0 ),
			D3DVSD_REG( 0, D3DVSDT_FLOAT3 ),  // Position
			D3DVSD_REG( 1, D3DVSDT_FLOAT3 ),  // Normal
			D3DVSD_REG( 2, D3DVSDT_D3DCOLOR), // Diffuse color
			D3DVSD_REG( 7, D3DVSDT_FLOAT2 ),  // Tex coord
			D3DVSD_END()
		};
		RenderResult hr = W3DShaderManager::LoadAndCreateD3DVertexShader("shaders\\Trees.vso", &declaration[0],
			&m_vertexShader, &m_vertexDeclaration);
		if (Render_Failed(hr) || m_vertexShader == NULL) {
			DEBUG_LOG(("GROUNDFOLIAGE no vertex shader, no grass\n"));
			m_deviceFailed = TRUE;
			return FALSE;
		}
		// The loader registered this object as Trees.vso; a second registration overwrites it, so
		// Direct3D 11 draws it with the grass program (field projection, shadow receiving) and the
		// trees keep theirs.
		Register_Engine_Shader(m_vertexShader, GRASS_SHADER_NAME);
	}
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
/** Rooted cards: planes crossed about (x, y), each foot sunk under the drawn ground at its own corner
	and still, the top swaying. */
//-------------------------------------------------------------------------------------------------
Bool W3DGrassBuffer::addCards(Real x, Real y, Real yaw, Int planes, Real height, Real halfWidth, Real sink,
	Int atlasCell, Bool mirror, Real sway, UnsignedInt top, UnsignedInt root)
{
	const size_t base = m_vertices.size();
	if (base + planes * 4 > MAX_CHUNK_VERTICES || m_indices.size() + planes * 6 > MAX_CHUNK_INDICES) {
		return FALSE;
	}
	Real u0, v0, u1, v1;
	atlasCorners(atlasCell, u0, v0, u1, v1);
	v1 = v0 + (v1 - v0) * (ATLAS_ROOT_ROW / 256.0f);	// the painted roots, not the cell's bottom
	if (mirror) {
		const Real swap = u0; u0 = u1; u1 = swap;
	}
	const Real rootZ = m_terrain->getDrawnHeight(x, y) - sink;
	for (Int p = 0; p < planes; p++) {
		const Real angle = yaw + p * (PI / planes);
		const Real ax = WWMath::Cos(angle) * halfWidth, ay = WWMath::Sin(angle) * halfWidth;
		const Real z0 = m_terrain->getDrawnHeight(x - ax, y - ay) - sink;
		const Real z1 = m_terrain->getDrawnHeight(x + ax, y + ay) - sink;
		VertexFormatXYZNDUV1 v[4];
		putVertex(v[0], x - ax, y - ay, z0, sway, z0, root, u0, v1);
		putVertex(v[1], x + ax, y + ay, z1, sway, z1, root, u1, v1);
		// A stump has no flexible height, even in a dam current.
		const Real foot = sway ? rootZ : rootZ + height;
		putVertex(v[2], x + ax, y + ay, rootZ + height, sway, foot, top, u1, v0);
		putVertex(v[3], x - ax, y - ay, rootZ + height, sway, foot, top, u0, v0);
		const UnsignedShort first = (UnsignedShort)m_vertices.size();
		m_vertices.insert(m_vertices.end(), v, v + 4);
		const UnsignedShort quad[6] = { first, (UnsignedShort)(first + 1), (UnsignedShort)(first + 2),
			first, (UnsignedShort)(first + 2), (UnsignedShort)(first + 3) };
		m_indices.insert(m_indices.end(), quad, quad + 6);
	}
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
// Shoots use the foliage atlas. Their folded leaf pairs get an independent
// cutout and are appended only after all permanent geometry fits in the slot.
Bool W3DGrassBuffer::addBush(const ShrubSite &site, Bool arid, UnsignedInt light)
{
	using namespace ShrubArt;
	if (m_vertices.size()+maxShoots*bodyVertices > MAX_CHUNK_VERTICES ||
		m_indices.size()+maxShoots*bodyIndices > MAX_CHUNK_INDICES) return FALSE;

	struct Sink {
		std::vector<VertexFormatXYZNDUV1> &vertices;
		std::vector<UnsignedShort> &indices;
		Real sway;
		UnsignedInt light;
		bool detail;

		void point(GrassArt::Vec p, int tile, float u, float v, GrassArt::Vec colour, float bend, float)
		{
			if (!detail) {
				// Stem vertices only need an opaque sample. Their colour comes from the bark.
				if (tile == leafTile) tile = ATLAS_DEAD_BARK;
				Real u0,v0,u1,v1;
				atlasCorners(tile,u0,v0,u1,v1);
				u = u0+(u1-u0)*u;
				v = v0+(v1-v0)*v;
			}
			const auto rgb = tinted(light,Vector3(colour.x,colour.y,colour.z));
			vertices.emplace_back();
			putVertex(vertices.back(),p.x,p.y,p.z,sway,p.z-bend,rgb,u,v);
		}
		void quad(unsigned a,unsigned b,unsigned c,unsigned d)
		{
			for (unsigned index : {a,b,c,a,c,d}) indices.push_back(UnsignedShort(index));
		}
	};
	const Real sway = (Real)swayType(site.wx,site.wy,m_swayDirX,m_swayDirY,GUST_WAVE);
	Sink body{m_vertices,m_indices,sway,light,false};
	Sink leaves{m_leafVertices,m_indices,sway,light,true};
	grow(body,leaves,m_leafStarts,site,GrassArt::Vec{site.wx,site.wy,0},arid,
		[this](float x,float y) { return m_terrain->getDrawnHeight(x,y); });
	return TRUE;
}

void W3DGrassBuffer::appendShrubLeaves(Slot &slot)
{
	// Each prefix is scattered over every bush in the chunk. If a grove is
	// exceptionally dense, spend the remaining 16-bit buffer space on leaves.
	for (unsigned first : m_leafStarts) {
		if (m_vertices.size()+ShrubArt::leafVertices > MAX_CHUNK_VERTICES ||
			m_indices.size()+ShrubArt::leafIndices > MAX_CHUNK_INDICES) break;
		const unsigned base = unsigned(m_vertices.size());
		const auto begin = m_leafVertices.begin()+first;
		m_vertices.insert(m_vertices.end(),begin,begin+ShrubArt::leafVertices);
		for (unsigned i : {0,1,4,0,4,3,1,2,5,1,5,4}) m_indices.push_back(UnsignedShort(base+i));
		++slot.leafCount;
	}
}

//-------------------------------------------------------------------------------------------------
/** Stand a clump of foliage on the drawn ground and light it from its own normals. */
//-------------------------------------------------------------------------------------------------
Bool W3DGrassBuffer::addPlantMesh(const TreeMesh &mesh, Real x, Real y, Real ground, Real yaw, Real height, const Vector3 &tint,
	Bool juniper)
{
	if (m_vertices.size() + mesh.vertices.size() > MAX_CHUNK_VERTICES
		|| m_indices.size() + mesh.indices.size() > MAX_CHUNK_INDICES) {
		return FALSE;
	}
	const Real c = WWMath::Cos(yaw), s = WWMath::Sin(yaw);
	const Real rootZ = ground - PLANT_SINK;
	const TreeShade canopy(x, y, false, juniper && m_treeLighting);
	const Real sway = juniper ? 0.f : (Real)swayType(x, y, m_swayDirX, m_swayDirY, GUST_WAVE);
	const UnsignedShort first = (UnsignedShort)m_vertices.size();
	for (const TreeVertex &t : mesh.vertices) {
		Real u0, v0, u1, v1;
		atlasCorners(t.cell, u0, v0, u1, v1);
		Vector3 normal(t.nx * c - t.ny * s, t.nx * s + t.ny * c, t.nz);
		Real exposure;
		UnsignedInt colour = lightRock(normal, tint, 1.f, .8f, &exposure);
		if (juniper && m_treeLighting) colour = canopy.colour(colour, t.z, exposure);
		if (juniper && m_leafLighting)
			colour = Leaves::weights(colour,t.z,sqrtf(t.x*t.x+t.y*t.y)*height,exposure,true);
		VertexFormatXYZNDUV1 v;
		// Juniper needles have their own motion. The lighter plants sway as a clump.
		const Real pz = rootZ + t.z * height;
		putVertex(v, x + (t.x * c - t.y * s) * height, y + (t.x * s + t.y * c) * height, pz, sway, rootZ,
			colour, u0 + (u1 - u0) * t.u, v0 + (v1 - v0) * t.v);
		m_vertices.push_back(v);
	}
	for (size_t i = 0; i < mesh.indices.size(); i++) {
		m_indices.push_back((UnsignedShort)(first + mesh.indices[i]));
	}
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
/** A card lying on the ground, FLAT_GRID vertices a side so it bends with the subdivided ground's
	five unit triangles, FLAT_LIFT above it. */
//-------------------------------------------------------------------------------------------------
Bool W3DGrassBuffer::addFlat(Real x, Real y, Real yaw, Real half, Int atlasCell, UnsignedInt colour)
{
	const Int n = FLAT_GRID, cells = FLAT_GRID - 1;
	if (m_vertices.size() + n * n > MAX_CHUNK_VERTICES || m_indices.size() + cells * cells * 6 > MAX_CHUNK_INDICES) {
		return FALSE;
	}
	Real u0, v0, u1, v1;
	atlasCorners(atlasCell, u0, v0, u1, v1);
	const Real c = WWMath::Cos(yaw) * half, s = WWMath::Sin(yaw) * half;
	const UnsignedShort first = (UnsignedShort)m_vertices.size();
	for (Int j = 0; j < n; j++) {
		for (Int i = 0; i < n; i++) {
			const Real fi = (Real)i / cells, fj = (Real)j / cells;
			const Real a = fi * 2.0f - 1.0f, b = fj * 2.0f - 1.0f;
			const Real px = x + a * c - b * s, py = y + a * s + b * c;
			const Real pz = m_terrain->getDrawnHeight(px, py) + FLAT_LIFT;
			VertexFormatXYZNDUV1 v;
			putVertex(v, px, py, pz, 0.0f, pz, colour, u0 + (u1 - u0) * fi, v0 + (v1 - v0) * fj);
			m_vertices.push_back(v);
		}
	}
	for (Int j = 0; j < cells; j++) {
		for (Int i = 0; i < cells; i++) {
			const UnsignedShort a = (UnsignedShort)(first + j * n + i);
			const UnsignedShort quad[6] = { a, (UnsignedShort)(a + 1), (UnsignedShort)(a + n + 1),
				a, (UnsignedShort)(a + n + 1), (UnsignedShort)(a + n) };
			m_indices.insert(m_indices.end(), quad, quad + 6);
		}
	}
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
/** A rock: one of the icosahedron variants, faceted (a boulder's faces split in four, so up close it
	is no crude prism), its texture projected along each face's main axis.  Lit from its own normals
	with a dark side, darker still where it meets the ground, and tinted the ground's colour.  It sits
	sink radii under the lowest ground beneath it, so a slope never shows its underside. */
//-------------------------------------------------------------------------------------------------
Bool W3DGrassBuffer::addRock(Real x, Real y, Real yaw, Real radius, Real stretch, Int variant, Int atlasCell,
	Bool detailed, Real sink, const Vector3 &tint)
{
	const Int triangles = detailed ? ROCK_FACES * 4 : ROCK_FACES;
	if (m_vertices.size() + triangles * 3 > MAX_CHUNK_VERTICES || m_indices.size() + triangles * 3 > MAX_CHUNK_INDICES) {
		return FALSE;
	}
	Real u0, v0, u1, v1;
	atlasCorners(atlasCell, u0, v0, u1, v1);
	const Real c = WWMath::Cos(yaw), s = WWMath::Sin(yaw);
	// the lowest drawn ground under the whole footprint, out to the stretched side's reach in eight
	// directions, so the downhill side of a rock on a slope is buried rather than hanging in the air
	const Real middle = m_terrain->getDrawnHeight(x, y);
	Real ground = middle;
	const Real reach = radius * stretch * ROCK_MAX_RADIUS * 1.05f;	// the widest corner, or a split edge pushed out
	for (Int k = 0; k < 8; k++) {
		const Real a = k * (PI * 0.25f);
		const Real below = m_terrain->getDrawnHeight(x + WWMath::Cos(a) * reach, y + WWMath::Sin(a) * reach);
		if (below < ground) {
			ground = below;
		}
	}
	// but not down a drop the rock's edge reaches over: it would vanish into the ground at its middle
	if (ground < middle - ROCK_DROP * radius) {
		ground = middle - ROCK_DROP * radius;
	}
	const Real centreZ = ground - sink * radius;
	const Int v = variant % ROCK_VARIANTS;
	const Real (*corners)[3] = m_rockCorners[v];
	const int (*faces)[3] = rockFaces();
	for (Int f = 0; f < ROCK_FACES; f++) {
		// the face, or its four quarters split at the edges' pushed-out middles
		Real tri[4][3][3];
		Int count = 1;
		const Int ia = faces[f][0], ib = faces[f][1], ic = faces[f][2];
		if (!detailed) {
			memcpy(tri[0][0], corners[ia], sizeof(tri[0][0]));
			memcpy(tri[0][1], corners[ib], sizeof(tri[0][1]));
			memcpy(tri[0][2], corners[ic], sizeof(tri[0][2]));
		} else {
			Real ab[3], bc[3], ca[3];
			rockMidpoint(v, ia, ib, corners, ab);
			rockMidpoint(v, ib, ic, corners, bc);
			rockMidpoint(v, ic, ia, corners, ca);
			const Real *quarters[4][3] = {
				{ corners[ia], ab, ca }, { ab, corners[ib], bc }, { ca, bc, corners[ic] }, { ab, bc, ca } };
			for (Int q = 0; q < 4; q++) {
				for (Int e = 0; e < 3; e++) {
					memcpy(tri[q][e], quarters[q][e], sizeof(tri[q][e]));
				}
			}
			count = 4;
		}
		for (Int q = 0; q < count; q++) {
			Vector3 local[3], world[3];
			for (Int e = 0; e < 3; e++) {
				local[e].Set(tri[q][e][0] * stretch, tri[q][e][1], tri[q][e][2]);
				world[e].Set(x + (local[e].X * c - local[e].Y * s) * radius, y + (local[e].X * s + local[e].Y * c) * radius,
					centreZ + local[e].Z * radius);
			}
			Vector3 normal;
			Vector3::Cross_Product(world[1] - world[0], world[2] - world[0], &normal);
			normal.Normalize();
			const Vector3 outward = (world[0] + world[1] + world[2]) * (1.0f / 3.0f) - Vector3(x, y, centreZ);
			if (Vector3::Dot_Product(normal, outward) < 0.0f) {
				normal = normal * -1.0f;
			}
			Vector3 localNormal;
			Vector3::Cross_Product(local[1] - local[0], local[2] - local[0], &localNormal);
			const Real nx = fabsf(localNormal.X), ny = fabsf(localNormal.Y), nz = fabsf(localNormal.Z);
			const UnsignedInt lit = lightRock(normal, tint, 1.0f);
			const UnsignedInt contact = lightRock(normal, tint, ROCK_CONTACT);
			for (Int e = 0; e < 3; e++) {
				Real a, b;
				if (nz >= nx && nz >= ny) {
					a = local[e].X; b = local[e].Y;
				} else if (nx >= ny) {
					a = local[e].Y; b = local[e].Z;
				} else {
					a = local[e].X; b = local[e].Z;
				}
				const Real tu = WWMath::Clamp(0.5f + a / 3.6f, 0.0f, 1.0f), tv = WWMath::Clamp(0.5f + b / 3.6f, 0.0f, 1.0f);
				VertexFormatXYZNDUV1 vertex;
				// the ring where it meets the ground darker, the contact shadow a rock casts on itself
				const Bool atGround = world[e].Z < ground + 0.15f * radius;
				putVertex(vertex, world[e].X, world[e].Y, world[e].Z, 0.0f, world[e].Z, atGround ? contact : lit,
					u0 + (u1 - u0) * tu, v0 + (v1 - v0) * tv);
				m_indices.push_back((UnsignedShort)m_vertices.size());
				m_vertices.push_back(vertex);
			}
		}
	}
	return TRUE;
}

namespace
{
	struct GrassPaint
	{
		const UnsignedByte *rgb = NULL;
		BladeStyle style = NO_BLADES;
		UnsignedByte alpha[4] = {};
		Bool flip = FALSE;

		Vector3 colour(Real u, Real v) const
		{
			// One quadrant of the tile's 16x16 BGRA mip. Each quadrant is one map cell.
			if (!rgb) return Vector3(0, 0, 0);
			const UnsignedByte *p = rgb + 4 * (16 * min(7, (Int)(8*v)) + min(7, (Int)(8*u)));
			return Vector3(p[2], p[1], p[0]) * (1.0f / 255);
		}
	};

	struct GrassCell
	{
		GrassPaint paint[3];
		bool crops = false, grasses = false;
		Int x, y;
		Bool planted;
#if defined(ZH_RENDERER_SDL_GPU)
		veg::GrassNormal normal;
		veg::planting::DormantPatch dormant;
#endif
		UnsignedInt light;
		Real canopy;
		Real bushU, bushV, bushRadius;
	};
}

// Bake in rounds, one clump per cell per round. A prefix of the buffer is an evenly spaced
// subset at every distance. No sorting, per-frame sampling, or individual shadow casters.
#if defined(ZH_RENDERER_SDL_GPU)
static uint32_t plantColour(UnsignedInt value, bool snow)
{
	return (value>>16 & 255u) | (value & 0xff00u) | ((value & 255u)<<16) | (snow ? 0u : 0xff000000u);
}
#endif

void W3DGrassBuffer::buildBlades(Slot &slot, Int key, Bool field)
{
	const Int span = field ? GrassDetail::PATCH_CELLS : BLADE_CELLS;
	// One quad per persistent tuft. The denser mesh checks the space
	// available to each complete round including the contact overlay.
	static_assert(GrassDetail::PATCH_CELLS * GrassDetail::PATCH_CELLS * (GrassDetail::ROUNDS + GrassDetail::Site::CropRounds) * 6 <= 65535 - BUFFER_STEP,
		"field buffer overflow");
	slot.contactCells = 0;
#if defined(ZH_RENDERER_SDL_GPU)
	if (slot.key != key) slot.fade = {};
#endif
	slot.key = key;
	slot.dirty = FALSE;
	slot.ends.clear();
	m_vertices.clear();
	m_indices.clear();
	const Int across = (m_width + span - 1) / span;
	const Int x0 = key % across * span, y0 = key / across * span;
	const Real originX = (x0 - m_border)*MAP_XY_FACTOR, originY = (y0 - m_border)*MAP_XY_FACTOR;
	// Keep cached root occlusion centred on the plant. A directional offset
	// would preserve the sun's bearing from the moment this patch was built.
	Vector3 sun(0,0,-1);
#if defined(ZH_RENDERER_SDL_GPU)
	if (!m_instanced)
#endif
	{
		const Coord3D &ray = TheGlobalData->m_terrainLightPos[0];
		sun.Set(ray.x,ray.y,ray.z);
		if (sun.Length2() > .000001f) sun.Normalize();
		else sun.Set(0,0,-1);
	}
	BladeShade shade(MAP_XY_FACTOR, sun.X, sun.Y);
	WorldHeightMap *map = m_terrain->getMap();
	GrassCell nearCells[BLADE_CELLS * BLADE_CELLS];
	std::vector<GrassCell> patchCells;
	if (field) patchCells.resize(grassChunks().field[key].cells);
	GrassCell *cells = field ? patchCells.data() : nearCells;
	Int count = 0;
	for (Int y = y0; y < min(y0 + span, m_height - 1); ++y) {
		for (Int x = x0; x < min(x0 + span, m_width - 1); ++x) {
			const Int ndx = y * m_width + x;
			const UnsignedByte *cell = &m_cells[(size_t)ndx * CELL_BYTES];
			if (!m_openGround[ndx]) continue;
#if defined(ZH_RENDERER_SDL_GPU)
			const bool dormant=m_instanced && (m_coverCells[ndx]&DORMANT_GRASS);
#else
			constexpr bool dormant=false;
#endif
			if (!(cell[BYTE_KIND]&KIND_BLADES) && !dormant) continue;
			GrassCell &c = cells[count++];
			c.x = x;
			c.y = y;
			c.planted = FALSE;
			c.grasses = dormant;
			const Vector3 normal = cellNormal(map, x, y, NORMAL_TO_UP);
#if defined(ZH_RENDERER_SDL_GPU)
			if (m_instanced) {
				if (dormant) c.dormant=veg::planting::DormantPatch::at(m_biome,x,y);
				c.normal = veg::GrassNormal::encode(normal.X, normal.Y);
				c.light = 0xffffffffu; // keep the paint independent of the time of day
			} else
#endif
			c.light = lightOn(normal, 1.0f);
			c.canopy = cell[BYTE_CANOPY] >= 3 ? 0.4f : cell[BYTE_CANOPY] == 2 ? 0.7f : 1.0f;
			c.bushRadius = 0;
			if (m_bladesWithProps && piecePresent(x-m_border, y-m_border, PIECE_SHRUB, cell)) {
				const ShrubSite site(x-m_border,y-m_border,cell);
				c.bushU = site.tuft.fx;
				c.bushV = site.tuft.fy;
				c.bushRadius = site.radius() / MAP_XY_FACTOR;
			}
			for (Int layer = 0; layer < 3; ++layer) {
				GrassPaint &paint = c.paint[layer];
				Int tile = map->m_tileNdxes[ndx];
				if (layer) {
					const Short *table = layer == 1 ? map->m_blendTileNdxes : map->m_extraBlendTileNdxes;
					const Int blend = table ? table[ndx] : 0;
					if (blend <= 0 || blend >= map->m_numBlendedTiles || blend >= NUM_BLEND_TILES) continue;
					tile = map->m_blendedTiles[blend].blendNdx;
					Real U[4], V[4];
					Bool cliff;
					if (layer == 1)
						map->getAlphaUVData(x - map->getDrawOrgX(), y - map->getDrawOrgY(), U, V, paint.alpha, &paint.flip, FALSE);
					else
						map->getExtraAlphaUVData(x, y, U, V, paint.alpha, &paint.flip, &cliff);
				}
				if (tile < 0 || tile / 4 >= NUM_SOURCE_TILES) continue;
				TileData *source = map->getSourceTile(tile / 4);
				if (!source) continue;
				paint.style = m_bladeStyles[tile / 4];
				if (paint.style == ROW_CROP) c.crops = true;
				else if (paint.style != NO_BLADES) c.grasses = true;
				paint.rgb = source->getRGBDataForWidth(16) + 4 * (8 * (tile & 1) + 16 * 8 * ((tile & 2) >> 1));
			}
		}
	}

#if defined(ZH_RENDERER_SDL_GPU)
	slot.plants.clear();
	++slot.revision;
#endif
	const Int rounds = field ? GrassDetail::ROUNDS : GrassDetail::DENSE_ROUNDS;
	const Int reserved = field ? 0 : count*24;
	const Int maxIndices = 65535 - BUFFER_STEP - reserved;
	GrassArt::Mesh clump;
	for (Int round = 0; round < rounds; ++round) {
		// A blend can contribute both a flower (66 indices) and a planted
		// crop. Never split a complete round across a 16-bit buffer boundary.
		const bool cropRound = round < GrassDetail::Site::CropRounds;
		const Int perCell = 66 + (cropRound ? GrassArt::Crop::indexCount : 0);
		if (!field && (Int)m_indices.size() + count*perCell > maxIndices) break;
		auto emit = [&](GrassCell &c, const GrassDetail::Site &site, [[maybe_unused]] bool extra, bool crop) {
			const int sx=site.x, sy=site.y;
			auto random = [&](Int salt) { return unit(hash(sx, sy, salt)); };
			const Real u = site.u, v = site.v;
			const GrassPaint *p = c.paint;
			const BladeBlend blend(bladeAlpha(p[1].alpha, p[1].flip, u, v), bladeAlpha(p[2].alpha, p[2].flip, u, v));
#if defined(ZH_RENDERER_SDL_GPU)
			const bool dormant=c.dormant.scale>0;
#else
			constexpr bool dormant=false;
#endif
			const GrassPaint &layer = p[blend.pick(random(115))];
			BladeStyle kind = dormant ? DRY_GRASS : layer.style;
			if (!kind || (kind == ROW_CROP) != crop) return;
			if (crop) {
				// A bare patch in the selected layer should break the row.
				const Vector3 leaf = layer.colour(u,v);
				if (leaf.Y <= leaf.X) return;
			}
			const Real x = (c.x - m_border + u) * MAP_XY_FACTOR, y = (c.y - m_border + v) * MAP_XY_FACTOR;
			const Real coverage=dormant ? 1.f : blend.cover(p[0].style,p[1].style,p[2].style);
			const auto &shape = GrassArt::styles[kind];
			const Real patch = GrassArt::patch(x/14, y/14, 92);
			Real density = shape.density * c.canopy;
#if defined(ZH_RENDERER_SDL_GPU)
			if (dormant) density=c.dormant.density(u,v,field);
			else
#endif
			if (kind == DRY_GRASS || kind == WOODLAND) density *= .50f + .80f * GrassArt::smooth((patch-.2f)*1.8f);
			if (random(33) >= density) return;

			Real edge = GrassArt::smooth(crop ? (coverage-.38f)*2.4f : coverage*1.65f);
			if (c.bushRadius > 0) {
				const Real du = u - c.bushU, dv = v - c.bushV;
				edge *= GrassArt::smooth((sqrtf(du*du + dv*dv)/c.bushRadius - .55f) * 1.6f);
			}
			if (edge < .08f) return;
			Real height = crop ? shape.height * (.79f + .28f*random(34) + .14f*patch) * edge
				: (kind == TURF ? 2.3f + 1.4f*patch : 1.1f + 1.8f*patch)
					* shape.height * (.76f + .48f*random(34)) * edge;
			// The shader uses the fractional part to damp the sway of shorter, stiffer blades.
			Real sway = (Real)swayType(x, y, m_swayDirX, m_swayDirY, GUST_WAVE)
				+ (kind == TURF || kind == WOODLAND ? .09f : kind == DRY_GRASS ? .05f : 0.0f);
			const Vector3 local = p[0].colour(u,v)*blend.base + p[1].colour(u,v)*blend.overlay + p[2].colour(u,v)*blend.extra;
			const GrassArt::Vec paint{local.X,local.Y,local.Z};
			const Real dry = GrassArt::smooth((GrassArt::patch(x/32, y/32, 43)-.37f)*2.7f);
			GrassArt::Vec root = crop ? shape.root*.77f + paint*.12f : shape.root*.35f + paint*.34f;
			GrassArt::Vec tip = (crop ? shape.tip*.79f + paint*.26f : shape.tip*.48f + paint*.75f)*(.96f+.08f*dry);
			Real flowers = kind == FLOWERS ? GrassArt::smooth((GrassArt::patch(x/8,y/8,105)-.42f)*3.8f) : 0.f;
#if defined(ZH_RENDERER_SDL_GPU)
			veg::planting::Grass grass{kind,height,root,tip,flowers,sway};
			if (crop) {
				grass.form = veg::planting::GrassForm::Crop;
			} else if (m_instanced) {
				const veg::planting::GrassSite location{x,y,m_swayDirX,m_swayDirY,patch,c.canopy,
					edge,c.dormant.scale,bool(field),extra};
				grass.vary(m_biome,site,location,paint);
				kind=grass.style;
				height=grass.height;
				root=grass.root;
				tip=grass.tip;
				flowers=grass.flowers;
				sway=grass.sway;
			}
			// When the crop layer wins a blend, snow in the underlying cell is covered.
			const bool snow=m_instanced && !crop && (dormant ? m_biome!=veg::planting::Biome::Desert : snowy(x,y));
			if (m_instanced && !field) {
				auto tint = [&](const GrassArt::Vec &v) {
					return plantColour(tinted(c.light,Vector3(v.x,v.y,v.z)),snow);
				};
				const auto flags = grass.bladeFlags(site,edge>.55f);
				const auto seed = uint32_t(sx)*0x8da6b343u ^ uint32_t(sy)*0xd8163841u;
				const Real z = m_terrain->getDrawnHeight(x,y)-.12f;
				shade.add(x-originX,y-originY,height);
				slot.plants.push_back({{x,y,z},height,tint(root),tint(tip)|0xff000000u,seed,flags});
				c.normal.pack(slot.plants.back());
				return;
			}
#endif
			const UnsignedShort first = (UnsignedShort)m_vertices.size();
			if (field) {
				// One wind-animated, terrain-rooted quad per site. Stagger its
				// direction in world space so the field never forms camera rows.
				using namespace GrassArt::Tufts;
				Int variant = hash(sx,sy,162)%variants;
				if (kind == FLOWERS) variant = variant%(variants/2) + (random(163)<flowers ? variants/2 : 0);
				Int row=rowFor(kind);
				Real spanScale=kind==TURF ? .8f : 1.f;
#if defined(ZH_RENDERER_SDL_GPU)
				if (m_instanced) {
					row=grass.tuftRow(site,variant);
					spanScale=dormant ? .72f : kind==TURF ? .81f : 1.f;
				}
#endif
				const Real half = crop ? height*1.15f : width*(.36f+.26f*random(164))*sqrtf(edge)*spanScale;
				const Real angle = 2*PI*random(165);
				const Real dx = half*WWMath::Cos(angle), dy = half*WWMath::Sin(angle);
				const Real top = row>=Meadow ? height*1.80f : height*scale(kind)*(kind==TURF ? 1.14f : 1.04f);
				const auto pigment=row>=Meadow ? meadowTip : GrassArt::styles[kind].tip;
				const Vector3 gain(tip.x/pigment.x,tip.y/pigment.y,tip.z/pigment.z);
				// The terrain can be warmer or brighter than the baked grass.
				// Reserve a factor of two in the 8-bit colour for that gain.
				const UnsignedInt colour = tinted(c.light,gain*.5f);
#if defined(ZH_RENDERER_SDL_GPU)
				if (m_instanced) {
					const Real l = m_terrain->getDrawnHeight(x-dx,y-dy)-.12f;
					const Real r = m_terrain->getDrawnHeight(x+dx,y+dy)-.12f;
					const float slope = .5f*(r-l);
					uint32_t heightBits;
					memcpy(&heightBits,&slope,sizeof(heightBits));
					const uint32_t span = uint16_t(lroundf(dx*2048)) | (uint32_t(uint16_t(lroundf(dy*2048)))<<16);
					const uint32_t stiffness = uint32_t((sway-floorf(sway))*4.f*255.f+.5f);
					const uint32_t flags = (uint32_t(variant)<<9) | (uint32_t(row)<<12) | (uint32_t(extra)<<15) |
						(stiffness<<16) | (uint32_t(dormant)<<24) | (uint32_t(sway)<<25);
					slot.plants.push_back({{x,y,.5f*(r+l)},top,plantColour(colour,snow),span,heightBits,flags});
					c.normal.pack(slot.plants.back());
					return;
				}
#endif
				for (Int end = 0; end < 2; ++end) {
					const Real bx=x+(end ? dx : -dx), by=y+(end ? dy : -dy);
					const Real foot=m_terrain->getDrawnHeight(bx,by)-.12f;
					const Real tu=(variant+(end ? .94f : .06f))/variants;
					// The field has no per-root occlusion. Store both horizontal
					// offsets in its spare colour factor for the vertex shader.
					const Real offset = GrassArt::Tufts::packOffset(end ? dx : -dx, end ? dy : -dy);
					m_vertices.emplace_back();
					putVertex(m_vertices.back(),bx,by,foot,sway,foot,colour,tu,(row+.06f)/variants);
					m_vertices.back().ny = offset;
					m_vertices.emplace_back();
					putVertex(m_vertices.back(),bx,by,foot+top,sway,foot,colour,tu,(row+.94f)/variants);
					m_vertices.back().ny = offset;
				}
				for (Int k : {0,1,3,0,3,2}) m_indices.push_back(UnsignedShort(first+k));
			} else {
				c.planted = TRUE;
				shade.add(x-originX,y-originY,height);
				const Real z = m_terrain->getDrawnHeight(x,y)-.12f;
				clump.vertices.clear();
				clump.indices.clear();
				GrassArt::growClump(clump,kind,sx,sy,{x,y,z},height,root,tip,edge>.55f,flowers,
					{-sun.X,-sun.Y,-sun.Z});
				for (const auto &blade : clump.vertices) {
					const auto &light = blade.light;
					m_vertices.emplace_back();
					const UnsignedInt rgb = tinted(c.light,Vector3(light.x,light.y,light.z));
					putVertex(m_vertices.back(),blade.p.x,blade.p.y,blade.p.z,sway,z,
						(rgb&0xffffffu) | (blade.facingByte()<<24),blade.uv.u,blade.uv.v);
				}
				for (unsigned k : clump.indices) m_indices.push_back(UnsignedShort(first+k));
			}
			slot.ends.push_back((UnsignedInt)m_indices.size() | ((UnsignedInt)m_vertices.size() << 16));
		};
		for (Int i = 0; i < count; ++i) {
			GrassCell &c = cells[i];
			if (!c.grasses && !cropRound) continue;
			GrassDetail::Site site(c.x,c.y,round,!field);
			if (c.grasses) {
				emit(c,site,false,false);
#if defined(ZH_RENDERER_SDL_GPU)
				// Keep both roots in the same round through distance thinning.
				if (m_instanced && veg::planting::fineCompanion(m_biome,site))
					emit(c,veg::planting::companion(site),true,false);
#endif
			}
			if (c.crops && cropRound && site.crop(c.x,c.y,round)) emit(c,site,false,true);
		}
	}
#if defined(ZH_RENDERER_SDL_GPU)
	if (m_instanced) {
		if (!field) for (auto &plant : slot.plants) {
			const float occlusion = shade.rootLight(plant.root.x-originX,plant.root.y-originY);
			plant.flags |= uint32_t(occlusion*255+.5f)<<17;
		}
		return;
	}
#endif
	if (field) {
		if (!m_vertices.empty() && !uploadChunk(slot)) releaseSlot(slot);
		return;
	}
	if (slot.ends.empty()) return;

	// All neighbours have contributed. The original colour multiplier darkens just
	// the roots, interpolating back to normal lighting on the way up the blade.
	for (VertexFormatXYZNDUV1 &v : m_vertices) {
		if (v.z == v.nz) v.ny = shade.rootLight(v.x-originX, v.y-originY);
	}
	if (uploadContacts(slot, shade)) {
		// The exact same triangles as the subdivided ground, lifted just clear of it.
		// Append to this slot's buffers, outside every prefix used for blade thinning.
		for (Int i = 0; i < count; ++i) {
			const GrassCell &c = cells[i];
			if (!c.planted) continue;
			const Int first = (Int)m_vertices.size();
			for (Int b = 0; b < 3; ++b) for (Int a = 0; a < 3; ++a) {
				const Real dx = c.x-x0 + a*.5f, dy = c.y-y0 + b*.5f;
				const Real z = m_terrain->drawnHalfZ(2*c.x+a, 2*c.y+b) + .035f;
				m_vertices.emplace_back();
				putVertex(m_vertices.back(), originX + dx*MAP_XY_FACTOR, originY + dy*MAP_XY_FACTOR,
					z, 0, z, 0xffffffff, dx/BLADE_CELLS, dy/BLADE_CELLS);
			}
			const size_t at = m_indices.size();
			m_indices.resize(at + 24);
			TerrainSubdivide::cell(&m_indices[at], first, m_terrain->drawnFlip(c.x, c.y));
			++slot.contactCells;
		}
	}
	if (!uploadChunk(slot)) releaseSlot(slot);
}

// One small clamped texture per cached chunk. Reuse it across rebakes and slot
// eviction. A missed texture upload leaves the blades usable without the overlay.
Bool W3DGrassBuffer::uploadContacts(Slot &slot, const BladeShade &shade)
{
	const Int size = BladeShade::SIZE;
	if (!slot.contact) {
		slot.contact = MSGNEW("TextureClass") TextureClass(size, size, WW3D_FORMAT_A8R8G8B8, MIP_LEVELS_1);
		slot.contact->Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
		slot.contact->Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
	}
	SurfaceClass *surface = slot.contact->Get_Surface_Level();
	if (!surface) return FALSE;
	Int pitch;
	UnsignedByte *data = (UnsignedByte *)surface->Lock(&pitch);
	if (data) {
		for (Int y = 0; y < size; ++y) {
			UnsignedInt *row = (UnsignedInt *)(data + y*pitch);
			for (Int x = 0; x < size; ++x) {
				// At most 35% shade. Leave the destination alpha channel untouched.
				const UnsignedInt grey = (shade.pixels[y*size+x]*90u) >> 8;
				row[x] = grey * 0x010101u;
			}
		}
		surface->Unlock();
	}
	REF_PTR_RELEASE(surface);
	return data != NULL;
}

//-------------------------------------------------------------------------------------------------
/** Bake one chunk, its pieces in PieceGroup order and the cards of each group by rank, so drawing
	the first n of a group is an even thinning. */
//-------------------------------------------------------------------------------------------------
void W3DGrassBuffer::buildChunk(Slot &slot, Int key)
{
	slot.propSites.clear();
	slot.key = key;
	slot.dirty = FALSE;
	memset(slot.groups, 0, sizeof(slot.groups));
	slot.drawnThin = 0;
	slot.leafCount = slot.drawnLeaves = 0;
	m_leafStarts.clear();
	m_leafVertices.clear();
	slot.ends.clear();

	const Int cx = key % m_chunksX, cy = key / m_chunksX;
	const Int x0 = cx * CHUNK_CELLS, y0 = cy * CHUNK_CELLS;
	const Int x1 = min(x0 + CHUNK_CELLS, m_width - 1), y1 = min(y0 + CHUNK_CELLS, m_height - 1);
	m_scratch.clear();
	for (Int y = y0; y < y1; y++) {
		for (Int x = x0; x < x1; x++) {
			if (!m_openGround[(size_t)y * m_width + x]) continue;
			const UnsignedByte *cell = &m_cells[((size_t)y * m_width + x) * CELL_BYTES];
			ChunkPiece cp;
			cp.x = (Short)x;
			cp.y = (Short)y;
			for (Int k = 0; !m_replacedTufts && k < MAX_TUFTS_PER_CELL; k++) {
				if (tuftPresent(x, y, k, groveGrass(cell))) {
					cp.rank = placeTuft(x, y, k).rank;
					cp.piece = PIECE_TUFT;
					cp.k = (UnsignedByte)k;
					cp.group = (UnsignedByte)pieceGroup(PIECE_TUFT);
					m_scratch.push_back(cp);
				}
			}
			for (Int p = PIECE_SHRUB; p < PIECE_KINDS; p++) {
#if defined(ZH_RENDERER_SDL_GPU)
				if (m_instanced && (p==PIECE_SHRUB || p==PIECE_FERN ||
					(veg::planting::warm(m_biome) && (p==PIECE_SNOW_SHRUB || p==PIECE_WINTERGREEN)))) continue;
#endif
				const Int offset = p == PIECE_SHRUB ? m_border : 0;
				if (piecePresent(x - offset, y - offset, (Piece)p, cell)) {
					cp.rank = placeTuft(x - offset, y - offset, pieceSlot((Piece)p)).rank;
					cp.piece = (UnsignedByte)p;
					cp.k = 0;
					cp.group = (UnsignedByte)pieceGroup((Piece)p);
					m_scratch.push_back(cp);
				}
			}
		}
	}
	if (m_scratch.empty()) {
		return;
	}
	// Border plants first, the remaining fixed pieces, then the
	// upright and the flat cards, each by rank
	std::sort(m_scratch.begin(), m_scratch.end(), [](const ChunkPiece &a, const ChunkPiece &b) {
		if (a.group != b.group) return a.group < b.group;
		if (a.rank != b.rank) return a.rank < b.rank;
		if (a.y != b.y) return a.y < b.y;
		if (a.x != b.x) return a.x < b.x;
		if (a.piece != b.piece) return a.piece < b.piece;
		return a.k < b.k;
	});

	WorldHeightMap *map = m_terrain->getMap();
	const bool nearScenery = nearBackdrop(key, m_backdrops);
	m_vertices.clear();
	m_indices.clear();
	for (size_t n = 0; n < m_scratch.size(); n++) {
		const ChunkPiece &cp = m_scratch[n];
		const UnsignedByte *cell = &m_cells[((size_t)cp.y * m_width + cp.x) * CELL_BYTES];
		const Piece piece = (Piece)cp.piece;
		const Tuft t = placeTuft(cp.x, cp.y, piece == PIECE_TUFT ? cp.k : pieceSlot(piece));
		const Real wx = (cp.x - m_border + t.fx) * MAP_XY_FACTOR;
		const Real wy = (cp.y - m_border + t.fy) * MAP_XY_FACTOR;
		// Keep the classified ground intact. Colour and sun casters share this slot.
		auto skipProp = [&](Real ground, Real top) {
			const bool canBurn = piece == PIECE_WINTERGREEN || piece == PIECE_DRY_GRASS || piece == PIECE_SNOW_SHRUB;
			bool burned = false;
#if defined(ZH_RENDERER_SDL_GPU)
			burned = m_instanced && canBurn && m_field->surface.consumesTree({wx,wy,0});
#endif
			if (canBurn || nearScenery) slot.propSites.push_back({wx, wy, ground, top, canBurn, burned});
			return burned || (nearScenery && m_backdrops.intersects(key, wx, wy, ground, top));
		};
		const Int rockAtlas = rockCell((Rock)(cell[BYTE_FLAGS] & CF_ROCK_MASK));
		const Int variant = (Int)(t.rank >> 24);
		const size_t firstVertex = m_vertices.size(), firstIndex = m_indices.size();
		Bool added = FALSE;
		switch (piece) {
		case PIECE_TUFT:
		case PIECE_FERN:
		case PIECE_STUMP: {
			const Vector3 normal = cellNormal(map, cp.x, cp.y, NORMAL_TO_UP);
			UnsignedInt top = lightOn(normal, 1.0f);
			UnsignedInt root = lightOn(normal, ROOT_SHADE);
			const Real sway = (Real)swayType(wx, wy, m_swayDirX, m_swayDirY, GUST_WAVE);
			if (piece == PIECE_TUFT) {
				const Real h = TUFT_HEIGHT * t.scale;
				added = addCards(wx, wy, t.yaw, 2, h, h * TUFT_HALF_WIDTH, TUFT_SINK, t.atlasCell, t.mirror, sway, top, root);
			} else if (piece == PIECE_STUMP) {
				const Real h = STUMP_HEIGHT * t.scale;
				added = addCards(wx, wy, t.yaw, 2, h, h * 0.6f, TUFT_SINK, ATLAS_STUMP, t.mirror, 0.0f, top, root);
			} else {
				const Vector3 tint = bushTint(map, wx, wy);
				const Real h = FERN_HEIGHT * t.scale;
				added = addCards(wx, wy, t.yaw, 2, h, h * .6f, TUFT_SINK, ATLAS_FERN, t.mirror, sway,
					tinted(top, tint), tinted(root, tint));
			}
			break;
		}
		case PIECE_SHRUB: {
			const ShrubSite site(cp.x-m_border,cp.y-m_border,cell);
			const Int tile = map->m_tileNdxes[cp.y*m_width+cp.x] >> 2;
			const Bool arid = scrubGround(cell) || dryGround(cell)
				|| (tile >= 0 && tile < Int(m_bladeStyles.size()) && m_bladeStyles[tile] == DRY_GRASS);
			added = addBush(site, arid, lightOn(cellNormal(map,cp.x,cp.y,NORMAL_TO_UP),1.f));
			break;
		}
		case PIECE_LITTER:
			// 0.6 to 1 of LITTER_HALF, any turn, so the patches do not tile into a pattern
			added = addFlat(wx, wy, t.yaw * 4.0f, LITTER_HALF * (0.6f + 0.8f * (t.scale - 0.75f)),
				(cell[BYTE_FLAGS] & CF_CONIFER) ? ATLAS_NEEDLE_LITTER : ATLAS_LEAF_LITTER,
				tinted(lightOn(cellNormal(map, cp.x, cp.y, 0.0f), 1.0f), litterTint(map, wx, wy)));
			break;
		case PIECE_DRY_GRASS:
		case PIECE_WINTERGREEN: {
			const bool dry = piece == PIECE_DRY_GRASS;
			const Real ground = m_terrain->getDrawnHeight(wx, wy);
			const Real height = (dry ? DRY_GRASS_HEIGHT : WINTERGREEN_HEIGHT) * t.scale;
			if (skipProp(ground, ground - PLANT_SINK + height)) continue;
			const auto &mesh = (dry ? m_dryGrass : m_wintergreen)[variant % CLUMP_VARIANTS];
			const Vector3 tint = dry ? Vector3(1.28f, 1.23f, 1.05f) : bushTint(map, wx, wy);
			added = addPlantMesh(mesh, wx, wy, ground, t.yaw * 4.f, height, tint, FALSE);
			break;
		}
		case PIECE_SNOW_SHRUB: {
			const Real ground = m_terrain->getDrawnHeight(wx, wy);
			const Real height = SNOW_SHRUB_HEIGHT * t.scale;
			if (skipProp(ground, ground - PLANT_SINK + height)) continue;
			// The atlas carries both the snow and the green underneath. Keep
			// the map's light neutral on the snow, even on darker rock faces.
			const Real light = whiteGround(cell) ? 1.f : .92f;
			added = addPlantMesh(m_snowShrubs[variant % SNOW_SHRUB_VARIANTS], wx, wy, ground, t.yaw * 4.0f, height,
				Vector3(light, light, light), TRUE);
			break;
		}
		case PIECE_LOG:
			added = addFlat(wx, wy, t.yaw * 4.0f, LOG_HALF * t.scale, ATLAS_LOG, lightOn(cellNormal(map, cp.x, cp.y, 0.0f), 1.0f));
			break;
		case PIECE_TWIGS:
			added = addFlat(wx, wy, t.yaw * 4.0f, TWIG_HALF * t.scale, ATLAS_TWIGS,
				lightOn(cellNormal(map, cp.x, cp.y, 0.0f), 1.0f));
			break;
		case PIECE_PEBBLES:
			// the ground's own colour, or grey gravel on warm sand reads as a stain
			added = addFlat(wx, wy, t.yaw * 4.0f, PEBBLE_HALF * t.scale, ATLAS_PEBBLES,
				tinted(lightOn(cellNormal(map, cp.x, cp.y, 0.0f), 1.0f), groundTint(map, wx, wy)));
			break;
		case PIECE_STONE:
			added = addRock(wx, wy, t.yaw * 4.0f, STONE_RADIUS * t.scale, 1.0f + 0.4f * t.fx, variant, rockAtlas,
				FALSE, ROCK_SINK, groundTint(map, wx, wy));
			break;
		case PIECE_BOULDER:
			// resting on the ground at the cliff's foot, a quarter of them half buried
			added = addRock(wx, wy, t.yaw * 4.0f, BOULDER_RADIUS * t.scale, 1.0f + 0.35f * t.fy, variant, rockAtlas,
				TRUE, ROCK_SINK + ((t.rank & 3) == 0 ? BOULDER_BURY : 0.0f), groundTint(map, wx, wy));
			break;
		default:
			continue;	// a piece this switch does not know draws nothing and fills nothing
		}
		if (!added) {
			break;	// the chunk is full: what is left is the last of the cards by rank
		}
		// USA03's painted terrain sits just 0.2 above the snow. Use the baked
		// height of rocks and ground cards, including their slope and burial.
		if (nearScenery && (pieceFlat(piece) || piece == PIECE_STONE || piece == PIECE_BOULDER)) {
			const Real ground = m_terrain->getDrawnHeight(wx, wy);
			Real top = ground;
			for (size_t i = firstVertex; i < m_vertices.size(); ++i) top = max(top, m_vertices[i].z);
			if (skipProp(ground, top)) {
				m_vertices.resize(firstVertex);
				m_indices.resize(firstIndex);
				continue;
			}
		}
		slot.ends.push_back((UnsignedInt)m_indices.size() | ((UnsignedInt)m_vertices.size() << 16));
		slot.groups[cp.group]++;
	}
	appendShrubLeaves(slot);
	if (!uploadChunk(slot)) {
		releaseSlot(slot);	// a device that has gone away: the next bake makes new buffers
	}
}

//-------------------------------------------------------------------------------------------------
/** The baked chunk into its slot's buffers, grown in BUFFER_STEP when it does not fit. */
//-------------------------------------------------------------------------------------------------
Bool W3DGrassBuffer::uploadChunk(Slot &slot)
{
	const Int vertices = (Int)m_vertices.size(), indices = (Int)m_indices.size();
	if (vertices == 0) {
		return TRUE;
	}
	if (vertices > slot.vbCapacity) {
		REF_PTR_RELEASE(slot.vb);
		slot.vbCapacity = (vertices + BUFFER_STEP - 1) / BUFFER_STEP * BUFFER_STEP;
		slot.vb = NEW_REF(DX8VertexBufferClass, (DX8_FVF_XYZNDUV1, slot.vbCapacity, DX8VertexBufferClass::USAGE_DEFAULT));
	}
	if (indices > slot.ibCapacity) {
		REF_PTR_RELEASE(slot.ib);
		slot.ibCapacity = (indices + BUFFER_STEP - 1) / BUFFER_STEP * BUFFER_STEP;
		slot.ib = NEW_REF(DX8IndexBufferClass, (slot.ibCapacity, DX8IndexBufferClass::USAGE_DEFAULT));
	}
	{
		DX8VertexBufferClass::WriteLockClass lock(slot.vb, 0);
		VertexFormatXYZNDUV1 *vb = (VertexFormatXYZNDUV1 *)lock.Get_Vertex_Array();
		if (vb == NULL) {
			return FALSE;
		}
		memcpy(vb, &m_vertices[0], vertices * sizeof(VertexFormatXYZNDUV1));
	}
	{
		DX8IndexBufferClass::WriteLockClass lock(slot.ib, 0);
		UnsignedShort *ib = lock.Get_Index_Array();
		if (ib == NULL) {
			return FALSE;
		}
		memcpy(ib, &m_indices[0], indices * sizeof(UnsignedShort));
	}
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
/** Draw the foliage in the camera frustum. From renderTrees, after the trees; never the water's
	mirror.  The sun's map takes the same chunks through drawGrassCasters. */
//-------------------------------------------------------------------------------------------------
void W3DGrassBuffer::drawGrass(CameraClass *camera, Int contentVersion, const Matrix3D &world)
{
	if (camera == NULL || ShaderClass::Is_Backface_Culling_Inverted()) return;
	const Bool active = drawable() && m_classifiedMap && m_terrain->getMap() == m_classifiedMap;
	const Bool foliage = active && TheGlobalData->m_groundFoliage && m_anyFoliage;
#if defined(ZH_RENDERER_SDL_GPU)
	const bool interactive = active && m_field && !m_instanceFailed;
	if (interactive != m_instanced) {
		for (Slot &slot : m_bladeSlots) releaseSlot(slot);
		for (Slot &slot : m_fieldSlots) releaseSlot(slot);
		for (Slot &slot : m_slots) slot.key=-1;
		m_bladeSlots.resize(interactive?NATIVE_SLOTS:BLADE_SLOTS);
		m_instanced = interactive;
	}
	// Check only resident roots when permanent damage changes. A new scar
	// or observer must not leave a stale tree in the color or shadow pass.
	if (interactive && m_propAshVersion != m_field->surface.ashVersion) {
		m_propAshVersion = m_field->surface.ashVersion;
		for (Slot &slot : m_slots) {
			if (slot.key < 0) continue;
			for (const auto &root : slot.propSites) {
				if (root.canBurn && root.burned != m_field->surface.consumesTree({root.x,root.y,0})) {
					slot.footprintChanged = TRUE;
					break;
				}
			}
		}
	}
	m_sceneGrass.batches.clear();
#else
	constexpr bool interactive = false;
#endif
	// A device that loses the native path keeps drawing the original 3D
	// grass until the setting is toggled or a new map is loaded.
	const Bool useGrass = TheGlobalData->m_grassQuality != GRASS_OFF;
	Bool blades = active && useGrass && !grassChunks().blades.empty();
	if (!blades && m_bladeAtlas) {
		for (Slot &slot : m_bladeSlots) releaseSlot(slot);
		for (Slot &slot : m_fieldSlots) releaseSlot(slot);
		REF_PTR_RELEASE(m_bladeAtlas);
		REF_PTR_RELEASE(m_tufts);
	}
	if (!foliage && !blades && !interactive) return;
	if ((foliage || blades) && !makeDeviceObjects(foliage, blades) && !interactive) return;

	// A live switch must never show both sets of grass, even while the cache is filling.
	const Bool replace = useGrass && (!blades || (m_bladeAtlas && m_tufts));
	if (m_replacedTufts != replace) {
		m_replacedTufts = replace;
		for (Slot &slot : m_slots) slot.key = -1;
	}
	const Bool withProps = foliage && m_texture;
	if (m_treeLighting != TheGlobalData->m_enhancedTrees || m_leafLighting != TheGlobalData->m_leafLightingMotion) {
		m_treeLighting = TheGlobalData->m_enhancedTrees;
		m_leafLighting = TheGlobalData->m_leafLightingMotion;
		for (Slot &slot : m_slots) {
			if (slot.groups[GROUP_FAR]) slot.dirty = TRUE;
		}
	}
	if (m_bladesWithProps != withProps) {
		m_bladesWithProps = withProps;
		for (Slot &slot : m_bladeSlots) slot.key = -1;
		for (Slot &slot : m_fieldSlots) slot.key = -1;
	}
	++m_drawFrame;

	if (contentVersion != m_contentVersion) {
		m_contentVersion = contentVersion;	// heights, lighting, time of day
		dirtyAll();
	}

	// The sway types are baked against the wind's direction; the phase walks once a client frame,
	// like the trees' (W3DTreeBuffer::drawTrees).
	const BreezeInfo &info = m_breezeForDraw;
	Real dirX = info.m_directionVec.x, dirY = info.m_directionVec.y;
	if (dirX == 0.0f && dirY == 0.0f) {
		dirX = 1.0f;
	}
	if (dirX != m_swayDirX || dirY != m_swayDirY) {
		m_swayDirX = dirX;
		m_swayDirY = dirY;
		dirtyAll();
	}

	const Coord3D focus = drawFocus(camera);

	const long long deadline = Clock_Ticks() + Clock_Ticks_Per_Second() * BUILD_BUDGET_MS / 1000;
	const Vector3 target(focus.x, focus.y, m_terrain->getDrawnHeight(focus.x, focus.y));
	const Real distance = (camera->Get_Position() - target).Length();
	Vector2 lo, hi;
	camera->Get_View_Plane(lo,hi);
	const Real span = distance*(hi.Y-lo.Y);
	const Real grassSpan = m_grassZoom.advance(span,m_grassTime);
#if defined(ZH_RENDERER_SDL_GPU)
	if (interactive) {
		m_sceneGrass.span=span;
		m_sceneGrass.grassSpan=grassSpan;
		gatherCover(camera);
	}
#endif
	using GrassDetail::DenseLevel;
	const auto budget = TheGlobalData->m_grassQuality == GRASS_HIGH ? DenseLevel::High :
		TheGlobalData->m_grassQuality == GRASS_LOW ? DenseLevel::Low : DenseLevel::Medium;
	// Instanced roots fade individually as their target counts change.
	// Expanded meshes use the blended span for the draw counts as well.
	DenseLevel lod(grassSpan, budget);
	if (interactive) lod.blades = DenseLevel(span,budget).blades;
	if (withProps) {
		const Real detail = 1.f-GrassDetail::fade((span-150.f)/280.f);
		drawChunks(camera, world, focus, PROPS, deadline, lod, detail);
	}
	if (blades && m_bladeAtlas && m_tufts) {
		if (lod.blades > 0) drawChunks(camera, world, focus, DETAIL_GRASS, deadline, lod);
		if (lod.tufts() > 0) drawChunks(camera, world, focus, FIELD_GRASS, deadline, lod);
	}
#if defined(ZH_RENDERER_SDL_GPU)
	if (interactive && !drawInstances(camera, world, lod)) {
		// No native packet reached the visible scene. Rebuild the original
		// grass only, without submitting the ordinary scenery a second time.
		m_instanceFailed = true;
		m_instanced = false;
		for (Slot &slot : m_slots) slot.key=-1;
		lod=DenseLevel(grassSpan, budget);
		blades=useGrass && !grassChunks().blades.empty();
		for (Slot &slot : m_bladeSlots) releaseSlot(slot);
		for (Slot &slot : m_fieldSlots) releaseSlot(slot);
		if (blades && m_bladeAtlas && m_tufts) {
			if (lod.blades > 0) drawChunks(camera, world, focus, DETAIL_GRASS, deadline, lod);
			if (lod.tufts() > 0) drawChunks(camera, world, focus, FIELD_GRASS, deadline, lod);
		}
	}
#endif
}

#if defined(ZH_RENDERER_SDL_GPU)
void W3DGrassBuffer::gatherCover(CameraClass *camera)
{
	WorldHeightMap *map=m_terrain->getMap();
	const unsigned across=(m_width+COVER_CELLS-1)/COVER_CELLS;
	const Real side=COVER_CELLS*MAP_XY_FACTOR, half=side*.5f;
	const Real origin=half-m_border*MAP_XY_FACTOR;
	for (unsigned key=0; key<m_coverChunks.size(); ++key) {
		auto &chunk=m_coverChunks[key];
		if (chunk.roots.empty()) continue;
		// Use the full height range until a visible patch has been grounded.
		// Its measured heights stay valid until the lighting or terrain changes.
		// A tall birch or a leaning frond can still be visible after its root
		// leaves the screen. Keep the extra clearance local to that chunk.
		const Real extent=half+max(14.f,chunk.largest*veg::artwork::CrownRadius);
		auto culled = [&](Real low,Real high) {
			low-=max(9.f,chunk.largest);
			high+=max(19.f,chunk.largest*veg::artwork::CrownHeight);
			return camera->Cull_Box(AABoxClass(
				Vector3(origin+(key%across)*side,origin+(key/across)*side,(low+high)*.5f),
				Vector3(extent,extent,(high-low)*.5f)));
		};
		if (chunk.dirty) {
			if (culled(m_terrain->getMinHeight(),m_terrain->getMaxHeight())) continue;
			chunk.visible.clear();
			chunk.bounds={};
			for (auto plant : chunk.roots) {
				const Int cell=Int(plant.tip);
				if (!m_openGround[cell]) continue;
				const Vector3 normal=cellNormal(map,cell%m_width,cell/m_width,NORMAL_TO_UP);
				auto &p=plant.root;
				const auto model=veg::artwork::coverModel(plant.shape());
				const bool frosted=veg::planting::frost(m_biome,model,snowy(p.x,p.y),m_cells[cell*CELL_BYTES+BYTE_LIGHT]);
				plant.base=plantColour(lightOn(normal,1.f),frosted);
				plant.flags|=unsigned(swayType(p.x,p.y,m_swayDirX,m_swayDirY,GUST_WAVE))<<25;
				p.z=m_terrain->getDrawnHeight(p.x,p.y)-.18f;
				chunk.visible.push_back(plant);
				chunk.bounds.include(p.z,p.z);
			}
			chunk.revision=++m_coverRevision;
			chunk.dirty=false;
		}
		if (!chunk.visible.empty() && !culled(chunk.bounds.low,chunk.bounds.high))
			m_sceneGrass.batches.push_back({chunk.visible.data(),NATIVE_SLOTS+FIELD_SLOTS+key,
				unsigned(chunk.visible.size()),chunk.revision});
	}
}

// Draw the same triangles and diagonals as the ground. Only a change to the
// visible page set or the terrain itself rebuilds this mesh. Fading a track
// changes the sparse texture alone.
void W3DGrassBuffer::gatherMarks(CameraClass *camera)
{
	const auto &surface = m_field->surface;
	m_visiblePages.clear();
	auto gather = [&](int index) {
		const float x = surface.world(index%surface.width*veg::Surface::Cells)+veg::Surface::Size*.5f;
		const float y = surface.world(index/surface.width*veg::Surface::Cells)+veg::Surface::Size*.5f;
		// Heights range from 0..255 times MAP_HEIGHT_SCALE, even across cliffs.
		const AABoxClass box(Vector3(x,y,128*MAP_HEIGHT_SCALE),Vector3(21,21,129*MAP_HEIGHT_SCALE));
		if (!camera->Cull_Box(box)) m_visiblePages.push_back(index);
	};
	for (const auto &tile : surface.ash) gather(tile.index);
	for (const auto &page : surface.pages)
		if (page.index>=0 && !(surface.directory[page.index]>>16)) gather(page.index);
	if (m_marksTerrain == m_contentVersion && m_lastPages == m_visiblePages) return;
	m_marksTerrain = m_contentVersion;
	m_lastPages.swap(m_visiblePages);
	m_marks.vertices.clear();
	m_marks.indices.clear();
	++m_marks.revision;
	for (const int page : m_lastPages) {
		const int x0 = page%surface.width*veg::Surface::Cells, y0 = page/surface.width*veg::Surface::Cells;
		const int w = min(veg::Surface::Cells, m_width-1-x0), h = min(veg::Surface::Cells, m_height-1-y0);
		const unsigned base = (unsigned)m_marks.vertices.size();
		const int pitch = 2*w+1;
		for (int y=0; y<=2*h; ++y) for (int x=0; x<=2*w; ++x) {
			const float wx = surface.world(x0)+x*(MAP_XY_FACTOR*.5f);
			const float wy = surface.world(y0)+y*(MAP_XY_FACTOR*.5f);
			const float z = m_terrain->drawnHalfZ(2*x0+x,2*y0+y)+.055f;
			const bool submerged=surface.wet((y0+y/2)*m_width+x0+x/2);
			m_marks.vertices.push_back({{wx,wy,z},submerged ? -1.f : snowy(wx,wy) ? 1.f : 0.f});
		}
		for (int y=0; y<2*h; ++y) for (int x=0; x<2*w; ++x) {
			const int tl = y*pitch+x;
			unsigned short quad[6];
			TerrainSubdivide::quad(quad,tl,tl+1,tl+1+pitch,tl+pitch,m_terrain->drawnFlip(x0+x/2,y0+y/2));
			for (unsigned short offset : quad) m_marks.indices.push_back(base+offset);
		}
	}
}

void W3DGrassBuffer::queueGrass(Slot &slot, unsigned id, unsigned wanted)
{
	// A rebuilt patch can lose roots immediately to a building or road.
	if (slot.fade.count()>slot.plants.size())
		slot.fade.advance(unsigned(slot.plants.size()), GrassDetail::FADE_MS);
	slot.fade.advance(wanted,m_grassZoom.elapsed);
	if (!slot.fade.count()) return;
	slot.lastUsed=m_drawFrame;
	m_sceneGrass.batches.push_back({slot.plants.data(),id,slot.fade.count(),slot.revision,&slot.fade});
}

bool W3DGrassBuffer::drawInstances(CameraClass *camera, const Matrix3D &world, const GrassDetail::DenseLevel &lod)
{
	// When an entire layer switches off, finish fading its last visible
	// patches without baking new ones or retaining a stale building mask.
	auto finishLayer = [&](Slot *slots, unsigned count, unsigned base) {
		for (unsigned i=0; i<count; ++i) {
			Slot &slot=slots[i];
			if (slot.lastUsed==m_drawFrame-1 && slot.key>=0 && !slot.footprintChanged && slot.fade.count())
				queueGrass(slot,base+i,0);
		}
	};
	if (lod.blades==0.f) finishLayer(m_bladeSlots.data(),unsigned(m_bladeSlots.size()),0);
	if (lod.tufts()==0.f) finishLayer(m_fieldSlots,FIELD_SLOTS,NATIVE_SLOTS);
	m_field->finish();
	gatherMarks(camera);
	auto &scene = m_sceneGrass;
	scene.surface = &m_field->surface;
	scene.tick = m_field->tick;
	memset(scene.zones,0,sizeof(scene.zones));
	unsigned index=0;
	for (const auto &zone : m_field->radiationZones) {
		if (!zone.active || scene.tick>=zone.expires) continue;
		auto &scar=scene.zones[index++];
		scar[0]=zone.center.x+m_border*MAP_XY_FACTOR;
		scar[1]=zone.center.y+m_border*MAP_XY_FACTOR;
		scar[2]=1.f/zone.radius;
		scar[3]=(scene.tick-zone.born)/LOGICFRAMES_PER_GAME_SECOND_REAL;
	}
	scene.tracks = m_field->tracks;
	scene.scorches = m_field->scorches;
	scene.blasts = m_field->blasts;
	scene.toppled = m_field->toppled;
	scene.singed = m_field->singed;
	scene.structures = (unsigned)m_footprints.size();
	scene.marks = &m_marks;
	scene.slots = NATIVE_SLOTS+FIELD_SLOTS+unsigned(m_coverChunks.size());
	scene.tufts = m_tufts ? m_tufts->Peek_D3D_Base_Texture() : nullptr;
	scene.bladeAtlas = m_bladeAtlas ? m_bladeAtlas->Peek_D3D_Base_Texture() : nullptr;
	scene.fog = nullptr;
	if (W3DShroud *shroud = m_terrain->getShroud()) {
		if (TextureClass *texture = shroud->getShroudTexture()) {
			scene.fog = texture->Peek_D3D_Base_Texture();
			if (!scene.fog || !shroud->getTextureWidth() || !shroud->getTextureHeight()) return false;
			scene.shroud[0] = -shroud->getDrawOriginX()+shroud->getCellWidth();
			scene.shroud[1] = -shroud->getDrawOriginY()+shroud->getCellHeight();
			scene.shroud[2] = 1.f/(shroud->getCellWidth()*shroud->getTextureWidth());
			scene.shroud[3] = 1.f/(shroud->getCellHeight()*shroud->getTextureHeight());
		}
	}

	DX8Wrapper::Set_Transform(D3DTS_WORLD, world);
	DX8Wrapper::Apply_Render_State_Changes();
	D3DXMATRIX mat, view, projection, model;
	DX8Wrapper::_Get_DX8_Transform(D3DTS_WORLD, *(Matrix4x4*)&model);
	DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, *(Matrix4x4*)&view);
	DX8Wrapper::_Get_DX8_Transform(D3DTS_PROJECTION, *(Matrix4x4*)&projection);
	D3DXMatrixMultiply(&mat,&view,&projection);
	D3DXMatrixMultiply(&mat,&model,&mat);
	D3DXMatrixTranspose(&mat,&mat);
	memcpy(scene.clip,&mat,sizeof(scene.clip));
	const BreezeInfo &info = m_breezeForDraw;
	scene.breeze[0]=m_swayDirX;
	scene.breeze[1]=m_swayDirY;
	scene.breeze[2]=m_phase;
	scene.breeze[3]=info.m_intensity;
	scene.storm=m_stormForDraw;
	for (int k=0; k<SWAY_TYPES; ++k) {
		const float bend = WWMath::Clamp(info.m_lean+SWAY_GAIN*info.m_intensity*
			WWMath::Sin(m_phase-2.f*PI*k/SWAY_TYPES),-SWAY_MAX,SWAY_MAX);
		const float s = WWMath::Sin(bend);
		scene.wind[k+1][0] = m_swayDirX*s;
		scene.wind[k+1][1] = m_swayDirY*s;
		scene.wind[k+1][2] = WWMath::Cos(bend)-1.f;
		scene.wind[k+1][3] = s;
	}
	// Use the same live table as lightOn(), including the map's fill lights.
	static_assert(veg::SceneGrass::LightCount == MAX_GLOBAL_LIGHTS);
	const auto &lights = TheGlobalData->m_terrainLighting[TheGlobalData->m_timeOfDay];
	const auto &ambient = lights[0].ambient;
	scene.ambient = {ambient.red,ambient.green,ambient.blue};
	for (int k=0; k<MAX_GLOBAL_LIGHTS; ++k) {
		const auto &ray = lights[k].lightPos;
		const auto &rgb = lights[k].diffuse;
		scene.lightDir[k] = GrassArt::normalized({-ray.x,-ray.y,-ray.z});
		scene.diffuse[k] = {rgb.red,rgb.green,rgb.blue};
	}
	const auto &sun = lights[0].diffuse;
	scene.sunlight = WWMath::Clamp((sun.red+sun.green+sun.blue)*.66f,0.f,1.f);
	scene.spread = m_fieldSpread.advance(lod.spread(),m_grassTime);
	scene.farField = lod.farField;
	scene.cutoff = 1.f-m_fieldCoverage.advance(lod.tufts(),m_grassTime)*(144.f+36.f*scene.spread)/255.f;
	scene.lean = .42f+1.04f*GrassDetail::fade((fabsf(view._33)-.6f)*2.5f)+.55f*scene.spread;
	return veg::drawGrass(DX8Wrapper::_Get_D3D_Device(),scene);
}
#endif

void W3DGrassBuffer::drawChunks(CameraClass *camera, const Matrix3D &world, const Coord3D &focus,
	Layer layer, long long deadline, GrassDetail::DenseLevel &lod, Real leafDetail)
{
	const Bool field = layer == FIELD_GRASS;
	const Bool blades = layer != PROPS;
	const Int cells = field ? GrassDetail::PATCH_CELLS : blades ? BLADE_CELLS : CHUNK_CELLS;
	const Int across = (m_width + cells - 1) / cells, down = (m_height + cells - 1) / cells;
	auto bake = [&](Slot &slot, Int key) {
		slot.footprintChanged = FALSE;
		if (blades) buildBlades(slot, key, field);
		else buildChunk(slot, key);
	};

	// Visit the camera frustum. Distance only prioritises pending work. A
	// fixed radius or a nearest-N cap would outline the camera on the ground.
	m_visible.clear();
	const Real chunkWorld = cells * MAP_XY_FACTOR;
	const Real origin = -m_border * MAP_XY_FACTOR;
	const auto &patches = field ? grassChunks().field : grassChunks().blades;
	Int eligible = 0;
	for (Int cy = 0; cy < down; cy++) {
		for (Int cx = 0; cx < across; cx++) {
			const Real x0 = origin + cx * chunkWorld, y0 = origin + cy * chunkWorld;
			const Int key = cy * across + cx;
			if (blades) {
				const GrassPatch &patch = patches[key];
				if (!patch.cells) continue;
				// Include leaning tips, terrain subdivision and the blade height.
				const Real half = chunkWorld*.5f;
				const AABoxClass box(Vector3(x0+half, y0+half, (patch.low+patch.high)*.5f+5.f),
					Vector3(half+9.f, half+9.f, (patch.high-patch.low)*.5f+10.f));
				if (camera->Cull_Box(box)) continue;
				eligible += patch.cells;
			} else if ((m_replacedTufts && !m_propChunks[key]) || camera->Cull_Box(chunkBox(key))) continue;
			const Real dx = max(0.0f, max(x0 - focus.x, focus.x - (x0 + chunkWorld)));
			const Real dy = max(0.0f, max(y0 - focus.y, focus.y - (y0 + chunkWorld)));
			m_visible.push_back({key,dx*dx+dy*dy});
		}
	}
	if (field) {
		lod.limitField(eligible);
	} else if (blades) {
#if defined(ZH_RENDERER_SDL_GPU)
		// The old 80-mesh limit could eliminate every curved blade even
		// when only a small corner of each visible patch was planted.
		if (m_instanced)
			lod.limitDensity(eligible);
		else
#endif
			lod.limitDetail(eligible,Int(m_visible.size()));
		if (lod.blades <= 0.f) return;
	} else if (m_slots.size() < m_visible.size()) {
		m_slots.resize(m_visible.size());
	}
	std::sort(m_visible.begin(), m_visible.end(), [](const VisibleChunk &a, const VisibleChunk &b) {
		return a.dist != b.dist ? a.dist < b.dist : a.key < b.key;
	});
	Slot *slots = field ? m_fieldSlots : blades ? m_bladeSlots.data() : m_slots.data();
	Int capacity = field ? FIELD_SLOTS : blades ? BLADE_SLOTS : Int(m_slots.size());
#if defined(ZH_RENDERER_SDL_GPU)
	if (m_instanced && blades && !field) capacity=NATIVE_SLOTS;
#endif
	const Int numNear = min(Int(m_visible.size()),capacity);

	// Claim every resident, visible chunk before recycling any slot. A new
	// chunk at the leading edge of a pan must not evict one still on screen.
	m_visibleIndex.assign((size_t)across * down, -1);
	m_drawSlots.assign(numNear, nullptr);
	for (Int n = 0; n < numNear; ++n) m_visibleIndex[m_visible[n].key] = n;
	for (Int i = 0; i < capacity; ++i) {
		Slot &slot = slots[i];
		if (slot.key < 0) continue;
		const Int n = m_visibleIndex[slot.key];
		if (n < 0) continue;
		slot.lastUsed = m_drawFrame;
		m_drawSlots[n] = &slot;
	}

	// a slot each, nearest first.  A dirty one rebakes BUILDS_PER_FRAME a frame and draws its old pieces
	// meanwhile (a light or height change dirties every slot, and that stays two a frame).  A missing
	// one, which draws nothing, bakes past that while BUILD_BUDGET_MS lasts: two a frame alone took a
	// minimap jump's far props 1 to 2 s to fill in.  The clock only paces the bake; nothing reaches logic.
	Int drawn = 0;
	Int builds = 0;
	Int wantedThin = 0;
	const Int guaranteed = blades ? 1 : BUILDS_PER_FRAME;
	auto mayBuild = [&]() {
		return builds < guaranteed || Clock_Ticks() < deadline;
	};
	for (Int n = 0; n < numNear; n++) {
		const Int key = m_visible[n].key;
		Slot *slot = m_drawSlots[n];
		// A newly hidden building must regain its cover in this picture.
		if (slot && (slot->footprintChanged || (slot->dirty && builds < guaranteed))) {
			bake(*slot, key);
			builds++;
			if (slot->key != key) {
				continue;	// the upload failed
			}
		}
		if (slot == NULL && mayBuild()) {
			// a free slot, or the one drawn longest ago that this frame has not claimed
			for (Int i = 0; i < capacity; i++) {
				if (slots[i].key < 0) {
					slot = &slots[i];
					break;
				}
				if (slots[i].lastUsed != m_drawFrame && (slot == NULL || slots[i].lastUsed < slot->lastUsed)) {
					slot = &slots[i];
				}
			}
			if (slot) {
				bake(*slot, key);
				builds++;
				if (slot->key != key) {
					continue;
				}
			}
		}
		if (slot == NULL) {
			continue;
		}
		slot->lastUsed = m_drawFrame;
		slot->drawnThin = 0;
		slot->drawnLeaves = 0;
#if defined(ZH_RENDERER_SDL_GPU)
		if (blades && m_instanced) {
			const float fraction = field ? lod.rounds / GrassDetail::ROUNDS : lod.blades;
			const auto count = unsigned(fraction*slot->plants.size()+.5f);
			const auto id = unsigned(slot-slots) + (field ? NATIVE_SLOTS : 0);
			queueGrass(*slot,id,count);
			continue;
		}
#endif
		if (slot->ends.empty()) continue;
		if (!blades) {
			wantedThin += slot->groups[GROUP_THIN] + slot->groups[GROUP_THIN_FLAT];
			slot->drawnLeaves = Int(slot->leafCount * leafDetail);
		}
		m_drawSlots[drawn++] = slot;
	}
	m_drawSlots.resize(drawn);
	if (m_drawSlots.empty()) return;
	// Apply one density across the view. The same ranked subset of each
	// chunk is retained, including at the old 480-unit draw limit.
	const Real budget = wantedThin > MAX_DRAWN_THIN ? (Real)MAX_DRAWN_THIN / wantedThin : 1.0f;

	const Real fraction = field ? lod.rounds / GrassDetail::ROUNDS : lod.blades;
	beginDraw(world, FALSE, layer, lod.tufts(), lod.spread(), lod.farField);
	for (Slot *entry : m_drawSlots) {
		Slot &slot = *entry;
		if (blades) {
			// Every prefix spans the patch. A zoom changes just the draw count.
			drawPieces(slot, 0, (Int)(fraction * slot.ends.size() + .5f));
			continue;
		}
		slot.drawnThin = Int(slot.groups[GROUP_THIN] * budget + .5f);
		const Int flat = Int(slot.groups[GROUP_THIN_FLAT] * budget + .5f);
		PieceRange ranges[2];
		screenRanges(slot.groups, slot.drawnThin, flat, ranges);
		drawPieces(slot, ranges[0].first, ranges[0].count);
		drawPieces(slot, ranges[1].first, ranges[1].count);
	}
	if (!blades) drawShrubLeaves(m_drawSlots);
	if (layer == DETAIL_GRASS && lod.blades > .2f) {
		// Fade contact shading with density across the whole view.
		DX8Wrapper::Set_Shader(contactShader);
		DX8Wrapper::Apply_Render_State_Changes();
		W3DShaderManager::setShroudTex(1);
		const Vector4 contact(0, -1, GrassDetail::fade((lod.blades-.2f)/.8f), -1);
		DX8Wrapper::Set_Vertex_Shader_Constant(20, &contact, 1);
		for (const Slot *entry : m_drawSlots) {
			const Slot &slot = *entry;
			if (!slot.contactCells || fraction*slot.ends.size() < .5f) continue;
			const UnsignedInt end = slot.ends.back();
			DX8Wrapper::Set_Texture(0, slot.contact);
			drawRange(slot, end & 0xffff, slot.contactCells*24, end >> 16, slot.contactCells*9);
		}
	}
	endDraw();
}

//-------------------------------------------------------------------------------------------------
/** The sun's map.  The chunks the screen drew last are the ones round the view, which is what the
	sun's box covers; each casts what the screen showed of it, the flat cards left out, through the
	same program, sway and leaf detail. The pixel side is the screen's: the
	atlas's alpha tested at GRASS_ALPHAREF, so a tuft casts its blades and not its card. */
//-------------------------------------------------------------------------------------------------
Int W3DGrassBuffer::drawGrassCasters(CameraClass *sunCamera, const Matrix3D &world)
{
	if (!drawable() || !TheGlobalData->m_groundFoliage || !m_anyFoliage || sunCamera == NULL || m_vertexShader == NULL || m_texture == NULL
		|| m_terrain == NULL || m_terrain->getMap() == NULL) {
		return 0;
	}
	m_drawSlots.clear();
	for (Slot &slot : m_slots) {
		if (slot.key < 0 || slot.footprintChanged || slot.lastUsed != m_drawFrame || slot.ends.empty()) continue;
		if (!sunCamera->Cull_Box(chunkBox(slot.key))) m_drawSlots.push_back(&slot);
	}
	if (m_drawSlots.empty()) return 0;
	Int pieces = 0;
	beginDraw(world, TRUE);
	for (const Slot *slot : m_drawSlots) {
		PieceRange ranges[2];
		casterRanges(slot->groups, slot->drawnThin, ranges);
		drawPieces(*slot, ranges[0].first, ranges[0].count);
		drawPieces(*slot, ranges[1].first, ranges[1].count);
		pieces += ranges[0].count + ranges[1].count;
	}
	drawShrubLeaves(m_drawSlots);
	endDraw();
	return pieces;
}

//-------------------------------------------------------------------------------------------------
/** Ground target for projected size and chunk build order. */
//-------------------------------------------------------------------------------------------------
Coord3D W3DGrassBuffer::drawFocus(CameraClass *camera) const
{
	Coord3D focus;
	focus.set(0.0f, 0.0f, 0.0f);
	if (TheTacticalView) {
		TheTacticalView->getPosition(&focus);
	} else if (camera) {
		const Vector3 eye = camera->Get_Position();
		focus.set(eye.X, eye.Y, 0.0f);
	}
	return focus;
}

//-------------------------------------------------------------------------------------------------
/** Keep prop culling independent of which species were generated in the chunk. */
//-------------------------------------------------------------------------------------------------
AABoxClass W3DGrassBuffer::chunkBox(Int key) const
{
	const Real chunkWorld = CHUNK_CELLS * MAP_XY_FACTOR;
	const Real origin = -m_border * MAP_XY_FACTOR;
	const Real x0 = origin + (key % m_chunksX) * chunkWorld, y0 = origin + (key / m_chunksX) * chunkWorld;
	const Real reach = BIG_MESH_REACH;
	const Real minZ = m_terrain->getMinHeight(), maxZ = m_terrain->getMaxHeight() + PROP_CHUNK_HEADROOM;
	return AABoxClass(Vector3(x0 + chunkWorld * 0.5f, y0 + chunkWorld * 0.5f, (minZ + maxZ) * 0.5f),
		Vector3(chunkWorld * 0.5f + reach, chunkWorld * 0.5f + reach, (maxZ - minZ) * 0.5f + 1.0f));
}

void W3DGrassBuffer::drawShrubLeaves(const std::vector<Slot *> &slots)
{
	if (!m_shrubLeaf) return;
	bool bound = false;
	for (const Slot *slot : slots) {
		if (!slot->drawnLeaves) continue;
		if (!bound) {
			DX8Wrapper::Set_Texture(0,m_shrubLeaf);
			bound = true;
		}
		const UnsignedInt end = slot->ends.back();
		drawRange(*slot,end & 0xffff,slot->drawnLeaves*ShrubArt::leafIndices,
			end >> 16,slot->drawnLeaves*ShrubArt::leafVertices);
	}
}

void W3DGrassBuffer::drawPieces(const Slot &slot, Int first, Int count)
{
	if (count <= 0 || first < 0 || first + count > (Int)slot.ends.size()) {
		return;
	}
	const Int startIndex = first == 0 ? 0 : (Int)(slot.ends[first - 1] & 0xFFFF);
	const UnsignedInt end = slot.ends[first + count - 1];
	const Int indices = (Int)(end & 0xFFFF) - startIndex, vertices = (Int)(end >> 16);
	drawRange(slot, startIndex, indices, 0, vertices);
}

void W3DGrassBuffer::drawRange(const Slot &slot, Int startIndex, Int indices, Int firstVertex, Int vertices)
{
	if (indices <= 0) {
		return;
	}
	DX8Wrapper::Set_Index_Buffer(slot.ib, 0);
	DX8Wrapper::Set_Vertex_Buffer(slot.vb);
	DX8Wrapper::Apply_Render_State_Changes();
	// the declaration beside the shader, every draw: the FVF the buffer set has no slot the sway
	// rides in (the w3d-renderer rule's black-trees trap)
	LPDIRECT3DDEVICE9 dev = DX8Wrapper::_Get_D3D_Device();
	if (dev) {
		dev->SetVertexDeclaration(m_vertexDeclaration);
	}
	DX8Wrapper::Set_Vertex_Shader(m_vertexShader);
	DX8Wrapper::Draw_Triangles(startIndex, indices / 3, firstVertex, vertices);
}

void W3DGrassBuffer::endDraw(void)
{
	DX8Wrapper::Set_Vertex_Format(DX8_FVF_XYZNDUV1);
	DX8Wrapper::Set_Pixel_Shader(NULL);
	DX8Wrapper::Invalidate_Cached_Render_States();	// the alpha reference and the stages went in behind the wrapper
}

//-------------------------------------------------------------------------------------------------
/** The tree pass's states, constants and shroud (W3DTreeBuffer::drawTrees), the screen's and the
	sun's map's alike but for the shroud, which a shadow's shape never takes.  The world matrix is the
	terrain's, set only here, past every way out, so a frame without grass sets nothing: apply before
	reading the transforms back, or the device hands over whatever was drawn last. */
//-------------------------------------------------------------------------------------------------
void W3DGrassBuffer::beginDraw(const Matrix3D &world, Bool sunPass, Layer layer,
	Real coverage, Real spread, Real farField)
{
	const Bool blades = layer == DETAIL_GRASS;
	const Bool field = layer == FIELD_GRASS;
	const BreezeInfo &info = m_breezeForDraw;
	DX8Wrapper::Set_Transform(D3DTS_WORLD, world);
	DX8Wrapper::Apply_Render_State_Changes();
	D3DXMATRIX mat, matProj, matView, matWorld;
	DX8Wrapper::_Get_DX8_Transform(D3DTS_WORLD, *(Matrix4x4*)&matWorld);
	DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, *(Matrix4x4*)&matView);
	DX8Wrapper::_Get_DX8_Transform(D3DTS_PROJECTION, *(Matrix4x4*)&matProj);
	D3DXMatrixMultiply(&mat, &matView, &matProj);
	D3DXMatrixMultiply(&mat, &matWorld, &mat);
	D3DXMatrixTranspose(&mat, &mat);

	DX8Wrapper::Set_Shader(grassShader);
	DX8Wrapper::Set_Texture(0, blades ? m_bladeAtlas : field ? m_tufts : m_texture);
	DX8Wrapper::Set_Texture(1, NULL);
#if defined(ZH_RENDERER_SDL_GPU) && ZH_VULKAN_WATER
	const float dry[2][4] = {};
	DX8Wrapper::Set_Texture(2, m_sceneGrass.flood ? m_flood : nullptr);
	DX8Wrapper::Set_Vertex_Shader_Constant(24, m_sceneGrass.flood ? m_sceneGrass.floodRows : dry, 2);
#endif
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_TEXCOORDINDEX, 0);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_TEXCOORDINDEX, 1);
	DX8Wrapper::Apply_Render_State_Changes();
	if (!sunPass) {
		W3DShaderManager::setShroudTex(1);
		DX8Wrapper::Apply_Render_State_Changes();
	}
	// the sun's map is coarser than the screen, so a tuft there reads a smaller mip whose averaged
	// alpha falls under the screen's cut: cut lower, or the shadow comes out thin and blotchy
	// Reveal the densest parts of the tufts first as the real blades recede.
	const Int alpha = field ? Int(255.f - coverage*(144.f + 36.f*spread)) : sunPass ? GRASS_SUN_ALPHAREF : GRASS_ALPHAREF;
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAREF, alpha);

	// c4 world-view-projection, c8 still, c9..c18 sway, c19/c20 field projection and lighting
	// (the native/DX11 grass program), c32/c33 the shroud
	DX8Wrapper::Set_Vertex_Shader_Constant(4, &mat, 4);
	const bool leaves = m_leafLighting && layer == PROPS && !sunPass;
	Vector4 still(0, 0, 0, blades ? 0.f : field ? 1.f : leaves ? 2.f : -1.f);
	DX8Wrapper::Set_Vertex_Shader_Constant(8, &still, 1);
	if (leaves) {
		const Coord3D &ray = TheGlobalData->m_terrainLightPos[0];
		const RGBColor &sun = TheGlobalData->m_terrainDiffuse[0];
		const float light = Leaves::sunlight(matView._13,matView._23,ray.x,ray.y,(sun.red+sun.green+sun.blue)*.66f);
		Vector4 leaf(weatherLeafSeconds(),light,TheGlobalData->m_useTreeSway ? 1.f : 0.f,0);
		DX8Wrapper::Set_Vertex_Shader_Constant(21,&leaf,1);
	}
	for (Int k = 0; k < SWAY_TYPES; k++) {
		Real bend = info.m_lean + SWAY_GAIN * info.m_intensity * WWMath::Sin(m_phase - 2.0f * PI * k / SWAY_TYPES);
		bend = WWMath::Clamp(bend, -SWAY_MAX, SWAY_MAX);
		const Real s = WWMath::Sin(bend);
		Vector4 sway(m_swayDirX * s, m_swayDirY * s, WWMath::Cos(bend) - 1.0f, blades ? s : 0);
		DX8Wrapper::Set_Vertex_Shader_Constant(9 + k, &sway, 1);
	}
	Vector4 projection(0,0,0,0);
	if (field) {
		// Give the tips depth as the view steepens. Keep the roots planted.
		// The clip W row points into the scene regardless of view handedness.
		const float length = sqrtf(mat._41*mat._41 + mat._42*mat._42);
		const float lean = .42f + 1.04f*GrassDetail::fade((fabsf(matView._33)-.6f)*2.5f) + .55f*spread;
		const float scale = lean / max(length, .01f);
		projection.Set(mat._41*scale, mat._42*scale, 0, 0);
		const auto &sun = TheGlobalData->m_terrainLighting[TheGlobalData->m_timeOfDay][0];
		const auto &ray = sun.lightPos;
		const auto dir = GrassArt::normalized({-ray.x,-ray.y,-ray.z});
		const auto &rgb = sun.diffuse;
		const Vector4 breeze(m_swayDirX,m_swayDirY,m_phase,info.m_intensity);
		const Vector4 light(dir.x,dir.y,WWMath::Clamp((rgb.red+rgb.green+rgb.blue)*.66f,0.f,1.f),farField);
		DX8Wrapper::Set_Vertex_Shader_Constant(22, &breeze, 1);
		DX8Wrapper::Set_Vertex_Shader_Constant(23, &light, 1);
	}
	DX8Wrapper::Set_Vertex_Shader_Constant(19, &projection, 1);
	// c20.y selects regular foliage (zero), sunlit blades (positive) or contacts
	// (negative). A dim sun also reduces the glint during the day/night cycle.
	const RGBColor &sun = TheGlobalData->m_terrainDiffuse[0];
	const Real sunlight = blades ? WWMath::Clamp((sun.red + sun.green + sun.blue)*.66f, 0.f, 1.f) : 0.f;
	Vector4 lighting(field ? spread : 0.f, sunlight, 1.f, field ? 1.f : blades ? -1.f : 0.f);
	DX8Wrapper::Set_Vertex_Shader_Constant(20, &lighting, 1);
	W3DShroud *shroud = m_terrain->getShroud();
	if (shroud) {
		Real width = shroud->getCellWidth();
		Real height = shroud->getCellHeight();
		Vector4 offset(-(float)shroud->getDrawOriginX() + width, -(float)shroud->getDrawOriginY() + height, 0, 0);
		DX8Wrapper::Set_Vertex_Shader_Constant(32, &offset, 1);
		offset.Set(1.0f / (width * shroud->getTextureWidth()), 1.0f / (height * shroud->getTextureHeight()), 1, 1);
		DX8Wrapper::Set_Vertex_Shader_Constant(33, &offset, 1);
	} else {
		Vector4 offset(0, 0, 0, 0);
		DX8Wrapper::Set_Vertex_Shader_Constant(32, &offset, 1);
		DX8Wrapper::Set_Vertex_Shader_Constant(33, &offset, 1);
	}
}
