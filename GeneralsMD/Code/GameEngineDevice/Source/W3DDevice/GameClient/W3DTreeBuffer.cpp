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
// Modified 2025-2026 by Olcay Seygan for Zero Hour Reforged; see the git history.
// Modified 2026 by İlyas Akın for the macOS/Linux port; see NOTICE.md and the git history.

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: W3DTreeBuffer.cpp ////////////////////////////////////////////////
//-----------------------------------------------------------------------------
//                                                                          
//                       Westwood Studios Pacific.                          
//                                                                          
//                       Confidential Information                           
//                Copyright (C) 2001 - All Rights Reserved                  
//                                                                          
//-----------------------------------------------------------------------------
//
// Project:   RTS3
//
// File name: W3DTreeBuffer.cpp
//
// Created:   John Ahlquist, May 2001
//
// Desc:      Draw buffer to handle all the trees in a scene.
//
//-----------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
/** Topple options */
// ------------------------------------------------------------------------------------------------
enum
{
	W3D_TOPPLE_OPTIONS_NONE			 = 0x00000000,
	W3D_TOPPLE_OPTIONS_NO_BOUNCE = 0x00000001,  ///< do not bounce when hit the ground
	W3D_TOPPLE_OPTIONS_NO_FX		 = 0x00000002	///< do not play any FX when hit the ground
};
//-----------------------------------------------------------------------------
//         Includes                                                      
//-----------------------------------------------------------------------------
#include "Platform/SunShadow.h"
#include "W3DDevice/GameClient/SunShadowCasterCull.h"
#include "W3DDevice/GameClient/W3DTreeBuffer.h"
#include "W3DDevice/GameClient/W3DGrassBuffer.h"
#include "W3DDevice/GameClient/FoliagePlacement.h"
#include "W3DDevice/GameClient/W3DWater.h"

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <climits>
#include <stdio.h>
#include <string.h>
#include <assetmgr.h>
#include <texture.h>
#include "Common/MapReaderWriterInfo.h"
#include "Common/TerrainTypes.h"
#include "Common/ThingFactory.h"
#include "Common/ThingTemplate.h"
#include "W3DDevice/GameClient/BaseHeightMap.h"
#include "Common/FileSystem.h" 
#include "Common/file.h"
#include "Common/PerfTimer.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameLogic/ScriptEngine.h"
#include "GameClient/Snow.h"
#include "GameClient/WeatherBreezeMath.h"
#include "GameClient/TreeWaterSway.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/TerrainLogic.h"
#include "Lib/Clock.h"
#include "GameLogic/Object.h"
#include "GameLogic/PartitionManager.h"
#include "GameClient/ClientRandomValue.h"
#include "GameClient/GameClient.h"		// logic-frame gate for the sway phase
#include "GameClient/FXList.h"
#include "GameClient/ObserverCamera.h"
#include "W3DDevice/GameClient/TerrainTex.h"
#include "W3DDevice/GameClient/HeightMap.h"
#include "W3DDevice/GameClient/W3DDynamicLight.h"
#include "W3DDevice/GameClient/Module/W3DTreeDraw.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/W3DShadow.h"
#include "W3DDevice/GameClient/W3DShroud.h"
#include "W3DDevice/GameClient/W3DProjectedShadow.h"
#include "WW3D2/camera.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/dx8renderer.h"
#include "WW3D2/hlod.h"
#include "WW3D2/matinfo.h"
#include "WW3D2/mesh.h"
#include "WW3D2/meshmdl.h"
#include "WW3D2/vertmaterial.h"
#include "d3dx9runtime.h"
#include "d3d8shadertranslate.h"
#include "Platform/RenderTypes.h"
#ifdef _WIN32
#include "WW3D2/dx11runtime.h"
#endif

#ifdef _INTERNAL
// for occasional debugging...
//#pragma optimize("", off)
//#pragma MESSAGE("************************************** WARNING, optimization disabled for debugging purposes")
#endif

// If TEST_AND_BLEND is defined, it will do an alpha test and blend.  Otherwise just alpha test. jba. [5/30/2003]
#define dontTEST_AND_BLEND 1

#define USE_STATIC 1

#define END_OF_PARTITION (-1)

#define DELETED_TREE_TYPE (-2)

/******************************************************************************
						W3DTreeTextureClass
******************************************************************************/
//-----------------------------------------------------------------------------
//         Public Functions                                                
//-----------------------------------------------------------------------------

//=============================================================================
// W3DTreeBuffer::W3DTreeTextureClass::W3DTreeTextureClass
//=============================================================================
/** Constructor. Calls parent constructor to create a 16 bit per pixel D3D 
texture of the desired height and mip level. */
//=============================================================================
W3DTreeBuffer::W3DTreeTextureClass::W3DTreeTextureClass(unsigned width, unsigned height) :
	TextureClass(width, height, 
		WW3D_FORMAT_A8R8G8B8, MIP_LEVELS_ALL )
{
}

// Classify each mesh once while the CPU still has the top mip of the atlas.
// Tree instances reuse the mask on refills, including live option changes.
static void markLeafCards(TTreeType &tree, MeshModelClass *model, std::vector<unsigned char> &mask,
	const D3DLOCKED_RECT &atlas, int width, int height)
{
	using namespace FoliagePlacement;
	mask.clear();
	if (!model || tree.m_tileWidth <= 0 || nameHas(tree.m_data->m_modelName.str(), "bush")) return;
	const int size = tree.m_tileWidth*TILE_PIXEL_EXTENT / (tree.m_halfTile ? 2 : 1);
	const int x = tree.m_textureOrigin.x, y = tree.m_textureOrigin.y + (tree.m_halfTile ? TILE_PIXEL_EXTENT/2 : 0);
	if (x < 0 || y < 0 || x+size > width || y+size > height) return;
	const Vector3 *vertices = model->Get_Vertex_Array();
	const Vector2 *uv = model->Get_UV_Array_By_Index(0);
	const TriIndex *tris = model->Get_Polygon_Array();
	if (!vertices || !uv || !tris) return;
	mask.resize(model->Get_Vertex_Count(),0);
	const auto corner = [&](unsigned i) -> Leaves::Corner {
		return {WWMath::Clamp(uv[i].U,0.f,1.f),WWMath::Clamp(uv[i].V,0.f,1.f),
			(vertices[i].Z-tree.m_minZ)*tree.m_invHeight};
	};
	const auto gap = [&](float u,float v) {
		if (!(u >= 0.f && u <= 1.f && v >= 0.f && v <= 1.f)) return false;
		const int px = x+(int)(.5f+u*(size-1)), py = y+(int)(.5f+v*(size-1));
		return ((const unsigned char*)atlas.pBits)[py*atlas.Pitch+px*4+3] < 112;
	};
	for (int i=0; i<model->Get_Polygon_Count(); ++i) {
		const unsigned a=tris[i].I, b=tris[i].J, c=tris[i].K;
		if (a>=mask.size() || b>=mask.size() || c>=mask.size()) continue;
		if (Leaves::cutout(corner(a),corner(b),corner(c),gap))
			mask[a]=mask[b]=mask[c]=1;
	}
}

//=============================================================================
// W3DTreeBuffer::W3DTreeTextureClass::update
//=============================================================================
/** Sets the tile bitmap data into the texture.  The tiles are placed with 4
	pixel borders around them, so that when the tiles are scaled and bilinearly
	interpolated, you don't get seams between the tiles.  */
//=============================================================================
int W3DTreeBuffer::W3DTreeTextureClass::update(W3DTreeBuffer *buffer)
{

	//Set to clamp.
	Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
	Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);

	IDirect3DSurface9 *surface_level;
	D3DSURFACE_DESC surface_desc;
	D3DLOCKED_RECT locked_rect;
	DX8_ErrorCode(Peek_D3D_Texture()->GetSurfaceLevel(0, &surface_level));
	DX8_ErrorCode(surface_level->GetDesc(&surface_desc));

	DX8_ErrorCode(surface_level->LockRect(&locked_rect, NULL, 0));

	Int tilePixelExtent = TILE_PIXEL_EXTENT;		 
//	Int numRows = surface_desc.Height/(tilePixelExtent+TILE_OFFSET);
#ifdef _DEBUG
	//DASSERT_MSG(tilesPerRow*numRows >= htMap->m_numBitmapTiles,Debug::Format ("Too many tiles.")); 
	//DEBUG_ASSERTCRASH((Int)surface_desc.Width >= tilePixelExtent*tilesPerRow, ("Bitmap too small."));
#endif
	if (surface_desc.Format == D3DFMT_A8R8G8B8) {
		Int tileNdx;
		Int pixelBytes = 4;
#if 0 // Fill unused texture for debug display.
		UnsignedInt cellX, cellY;
		for (cellX = 0; cellX < surface_desc.Width; cellX++) {
			for (cellY = 0; cellY < surface_desc.Height; cellY++) {
				UnsignedByte *pBGR = ((UnsignedByte *)locked_rect.pBits)+(cellY*surface_desc.Width+cellX)*pixelBytes;
				//*((Short*)pBGR) =  0x8000 + (((255-2*cellY)>>3)<<10) + ((4*cellX)>>4);
				*((Int*)pBGR) =  0xFF000000 | ( (((255-cellY))<<16) + ((cellX)) );
				
			}
		}
#endif
		for (tileNdx=0; tileNdx < buffer->getNumTiles(); tileNdx++) {
			TileData *pTile = buffer->getSourceTile(tileNdx);
			if (!pTile) continue;
			ICoord2D position = pTile->m_tileLocationInTexture;
			if (position.x<0) {
				continue;
			}
			Int i,j;
			for (j=0; j<tilePixelExtent; j++) {
				UnsignedByte *pBGR = pTile->getRGBDataForWidth(tilePixelExtent);
				pBGR += (tilePixelExtent-(1+j))*TILE_BYTES_PER_PIXEL*tilePixelExtent; // invert to match.
				Int row = position.y+j;
				UnsignedByte *pBGRA = ((UnsignedByte*)locked_rect.pBits) +
							row*locked_rect.Pitch;

				Int column = position.x;
				pBGRA += column*pixelBytes;
				for (i=0; i<tilePixelExtent; i++) {
					// 15 bit color *((Short*)pBGRA) = 0x8000 + ((pBGR[2]>>3)<<10) + ((pBGR[1]>>3)<<5) + (pBGR[0]>>3);
					*((Int *)pBGRA) = (pBGR[3]<<24) + (pBGR[2]<<16) + (pBGR[1]<<8) + (pBGR[0]); 
					pBGRA +=pixelBytes;
					pBGR +=TILE_BYTES_PER_PIXEL;
				}
			}
		}

		// The tile data goes away after upload. Inspect it once now so even a
		// mid-match toggle can reuse the mask without a GPU readback.
		for (int type=0; type<buffer->m_numTreeTypes; ++type) {
			auto &tree=buffer->m_treeTypes[type];
			if (!tree.m_mesh) continue;
			markLeafCards(tree,tree.m_mesh->Peek_Model(),tree.m_leafMask,locked_rect,surface_desc.Width,surface_desc.Height);
			if (!tree.m_canopy && !tree.m_leafMask.empty() && !buffer->m_alwaysVisible) {
				tree.m_canopy=tree.m_mesh->Build_Tree_Canopy(tree.m_data->m_modelName.str(),tree.m_leafMask.data());
				if (tree.m_canopy) {
					// Keep gameplay bounds unchanged. Only the view needs room for projecting branches.
					const auto *v=tree.m_canopy->Get_Vertex_Array();
					for (int i=0; i<tree.m_canopy->Get_Vertex_Count(); ++i) {
						const float extra=(v[i]+tree.m_offset-tree.m_bounds.Center).Length()-tree.m_bounds.Radius;
						tree.m_canopyExtraRadius=max(tree.m_canopyExtraRadius,extra);
					}
				}
			}
			if (tree.m_canopy)
				markLeafCards(tree,tree.m_canopy,tree.m_canopyLeafMask,locked_rect,surface_desc.Width,surface_desc.Height);
		}
	}
	DX8_ErrorCode(surface_level->UnlockRect());
	surface_level->Release();
	DX8_ErrorCode(D3DXFilterTexture(Peek_D3D_Texture(), NULL, (UINT)0, D3DX_FILTER_BOX));	
	if (TheWritableGlobalData->m_textureReductionFactor) {
		DX8_ErrorCode(Peek_D3D_Texture()->SetLOD((UnsignedInt)TheWritableGlobalData->m_textureReductionFactor));
	}
	return(surface_desc.Height);
}


//=============================================================================
// W3DTreeBuffer::W3DTreeTextureClass::setLOD
//=============================================================================
/** Sets the lod of the texture to be loaded into the video card.  */
//=============================================================================
void W3DTreeBuffer::W3DTreeTextureClass::setLOD(Int LOD) const
{
	if (Peek_D3D_Texture()) {
		DX8_ErrorCode(Peek_D3D_Texture()->SetLOD((UnsignedInt)LOD));
	}
}
//=============================================================================
// W3DTreeBuffer::W3DTreeTextureClass::Apply
//=============================================================================
/** Sets the texture as the current D3D texture, and does some custom setup
(standard D3D setup, but beyond the scope of W3D).  */
//=============================================================================
void W3DTreeBuffer::W3DTreeTextureClass::Apply(unsigned int stage)
{
	// Do the base apply.
	TextureClass::Apply(stage);
}
//-----------------------------------------------------------------------------
//         Private Data                                                     
//-----------------------------------------------------------------------------

#ifdef TEST_AND_BLEND
// A W3D shader that does alpha, texturing, tests zbuffer, doesn't update zbuffer.
#define SC_ALPHA_DETAIL ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE, ShaderClass::SRCBLEND_SRC_ALPHA, \
	ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, ShaderClass::TEXTURING_ENABLE, \
	ShaderClass::ALPHATEST_ENABLE, ShaderClass::CULL_MODE_ENABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

#define SC_ALPHA_DETAIL_2X ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE, ShaderClass::SRCBLEND_SRC_ALPHA, \
	ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE2X, ShaderClass::SECONDARY_GRADIENT_DISABLE, ShaderClass::TEXTURING_ENABLE, \
	ShaderClass::ALPHATEST_ENABLE, ShaderClass::CULL_MODE_ENABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

#else
#define SC_ALPHA_DETAIL ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE, ShaderClass::SRCBLEND_ONE, \
	ShaderClass::DSTBLEND_ZERO, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, ShaderClass::TEXTURING_ENABLE, \
	ShaderClass::ALPHATEST_ENABLE, ShaderClass::CULL_MODE_DISABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

#define SC_ALPHA_DETAIL_2X ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE, ShaderClass::SRCBLEND_ONE, \
	ShaderClass::DSTBLEND_ZERO, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE2X, ShaderClass::SECONDARY_GRADIENT_DISABLE, ShaderClass::TEXTURING_ENABLE, \
	ShaderClass::ALPHATEST_ENABLE, ShaderClass::CULL_MODE_ENABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )
#endif
static ShaderClass detailAlphaShader(SC_ALPHA_DETAIL);
static ShaderClass detailAlphaShader2X(SC_ALPHA_DETAIL_2X);

// The shadow pass draws the same triangles flattened onto the ground, so it must not write z (the
// tree standing on the shadow is drawn right after it) and must not cull: flattening a leaf card
// reverses the winding of whichever half of the crown faces away from the sun, and culling would
// drop it.
#define SC_TREE_SHADOW ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_DISABLE, ShaderClass::COLOR_WRITE_ENABLE, ShaderClass::SRCBLEND_SRC_ALPHA, \
	ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, ShaderClass::TEXTURING_ENABLE, \
	ShaderClass::ALPHATEST_ENABLE, ShaderClass::CULL_MODE_DISABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

static ShaderClass treeShadowShader(SC_TREE_SHADOW);

// The object trees' shadows carry their own colour on the vertex and their shape in the texture's
// alpha, so this one blends rather than tests: an alpha test would cut the soft edge of a frond off
// at whatever the reference happened to be.
#define SC_MODEL_SHADOW ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_DISABLE, ShaderClass::COLOR_WRITE_ENABLE, ShaderClass::SRCBLEND_SRC_ALPHA, \
	ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, ShaderClass::TEXTURING_ENABLE, \
	ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_DISABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

static ShaderClass modelShadowShader(SC_MODEL_SHADOW);

// How dark a leaf lands on the ground, 0-255. The blob decal uses 160 and that is far too heavy for
// a silhouette: the blob's alpha falls off towards its rim, a leaf's does not, and the crown's own
// cards overlap so the middle of a shadow is paid for twice. Tune here.
#define TREE_SHADOW_ALPHA 90

// Where the shadow's own alpha test cuts, 0-255. Anything above the gaps between the leaves.
#define TREE_SHADOW_ALPHAREF 12

// How far the shadow floats over the tree's own base height, in world units. Without it the two
// surfaces are coplanar at the trunk and fight for the depth buffer.
#define TREE_SHADOW_LIFT 1.0f

// A sun near the horizon projects a shadow hundreds of units long, over terrain the flat projection
// knows nothing about. Cap the stretch at this many tree heights.
#define TREE_SHADOW_MAX_STRETCH 3.0f

// The sun, as how far a tree's shadow reaches sideways for every unit of height.  Both kinds of
// tree shadow are the same shear about the ground, and this is the number it shears by.  FALSE
// with no sun high enough to cast one.
static Bool treeShadowStretch(Real &stretchX, Real &stretchY)
{
	stretchX = 0.0f;
	stretchY = 0.0f;
	if (TheW3DShadowManager == NULL) {
		return false;
	}
	Vector3 &sunPos = TheW3DShadowManager->getLightPosWorld(0);
	if (sunPos.Z <= 1.0f) {
		return false;
	}
	stretchX = -sunPos.X / sunPos.Z;
	stretchY = -sunPos.Y / sunPos.Z;
	Real stretchSq = stretchX*stretchX + stretchY*stretchY;
	if (stretchSq > TREE_SHADOW_MAX_STRETCH*TREE_SHADOW_MAX_STRETCH) {
		Real scale = TREE_SHADOW_MAX_STRETCH / WWMath::Sqrt(stretchSq);
		stretchX *= scale;
		stretchY *= scale;
	}
	return true;
}

// Shadows are wanted under either option.  The silhouette pass needs the vertex shader, since
// flattening the tree onto the ground is the shader's own sway arithmetic with different constants.
// Hardware without one keeps the blob, and so does classic graphics, because the blob is what every
// tree had in 2003.
static Bool treeSilhouetteShadows(IDirect3DVertexShader9 *treeVertexShader)
{
	return (TheGlobalData->m_useShadowDecals || TheGlobalData->m_useShadowVolumes) && treeVertexShader != 0
		&& TheW3DShadowManager != NULL && !TheGlobalData->m_classicGraphics;
}


/*
#define SC_ALPHA_DETAIL ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE, ShaderClass::SRCBLEND_ONE, \
	ShaderClass::DSTBLEND_ZERO, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, ShaderClass::TEXTURING_ENABLE, \
	ShaderClass::ALPHATEST_ENABLE, ShaderClass::CULL_MODE_DISABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

static ShaderClass detailAlphaShader(SC_ALPHA_DETAIL);
*/

/*
#define SC_ALPHA_DETAIL ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_DISABLE, ShaderClass::COLOR_WRITE_ENABLE, ShaderClass::SRCBLEND_SRC_ALPHA, \
	ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, ShaderClass::TEXTURING_ENABLE, \
	ShaderClass::ALPHATEST_ENABLE, ShaderClass::CULL_MODE_ENABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

static ShaderClass detailAlphaShader(SC_ALPHA_DETAIL);
*/

/*
#define SC_ALPHA_MIRROR ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_DISABLE, ShaderClass::COLOR_WRITE_ENABLE, ShaderClass::SRCBLEND_SRC_ALPHA, \
	ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, ShaderClass::TEXTURING_ENABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_DISABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

static ShaderClass mirrorAlphaShader(SC_ALPHA_DETAIL);

// ShaderClass::PASS_ALWAYS, 

#define SC_ALPHA_2D ( SHADE_CNST(PASS_ALWAYS, DEPTH_WRITE_DISABLE, COLOR_WRITE_ENABLE, \
	SRCBLEND_SRC_ALPHA, DSTBLEND_ONE_MINUS_SRC_ALPHA, FOG_DISABLE, GRADIENT_DISABLE, \
	SECONDARY_GRADIENT_DISABLE, TEXTURING_ENABLE, DETAILCOLOR_DISABLE, DETAILALPHA_DISABLE, \
	ALPHATEST_DISABLE, CULL_MODE_ENABLE, DETAILCOLOR_DISABLE, DETAILALPHA_DISABLE) )
ShaderClass ShaderClass::_PresetAlpha2DShader(SC_ALPHA_2D);
*/
//-----------------------------------------------------------------------------
//         Private Functions                                               
//-----------------------------------------------------------------------------

//=============================================================================
// W3DTreeBuffer::cull
//=============================================================================
/** Culls the trees, marking the visible flag.  If a tree becomes visible, it sets
it's sortKey */
//=============================================================================
void W3DTreeBuffer::cull(const CameraClass * camera, const CameraClass *sunCamera)
{
	Int curTree;

	// Calulate the vector direction that the camera is looking at.
	Matrix3D camera_matrix = camera->Get_Transform();
	float zmod = -1;
	float x = zmod * camera_matrix[0][2] ;
	float y = zmod * camera_matrix[1][2] ;
	float z = zmod * camera_matrix[2][2] ;
	m_cameraLookAtVector.Set(x,y,z);

	/* Drawn whole (the skirt's scenery): every tree is in the buffers once, filled again only when a
		 tree comes or goes, and the device clips what the view leaves out.  Culled, the thousands past the
		 map's edge refilled the buffers on every frame the camera moved. */
	if (m_alwaysVisible) {
		if (m_alwaysVisibleTrees != m_numTrees) {
			m_alwaysVisibleTrees = m_numTrees;
			m_alwaysCasters = 0;
			for (curTree=0; curTree<m_numTrees; curTree++) {
				const Int type = m_trees[curTree].treeType;
				if (!m_trees[curTree].visible) {
					m_trees[curTree].visible = true;
					m_anythingChanged = true;
				}
				if (type >= 0 && m_treeTypes[type].m_doShadow)
					++m_alwaysCasters;
			}
		}
		if (sunCamera)
			m_sunCasterTrees = TheGlobalData->m_shadowsForProps ? m_numTrees : m_alwaysCasters;
		m_updateAllKeys = false;
		return;
	}

	/* A tree's silhouette shadow is drawn out of the same batch as the tree, so a tree culled by its
		 own outline took its shadow with it: the shadow of a tree just past the edge of the screen lay
		 on the ground in view and went out all at once.  Where that shadow is drawn, a tree whose
		 shadow can reach the view is in the batch too.  It lies flat at the tree's base. */
	Real stretchX, stretchY;
	const Bool castsSilhouette = treeSilhouetteShadows(m_dwTreeVertexShader) && treeShadowStretch(stretchX, stretchY);
	/* The sun pass culls every frame, and with the camera still the answer is the same flags, the same
		 keys and the same count as last time: every input is in the key, and every change to a tree's
		 bounds or type comes through m_anythingChanged or a new tree, which drop it. */
	if (sunCamera) {
		static_assert(sizeof(PlaneClass) == 4*sizeof(Real), "the key copies the frustum planes as floats");
		Real key[SUN_CULL_KEY];
		memcpy(key, camera->Get_Frustum_Planes(), 6*sizeof(PlaneClass));
		memcpy(key+24, sunCamera->Get_Frustum_Planes(), 6*sizeof(PlaneClass));
		key[48] = castsSilhouette ? 1.0f : 0.0f;
		key[49] = castsSilhouette ? stretchX : 0.0f;
		key[50] = castsSilhouette ? stretchY : 0.0f;
		key[51] = TheGlobalData->m_shadowsForProps ? 1.0f : 0.0f;
		if (m_sunCullValid && m_sunCullTrees == m_numTrees && memcmp(key, m_sunCullKey, sizeof(key)) == 0) {
			m_updateAllKeys = false;
			return;
		}
		memcpy(m_sunCullKey, key, sizeof(key));
		m_sunCullTrees = m_numTrees;
		m_sunCullValid = TRUE;
	} else {
		m_sunCullValid = FALSE;
	}
	m_movedSinceCull = FALSE;
	/* The sun's box holds trees the screen does not, and they go into the same buffers the screen
		 draws from.  The fill takes trees in index order and stops at MAX_BUFFERS, so a box over dense
		 woodland (the freecam's is the whole map) would push trees in plain view out.  The screen's own
		 trees are counted first and the box only adds what the room left over holds.
		 ponytail: one whole buffer is kept spare for what each buffer's last break wastes; an exact
		 packing would have to fill the screen's trees first, which the fill loop does not do. */
	long long roomVertices = 0;
	long long roomIndices = 0;
	if (sunCamera) {
		m_sunCasterTrees = 0;
		roomVertices = (MAX_BUFFERS - 1) * MAX_TREE_VERTEX;
		roomIndices = (MAX_BUFFERS - 1) * MAX_TREE_INDEX;
		for (curTree=0; curTree<m_numTrees; curTree++) {
			const Int type = m_trees[curTree].treeType;
			if (type < 0 || m_treeTypes[type].m_mesh == 0)
				continue;
			if (m_trees[curTree].flood == FloodPhysics::TreeState::Gone) continue;
			const SphereClass bounds = cullBounds(m_trees[curTree]);
			if (camera->Cull_Sphere(bounds) && !(castsSilhouette && shadowCanReachView(camera->Get_Frustum(),
					bounds, m_trees[curTree].location.Z, stretchX, stretchY)))
				continue;
			roomVertices -= m_treeTypes[type].m_mesh->Peek_Model()->Get_Vertex_Count();
			roomIndices -= 3 * m_treeTypes[type].m_mesh->Peek_Model()->Get_Polygon_Count();
		}
	}
	for (curTree=0; curTree<m_numTrees; curTree++) {
		if (m_trees[curTree].flood == FloodPhysics::TreeState::Gone) {
			if (m_trees[curTree].visible) m_anythingChanged = true;
			m_trees[curTree].visible = false;
			continue;
		}
		Bool doKey = false;	// We calculate the key when a tree becomes visible.
		const Int type = m_trees[curTree].treeType;
		const SphereClass bounds = cullBounds(m_trees[curTree]);
		Bool visible = !camera->Cull_Sphere(bounds);
		if (!visible && castsSilhouette)
			visible = shadowCanReachView(camera->Get_Frustum(), bounds, m_trees[curTree].location.Z,
				stretchX, stretchY);
		// Keep one shared buffer for both views. A tree outside the screen can still
		// cast onto it; reculling to just the screen would also rebuild it twice a frame.
		m_trees[curTree].sunOnly = !visible;
		if (!visible && sunCamera && type >= 0 && m_treeTypes[type].m_mesh != 0
			&& !sunCamera->Cull_Sphere(bounds)) {
			const Int vertices = m_treeTypes[type].m_mesh->Peek_Model()->Get_Vertex_Count();
			const Int indices = 3 * m_treeTypes[type].m_mesh->Peek_Model()->Get_Polygon_Count();
			if (vertices <= roomVertices && indices <= roomIndices) {
				visible = TRUE;
				roomVertices -= vertices;
				roomIndices -= indices;
			}
		}
		if (sunCamera && visible && type >= 0 && (m_treeTypes[type].m_doShadow || TheGlobalData->m_shadowsForProps))
			++m_sunCasterTrees;	// what loadTreesInVertexAndIndexBuffers gives a shadow range
		if (visible != m_trees[curTree].visible) {
			m_trees[curTree].visible=visible;
			m_anythingChanged = true;
			if (visible) {
				doKey = true;
			}
		}
		// Also calculate sort key if a tree is visible, and the view changed setting m_updateAllKeys to true.
		if (doKey || (visible&&m_updateAllKeys)) {
			// The sort key is essentially the distance of location in the direction of the 
			// camera look at.
			m_trees[curTree].sortKey = Vector3::Dot_Product(m_trees[curTree].location, m_cameraLookAtVector); 
		}
	}
	m_updateAllKeys = false;
}
//=============================================================================
// W3DTreeBuffer::getPartitionBucket
//=============================================================================
/** Returns the bucket index into m_areaPartition for a given location. */
//=============================================================================
Int W3DTreeBuffer::getPartitionBucket(const Coord3D &pos) const
{
	Real x = pos.x;
	Real y = pos.y;
	if (x<m_bounds.lo.x) x = m_bounds.lo.x;
	if (y<m_bounds.lo.y) y = m_bounds.lo.y;
	if (x>m_bounds.hi.x) x = m_bounds.hi.x;
	if (y>m_bounds.hi.y) y = m_bounds.hi.y;
	Int xIndex = REAL_TO_INT_FLOOR ( (x/(m_bounds.hi.x-m_bounds.lo.x)) * (PARTITION_WIDTH_HEIGHT-0.1f) );
	Int yIndex = REAL_TO_INT_FLOOR ( (y/(m_bounds.hi.y-m_bounds.lo.y)) * (PARTITION_WIDTH_HEIGHT-0.1f) );
	DEBUG_ASSERTCRASH(xIndex>=0 && yIndex>=0 && xIndex<PARTITION_WIDTH_HEIGHT && yIndex<PARTITION_WIDTH_HEIGHT, ("Invalid range."));
	return yIndex*PARTITION_WIDTH_HEIGHT + xIndex;
}

//=============================================================================
// W3DTreeBuffer::cull
//=============================================================================
/** Culls the trees, marking the visible flag.  If a tree becomes visible, it sets
it's sortKey */
//=============================================================================
void W3DTreeBuffer::updateSway(const BreezeInfo& info)
{
	m_curSwayPeriod=info.m_breezePeriod;
	Int i;
	for	(i=0; i<NUM_SWAY_ENTRIES; i++) {
		Real factor = Cos(i*2.0f*PI/(NUM_SWAY_ENTRIES+1.0f));
		Real angle = info.m_lean + (info.m_intensity  * factor);
		Real S = Sin(angle);
		Real C = Cos(angle);
		m_swayOffsets[i].X = info.m_directionVec.x * S;
		m_swayOffsets[i].Y = info.m_directionVec.y * S;
		m_swayOffsets[i].Z = C - 1.0f;
	}
	
	Real delta				= info.m_randomness * 0.5f;
	for	(i=0; i<m_numTrees; i++) {
		m_trees[i].swayType = 1+GameClientRandomValue(0, MAX_SWAY_TYPES-1);
	}
	for (i=0; i<MAX_SWAY_TYPES; i++) {
		m_curSwayStep[i] = NUM_SWAY_ENTRIES / (Real)info.m_breezePeriod;
		m_curSwayStep[i]	*= GameClientRandomValueReal(1.0f-delta, 1.0f+delta);
		if (m_curSwayStep[i]<0.0f) {
			m_curSwayStep[i] = 0.0f;
		}
		m_curSwayOffset[i] = 0;
		m_curSwayFactor[i] = GameClientRandomValueReal(1.0f-delta, 1.0f+delta);
	}	
	m_curSwayVersion = info.m_breezeVersion;
}

#if 0 // sort is not used, and messes up the order jba. [6/6/2003]
//=============================================================================
// W3DTreeBuffer::sort
//=============================================================================
/** Sorts the trees.  Does num_iterations of a bubble sort.  This is good because
it ends immediately if the trees are already sorted (which is most of the time)
and will perform a fixed amount of work each frame until it becomes sorted. */
//=============================================================================
void W3DTreeBuffer::sort(Int numIterations)
{
	// sort in descending order.
	Int iter;
	Bool swap = false;
	for (iter = 0; iter<numIterations; iter++) {
		Int cur = 0;
		// Note - only sorts the visible trees.
		while (cur<m_numTrees-iter && !m_trees[cur].visible) {
			cur++;
		}
		Int i;
		for (i=cur+1; i<m_numTrees-iter; i++) {
			if (m_trees[i].visible) {
				if (m_trees[cur].sortKey > m_trees[i].sortKey) {
					TTree tmp = m_trees[cur];
					m_trees[cur] = m_trees[i];
					m_trees[i] = tmp;
					swap = true;
				}
				cur = i;
			}
		}
		if (!swap) {
			return;
		}
		m_anythingChanged = true;
	}
}
#endif 

/********** GDIFileStream2 class ****************************/
class GDIFileStream2 : public InputStream
{
protected:
	File* m_file;
public:
	GDIFileStream2():m_file(NULL) {};
	GDIFileStream2(File* pFile):m_file(pFile) {};
	virtual Int read(void *pData, Int numBytes) {
		return(m_file?m_file->read(pData, numBytes):0);
	};
};

//=============================================================================
// W3DTreeBuffer::updateTexture
//=============================================================================
/** Creates a new texture. */
//=============================================================================
void W3DTreeBuffer::updateTexture(void)
{
	
	// Thirty-two tiles across, the way the terrain atlas is, so the bigger tiles fit the
	// same number of trees.
	const Int MAX_TEX_WIDTH = 32*TILE_PIXEL_EXTENT;

	Int i, j;
	Int maxHeight = 0;
	const Int maxTilesPerRow = 32;

	REF_PTR_RELEASE(m_treeTexture);

	Bool availableGrid[maxTilesPerRow][maxTilesPerRow];
	Int row, column;
	for (row=0; row<maxTilesPerRow; row++) {
		for (column=0; column<maxTilesPerRow; column++) {
			availableGrid[row][column] = true;
		}
	}

	for (i=0; i<m_numTiles; i++) {
		REF_PTR_RELEASE (m_sourceTiles[i]);
	}
	m_numTiles = 0;
	File *theFile = NULL;
	for (i=0; i<m_numTreeTypes; i++) {
		char texturePath[ _MAX_PATH ];
		m_treeTypes[i].m_numTiles = 0;
		snprintf( texturePath, ARRAY_SIZE(texturePath), "%s%s",TERRAIN_TGA_DIR_PATH, m_treeTypes[i].m_data->m_textureName.str() );
		theFile = TheFileSystem->openFile( texturePath, File::READ|File::BINARY);
		if (theFile==NULL) {
			snprintf( texturePath, ARRAY_SIZE(texturePath), "%s%s",TGA_DIR_PATH, m_treeTypes[i].m_data->m_textureName.str() );
			theFile = TheFileSystem->openFile( texturePath, File::READ|File::BINARY);
		}
		if (theFile != NULL) {
			GDIFileStream2 theStream(theFile);
			InputStream *pStr = &theStream;
			Bool halfTile;
			Int numTiles = WorldHeightMap::countTiles(pStr, &halfTile);
			Int width;
			for (width = 10; width >= 1; width--) {
				if (numTiles >= width*width) {
					numTiles = width*width;
					break;
				}
			}
			Bool texFound = false;
			for	(j=0; j<i; j++) {
				if (m_treeTypes[j].m_data->m_textureName.compareNoCase(m_treeTypes[i].m_data->m_textureName)==0) {					
					m_treeTypes[i].m_firstTile = 0;
					m_treeTypes[i].m_tileWidth = width;
					m_treeTypes[i].m_halfTile = halfTile;
					m_treeTypes[i].m_numTiles = 0;
					texFound = true;
					break;
				}
			}
			if (texFound) {
				theFile->close();
				continue;
			}
			if (m_numTiles+numTiles<=MAX_TILES) {
				theFile->seek(0, File::START);
				m_treeTypes[i].m_firstTile = m_numTiles;
				m_treeTypes[i].m_tileWidth = width;
				m_treeTypes[i].m_numTiles = numTiles;
				m_treeTypes[i].m_halfTile = halfTile;
				WorldHeightMap::readTiles(pStr, m_sourceTiles+m_treeTypes[i].m_firstTile, width);	
				m_numTiles += numTiles;
			} else {
				m_treeTypes[i].m_firstTile = 0;
				m_treeTypes[i].m_tileWidth = 0;
				m_treeTypes[i].m_numTiles = 0;
			}
			theFile->close();
		} else {
			DEBUG_CRASH(("Could not find texture %s\n", m_treeTypes[i].m_data->m_textureName.str()));
			m_treeTypes[i].m_firstTile = 0;
			m_treeTypes[i].m_tileWidth = 0;
			m_treeTypes[i].m_numTiles = 0;
		}
	}

	Int tmpWidth = 8;
	while (tmpWidth*tmpWidth<m_numTiles) {
		tmpWidth*=2;
	}
	Int tilesPerRow = tmpWidth;
	m_textureWidth = tmpWidth*TILE_PIXEL_EXTENT;
	
	if (m_textureWidth>MAX_TEX_WIDTH) {
		m_textureWidth = 64;
		m_textureHeight = 64;
		if (m_treeTexture==NULL) {
			m_treeTexture = new TextureClass("missing.tga");
		}
		DEBUG_CRASH(("Too many trees in a scene."));
		return;
	}

	for (i=0; i<m_numTiles; i++) {
		if (m_sourceTiles[i]) {
			m_sourceTiles[i]->m_tileLocationInTexture.x = -1;
			m_sourceTiles[i]->m_tileLocationInTexture.y = -1;
		}
	}	 

	/* put the tree tiles into the texture */
	Int texClass;
	Int tileWidth;
	for (tileWidth = tilesPerRow; tileWidth>0; tileWidth--) {
		for (texClass=0; texClass<m_numTreeTypes; texClass++) {
			Int width = m_treeTypes[texClass].m_tileWidth;
			if (width != tileWidth) continue;
			Bool texFound = false;
			for	(i=0; i<texClass; i++) {
				if (m_treeTypes[i].m_data->m_textureName.compareNoCase(m_treeTypes[texClass].m_data->m_textureName)==0) {					
					m_treeTypes[texClass].m_textureOrigin.x = m_treeTypes[i].m_textureOrigin.x;
					m_treeTypes[texClass].m_textureOrigin.y = m_treeTypes[i].m_textureOrigin.y;
					texFound = true;
					break;
				}
			}
			if (texFound) {
				continue;
			}

			// Find an available block of space.
			Bool found = false;
			for (row=0; row<(tilesPerRow-width)+1 && !found; row++) {
				for (column=0; column<(tilesPerRow-width)+1 && !found; column++) {
					if (availableGrid[row][column]) {
						Bool open = true;
						for (i=0; i<width && open; i++) {
							for (j=0; j<width&&open; j++) {
								if (!availableGrid[row+j][column+i]) {
									open = false;
								}
							}
						}
						if (open) found = true;
						break;
					}
				}
				if (found) break;
			}
			if (!found) {
				m_treeTypes[texClass].m_textureOrigin.x = 0;
				m_treeTypes[texClass].m_textureOrigin.y = 0;
				continue;
			}

			Int xOrigin = column*(TILE_PIXEL_EXTENT);
			Int yOrigin = row*(TILE_PIXEL_EXTENT);
			m_treeTypes[texClass].m_textureOrigin.x = xOrigin;
			m_treeTypes[texClass].m_textureOrigin.y = yOrigin;
			Int classHeight = yOrigin + width*TILE_PIXEL_EXTENT;
			if (maxHeight < classHeight) maxHeight = classHeight;

			for (i=0; i<width; i++) {
				for (j=0; j<width; j++) {
					availableGrid[row+j][column+i] = false;
					Int baseNdx = m_treeTypes[texClass].m_firstTile + i + j*width;
					Int x = xOrigin + i*TILE_PIXEL_EXTENT;
					Int y = yOrigin + ((width-j)-1)*TILE_PIXEL_EXTENT;
					m_sourceTiles[baseNdx]->m_tileLocationInTexture.x = x;
					m_sourceTiles[baseNdx]->m_tileLocationInTexture.y = y;
				}
			}
		}
	}
	DEBUG_ASSERTCRASH(maxHeight<=m_textureWidth, ("Bad max height."));
	W3DTreeTextureClass *tex = new W3DTreeTextureClass((UnsignedInt)m_textureWidth, (UnsignedInt)m_textureWidth);
	m_textureHeight = tex->update(this);

	m_treeTexture = tex;
	
	for (i=0; i<m_numTiles; i++) {
		REF_PTR_RELEASE (m_sourceTiles[i]);
	}
	//	m_treeTexture = NEW_REF (TextureClass, (m_treeTypes[0].m_textureName.str()));

}

/**Adjust the resolution of tree texture uploaded to the video card.  The system memory
version always remains at full resolution.  Someone should probably optimize this at
some point since it wastes a lot of system memory on low-end systems. -MW
*/
void W3DTreeBuffer::setTextureLOD(Int lod)
{
	if (m_treeTexture)
		((W3DTreeTextureClass*)m_treeTexture)->setLOD(lod);
}

//=============================================================================
// W3DTreeBuffer::doLighting
//=============================================================================
/** Calculates the diffuse lighting as affected by dynamic lighting. */
//=============================================================================
UnsignedInt W3DTreeBuffer::doLighting(const Vector3 *normal,  
															const GlobalData::TerrainLighting	*objectLighting, 
															const Vector3 *emissive, UnsignedInt vertDiffuse, Real &sunExposure) const
{

	Real shadeR, shadeG, shadeB;
	Real shade;
	shadeR = objectLighting[0].ambient.red+emissive->X;	//only the first light contributes to ambient
	shadeG = objectLighting[0].ambient.green+emissive->Y;
	shadeB = objectLighting[0].ambient.blue+emissive->Z;

	Int i;
	for	(i=0; i<MAX_GLOBAL_LIGHTS; i++) {
		Vector3 lightDirection(objectLighting[i].lightPos.x, objectLighting[i].lightPos.y, objectLighting[i].lightPos.z);
		lightDirection.Normalize();
		Vector3 lightRay(-lightDirection.X, -lightDirection.Y, -lightDirection.Z);
		shade = Vector3::Dot_Product(lightRay, *normal); 

		if (shade > 1.0) shade = 1.0;
		if(shade < 0.0f) shade = 0.0f;
		if (i == 0) sunExposure = shade;
		shadeR += shade*objectLighting[i].diffuse.red;
		shadeG += shade*objectLighting[i].diffuse.green;
		shadeB += shade*objectLighting[i].diffuse.blue;	
	}

	if (shadeR > 1.0) shadeR = 1.0;
	if(shadeR < 0.0f) shadeR = 0.0f;
	if (shadeG > 1.0) shadeG = 1.0;
	if(shadeG < 0.0f) shadeG = 0.0f;
	if (shadeB > 1.0) shadeB = 1.0;
	if(shadeB < 0.0f) shadeB = 0.0f;
	
	if (vertDiffuse!=0xFFFFFFFF) {
		shade = vertDiffuse&0xff; //blue;
		shadeB *= shade/255.0f;
		shade = (vertDiffuse>>8)&0xFF; // green;
		shadeG *= shade/255.0f;
		shade = (vertDiffuse>>16)&0xFF; // red;
		shadeR *= shade/255.0f;
	}

	shadeR*=255.0f;
	shadeG*=255.0f;
	shadeB*=255.0f;
	const Real alpha = 255.0;
	return REAL_TO_UNSIGNEDINT(shadeB) | (REAL_TO_INT(shadeG) << 8) | (REAL_TO_INT(shadeR) << 16) | ((Int)alpha << 24);
	
}

//=============================================================================
// W3DTreeBuffer::varietyScale, varietyHeight
//=============================================================================
/** With GroundFoliage on, no two trees of a kind are the same: a size within 20% either way, up to
12% brighter or darker and 10% warmer or cooler, hashed from where the tree stands.  Drawn only: the
tree's own scale, which a save keeps and the bounds and the toppling read, is left alone, and the
sun's map draws from the same buffers, so its shadow is the size it is drawn.  Off, both are one
and the picture is EA's. */
//=============================================================================
Real W3DTreeBuffer::varietyScale(const TTree &tree) const
{
	if (!m_varietyBaked) {
		return 1.0f;
	}
	const UnsignedInt h = FoliagePlacement::hash((Int)floorf(tree.location.X), (Int)floorf(tree.location.Y), 0x2001);
	return 0.8f + 0.4f * FoliagePlacement::unit(h);
}

/** And on top of that a height of its own, 0.8 to 1.35 of what its size gives: a stand of one kind
reads as different trees by its outline, which an even size change alone barely showed. */
Real W3DTreeBuffer::varietyHeight(const TTree &tree) const
{
	if (!m_varietyBaked) {
		return 1.0f;
	}
	const UnsignedInt h = FoliagePlacement::hash((Int)floorf(tree.location.X), (Int)floorf(tree.location.Y), 0x2004);
	return 0.8f + 0.55f * FoliagePlacement::unit(h);
}

/** The jitter scales a tree about where it stands, so its sphere's middle moves with it: the sphere
round every drawn size grows by the jitter's share of the radius and of the middle's distance from
the foot.  Off, the bounds as they always were. */
SphereClass W3DTreeBuffer::cullBounds(const TTree &tree) const
{
	SphereClass base=tree.bounds;
	if (tree.treeType>=0 && TheGlobalData->m_enhancedTrees && !TheGlobalData->m_classicGraphics)
		base.Radius+=m_treeTypes[tree.treeType].m_canopyExtraRadius*tree.scale;
	if (tree.flood == FloodPhysics::TreeState::Floating) {
		if (const auto *pose = FloodPhysics::treePose(tree.drawableID)) {
			SphereClass bounds = base;
			bounds.Center = pose->Get_Translation();
			bounds.Radius = (base.Radius + (base.Center-tree.location).Length()) * 1.62f;
			return bounds;
		}
	}
#if defined(ZH_RENDERER_SDL_GPU)
	if (const auto *pose = reaction(tree); pose && pose->start >= 0) {
		SphereClass bounds = base;
		bounds.Center = tree.location;
		bounds.Radius = (base.Radius + (base.Center-tree.location).Length()) * 1.62f;
		return bounds;
	}
#endif
	// Culling precedes the refill. Use the requested geometry when an option change
	// invalidates the buffers, including when the sun pass is first this frame.
	if (!W3DGrassBuffer::wanted()) {
		return base;
	}
	// Across, the size alone: 0.8 to 1.2 about the foot.  Up, the size and the height together: 0.64
	// to 1.62 about the foot, so the middle goes up to 1.13 of its height over the foot.  Round that
	// middle every drawn point lies within the radius times the largest stretch (1.62, up) plus how
	// far the stretches can move the sphere's own middle: 0.2 of its offset across, 0.49 of it up.
	const Vector3 offset = base.Center - tree.location;
	SphereClass grown = base;
	grown.Center.Z = tree.location.Z + offset.Z * 1.13f;
	grown.Radius = base.Radius * 1.62f
		+ sqrtf(0.04f * (offset.X * offset.X + offset.Y * offset.Y) + 0.2401f * offset.Z * offset.Z);
	return grown;
}

/** A tree on snow ground: the Terrain.ini class of the tile under it is one of the snow ones, or its
name says snow.  Asked once a tree, the first fill with the option on. */
Bool W3DTreeBuffer::standsOnSnow(TTree &tree) const
{
	if (tree.snowState < 0) {
		tree.snowState = 0;
		WorldHeightMap *map = TheTerrainRenderObject ? TheTerrainRenderObject->getMap() : NULL;
		if (map) {
			const AsciiString name = map->getTerrainNameAt(tree.location.X, tree.location.Y);
			TerrainType *terrain = TheTerrainTypes ? TheTerrainTypes->findTerrain(name) : NULL;
			const TerrainClass terrainClass = terrain ? terrain->getClass() : TERRAIN_NONE;
			const Bool snow = terrainClass == TERRAIN_SNOW_1 || terrainClass == TERRAIN_SNOW_2 || terrainClass == TERRAIN_SNOW_3
				|| terrainClass == TERRAIN_RUGGED_SNOW || terrainClass == TERRAIN_FLAT_SNOW
				|| FoliagePlacement::nameHas(name.str(), "snow");
			tree.snowState = snow ? 1 : 0;
		}
	}
	return tree.snowState == 1;
}

UnsignedInt W3DTreeBuffer::snowColour(Bool snowy, UnsignedInt colour, Real height) const
{
	if (!snowy) {
		return colour;
	}
	// the crown's tips most, the trunk's foot not at all
	const Real h = WWMath::Clamp(height, 0.0f, 1.0f);
	const Real white = 0.6f * h * sqrtf(h);
	const Real r = ((colour >> 16) & 0xFF) + (235.0f - ((colour >> 16) & 0xFF)) * white;
	const Real g = ((colour >> 8) & 0xFF) + (240.0f - ((colour >> 8) & 0xFF)) * white;
	const Real b = (colour & 0xFF) + (250.0f - (colour & 0xFF)) * white;
	return (colour & 0xFF000000u) | (REAL_TO_UNSIGNEDINT(r) << 16) | (REAL_TO_UNSIGNEDINT(g) << 8) | REAL_TO_UNSIGNEDINT(b);
}

//=============================================================================
// W3DTreeBuffer::getTreeForFoliage
//=============================================================================
Bool W3DTreeBuffer::getTreeForFoliage(Int i, Vector3 *location, Bool *conifer) const
{
	if (i < 0 || i >= m_numTrees || m_trees[i].treeType < 0 || m_trees[i].m_toppleState != TOPPLE_UPRIGHT) {
		return FALSE;
	}
	const W3DTreeDrawModuleData *data = m_treeTypes[m_trees[i].treeType].m_data;
	*location = m_trees[i].location;
	*conifer = data != NULL && FoliagePlacement::coniferName(data->m_modelName.str());
	return TRUE;
}

// One choice per filled slot, shared by colour, shadows, reflections and in-place motion.
static MeshModelClass *treeDrawModel(const TTree &tree, const TTreeType &type, bool motion=false, int *pairedFaces=nullptr)
{
	auto *source=tree.compact ? type.m_canopy : type.m_mesh->Peek_Model();
	if (!motion) return source;
	const auto &mask=tree.compact ? type.m_canopyLeafMask : type.m_leafMask;
	return mask.size()==size_t(source->Get_Vertex_Count()) ? source->Leaf_Draw_Model(pairedFaces) : source;
}

static bool movingLeaves(bool leaves)
{
#if defined(ZH_RENDERER_SDL_GPU)
	return leaves && TheGlobalData->m_useTreeSway;
#else
	return false;
#endif
}

//=============================================================================
// W3DTreeBuffer::loadTreesInVertexAndIndexBuffers
//=============================================================================
/** Loads the trees into the vertex buffer for drawing. */
//=============================================================================
void W3DTreeBuffer::loadTreesInVertexAndIndexBuffers(RefRenderObjListIterator *pDynamicLightsIterator)
{
	if (!m_indexTree[0] || !m_vertexTree[0] || !m_initialized) {
		return;
	}
	if (!m_anythingChanged) {
		return;
	}

	if (m_shadow == NULL && TheW3DProjectedShadowManager) {
		Shadow::ShadowTypeInfo shadowInfo;
		shadowInfo.m_ShadowName[0] = 0;
		shadowInfo.allowUpdates=FALSE;	//shadow image will never update
		shadowInfo.allowWorldAlign=TRUE;	//shadow image will wrap around world objects
		shadowInfo.m_type = (ShadowType)SHADOW_DECAL;
		shadowInfo.m_sizeX=20;
		shadowInfo.m_sizeY=20;
		shadowInfo.m_offsetX=0;
		shadowInfo.m_offsetY=0;
		m_shadow = TheW3DProjectedShadowManager->createDecalShadow(&shadowInfo);
	}
	
	m_anythingChanged = false;
	m_varietyBaked = W3DGrassBuffer::wanted();
	m_enhancedTreesBaked = TheGlobalData->m_enhancedTrees && !TheGlobalData->m_classicGraphics;
	m_leavesBaked = TheGlobalData->m_leafLightingMotion && !TheGlobalData->m_classicGraphics;
	m_leafMotionBaked = movingLeaves(m_leavesBaked && m_dwTreeVertexShader);
	Int curTree=0;
	Int bNdx;
	for (bNdx=0; bNdx<MAX_BUFFERS; ++bNdx) m_shadowRanges[bNdx].clear();
	// Reserve all admitted source trees first, including shadow casters.
	// Leave the same buffer of slack as cull() for partially filled tails.
	long long vertices=(MAX_BUFFERS-1)*MAX_TREE_VERTEX, indices=(MAX_BUFFERS-1)*MAX_TREE_INDEX;
	struct Candidate { TTree *tree; Int extraVertices, extraIndices; };
	std::vector<Candidate> candidates;
	long long wantedVertices=0, wantedIndices=0;
	for (curTree=0; curTree<m_numTrees; ++curTree) {
		// A stale slot would let a moved tree overwrite another tree's vertices.
		auto &tree=m_trees[curTree];
		tree.bufferNdx=-1;
		tree.moved=false;
		tree.compact=false;
		if (!m_enhancedTreesBaked || m_alwaysVisible || !tree.visible || tree.treeType<0) continue;
		const auto &type=m_treeTypes[tree.treeType];
		if (!type.m_mesh) continue;
		auto *source=type.m_mesh->Peek_Model();
		vertices-=source->Get_Vertex_Count();
		indices-=3*source->Get_Polygon_Count();
		if (type.m_canopy) {
			Int dv=type.m_canopy->Get_Vertex_Count()-source->Get_Vertex_Count();
			Int di=3*(type.m_canopy->Get_Polygon_Count()-source->Get_Polygon_Count());
			if (dv<=0 && di<=0) {
				tree.compact=true;
				vertices-=dv;
				indices-=di;
			} else {
				candidates.push_back({&tree,dv,di});
				wantedVertices+=max(0,dv);
				wantedIndices+=max(0,di);
			}
		}
	}
	if (wantedVertices>vertices || wantedIndices>indices) {
		std::sort(candidates.begin(),candidates.end(),[](const Candidate &first,const Candidate &second) {
			const auto *a=first.tree, *b=second.tree;
			if (a->sunOnly!=b->sunOnly) return !a->sunOnly;
			return a->sortKey==b->sortKey ? a<b : a->sortKey<b->sortKey;
		});
	}
	for (const auto &c : candidates) {
		if (c.extraVertices<=vertices && c.extraIndices<=indices) {
			c.tree->compact=true;
			vertices-=c.extraVertices;
			indices-=c.extraIndices;
		}
	}
	// Unusually large mod meshes can waste more than one buffer between
	// batches. Verify exact packing before expanding any tree in a busy view.
	if (!candidates.empty() && (vertices<MAX_TREE_VERTEX || indices<MAX_TREE_INDEX)) {
		Int buffers=1, usedVertices=0, usedIndices=0;
		for (int i=0; i<m_numTrees; ++i) {
			const auto &t=m_trees[i];
			if (!t.visible || t.treeType<0 || !m_treeTypes[t.treeType].m_mesh) continue;
			const auto *model=treeDrawModel(t,m_treeTypes[t.treeType]);
			const Int nv=model->Get_Vertex_Count(), ni=3*model->Get_Polygon_Count();
			if (nv+2>=MAX_TREE_VERTEX || ni+6>=MAX_TREE_INDEX) continue;
			if (usedVertices+nv+2>=MAX_TREE_VERTEX || usedIndices+ni+6>=MAX_TREE_INDEX) {
				if (++buffers>MAX_BUFFERS) {
					for (const auto &c : candidates) c.tree->compact=false;
					break;
				}
				usedVertices=usedIndices=0;
			}
			usedVertices+=nv;
			usedIndices+=ni;
		}
	}
	m_movedTrees.clear();
	curTree = 0;
	const GlobalData::TerrainLighting *objectLighting = TheGlobalData->m_terrainObjectsLighting[TheGlobalData->m_timeOfDay];
	for (bNdx=0; bNdx<MAX_BUFFERS; bNdx++) {
		m_curNumTreeVertices[bNdx] = 0;
		m_curNumTreeIndices[bNdx] = 0;
		m_pairedLeafIndices[bNdx] = 0;
		if (curTree >= m_numTrees) {
			break;
		}
		VertexFormatXYZNDUV1 *vb;
		UnsignedShort *ib;
		// Lock the buffers.
	#ifdef USE_STATIC
		DX8IndexBufferClass::WriteLockClass lockIdxBuffer(m_indexTree[bNdx], 0);
		DX8VertexBufferClass::WriteLockClass lockVtxBuffer(m_vertexTree[bNdx], 0);
	#else 
		DX8IndexBufferClass::WriteLockClass lockIdxBuffer(m_indexTree[bNdx], D3DLOCK_DISCARD);
		DX8VertexBufferClass::WriteLockClass lockVtxBuffer(m_vertexTree[bNdx], D3DLOCK_DISCARD);
	#endif
		vb=(VertexFormatXYZNDUV1*)lockVtxBuffer.Get_Vertex_Array();
		ib = lockIdxBuffer.Get_Index_Array();
		// a failed lock - a device that has gone away - hands back nothing to write into
		if (vb == NULL || ib == NULL) {
			DEBUG_LOG(("TREEBUFFER lock failed on buffer %d (vb %d ib %d), %d trees not drawn\n",
				bNdx, vb!=NULL, ib!=NULL, m_numTrees-curTree));
			continue;
		}
		// Add to the index buffer & vertex buffer.
		Vector2 lookAtVector(m_cameraLookAtVector.X, m_cameraLookAtVector.Y);
		lookAtVector.Normalize();
		// We draw from back to front, so we put the indexes in the buffer 
		// from back to front.
		UnsignedShort *curIb = ib;
		// Batched trees share a material. Group the paired cards at the end
		// for one culled colour draw, keeping the shadow casters contiguous.
		std::vector<UnsignedShort> pairedCasters, pairedOther;
		std::vector<unsigned char> motionMask;
		const auto addCasters=[&](Int first,Int count) {
			if (!count) return;
			auto &ranges=m_shadowRanges[bNdx];
			if (!ranges.empty() && ranges.back().first+ranges.back().count==first)
				ranges.back().count+=count;
			else ranges.push_back({first,count});
		};

		VertexFormatXYZNDUV1 *curVb = vb;



		
		for ( ;curTree<m_numTrees;curTree++) {
			Int type = m_trees[curTree].treeType;
			if (type<0) {
				continue; // Deleted tree. [6/9/2003]
			}
			if (!m_trees[curTree].visible) continue;
			Real scale = m_trees[curTree].scale * varietyScale(m_trees[curTree]);	// the drawn size only: tree.scale is saved
#if defined(ZH_RENDERER_SDL_GPU)
			const auto *pose = reaction(m_trees[curTree]);
#endif
			const auto *drift = m_trees[curTree].flood == FloodPhysics::TreeState::Floating
				? FloodPhysics::treePose(m_trees[curTree].drawableID) : nullptr;
			const Bool snowy = m_varietyBaked && standsOnSnow(m_trees[curTree]);
			const Real treeTop = m_treeTypes[m_trees[curTree].treeType].m_bounds.Center.Z
				+ m_treeTypes[m_trees[curTree].treeType].m_bounds.Radius;
			Vector3 loc = m_trees[curTree].location;
			const FoliagePlacement::TreeShade shade(loc.X, loc.Y, m_varietyBaked, m_enhancedTreesBaked);
			Real theSin = m_trees[curTree].sin;
			Real theCos = m_trees[curTree].cos;
			if (type<0 || m_treeTypes[type].m_mesh == 0) {
				continue;
			}

			Bool doVertexLighting = true;

	#if 0 // no dynamic lighting.
			for (pDynamicLightsIterator->First(); !pDynamicLightsIterator->Is_Done(); pDynamicLightsIterator->Next())
			{		
				W3DDynamicLight *pLight = (W3DDynamicLight*)pDynamicLightsIterator->Peek_Obj();
				if (!pLight->isEnabled()) {
					continue; // he is turned off.
				}
				if (CollisionMath::Overlap_Test(m_trees[curTree].bounds, pLight->Get_Bounding_Sphere()) == CollisionMath::OUTSIDE) {
					continue; // this tree is outside of the light's influence.
				}
				doVertexLighting = true;
			}
	#endif
			Vector3 emissive(0.0f,0.0f,0.0f);
			MaterialInfoClass * matInfo = m_treeTypes[type].m_mesh->Get_Material_Info();
			if (matInfo) {
				VertexMaterialClass *vertMat = matInfo->Peek_Vertex_Material(0);
				if (vertMat) {
					vertMat->Get_Emissive(&emissive);
				}
			}
			REF_PTR_RELEASE(matInfo);


			Int startVertex = m_curNumTreeVertices[bNdx];
			Int i;
			int pairedFaces=0;
			auto *model=treeDrawModel(m_trees[curTree],m_treeTypes[type],m_leafMotionBaked,&pairedFaces);
			Int numVertex = model->Get_Vertex_Count();
			Vector3 *pVert = model->Get_Vertex_Array();



			// The shared material already draws ordinary faces two-sided.
			// Skip the reverse indices needed only for individual W3D draws.
			const Int numIndex = pairedFaces ? treeDrawModel(m_trees[curTree],m_treeTypes[type])->Get_Polygon_Count()
				: model->Get_Polygon_Count();
			// A tree that cannot fit even an empty buffer must not block all following trees.
			if (numVertex+2 >= MAX_TREE_VERTEX || 3*numIndex+6 >= MAX_TREE_INDEX) {
				continue;
			}
			if (m_curNumTreeVertices[bNdx]+numVertex+2>= MAX_TREE_VERTEX) {
				DEBUG_LOG(("TREEBUDGET buffer %d full at %d vertices, tree %d of %d\n",
					bNdx, m_curNumTreeVertices[bNdx], curTree, m_numTrees));
				break;
			}
			const TriIndex *pPoly = model->Get_Polygon_Array();
			if (m_curNumTreeIndices[bNdx]+3*numIndex+6 >= MAX_TREE_INDEX) {
				DEBUG_LOG(("TREEBUDGET buffer %d full at %d indices, tree %d of %d\n",
					bNdx, m_curNumTreeIndices[bNdx], curTree, m_numTrees));
				break;
			}
			m_trees[curTree].firstIndex = startVertex;
			m_trees[curTree].bufferNdx = bNdx;

			const Vector2*uvs=model->Get_UV_Array_By_Index(0);
			const auto &leafMask = m_trees[curTree].compact ? m_treeTypes[type].m_canopyLeafMask : m_treeTypes[type].m_leafMask;
			const bool leaves = m_leavesBaked && leafMask.size() == (size_t)numVertex;
			const bool needles = leaves && FoliagePlacement::coniferName(m_treeTypes[type].m_data->m_modelName.str());
			// Alpha sampling can select just one half of a mirrored cutout.
			// Give corresponding corners the same bend, retaining separate lighting.
			const auto *weights=leafMask.data();
			if (pairedFaces) {
				motionMask=leafMask;
				const auto match=[&](int a,int b) { motionMask[a]=motionMask[b]=leafMask[a] || leafMask[b]; };
				for (int f=0; f<pairedFaces; f+=4) {
					match(pPoly[f].I,pPoly[f+2].I);
					match(pPoly[f].J,pPoly[f+2].K);
					match(pPoly[f].K,pPoly[f+2].J);
					match(pPoly[f+1].K,pPoly[f+3].J);
				}
				weights=motionMask.data();
			}
			
			const Vector3*normals = model->Get_Vertex_Normal_Array();
			const unsigned *vecDiffuse = model->Get_Color_Array(0, false);

			UnsignedInt diffuse = 0;
			Real sunExposure = 0;
			if (normals == NULL) {
				doVertexLighting = false;
				Vector3 normal(0.0f,0.0f,1.0f);
				diffuse = doLighting(&normal, objectLighting, &emissive, 0xFFFFFFFF, sunExposure);
			}
	/*
	 *	
			// If we are doing reduced resolution terrain, do reduced
			// poly trees.
			Bool doPanel = (TheGlobalData->m_useHalfHeightMap || TheGlobalData->m_stretchTerrain);

			if (doPanel) {
				if (m_trees[curTree].rotates) {
					theSin = -lookAtVector.X;
					theCos = lookAtVector.Y;
				}
				// panel start is index offset, there are 3 index per triangle.
				if (m_trees[curTree].panelStart/3 + 2 > numIndex) {
					continue; // not enought polygons for the offset.  jba.
				}
				for (j=0; j<6; j++) {
					i = ((Int *)pPoly)[j+m_trees[curTree].panelStart];
					if (m_curNumTreeVertices >= MAX_TREE_VERTEX) 
						break;

					// Update the uv values.  The W3D models each have their own texture, and 
					// we use one texture with all images in one, so we have to change the uvs to 
					// match.
					Real U, V;
					if (type==SHRUB) {
						// shrub texture is tucked in the corner
						U = ((512-64)+uvs[i].U*64.0f)/512.0f;
						V = ((256-64)+uvs[i].V*64.0f)/256.0f;
					} else if (type==FENCE) {
						U = uvs[i].U*0.5f; 
						V = 1.0f + uvs[i].V;		
					} else {
						U = typeOffset+uvs[i].U*0.5f; 
						V = uvs[i].V;		
					}

					curVb->u1 = U;
					curVb->v1 = V/2.0;
					Vector3 vLoc;
					vLoc.X = pVert[i].X*scale*theCos - pVert[i].Y*scale*theSin;
					vLoc.Y = pVert[i].Y*scale*theCos + pVert[i].X*scale*theSin;

					vLoc.X += loc.X;
					vLoc.Y += loc.Y;
					vLoc.Z = loc.Z + pVert[i].Z*scale; 

					curVb->x = vLoc.X;
					curVb->y = vLoc.Y;
					curVb->z = vLoc.Z;	 
					if (doVertexLighting) {
						curVb->diffuse = doLighting(&vLoc, shadeR, shadeG, shadeB, m_trees[curTree].bounds, pDynamicLightsIterator);
					} else {
						curVb->diffuse = diffuse;
					}
					curVb++;
					m_curNumTreeVertices++;
				}

				for (i=0; i<6; i++) {
					if (m_curNumTreeIndices+4 > MAX_TREE_INDEX) 
						break;
					curIb--;
					*curIb = startVertex + i;
					m_curNumTreeIndices++;
				}
			} else {
	 */
			Real Uscale = m_treeTypes[type].m_tileWidth * (Real)TILE_PIXEL_EXTENT / (Real)m_textureWidth;
			Real Vscale = m_treeTypes[type].m_tileWidth * (Real)TILE_PIXEL_EXTENT / (Real)m_textureHeight;
			Real UOffset = m_treeTypes[type].m_textureOrigin.x/(Real)m_textureWidth; 
			Real VOffset = m_treeTypes[type].m_textureOrigin.y/(Real)m_textureHeight; 
			if (m_treeTypes[type].m_halfTile) {
				Uscale *= 0.5f;
				Vscale *= 0.5f;
				VOffset += (TILE_PIXEL_EXTENT/2) / (Real)m_textureHeight;
			}
			for (i=0; i<numVertex; i++) {
				if (m_curNumTreeVertices[bNdx] >= MAX_TREE_VERTEX) 
					break;

				// Update the uv values.  The W3D models each have their own texture, and 
				// we use one texture with all images in one, so we have to change the uvs to 
				// match.
				Real U, V;
				U = uvs[i].U; 
				V = uvs[i].V;	
				
				if (U>1.0f) U=1.0f;
				if (U<0.0f) U=0.0f;
				if (V>1.0f) V=1.0f;
				if (V<0.0f) V=0.0f;

				curVb->u1 = U*Uscale + UOffset;
				curVb->v1 = V*Vscale + VOffset;
				Real x = pVert[i].X;
				Real y = pVert[i].Y;

				
				Vector3 vLoc;
				x += m_treeTypes[type].m_offset.X;
				y += m_treeTypes[type].m_offset.Y;
				vLoc.X = x*scale*theCos - y*scale*theSin;
				vLoc.Y = y*scale*theCos + x*scale*theSin;
				vLoc.Z = pVert[i].Z*scale*varietyHeight(m_trees[curTree]);
				vLoc.Z += m_treeTypes[type].m_offset.Z;

#if defined(ZH_RENDERER_SDL_GPU)
				if (pose) {
					const auto bent = pose->rotate({vLoc.X,vLoc.Y,vLoc.Z});
					vLoc.Set(bent.x,bent.y,bent.z);
				}
#endif
				if (drift) {
					Matrix3D::Transform_Vector(*drift,vLoc,&vLoc);
				} else if (m_trees[curTree].m_toppleState != TOPPLE_UPRIGHT) {
					Matrix3D::Transform_Vector(m_trees[curTree].m_mtx, vLoc, &vLoc);
				} else {
					if (m_trees[curTree].pushAside>0.0f) {
						vLoc.X += pVert[i].Z * m_trees[curTree].pushAside * m_trees[curTree].pushAsideCos * m_treeTypes[type].m_data->m_maxOutwardMovement;
						vLoc.Y += pVert[i].Z * m_trees[curTree].pushAside * m_trees[curTree].pushAsideSin* m_treeTypes[type].m_data->m_maxOutwardMovement;
					}
					vLoc.X += loc.X;
					vLoc.Y += loc.Y;
					vLoc.Z += loc.Z;
				}


				curVb->x = vLoc.X;
				curVb->y = vLoc.Y;
				curVb->z = vLoc.Z;
				curVb->nx = drift ? 0.f : TreeWaterSway::pack(m_trees[curTree].swayType,
					m_trees[curTree].hasWaterForDraw, vLoc.Z, m_trees[curTree].waterHeightForDraw);
				curVb->ny = 1.0f - m_treeTypes[type].m_data->m_darkening*m_trees[curTree].pushAside;
#if defined(ZH_RENDERER_SDL_GPU)
				if (pose) {
					curVb->ny *= pose->shade;
					if (pose->consumed>=0) curVb->nx=0;
				}
#endif
				curVb->nz = drift ? drift->Get_Translation().Z : loc.Z;
				if (doVertexLighting) {
					Vector3 normal(0.0f, 0.0f, 1.0f);
					if (normals) {
						normal.X = normals[i].X*theCos - normals[i].Y*theSin;
						normal.Y = normals[i].Y*theCos + normals[i].X*theSin;
						normal.Z = normals[i].Z;
					}
					UnsignedInt vertexDiffuse;
					if (vecDiffuse) {
						vertexDiffuse = vecDiffuse[i];
					} else {
						vertexDiffuse = 0xffffffff;
					}
					diffuse = doLighting(&normal, objectLighting, &emissive, vertexDiffuse, sunExposure);
				}
				const Real height = (pVert[i].Z - m_treeTypes[type].m_minZ) * m_treeTypes[type].m_invHeight;
				const UnsignedInt lit = m_varietyBaked || m_enhancedTreesBaked ? shade.colour(diffuse, height, sunExposure) : diffuse;
				curVb->diffuse = snowColour(snowy, lit, treeTop > 0.0f ? pVert[i].Z / treeTop : 0.0f);
				if (leaves && weights[i]) {
					curVb->diffuse = FoliagePlacement::Leaves::weights(curVb->diffuse,height,
						sqrtf(x*x+y*y),sunExposure,needles);
				}
				curVb++;
				m_curNumTreeVertices[bNdx]++;
			}

			const bool casts=m_treeTypes[type].m_doShadow || TheGlobalData->m_shadowsForProps;
			if (pairedFaces) {
				auto &indices=casts ? pairedCasters : pairedOther;
				for (i=0; i<pairedFaces; ++i) {
					indices.push_back(startVertex+pPoly[i].I);
					indices.push_back(startVertex+pPoly[i].J);
					indices.push_back(startVertex+pPoly[i].K);
				}
				m_curNumTreeIndices[bNdx]+=3*pairedFaces;
			}
			const Int firstShadowIndex = Int(curIb-ib);
			try {
			for (i=pairedFaces; i<numIndex; i++) {
				if (m_curNumTreeIndices[bNdx]+4 > MAX_TREE_INDEX) 
					break;
				*curIb++ = startVertex + pPoly[i].I;
				*curIb++ = startVertex + pPoly[i].J;
				*curIb++ = startVertex + pPoly[i].K;
				m_curNumTreeIndices[bNdx]+=3;
			}
			IndexBufferExceptionFunc();
			} catch(...) {
				IndexBufferExceptionFunc();
			}
			if (casts) addCasters(firstShadowIndex,Int(curIb-ib)-firstShadowIndex);
		}
		m_pairedLeafIndices[bNdx]=Int(pairedCasters.size()+pairedOther.size());
		addCasters(Int(curIb-ib),Int(pairedCasters.size()));
		curIb=std::copy(pairedCasters.begin(),pairedCasters.end(),curIb);
		curIb=std::copy(pairedOther.begin(),pairedOther.end(),curIb);
		WWASSERT(curIb-ib==m_curNumTreeIndices[bNdx]);
	}
	static const bool profile=std::getenv("ZH_TREE_PROFILE")!=nullptr;
	if (profile) {
		int visible=0, drawn=0, compact=0;
		for (int i=0; i<m_numTrees; ++i) {
			const auto &tree=m_trees[i];
			if (!tree.visible || tree.treeType<0) continue;
			++visible;
			if (tree.bufferNdx>=0) { ++drawn; compact+=tree.compact; }
		}
		std::fprintf(stderr,"[tree-buffer] visible=%d drawn=%d compact=%d\n",visible,drawn,compact);
	}
}
//=============================================================================
// W3DTreeBuffer::updateVertexBuffer
//=============================================================================
/** Writes the trees stepTrees moved into their own slots and nothing else.  It used to lock each
whole buffer, and on Direct3D 11 a static buffer's unlock copies and uploads every byte it locked:
about a megabyte a buffer, four buffers, for one bush a soldier walked through, and in a crowd that
was most passes.  stepTrees lists the trees it moved; each buffer takes one lock over the span its
moved trees cover, so a move is written once, by whichever pass comes first. */
//=============================================================================
void W3DTreeBuffer::updateVertexBuffer(void)
{
	if (!m_indexTree[0] || !m_vertexTree[0] || !m_initialized) {
		return;
	}
	Int lo[MAX_BUFFERS], hi[MAX_BUFFERS];
	Int bNdx;
	for (bNdx=0; bNdx<MAX_BUFFERS; bNdx++) {
		lo[bNdx] = MAX_TREE_VERTEX;
		hi[bNdx] = 0;
	}
	Int kept = 0;
	Int n;
	for (n=0; n<(Int)m_movedTrees.size(); n++) {
		TTree &tree = m_trees[m_movedTrees[n]];
		// Deleted, culled out or left out of the fill: the fill that next takes it in writes it as it
		// stands then.
		if (tree.treeType<0 || !tree.visible || tree.bufferNdx<0) {
			tree.moved = false;
			continue;
		}
		const Int end = tree.firstIndex + treeDrawModel(tree,m_treeTypes[tree.treeType])->Get_Vertex_Count();
		if (tree.firstIndex < lo[tree.bufferNdx]) lo[tree.bufferNdx] = tree.firstIndex;
		if (end > hi[tree.bufferNdx]) hi[tree.bufferNdx] = end;
		m_movedTrees[kept++] = m_movedTrees[n];
	}
	m_movedTrees.resize(kept);

	for (bNdx=0; bNdx<MAX_BUFFERS; bNdx++) {
		if (hi[bNdx] <= lo[bNdx]) {
			continue;
		}
		DX8VertexBufferClass::AppendLockClass lockVtxBuffer(m_vertexTree[bNdx], lo[bNdx], hi[bNdx]-lo[bNdx]);
		VertexFormatXYZNDUV1 *vb = (VertexFormatXYZNDUV1*)lockVtxBuffer.Get_Vertex_Array();
		// The lock fails when the device has gone out from under us: its trees wait for the next pass.
		if (vb == NULL) {
			m_anyPushChanged = true;
			continue;
		}
		for (n=0; n<(Int)m_movedTrees.size(); n++) {
			TTree &tree = m_trees[m_movedTrees[n]];
			if (tree.bufferNdx != bNdx) {
				continue;
			}
			tree.moved = false;
			const Int type = tree.treeType;
			auto *model=treeDrawModel(tree,m_treeTypes[type],m_leafMotionBaked);
			const Int numVertex = model->Get_Vertex_Count();
			const Vector3 *pVert = model->Get_Vertex_Array();
			VertexFormatXYZNDUV1 *curVb = vb + (tree.firstIndex - lo[bNdx]);

#if defined(ZH_RENDERER_SDL_GPU)
			const auto *pose = reaction(tree);
#endif
			const auto *drift = tree.flood == FloodPhysics::TreeState::Floating
				? FloodPhysics::treePose(tree.drawableID) : nullptr;
			const Real scale = tree.scale * varietyScale(tree);	// as the fill drew it
			const Vector3 loc = tree.location;
			const Real theSin = tree.sin;
			const Real theCos = tree.cos;
			for (Int i=0; i<numVertex; i++) {
				Real x = pVert[i].X;
				Real y = pVert[i].Y;

				Vector3 vLoc;
				x += m_treeTypes[type].m_offset.X;
				y += m_treeTypes[type].m_offset.Y;
				vLoc.X = x*scale*theCos - y*scale*theSin;
				vLoc.Y = y*scale*theCos + x*scale*theSin;
				vLoc.Z = pVert[i].Z*scale*varietyHeight(tree);
				vLoc.Z += m_treeTypes[type].m_offset.Z;

#if defined(ZH_RENDERER_SDL_GPU)
				if (pose) {
					const auto bent = pose->rotate({vLoc.X,vLoc.Y,vLoc.Z});
					vLoc.Set(bent.x,bent.y,bent.z);
				}
#endif
				if (drift) {
					Matrix3D::Transform_Vector(*drift,vLoc,&vLoc);
				} else if (tree.m_toppleState != TOPPLE_UPRIGHT) {
					tree.m_mtx.Transform_Vector(tree.m_mtx, vLoc, &vLoc);
				} else {
					if (tree.pushAside>0.0f) {
						vLoc.X += pVert[i].Z * tree.pushAside * tree.pushAsideCos * m_treeTypes[type].m_data->m_maxOutwardMovement;
						vLoc.Y += pVert[i].Z * tree.pushAside * tree.pushAsideSin* m_treeTypes[type].m_data->m_maxOutwardMovement;
					}
					vLoc.X += loc.X;
					vLoc.Y += loc.Y;
					vLoc.Z += loc.Z;
				}

				curVb->x = vLoc.X;
				curVb->y = vLoc.Y;
				curVb->z = vLoc.Z;
				curVb->nx = drift ? 0.f : TreeWaterSway::pack(tree.swayType, tree.hasWaterForDraw,
					vLoc.Z, tree.waterHeightForDraw);
				curVb->ny = 1.0f - m_treeTypes[type].m_data->m_darkening*tree.pushAside;
#if defined(ZH_RENDERER_SDL_GPU)
				if (pose) {
					curVb->ny *= pose->shade;
					if (pose->consumed>=0) curVb->nx=0;
				}
#endif
				curVb->nz = drift ? drift->Get_Translation().Z : loc.Z;
				curVb++;
			}
		}
	}

	// what a failed lock left stays listed
	kept = 0;
	for (n=0; n<(Int)m_movedTrees.size(); n++) {
		if (m_trees[m_movedTrees[n]].moved) {
			m_movedTrees[kept++] = m_movedTrees[n];
		}
	}
	m_movedTrees.resize(kept);
}

//-----------------------------------------------------------------------------
//         Public Functions                                                
//-----------------------------------------------------------------------------

//=============================================================================
// W3DTreeBuffer::~W3DTreeBuffer
//=============================================================================
/** Destructor. Releases w3d assets. */
//=============================================================================
W3DTreeBuffer::~W3DTreeBuffer(void)
{
	freeTreeBuffers();
	REF_PTR_RELEASE(m_treeTexture);
	Int i;
	for (i=0; i<MAX_TYPES; i++) {
		REF_PTR_RELEASE(m_treeTypes[i].m_canopy);
		m_treeTypes[i].m_canopyExtraRadius=0;
		REF_PTR_RELEASE(m_treeTypes[i].m_mesh);
	}
	if (m_shadow) {
		delete m_shadow;
		m_shadow = NULL;
	}
}

//=============================================================================
// W3DTreeBuffer::W3DTreeBuffer
//=============================================================================
/** Constructor. Sets m_initialized to true if it finds the w3d models it needs
for the trees. */
//=============================================================================
W3DTreeBuffer::W3DTreeBuffer(void)
{
	memset(this, sizeof(W3DTreeBuffer), 0);
	m_initialized = false;
	m_lightRefill = false;
	Int i;
	for	(i=0; i<MAX_BUFFERS; i++) {
		m_vertexTree[i] = NULL;
		m_indexTree[i] = NULL;
		m_curNumTreeVertices[i]=0;
		m_curNumTreeIndices[i]=0;
	}
	m_treeTexture = NULL;
	m_dwTreeVertexShader = 0;
	m_dwTreePixelShader = 0;
	// the memset above has its arguments the wrong way round and writes nothing, so anything
	// clearAllTrees releases has to be null before it is called
	m_numModelShadows = 0;
	m_numShadowTextures = 0;
	clearAllTrees();
	allocateTreeBuffers();
	m_initialized = true;
	m_curSwayVersion = -1;
	m_curSwayPeriod = 0;	// no displacement table until the first real breeze sample
	m_lastSwayFrame = 0xffffffff;	// so the first drawTrees always steps
	m_lastTreeStepFrame = 0xffffffff;

	m_shadow = NULL;

}


//=============================================================================
// W3DTreeBuffer::freeTreeBuffers
//=============================================================================
/** Frees the index and vertex buffers. */
//=============================================================================
void W3DTreeBuffer::freeTreeBuffers(void)
{
	Int i;
	for	(i=0; i<MAX_BUFFERS; i++) {
		REF_PTR_RELEASE(m_vertexTree[i]);
		REF_PTR_RELEASE(m_indexTree[i]);
	}
	
	if (m_dwTreePixelShader)
		m_dwTreePixelShader->Release();
	m_dwTreePixelShader = 0;

	if (m_dwTreeVertexShader)
		m_dwTreeVertexShader->Release();
	if (m_treeVertexDeclaration)
	{	m_treeVertexDeclaration->Release();
		m_treeVertexDeclaration=NULL;
	}
	m_dwTreeVertexShader = 0;
}

//=============================================================================
// W3DTreeBuffer::unitMoved
//=============================================================================
/** Check to see if a unit collided with a tree/grass/bush. */
//=============================================================================
void W3DTreeBuffer::unitMoved(Object *unit)
{
	if (unit->isKindOf(KINDOF_IMMOBILE)) {
		// This is the initial positioning of the object, and we don't care. jba. [6/5/2003]
		return;
	}
	Real radius = unit->getGeometryInfo().getMajorRadius();
	if (unit->getGeometryInfo().getGeomType()==GEOMETRY_BOX) {
		if (radius>unit->getGeometryInfo().getMinorRadius()) {
			radius = unit->getGeometryInfo().getMinorRadius();
		}
	}
	// Value to assume for the tree radius.
#define TREE_RADIUS_APPROX 7.0f
	radius += TREE_RADIUS_APPROX;

	Coord3D pos = *unit->getPosition();
	Real x = pos.x-radius;
	Real y = pos.y-radius;
	if (x<m_bounds.lo.x) x = m_bounds.lo.x;
	if (y<m_bounds.lo.y) y = m_bounds.lo.y;
	if (x>m_bounds.hi.x) x = m_bounds.hi.x;
	if (y>m_bounds.hi.y) y = m_bounds.hi.y;
	Int xIndex = REAL_TO_INT_FLOOR ( (x/(m_bounds.hi.x-m_bounds.lo.x)) * (PARTITION_WIDTH_HEIGHT-0.1f) );
	Int yIndex = REAL_TO_INT_FLOOR ( (y/(m_bounds.hi.y-m_bounds.lo.y)) * (PARTITION_WIDTH_HEIGHT-0.1f) );
	DEBUG_ASSERTCRASH(xIndex>=0 && yIndex>=0 && xIndex<PARTITION_WIDTH_HEIGHT && yIndex<PARTITION_WIDTH_HEIGHT, ("Invalid range."));

	x = pos.x+radius;
	y = pos.y+radius;
	if (x<m_bounds.lo.x) x = m_bounds.lo.x;
	if (y<m_bounds.lo.y) y = m_bounds.lo.y;
	if (x>m_bounds.hi.x) x = m_bounds.hi.x;
	if (y>m_bounds.hi.y) y = m_bounds.hi.y;
	Int xMax = REAL_TO_INT_CEIL ( (x/(m_bounds.hi.x-m_bounds.lo.x)) * (PARTITION_WIDTH_HEIGHT-0.1f) );
	Int yMax = REAL_TO_INT_CEIL ( (y/(m_bounds.hi.y-m_bounds.lo.y)) * (PARTITION_WIDTH_HEIGHT-0.1f) );
	DEBUG_ASSERTCRASH(xMax>=0 && yMax>=0 && xMax<=PARTITION_WIDTH_HEIGHT && yMax<=PARTITION_WIDTH_HEIGHT, ("Invalid range."));
	Int i, j;
	for (i=xIndex; i<xMax; i++) {
		for (j=yIndex; j<yMax; j++) {
			Int treeNdx = m_areaPartition[i + PARTITION_WIDTH_HEIGHT*j];
			while (treeNdx != END_OF_PARTITION) {
				// paranoia [7/7/2003]
				if (treeNdx<0 || treeNdx>=m_numTrees) {
					DEBUG_CRASH(("Invalid index."));
					break;
				}
				if (m_trees[treeNdx].treeType<0) {
					treeNdx = m_trees[treeNdx].nextInPartition;
					continue;	//  Tree is deleted. [7/11/2003]
				}
				Coord3D delta;
				delta.set(m_trees[treeNdx].location.X, m_trees[treeNdx].location.Y, m_trees[treeNdx].location.Z );
				delta.sub(&pos);
				if (radius*radius>delta.lengthSqr()) {
					bool canTopple = unit->getCrusherLevel() > 1;
					if (canTopple && m_treeTypes[m_trees[treeNdx].treeType].m_data->m_doTopple) {
						// Give a vector with direction to thing.
						Coord3D toppleVector;
						toppleVector.set(m_trees[treeNdx].location.X, m_trees[treeNdx].location.Y, 0);
						toppleVector.x -= unit->getPosition()->x;
						toppleVector.y -= unit->getPosition()->y;
						applyTopplingForce(m_trees+treeNdx, &toppleVector, 0, W3D_TOPPLE_OPTIONS_NONE);
					} else if (m_treeTypes[m_trees[treeNdx].treeType].m_data->m_framesToMoveOutward>1) {
						pushAsideTree(m_trees[treeNdx].drawableID, &pos, unit->getUnitDirectionVector2D(), unit->getID());
					}
				}
				treeNdx = m_trees[treeNdx].nextInPartition;
			}
		}
	}


}

//=============================================================================
// W3DTreeBuffer::allocateTreeBuffers
//=============================================================================
/** Allocates the index and vertex buffers. */
//=============================================================================
void W3DTreeBuffer::allocateTreeBuffers(void)
{
	Int i;
	for	(i=0; i<MAX_BUFFERS; i++) {
	#ifdef USE_STATIC
		m_vertexTree[i]=NEW_REF(DX8VertexBufferClass,(DX8_FVF_XYZNDUV1,MAX_TREE_VERTEX+4,DX8VertexBufferClass::USAGE_DEFAULT));
		m_indexTree[i]=NEW_REF(DX8IndexBufferClass,(MAX_TREE_INDEX+4, DX8IndexBufferClass::USAGE_DEFAULT));
	#else
		m_vertexTree[i]=NEW_REF(DX8VertexBufferClass,(DX8_FVF_XYZNDUV1,MAX_TREE_VERTEX+4,DX8VertexBufferClass::USAGE_DYNAMIC));
		m_indexTree[i]=NEW_REF(DX8IndexBufferClass,(MAX_TREE_INDEX+4, DX8IndexBufferClass::USAGE_DYNAMIC));
	#endif
		m_curNumTreeVertices[i]=0;
		m_curNumTreeIndices[i]=0;
	}
	// The buffers are new and empty.  After a device reset (BaseHeightMapRenderObjClass's
	// ReAcquireResources) nothing else asks for a refill: with the camera still, no tree changes
	// visibility, so the map stood without its trees and bushes until the view moved.
	m_anythingChanged = true;
	m_sunCullValid = FALSE;

		//shader decleration
	// DX8_FVF_XYZNDUV1
	RenderUInt32 Declaration[] =
	{
		D3DVSD_STREAM( 0 ),
		D3DVSD_REG( 0, D3DVSDT_FLOAT3 ),  // Position
		D3DVSD_REG( 1, D3DVSDT_FLOAT3 ),  // Normal
		D3DVSD_REG( 2, D3DVSDT_D3DCOLOR), // Diffuse color	
		D3DVSD_REG( 7, D3DVSDT_FLOAT2 ),  // Tex coord
		D3DVSD_END()
	};

	RenderResult hr;
	hr = W3DShaderManager::LoadAndCreateD3DVertexShader("shaders\\Trees.vso", &Declaration[0], &m_dwTreeVertexShader, &m_treeVertexDeclaration);
	if (Render_Failed(hr))
		return;

	hr = W3DShaderManager::LoadAndCreateD3DPixelShader("shaders\\Trees.pso", &m_dwTreePixelShader);
	if (Render_Failed(hr))
		return;
}

//=============================================================================
// W3DTreeBuffer::clearAllTrees
//=============================================================================
/** Removes all trees. */
//=============================================================================
void W3DTreeBuffer::clearAllTrees(void)
{
#if defined(ZH_RENDERER_SDL_GPU)
	m_reactions.clear();
	m_reactionFrame = -1;
	m_ashVersion = 0;
	m_animatingReactions = false;
#endif
	Int j;
	for (j=0; j<m_numModelShadows; j++) {
		Int k;
		for (k=0; k<m_modelShadows[j].numMesh; k++) {
			REF_PTR_RELEASE(m_modelShadows[j].mesh[k]);
		}
	}
	m_numModelShadows = 0;
	for (j=0; j<m_numShadowTextures; j++) {
		REF_PTR_RELEASE(m_shadowTextures[j]);
	}
	m_numShadowTextures = 0;

	m_numTrees=0;
	m_alwaysVisibleTrees = -1;
	m_alwaysVertices = 0;
	m_alwaysIndices = 0;
	m_movedTrees.clear();
	m_waterSwayForDraw = FALSE;
	m_treeWaterDirty = TRUE;
	m_bounds.lo.x = m_bounds.lo.y = 0;
	m_bounds.hi.x = m_bounds.hi.y = 1;
	REF_PTR_RELEASE(m_treeTexture);
	m_curNumTreeIndices[0]=0;
	m_anythingChanged = true;
	Int i;
	for (i=0; i<MAX_TYPES; i++) {
		REF_PTR_RELEASE(m_treeTypes[i].m_canopy);
		m_treeTypes[i].m_canopyExtraRadius=0;
		REF_PTR_RELEASE(m_treeTypes[i].m_mesh);
	}
	for (i=0; i<PARTITION_WIDTH_HEIGHT*PARTITION_WIDTH_HEIGHT; i++) {
		m_areaPartition[i] = END_OF_PARTITION;
	}
	m_numTreeTypes = 0;
}

//=============================================================================
// W3DTreeBuffer::removeTree
//=============================================================================
/** Removes a tree.  */
//=============================================================================
void W3DTreeBuffer::removeTree(DrawableID id)
{
#if defined(ZH_RENDERER_SDL_GPU)
	m_reactions.erase((uint32_t)id);
#endif
	Int i;
	for (i=0; i<m_numTrees; i++) {
		if (m_trees[i].drawableID == id) {
			m_trees[i].location = Vector3(0,0,0);
			m_trees[i].treeType = DELETED_TREE_TYPE;
			// Translate the bounding sphere of the model.
			m_trees[i].bounds.Center = Vector3(0,0,0);
			m_trees[i].bounds.Radius = 1;
			m_anythingChanged = true;
		}
	}
}

//=============================================================================
// W3DTreeBuffer::removeTree
//=============================================================================
/** Removes any trees that would be under a building.  */
//=============================================================================
void W3DTreeBuffer::removeTreesForConstruction(const Coord3D* pos, const GeometryInfo& geom, Real angle )
{
	// Just iterate all trees, as even non-collidable ones get removed. jba. [7/11/2003]
	Int i;
	for (i=0; i<m_numTrees; i++) {				// small, height,							radius,									minor radius
		if (m_trees[i].treeType < 0) {
			continue; // already deleted. jba [7/11/2003]
		}
		GeometryInfo info(GEOMETRY_CYLINDER, false, 5*TREE_RADIUS_APPROX, 2*TREE_RADIUS_APPROX, 2*TREE_RADIUS_APPROX);
		Coord3D treePos;
		treePos.set(m_trees[i].location.X, m_trees[i].location.Y, m_trees[i].location.Z);
		if (ThePartitionManager->geomCollidesWithGeom( pos, geom, angle, &treePos, info, 0.0f)) {
			// remove it [7/11/2003]
			m_trees[i].treeType = DELETED_TREE_TYPE;
			m_anythingChanged = true;
		} 
	}
}


//=============================================================================
// W3DTreeBuffer::addTreeTypes
//=============================================================================
/** Adds a type of tree (model & texture). */
//=============================================================================
//
// Every failure below returns -1, which is what addTree's "if (treeType<0)" already reads as "do
// not add this tree".  They used to return 0: a valid index, and when the failing type was the
// first one on the map, an index at a slot whose m_data was still null.  The tree was added anyway
// and put in the area partition, and the first unit to drive within its radius dereferenced that
// null in unitMoved - the access violation at 0x10 (m_framesToMoveOutward) a player hit with the
// base game's W3D.big not loaded, so every tree model on the map was missing.
//=============================================================================
Int W3DTreeBuffer::addTreeType(const W3DTreeDrawModuleData *data)
{
	if (m_numTreeTypes>=MAX_TYPES) {
		DEBUG_CRASH(("Too many kinds of trees in map.  Reduce kinds of trees, or raise tree limit. jba."));
		return -1;
	}
	m_needToUpdateTexture = true;

	m_treeTypes[m_numTreeTypes].m_mesh = NULL;

	RenderObjClass *robj=WW3DAssetManager::Get_Instance()->Create_Render_Obj(data->m_modelName.str());

	if (robj==NULL) {
		DEBUG_CRASH(("Unable to find model for tree %s\n", data->m_modelName.str()));
		return -1;
	}
	AABoxClass box;

	robj->Get_Obj_Space_Bounding_Box(box);
	Vector3 offset(0,0,0);
	if (robj->Class_ID() == RenderObjClass::CLASSID_HLOD) {
		RenderObjClass *hlod = robj;
		robj = hlod->Get_Sub_Object(0);
		// An HLOD with nothing in it answers this with NULL, and the bone transform below read
		// straight off it.  The model comes out of a big file the player supplies, so an empty one
		// is a thing that arrives rather than a thing that cannot happen.
		if (robj==NULL) {
			DEBUG_CRASH(("Tree %s is an empty hierarchy.\n", data->m_modelName.str()));
			REF_PTR_RELEASE(hlod);
			return -1;
		}
		const Matrix3D xfm = robj->Get_Bone_Transform(0);
		xfm.Get_Translation(&offset);
		REF_PTR_RELEASE(hlod);
	}

	if (robj->Class_ID() == RenderObjClass::CLASSID_MESH) {
		m_treeTypes[m_numTreeTypes].m_mesh = (MeshClass*)robj;
	} else {
		// m_mesh takes over the reference Create_Render_Obj (or Get_Sub_Object) handed us; every
		// other class walks out of this function and has to give it back.  A map full of trees the
		// asset manager answers with the wrong class leaked one render object per tree, because
		// addTreeType is called again for every instance of a type that never got added.
		REF_PTR_RELEASE(robj);
	}

	DEBUG_LOG(("TREETYPE %d: %s\n", m_numTreeTypes, data->m_modelName.str()));

	if (m_treeTypes[m_numTreeTypes].m_mesh==NULL) {
		DEBUG_CRASH(("Tree %s is not simple mesh. Tell artist to re-export. Don't Ignore!!!\n", data->m_modelName.str()));
		return -1;
	}

	Int numVertex = m_treeTypes[m_numTreeTypes].m_mesh->Peek_Model()->Get_Vertex_Count();
	Vector3 *pVert = m_treeTypes[m_numTreeTypes].m_mesh->Peek_Model()->Get_Vertex_Array();

	// Use the actual crown height. A bounding sphere overestimates it on wide palms.
	Real low = numVertex ? pVert[0].Z : 0, high = low;
	for (Int i = 1; i < numVertex; ++i) {
		low = min(low, pVert[i].Z);
		high = max(high, pVert[i].Z);
	}
	m_treeTypes[m_numTreeTypes].m_minZ = low;
	m_treeTypes[m_numTreeTypes].m_invHeight = high > low ? 1.f / (high - low) : 0.f;

	const Matrix3D xfm = m_treeTypes[m_numTreeTypes].m_mesh->Get_Transform();
	SphereClass bounds(pVert, numVertex);
	bounds.Center += offset;
	m_treeTypes[m_numTreeTypes].m_bounds = bounds;
	m_treeTypes[m_numTreeTypes].m_textureOrigin.x = 0;
	m_treeTypes[m_numTreeTypes].m_textureOrigin.y = 0;
	m_treeTypes[m_numTreeTypes].m_data = data;
	m_treeTypes[m_numTreeTypes].m_offset = offset;
	m_treeTypes[m_numTreeTypes].m_shadowSize = (box.Extent.X + box.Extent.Y); // Average extent * 2. jba.
	m_treeTypes[m_numTreeTypes].m_doShadow = data->m_doShadow;
	m_numTreeTypes++;
	return m_numTreeTypes-1;
}

//=============================================================================
// W3DTreeBuffer::addTree
//=============================================================================
/** Adds a tree.  Name is the W3D model name, supported models are
ALPINE, DECIDUOUS and SHRUB. */
//=============================================================================
void W3DTreeBuffer::addTree(DrawableID id, Coord3D location, Real scale, Real angle,
								Real randomScaleAmount, const W3DTreeDrawModuleData *data)
{
	if (m_numTrees >= MAX_TREES) {
		return;
	}
	if (!m_initialized) {
		return;
	}
	Real randomScale = GameClientRandomValueReal( 1.0f - randomScaleAmount, 1.0f+ randomScaleAmount );
	if (randomScaleAmount>0.0f) {
		// Randomizes the scale and orientation of trees.
		scale *= randomScale;
	}
	//
	// swayType is a vertex shader constant index counted from c8, and c8 itself is the all-zero
	// "no sway" slot - the ten real ones are c9 to c18.  So the range is 1..MAX_SWAY_TYPES, which
	// is what updateSway rolls when the breeze changes; this one rolled 0..MAX_SWAY_TYPES-1, and a
	// tree that drew a zero stood perfectly still.  One tree in ten, until the next breeze change.
	//
	const Int swayType = 1+GameClientRandomValue(0, MAX_SWAY_TYPES-1);
	insertTree(id, location, scale, angle, swayType, data, TRUE);
}

//=============================================================================
// W3DTreeBuffer::addSceneryTree
//=============================================================================
/** A tree the terrain skirt stands past the map's edge: no drawable, never pushed, toppled or saved,
its sway given rather than rolled.  FALSE once the buffer or, drawn whole, its vertex budget is full,
or the type would not load. */
//=============================================================================
Bool W3DTreeBuffer::addSceneryTree(Coord3D location, Real scale, Real angle, Int swayType,
	const W3DTreeDrawModuleData *data)
{
	if (m_numTrees >= MAX_TREES || !m_initialized || data == NULL) {
		return FALSE;
	}
	const Int tree = insertTree(INVALID_DRAWABLE_ID, location, scale, angle,
		1 + (swayType % MAX_SWAY_TYPES + MAX_SWAY_TYPES) % MAX_SWAY_TYPES, data, FALSE);
	if (tree < 0) {
		return FALSE;
	}
	if (m_alwaysVisible) {
		// every tree goes in the buffers at once, so they have to hold them all, a buffer kept spare
		// for what each buffer's last break wastes
		const MeshModelClass *model = m_treeTypes[m_trees[tree].treeType].m_mesh->Peek_Model();
		const Int vertices = model->Get_Vertex_Count(), indices = 3*model->Get_Polygon_Count();
		if (m_alwaysVertices + vertices > (MAX_BUFFERS-1)*MAX_TREE_VERTEX
			|| m_alwaysIndices + indices > (MAX_BUFFERS-1)*MAX_TREE_INDEX) {
			m_numTrees--;
			return FALSE;
		}
		m_alwaysVertices += vertices;
		m_alwaysIndices += indices;
		// in now: the cull that would set it runs only on a sun pass or a camera move
		m_trees[tree].visible = true;
		m_anythingChanged = true;
	}
	return TRUE;
}

const W3DTreeDrawModuleData *W3DTreeBuffer::getTreeData(Int i, Vector3 *location) const
{
	if (i < 0 || i >= m_numTrees || m_trees[i].treeType < 0 || m_trees[i].m_toppleState != TOPPLE_UPRIGHT) {
		return NULL;
	}
	*location = m_trees[i].location;
	return m_treeTypes[m_trees[i].treeType].m_data;
}

Int W3DTreeBuffer::insertTree(DrawableID id, Coord3D location, Real scale, Real angle, Int swayType,
	const W3DTreeDrawModuleData *data, Bool partition)
{
	Int treeType = DELETED_TREE_TYPE;
	Int i;
	for (i=0; i<m_numTreeTypes; i++) {
		if (m_treeTypes[i].m_data->m_modelName.compareNoCase(data->m_modelName)==0 && 
				m_treeTypes[i].m_data->m_textureName.compareNoCase(data->m_textureName)==0) {
			treeType = i;
			break;
		}
	}
	if (treeType<0) {
		treeType = addTreeType(data);
		if (treeType<0) {
			return -1;
		}
		m_needToUpdateTexture = true;
	}
	if (partition && (data->m_framesToMoveOutward > 2 || data->m_doTopple)) {
		// Trees/grass that topples or gets pushed aside (outward) gets put in the area partition. jba [7/7/2003]
		Short bucket = getPartitionBucket(location);
		m_trees[m_numTrees].nextInPartition = m_areaPartition[bucket];
		m_areaPartition[bucket] = m_numTrees;
	} else {
		m_trees[m_numTrees].nextInPartition = END_OF_PARTITION;
	}

	m_trees[m_numTrees].sin = WWMath::Sin(angle);
	m_trees[m_numTrees].cos = WWMath::Cos(angle);
	m_trees[m_numTrees].scale = scale;
	m_trees[m_numTrees].location = Vector3(location.x, location.y, location.z);
	m_trees[m_numTrees].treeType = treeType;
	// Translate the bounding sphere of the model.
	m_trees[m_numTrees].bounds = m_treeTypes[treeType].m_bounds;
	m_trees[m_numTrees].bounds.Center *= m_trees[m_numTrees].scale;
	m_trees[m_numTrees].bounds.Radius *= m_trees[m_numTrees].scale;
	m_trees[m_numTrees].bounds.Center += m_trees[m_numTrees].location;
	// Initially set it invisible.  cull will update it's visiblity flag.
	m_trees[m_numTrees].visible = false;
	m_trees[m_numTrees].drawableID = id;

	m_trees[m_numTrees].sunOnly = false;
	m_trees[m_numTrees].compact = false;
	m_trees[m_numTrees].firstIndex = 0;
	m_trees[m_numTrees].bufferNdx = -1;
	m_trees[m_numTrees].moved = false;
	m_trees[m_numTrees].flood = FloodPhysics::TreeState::Standing;
	m_trees[m_numTrees].swayType = swayType;
	m_trees[m_numTrees].hasWaterForDraw = FALSE;
	m_trees[m_numTrees].waterHeightForDraw = 0.0f;
	m_treeWaterDirty = TRUE;
	m_trees[m_numTrees].pushAside = 0;
	m_trees[m_numTrees].lastFrameUpdated = 0;
	m_trees[m_numTrees].pushAsideSource = INVALID_ID;
	m_trees[m_numTrees].pushAsideDelta = 0;
	m_trees[m_numTrees].pushAsideCos = 1;
	m_trees[m_numTrees].pushAsideSin = 1;
	m_trees[m_numTrees].m_toppleState = TOPPLE_UPRIGHT;
	m_trees[m_numTrees].snowState = -1;
	return m_numTrees++;
}

//=============================================================================
// W3DTreeBuffer::updateTreePosition
//=============================================================================
/** Updates a tree's position */
//=============================================================================
Bool W3DTreeBuffer::updateTreePosition(DrawableID id, Coord3D location, Real angle)
{
	Int i;
	for (i=0; i<m_numTrees; i++) {
		if (m_trees[i].drawableID == id) {
			m_trees[i].location = Vector3(location.x, location.y, location.z);
			m_trees[i].sin = WWMath::Sin(angle);
			m_trees[i].cos = WWMath::Cos(angle);
			// Translate the bounding sphere of the model.
			m_trees[i].bounds = m_treeTypes[m_trees[i].treeType].m_bounds;
			m_trees[i].bounds.Center *= m_trees[i].scale;
			m_trees[i].bounds.Radius *= m_trees[i].scale;
			m_trees[i].bounds.Center += m_trees[i].location;
			m_anythingChanged = true;
			m_treeWaterDirty = TRUE;
			return true;
		}
	}
	return false;
}

//=============================================================================
// W3DTreeBuffer::pushAsideTree
//=============================================================================
/** Push sideways tree or grass. */
//=============================================================================
void W3DTreeBuffer::pushAsideTree(DrawableID id, const Coord3D *pusherPos, 
																	const Coord3D *pusherDirection, ObjectID pusherID )
{
	Int i;
	for (i=0; i<m_numTrees; i++) {
		if (m_trees[i].drawableID == id) {
			UnsignedInt lastFrame = m_trees[i].lastFrameUpdated;
			m_trees[i].lastFrameUpdated = TheGameLogic->getFrame();
			if(m_trees[i].pushAsideSource == pusherID) {
				if (m_trees[i].lastFrameUpdated - lastFrame < ConvertRetailFrames(3u))
					return; // already pushing. [5/28/2003]
			}

			if(m_trees[i].pushAside != 0.0f) {
				return; // already pushing. [5/28/2003]
			}
			m_trees[i].pushAsideSource = pusherID;
			Coord3D delta;
			delta.set(m_trees[i].location.X, m_trees[i].location.Y, m_trees[i].location.Z);
			delta.sub(pusherPos);

			if (pusherDirection->x*delta.y - pusherDirection->y*delta.x > 0.0f) {
				m_trees[i].pushAsideCos = -pusherDirection->y;
				m_trees[i].pushAsideSin = pusherDirection->x;
			} else {
				m_trees[i].pushAsideCos = pusherDirection->y;
				m_trees[i].pushAsideSin = -pusherDirection->x;
			}
			m_anyPushChanged = true;
			m_trees[i].pushAsideDelta = 1.0f/(Real)m_treeTypes[m_trees[i].treeType].m_data->m_framesToMoveOutward;
		}
	}
}

//=============================================================================
// W3DTreeBuffer::addShadowTexture
//=============================================================================
/** Finds this texture in the shadow list, adding it if it is new.  The list is what the shadow pass
batches by: every palm on the map is two meshes and two textures, so a hundred of them cost two
draw calls and not two hundred. */
//=============================================================================
Int W3DTreeBuffer::addShadowTexture(TextureClass *tex)
{
	Int i;
	for (i=0; i<m_numShadowTextures; i++) {
		if (m_shadowTextures[i] == tex) {
			return i;
		}
	}
	if (m_numShadowTextures >= MAX_SHADOW_TEXTURES) {
		return -1;
	}
	m_shadowTextures[m_numShadowTextures] = NULL;
	REF_PTR_SET(m_shadowTextures[m_numShadowTextures], tex);
	return m_numShadowTextures++;
}

//=============================================================================
// W3DTreeBuffer::addModelShadow
//=============================================================================
/** Takes over the shadow of a tree the map placed as a real object.  The meshes are held with a
reference and their world transforms copied, because these things never move; the drawable can die
without leaving anything dangling here, and removeModelShadow is what actually forgets it.

Returns FALSE when there is nothing usable, and the caller then leaves the model with the round
decal the template asked for. */
//=============================================================================
Bool W3DTreeBuffer::addModelShadow(DrawableID id, RenderObjClass *robj)
{
	if (!m_initialized || robj == NULL || m_numModelShadows >= MAX_MODEL_SHADOWS) {
		return false;
	}

	TModelShadow &ms = m_modelShadows[m_numModelShadows];
	ms.drawableID = id;
	ms.numMesh = 0;
	ms.visible = false;

	// the top LOD is the model as it stands closest to the camera, which is the shape worth casting
	// (W3D keeps its levels coarsest first)
	Int subCount = 1;
	Int top = 0;
	Bool isHLod = robj->Class_ID() == RenderObjClass::CLASSID_HLOD;
	if (isHLod) {
		top = ((HLodClass *)robj)->Get_LOD_Count() - 1;
		subCount = ((HLodClass *)robj)->Get_Lod_Model_Count(top);
	}

	Int i;
	for (i=0; i<subCount && ms.numMesh<4; i++) {
		RenderObjClass *sub = isHLod ? ((HLodClass *)robj)->Peek_Lod_Model(top, i) : robj;
		if (sub == NULL || sub->Class_ID() != RenderObjClass::CLASSID_MESH) {
			continue;
		}
		MeshClass *mesh = (MeshClass *)sub;
		//a skinned mesh is deformed by its bones every frame and its vertex array is not where it
		//stands; nothing that casts one of these shadows is animated, so skip it rather than
		//lay the bind pose on the ground
		if (mesh->Peek_Model() == NULL || mesh->Peek_Model()->Get_Flag(MeshGeometryClass::SKIN)) {
			continue;
		}
		if (mesh->Peek_Model()->Get_Vertex_Count() < 3) {
			continue;
		}

		TextureClass *tex = NULL;
		MaterialInfoClass *matInfo = mesh->Get_Material_Info();
		if (matInfo) {
			if (matInfo->Texture_Count() > 0) {
				tex = matInfo->Peek_Texture(0);
			}
			REF_PTR_RELEASE(matInfo);
		}
		//no texture means no alpha, and the shape of a leafy sheet is entirely in its alpha
		if (tex == NULL) {
			continue;
		}
		Int texNdx = addShadowTexture(tex);
		if (texNdx < 0) {
			continue;
		}

		ms.mesh[ms.numMesh] = NULL;
		REF_PTR_SET(ms.mesh[ms.numMesh], mesh);
		ms.texNdx[ms.numMesh] = texNdx;
		ms.numMesh++;
	}

	if (ms.numMesh == 0) {
		return false;
	}

	//
	// No transform and no position are read here.  This runs while the drawable is being built, and
	// the object is not standing anywhere yet: the render object still reports its object-space
	// bounds around the origin.  The meshes are held with a reference, so where they stand is asked
	// of them every frame instead.
	//
	ms.baseZ = 0.0f;
	ms.visible = false;
	m_numModelShadows++;
	return true;
}

//=============================================================================
// W3DTreeBuffer::removeModelShadow
//=============================================================================
/** Forgets a model shadow.  The list is packed by moving the last entry into the hole, since
nothing here cares what order they are in. */
//=============================================================================
void W3DTreeBuffer::removeModelShadow(DrawableID id)
{
	Int i;
	for (i=0; i<m_numModelShadows; i++) {
		if (m_modelShadows[i].drawableID != id) {
			continue;
		}
		Int k;
		for (k=0; k<m_modelShadows[i].numMesh; k++) {
			REF_PTR_RELEASE(m_modelShadows[i].mesh[k]);
		}
		m_numModelShadows--;
		if (i != m_numModelShadows) {
			m_modelShadows[i] = m_modelShadows[m_numModelShadows];
		}
		m_modelShadows[m_numModelShadows].numMesh = 0;
		return;
	}
}

//=============================================================================
// W3DTreeBuffer::drawModelShadows
//=============================================================================
/** Lays the object trees' triangles on the ground, the same way the batched trees are laid: every
vertex slides along the sun by its own height and drops to the model's base.  These are done on the
CPU rather than in Trees.vso because they are not in the tree vertex buffer and there are few of
them on screen at once - a palm is forty vertices.

Colour comes from the vertex, not the texture, so the ground gets shade and not a picture of a
palm; alpha comes from the texture, so the gaps between the fronds are gaps in the shadow. */
//=============================================================================
Int W3DTreeBuffer::drawModelShadowCasters(RenderInfoClass &sunInfo, const SunShadowCasterCull &cull)
{
	Int drawn = 0;
	for (Int i=0; i<m_numModelShadows; ++i) {
		TModelShadow &model = m_modelShadows[i];
		if (FloodPhysics::masksSource(model.drawableID)) continue;
		Bool cast = FALSE;
		for (Int k=0; k<model.numMesh; ++k) {
			MeshClass *mesh = model.mesh[k];
			if (mesh->Is_Not_Hidden_At_All() && !sunInfo.Camera.Cull_Sphere(mesh->Get_Bounding_Sphere())
				&& cull.Visible(mesh->Get_Bounding_Sphere())) {
				mesh->Render(sunInfo);
				cast = TRUE;
			}
		}
		if (cast) ++drawn;
	}
	return drawn;
}

void W3DTreeBuffer::drawModelShadows(CameraClass *camera, Real stretchX, Real stretchY)
{
	if (m_numModelShadows == 0 || m_numShadowTextures == 0) {
		return;
	}

	Int i, t;
	Int numVisible = 0;
	for (i=0; i<m_numModelShadows; i++) {
		TModelShadow &ms = m_modelShadows[i];
		ms.visible = false;
		if (FloodPhysics::masksSource(ms.drawableID)) continue;
		ms.baseZ = 0.0f;
		Int k;
		for (k=0; k<ms.numMesh; k++) {
			//the meshes are where the object stands now, which is the only place this is known.  The
			//cached box never asks whether the transform moved: a sub-mesh takes its HLod's transform
			//only when something validates it, and a palm placed after a draw had already cached its
			//box at the origin kept that box, and its shadow stayed culled, for the whole match
			ms.mesh[k]->Get_Transform();
			const AABoxClass &box = ms.mesh[k]->Get_Bounding_Box();
			Real bottom = box.Center.Z - box.Extent.Z;
			if (k == 0 || bottom < ms.baseZ) {
				ms.baseZ = bottom;
			}
			if (!ms.visible && (camera == NULL || !camera->Cull_Sphere(ms.mesh[k]->Get_Bounding_Sphere()))) {
				ms.visible = true;
			}
		}
		//and when its shadow can reach the screen, not only its trunk: one standing just past the edge
		//lays its shadow in view, and culling by the trunk took that out all at once
		for (k=0; k<ms.numMesh && !ms.visible; k++) {
			ms.visible = shadowCanReachView(camera->Get_Frustum(), ms.mesh[k]->Get_Bounding_Sphere(), ms.baseZ,
				stretchX, stretchY);
		}
		if (ms.visible) {
			numVisible++;
		}
	}
	if (numVisible == 0) {
		return;
	}

	const UnsignedInt shadowDiffuse = (UnsignedInt)TREE_SHADOW_ALPHA << 24;

	//
	// The world transform is the caller's, the terrain's own, and it is left alone: these vertices
	// are built in world space exactly like the batched trees', which lean on the same thing.
	// Setting an identity here would hand the tree pass below the wrong matrix, since it reads the
	// world transform back out of the device to build its own.
	//
	VertexMaterialClass *vmat = VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);
	DX8Wrapper::Set_Shader(modelShadowShader);
	DX8Wrapper::Set_Texture(1, NULL);

	// The projected shadow blends both windings. Use the selected canopy
	// without the extra reverse faces of a culled leaf colour draw.
	for (t=0; t<m_numShadowTextures; t++) {
		// Keep the existing per-texture vertex budget. Dense meshes can need more
		// than one dynamic index buffer even when their vertices fit comfortably.
		Int numVertex = 0;
		for (i=0; i<m_numModelShadows; i++) {
			if (!m_modelShadows[i].visible) {
				continue;
			}
			Int k;
			for (k=0; k<m_modelShadows[i].numMesh; k++) {
				if (m_modelShadows[i].texNdx[k] != t) {
					continue;
				}
				MeshModelClass *model = m_modelShadows[i].mesh[k]->Peek_Detail_Model();
				if (numVertex + model->Get_Vertex_Count() > MAX_SHADOW_BATCH_VERTEX) {
					continue;
				}
				numVertex += model->Get_Vertex_Count();
			}
		}
		if (numVertex == 0) {
			continue;
		}

		//DynamicVBAccessClass hands out one format and one only, and asserts on it in a debug build;
		//in Release a mismatch is silent and every vertex comes out of the buffer at the wrong stride
		DynamicVBAccessClass vbAccess(BUFFER_TYPE_DYNAMIC_DX8, DX8_FVF_XYZNDUV2, numVertex);
		MeshModelClass *parts[MAX_SHADOW_BATCH_VERTEX / 3];
		Int partCount = 0;
		unsigned long long remaining = 0;
		{
			DynamicVBAccessClass::WriteLockClass vbLock(&vbAccess);
			VertexFormatXYZNDUV2 *vb = vbLock.Get_Formatted_Vertex_Array();
			if (vb == NULL) {
				continue;
			}

			Int curVertex = 0;
			for (i=0; i<m_numModelShadows; i++) {
				if (!m_modelShadows[i].visible) {
					continue;
				}
				Int k;
				for (k=0; k<m_modelShadows[i].numMesh; k++) {
					if (m_modelShadows[i].texNdx[k] != t) {
						continue;
					}
					MeshModelClass *model = m_modelShadows[i].mesh[k]->Peek_Detail_Model();
					Int meshVerts = model->Get_Vertex_Count();
					Int meshPolys = model->Get_Polygon_Count();
					if (meshVerts < 3 || meshPolys <= 0 || curVertex + meshVerts > numVertex) {
						continue;
					}
					const Vector3 *pVert = model->Get_Vertex_Array();
					const Vector2 *uvs = model->Get_UV_Array_By_Index(0);
					const TriIndex *pPoly = model->Get_Polygon_Array();
					if (pVert == NULL || uvs == NULL || pPoly == NULL) {
						continue;
					}
					const Matrix3D &xform = m_modelShadows[i].mesh[k]->Get_Transform();
					Real baseZ = m_modelShadows[i].baseZ;

					Int v;
					for (v=0; v<meshVerts; v++) {
						Vector3 world;
						Matrix3D::Transform_Vector(xform, pVert[v], &world);
						Real height = world.Z - baseZ;
						if (height < 0.0f) {
							height = 0.0f;
						}
						Real landX = world.X + height*stretchX;
						Real landY = world.Y + height*stretchY;
						//
						// The batched trees lie on a flat plane at the tree's own base, and on a
						// slope half of that plane ends up under the ground.  Here the vertices are
						// being built one at a time on the CPU anyway, so each one can ask the
						// terrain how high it is where it lands, and the shadow follows the hill.
						//
						Real groundZ = TheTerrainRenderObject != NULL
														? TheTerrainRenderObject->getHeightMapHeight(landX, landY, NULL)
														: baseZ;
						vb[curVertex].x = landX;
						vb[curVertex].y = landY;
						vb[curVertex].z = groundZ + TREE_SHADOW_LIFT;
						vb[curVertex].nx = 0.0f;
						vb[curVertex].ny = 0.0f;
						vb[curVertex].nz = 1.0f;
						vb[curVertex].diffuse = shadowDiffuse;
						vb[curVertex].u1 = uvs[v].U;
						vb[curVertex].v1 = uvs[v].V;
						vb[curVertex].u2 = 0.0f;
						vb[curVertex].v2 = 0.0f;
						curVertex++;
					}
					parts[partCount++] = model;
					remaining += meshPolys;
				}
			}
			numVertex = curVertex;
		}
		if (!remaining) {
			continue;
		}

		DX8Wrapper::Set_Texture(0, m_shadowTextures[t]);
		DX8Wrapper::Set_Vertex_Buffer(vbAccess);
		Int part = 0, face = 0, startVertex = 0;
		while (remaining) {
			const Int triangles = (Int)(std::min)(remaining, USHRT_MAX / 3ull);
			DynamicIBAccessClass ibAccess(BUFFER_TYPE_DYNAMIC_DX8, (UnsignedShort)(3 * triangles));
			{
				DynamicIBAccessClass::WriteLockClass ibLock(&ibAccess);
				UnsignedShort *ib = ibLock.Get_Index_Array();
				if (!ib) break;
				Int left = triangles;
				while (left) {
					auto *model = parts[part];
					const Int count = (std::min)(left, model->Get_Polygon_Count() - face);
					const TriIndex *polys = model->Get_Polygon_Array() + face;
					for (Int p=0; p<count; ++p) {
						*ib++ = startVertex + polys[p].I;
						*ib++ = startVertex + polys[p].J;
						*ib++ = startVertex + polys[p].K;
					}
					left -= count;
					face += count;
					if (face == model->Get_Polygon_Count()) {
						startVertex += model->Get_Vertex_Count();
						++part;
						face = 0;
					}
				}
			}
			DX8Wrapper::Set_Index_Buffer(ibAccess, 0);
			DX8Wrapper::Draw_Triangles(0, triangles, 0, numVertex);
			remaining -= triangles;
		}
	}

	DX8Wrapper::Invalidate_Cached_Render_States();
}

//=============================================================================
// W3DTreeBuffer::drawTreeBuffers
//=============================================================================
/** Draws every buffer that has anything in it, either as the trees themselves or, with the vertex
shader's constants set to flatten them, as their shadows.  The vertex and index buffers are the
same ones both times - a tree's shadow is that tree's triangles. */
//=============================================================================
void W3DTreeBuffer::drawTreeBuffers(Bool shadowPass, Bool sunPass)
{
	LPDIRECT3DDEVICE9 dev = DX8Wrapper::_Get_D3D_Device();
	if (!dev) {
		return;
	}
	Int bNdx;
	for (bNdx=0;bNdx<MAX_BUFFERS; bNdx++) {
		if (m_curNumTreeIndices[bNdx]==0) {
			break;
		}
		DX8Wrapper::Set_Index_Buffer(m_indexTree[bNdx],0);
		DX8Wrapper::Set_Vertex_Buffer(m_vertexTree[bNdx]);
		// Render the waving grass
		DX8Wrapper::Apply_Render_State_Changes();
		if (m_dwTreeVertexShader) {
			// D3D8 carried the vertex declaration beside the shader and SetVertexShader bound
			// both.  D3D9 split them, and a shader whose dcl_ inputs have no matching element in
			// whatever declaration is currently bound reads zero out of them.  The FVF the vertex
			// buffer sets has no blend weight and no blend indices, which is where Trees.vso keeps
			// the tree's base height, its sway type and its lit colour: without this the trees draw
			// unswayed and black, their shadows draw unflattened on top of them, and the buffer,
			// the draw call and the matrix all look right while it happens.
			dev->SetVertexDeclaration(m_treeVertexDeclaration);
			DX8Wrapper::Set_Vertex_Shader(m_dwTreeVertexShader);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXCOORDINDEX, 0);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXCOORDINDEX, 1);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
		}
		if (shadowPass) {
			//
			// A shadow has no colour of its own: the texture says where a leaf is, the texture
			// factor says how dark to paint the ground there.  Taking the colour from the vertices
			// instead would paint the tree's own lit greens flat on the grass.
			//
			// These go in behind DX8Wrapper's back, the way the shroud stage above does, so the
			// caller ends drawing with Invalidate_Cached_Render_States.
			//
			DX8Wrapper::Set_DX8_Render_State(D3DRS_TEXTUREFACTOR, (D3DCOLOR)(TREE_SHADOW_ALPHA<<24));
			//
			// ShaderClass sets the alpha test to 0x60 for the tree pass, where alpha comes straight
			// off the texture.  Here it is that alpha scaled down to the shadow's own opacity, so
			// every pixel in the crown would fail the same test and the shadow would be nothing at
			// all.  Test near zero instead: what is being rejected is the gaps between leaves.
			//
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAREF, TREE_SHADOW_ALPHAREF);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ALPHAARG2, D3DTA_TFACTOR);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
		}
		if (sunPass) {
			for (const ShadowRange &range : m_shadowRanges[bNdx])
				DX8Wrapper::Draw_Triangles(range.first, range.count/3, 0, m_curNumTreeVertices[bNdx]);
		} else if (!shadowPass && m_pairedLeafIndices[bNdx]) {
			const Int first=m_curNumTreeIndices[bNdx]-m_pairedLeafIndices[bNdx];
			if (first) DX8Wrapper::Draw_Triangles(0,first/3,0,m_curNumTreeVertices[bNdx]);
			DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE,
				ShaderClass::Is_Backface_Culling_Inverted() ? D3DCULL_CCW : D3DCULL_CW);
			DX8Wrapper::Draw_Triangles(first,m_pairedLeafIndices[bNdx]/3,0,m_curNumTreeVertices[bNdx]);
			DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE,D3DCULL_NONE);
		} else {
			DX8Wrapper::Draw_Triangles(0, m_curNumTreeIndices[bNdx]/3, 0, m_curNumTreeVertices[bNdx]);
		}
	}
	if (shadowPass) {
		DX8Wrapper::Invalidate_Cached_Render_States();
	}
}

DECLARE_PERF_TIMER(Tree_Render)

//=============================================================================
// W3DTreeBuffer::drawTrees
//=============================================================================
/** Draws the trees.  Uses camera to cull. */
//=============================================================================
//-------------------------------------------------------------------------------------------------
/** Update pushed aside and toppling trees, once a logic frame like the sway: the push and sink
	counts are logic frames, and the topple's speeds were converted to them.  Run every render pass,
	they went as much faster as the picture rate was over the logic's.  Called at the render's sync
	point rather than from drawTrees: a toppling tree asks the partition whether the drawn player sees
	its cell, and its bounce plays an effect (LOGIC-THREAD.md phase 3). */
//-------------------------------------------------------------------------------------------------
#if defined(ZH_RENDERER_SDL_GPU)
const veg::TreeReaction *W3DTreeBuffer::reaction(const TTree &tree) const
{
	if (tree.flood != FloodPhysics::TreeState::Standing || tree.m_toppleState != TOPPLE_UPRIGHT || m_reactions.empty()) return nullptr;
	const auto found = m_reactions.find((uint32_t)tree.drawableID);
	return found == m_reactions.end() ? nullptr : &found->second;
}

void W3DTreeBuffer::captureReactions(veg::Motion &motion) const
{
	if (motion.observer!=m_observer) return;
	for (const auto &entry:m_reactions) {
		// Permanent ash restores fully consumed trees, even in older saves.
		if (!entry.second.gone(motion.tick)) motion.trees.push_back(entry);
	}
	std::sort(motion.trees.begin(),motion.trees.end(),
		[](const auto &a,const auto &b) { return a.first<b.first; });
}

// Effects that have already passed the viewer's shroud check. A real fallen
// tree, its sink timing, sound, particles and snapshot are always left alone.
void W3DTreeBuffer::reactToVegetation(veg::Battlefield *field,const veg::Motion *resume)
{
	if (!field || resume || field->observer != m_observer || field->tick < m_reactionFrame) {
		if (!m_reactions.empty()) m_anythingChanged = true;
		m_reactions.clear();
		m_reactionFrame = -1;
		m_ashVersion = 0;
		m_animatingReactions = false;
		if (!field) return;
		m_observer = field->observer;
	}
	const int now = field->tick;
	const auto clock = field->clock;
	if (now == m_reactionFrame) return;
	field->treeFires.clear();
	const int previous = resume ? resume->tick : m_reactionFrame;
	m_reactionFrame = now;
	const auto previousAsh = m_ashVersion;
	const bool newAsh = previousAsh != field->surface.ashVersion;
	if (!resume && !field->hasWaves() && field->contacts.empty() && !newAsh && !m_animatingReactions) return;
	m_ashVersion = field->surface.ashVersion;
	m_animatingReactions = false;
	for (Int i=0; i<m_numTrees; ++i) {
		TTree &tree = m_trees[i];
		if (tree.treeType < 0 || tree.drawableID == INVALID_DRAWABLE_ID) continue;
		const auto id = (uint32_t)tree.drawableID;
		if (tree.m_toppleState != TOPPLE_UPRIGHT) {
			m_reactions.erase(id);
			continue;
		}
		if (resume) {
			// Buffer slots change when trees are sorted or recreated on load.
			// Rebuild the pose only on the surviving, upright drawable.
			const auto it = std::lower_bound(resume->trees.begin(),resume->trees.end(),id,
				[](const auto &entry,unsigned key) { return entry.first<key; });
			if (it!=resume->trees.end() && it->first==id) {
				auto &pose=m_reactions[id];
				pose=it->second;
				pose.step(previous,clock);
				m_anythingChanged=true;
			}
		}
		const veg::Vec root{tree.location.X,tree.location.Y,tree.location.Z};
		if (newAsh && !tree.hasWaterForDraw && field->surface.consumesTree(root)) {
			auto &pose = m_reactions[id];
			if (pose.consumed<0)
				pose.consumed = previous<0 || resume ? now : field->treeConsumptionTick(root,previousAsh);
		}
		const auto visible = [&]() {
			Coord3D pos;
			pos.set(root.x,root.y,root.z);
			return ThePartitionManager && !tree.hasWaterForDraw &&
				ThePartitionManager->getShroudStatusForPlayer(m_observer,&pos)==CELLSHROUD_CLEAR;
		};
		for (const auto &fire : field->contacts) {
			const veg::Vec d = root-fire.center;
			if (veg::dot(d,d) <= fire.radius*fire.radius && visible()) {
				auto &state = m_reactions[id];
				if (state.scorched < 0) ++field->singed;
				// An older radiation pulse must not rewind newer fire damage.
				state.scorched = (std::max)(state.scorched,fire.tick);
				if (state.scorched==now) break;
			}
		}
		const float height = std::clamp(tree.bounds.Radius*1.7f,8.f,70.f);
		Int arrival;
		veg::Vec direction;
		if (field->hasWaves() && field->treeHit(root,previous,arrival,direction) && visible()) {
			auto &pose = m_reactions[id];
			if (pose.start<0 || arrival-pose.start>=clock.ticks(600)) {
				pose.start = arrival;
				++field->toppled;
				pose.direction = direction;
				const veg::Vec tip = root+pose.direction*height;
				const Real floor = TheTerrainRenderObject->getDrawnHeight(tip.x,tip.y);
				pose.rest = 1.48f - std::clamp(atan2f(floor-root.z,height),-.5f,.65f);
			}
		}
		auto state = m_reactions.find(id);
		if (state==m_reactions.end()) continue;
		auto &pose = state->second;
		const bool settled = pose.down;
		const bool changed = pose.step(now,clock);
		// Lift the live flame into the shrinking crown. Old ash, radiation
		// and incidental particle flashes cannot light a tree on their own.
		if (pose.consumed>now && !pose.down && field->treeFires.size()<32) {
			const auto fire = field->flameAt(root);
			if (VegetationEffects::flame(fire) && visible()) {
				const auto crown = root+pose.rotate({0,0,height*.45f});
				const float radius = (std::min)(10.f,height*.24f)*pose.growth;
				field->treeFires.push_back({crown,radius,false,fire==VegetationEffects::Effect::BlueFlame,false,0.f,id});
			}
		}
		if (!settled && pose.down && !pose.gone(now)) {
			const float length = height*.45f;
			field->surface.add({veg::Surface::Trunk,root+pose.direction*length,pose.direction,3,length,
				clock.frame(pose.start)+24});
		}
		if (pose.expired(now,clock)) m_reactions.erase(state);
		else if (!pose.gone(now)) m_animatingReactions = true;
		if (changed) {
			if (!tree.moved) {
				tree.moved = true;
				m_movedTrees.push_back(i);
			}
			m_anyPushChanged = true;
		}
	}
	field->contacts.clear();
}
#endif

#if ZH_VULKAN_WATER
// Keep batched trees in their usual atlas and vertex buffers. Their original
// positions, topple state, collision partition and saved transforms stay put.
void W3DTreeBuffer::stepFloodTrees(const FloodPhysics::Surface &water, bool rebind)
{
	using FloodPhysics::TreeState;
	for (int i=0; i<m_numTrees; ++i) {
		auto &t=m_trees[i];
		if (t.treeType<0 || t.drawableID==INVALID_DRAWABLE_ID) continue;
		TreeState state=TreeState::Standing;
		// After a reload the crest may already have receded below the roots.
		// Only a new uprooting needs water at the original tree location.
		const bool submerged=t.hasWaterForDraw && t.waterHeightForDraw>t.location.Z+1.f &&
			t.m_toppleState==TOPPLE_UPRIGHT;
		const bool restored=rebind && (FloodPhysics::treePose(t.drawableID) || FloodPhysics::masksSource(t.drawableID));
		if (water.field && (t.flood!=TreeState::Standing || submerged || restored)) {
			const auto &type=m_treeTypes[t.treeType];
			const char *name=type.m_data ? type.m_data->m_modelName.str() : nullptr;
			const float height=(type.m_bounds.Center.Z+type.m_bounds.Radius)*t.scale;
			if (FoliagePlacement::floodCanLift(name,type.m_data && type.m_data->m_doTopple,height)) {
				state=FloodPhysics::tree(water,t.drawableID,t.location.X,t.location.Y,t.location.Z,height);
			}
		}
		if (state==t.flood && state!=TreeState::Floating) continue;
		if (t.flood==TreeState::Gone || state==TreeState::Gone) m_anythingChanged=true;
		t.flood=state;
		if (!t.moved) {
			t.moved=true;
			m_movedTrees.push_back(i);
		}
		m_anyPushChanged=m_movedSinceCull=m_updateAllKeys=true;
		m_sunCullValid=false;
	}
}
#endif

void W3DTreeBuffer::stepTrees( void )
{
	Bool pause = TheScriptEngine->isTimeFrozenScript() || TheScriptEngine->isTimeFrozenDebug();
	if (TheGameLogic && TheGameLogic->isGamePaused()) {
		pause = true;
	}
	m_breezeForDraw = weatherBreezeInfo();
	m_pauseForDraw = pause;
	const UnsignedInt now = TheGameClient ? TheGameClient->getFrame() : 0;
	const Bool step = !pause && now != m_lastTreeStepFrame;
	Bool waterSway = TheTerrainLogic && m_dwTreeVertexShader && !TheGlobalData->m_classicGraphics;
#if !defined(ZH_RENDERER_SDL_GPU)
	// D3D9 still runs the original Trees.vso, which has no fractional wind weight.
	waterSway = waterSway && Direct3D11_Is_Active();
#endif
	if (!step && waterSway == m_waterSwayForDraw && !m_treeWaterDirty) {
		return;
	}
	if (step) m_lastTreeStepFrame = now;
	m_waterSwayForDraw = waterSway;
	m_treeWaterDirty = FALSE;

	for (Int curTree=0; curTree<m_numTrees; curTree++) {
		Int type = m_trees[curTree].treeType;
		if (type<0) { // deleted.
			continue;
		}
		// Read moving flood grids and polygon water here, at the logic/render sync point. Every
		// draw pass shares the cached water height and the resulting per-vertex wind weights.
		Real waterZ = 0.0f;
		const Bool hasWater = waterSway && TheTerrainLogic->isUnderwater(
			m_trees[curTree].location.X, m_trees[curTree].location.Y, &waterZ);
		if (!hasWater) waterZ = 0.0f;
		Bool moved = hasWater != m_trees[curTree].hasWaterForDraw
			|| waterZ != m_trees[curTree].waterHeightForDraw;
		m_trees[curTree].hasWaterForDraw = hasWater;
		m_trees[curTree].waterHeightForDraw = waterZ;
		// Refreshing an option or a new tree while paused must not advance toppling/push timers.
		if(step && (m_trees[curTree].m_toppleState == TOPPLE_FALLING ||
			 m_trees[curTree].m_toppleState == TOPPLE_FOGGED)) {
			const W3DToppleState before = m_trees[curTree].m_toppleState;
			updateTopplingTree(m_trees+curTree);
			moved |= before != TOPPLE_FOGGED || m_trees[curTree].m_toppleState != TOPPLE_FOGGED;
		} else if(step && m_trees[curTree].m_toppleState == TOPPLE_DOWN) {
			if (m_treeTypes[type].m_data->m_killWhenToppled) {
				moved = true;
				if (m_trees[curTree].m_sinkFramesLeft==0) {
					m_trees[curTree].treeType = DELETED_TREE_TYPE; // delete it. [7/11/2003]
					m_anythingChanged = true; // need to regenerate trees. [7/11/2003]
				}
				m_trees[curTree].m_sinkFramesLeft--;
				m_trees[curTree].location.Z -= m_treeTypes[type].m_data->m_sinkDistance/m_treeTypes[type].m_data->m_sinkFrames;
				m_trees[curTree].m_mtx.Set_Translation(m_trees[curTree].location);
			}
		} else if (step && m_trees[curTree].pushAsideDelta!=0.0f) {
			moved = true;
			m_trees[curTree].pushAside += m_trees[curTree].pushAsideDelta;
			if (m_trees[curTree].pushAside>=1.0f) {
				m_trees[curTree].pushAsideDelta = -1.0/(Real)m_treeTypes[type].m_data->m_framesToMoveInward;
			} else if (m_trees[curTree].pushAside<=0.0f) {
				m_trees[curTree].pushAsideDelta = 0.0f;
				m_trees[curTree].pushAside = 0.0f;
			}
		}
		if (moved) {
			if (!m_trees[curTree].moved) {
				m_trees[curTree].moved = true;
				m_movedTrees.push_back(curTree);
			}
			m_anyPushChanged = true;
			m_movedSinceCull = true;
		}
	}
}

void W3DTreeBuffer::drawTrees(CameraClass * camera, RefRenderObjListIterator *pDynamicLightsIterator,
	const CameraClass *sunCamera)
{
#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
	const Bool mapped = SunShadow::OwnsSceneShadows(DX8Wrapper::_Get_D3D_Device());
#else
	const Bool mapped = FALSE;
#endif
	SunShadow::ReceiverExclusion sunReceivers(DX8Wrapper::_Get_D3D_Device(), !mapped);
	USE_PERF_TIMER(Tree_Render)
	if (!m_isTerrainPass && !sunCamera) {
		return;
	}

	// if breeze changes, always process the full update, even if not visible, 
	// so that things offscreen won't 'pop' when first viewed
	const BreezeInfo& info = m_breezeForDraw;
	Bool pause = m_pauseForDraw;
	Int i;
	const bool hasBreeze = info.m_breezePeriod > 0;
	if (!pause && hasBreeze) {
		if (WeatherBreezeMath::needsSwayTable(m_curSwayPeriod,m_curSwayVersion,info.m_breezePeriod,info.m_breezeVersion))
			updateSway(info);
		if (TheSnowManager != NULL && TheSnowManager->isWeatherOn() && TheSnowManager->isVisible()
			&& TheSnowManager->getWeatherGust() > 0.0f)
		{
			// Only the displacement table follows gusts/rain fades. Preserve the phase, per-tree
			// type and random speed factors; updateSway would reset all of those on every frame.
			for (Int sample = 0; sample < NUM_SWAY_ENTRIES; ++sample)
			{
				const Real angle = info.m_lean + info.m_intensity * Cos(sample * 2.0f * PI / (NUM_SWAY_ENTRIES + 1.0f));
				const Real sine = Sin(angle);
				m_swayOffsets[sample].Set(info.m_directionVec.x * sine, info.m_directionVec.y * sine, Cos(angle) - 1.0f);
			}
		}
	}

	//
	// m_curSwayStep is a per-LOGIC-frame increment, but drawTrees runs once per RENDER frame, so
	// with rendering uncapped the trees swayed at (fps/30)x speed. Advance the phase only when
	// the logic frame changed; the interpolation below still runs every render frame.
	//
	UnsignedInt swayNow = TheGameClient ? TheGameClient->getFrame() : 0;
	Bool stepSway = !pause && hasBreeze && (swayNow != m_lastSwayFrame);
	if (stepSway) {
		m_lastSwayFrame = swayNow;
	}

	Vector3 swayFactor[MAX_SWAY_TYPES];
	for (i=0; i<MAX_SWAY_TYPES; i++) {
		// A load or a paused first frame may precede stepTrees. Zero is
		// the neutral displacement in both the camera and sun passes.
		swayFactor[i].Set(0,0,0);
		if (!hasBreeze || m_curSwayPeriod <= 0) continue;
		if (stepSway) {
			const Real increment = WeatherBreezeMath::step(m_curSwayStep[i],m_curSwayPeriod,info.m_breezePeriod);
			m_curSwayOffset[i] = WeatherBreezeMath::advanceSway(m_curSwayOffset[i],increment,NUM_SWAY_ENTRIES);
		}
		Int minOffset = REAL_TO_INT_FLOOR(m_curSwayOffset[i]);
		if (minOffset>=0 && minOffset+1<NUM_SWAY_ENTRIES) {
			Real f2 = m_curSwayOffset[i] - minOffset;
			Real f1 = 1.0f - f2;
			swayFactor[i] = f1*m_swayOffsets[minOffset] + f2*m_swayOffsets[minOffset+1];
			swayFactor[i] *= m_curSwayFactor[i];
		}
	}
	
	if (!sunCamera) m_isTerrainPass = false;

	if (m_needToUpdateTexture) {
		m_needToUpdateTexture = false;
		updateTexture();
	}
	if (m_treeTexture==NULL) {
		return;
	}
	// The visible flags and the buffers built from them are shared by every pass.  A water mirror
	// culling them against its own frustum left the screen drawing the mirror's trees until the
	// next cull, and with the mirror skipping frames the trees flickered between the two sets.  The
	// mirror draws what the screen culled, which is what stands near the water it lands on.
	// A tree that came or went since the last cull drops the sun pass's key, whichever pass sees the
	// change first.  A moved one only matters to a cull asked to redo the sort keys: a sinking tree's
	// key follows its height.
	// Ground foliage and enhanced crowns can both change the visible bounds.
	if (m_varietyBaked != W3DGrassBuffer::wanted() ||
			m_enhancedTreesBaked != (TheGlobalData->m_enhancedTrees && !TheGlobalData->m_classicGraphics) ||
			m_leavesBaked != (TheGlobalData->m_leafLightingMotion && !TheGlobalData->m_classicGraphics) ||
			m_leafMotionBaked != movingLeaves(m_leavesBaked && m_dwTreeVertexShader)) {
		m_anythingChanged = true;
	}
	if (m_anythingChanged || (m_movedSinceCull && m_updateAllKeys)) {
		m_sunCullValid = FALSE;
	}
	if (sunCamera || (m_updateAllKeys && !ShaderClass::Is_Backface_Culling_Inverted())) {
		cull(camera, sunCamera);
	}

	Int curTree;

	// Shadows are wanted under either option: the loop used to be gated on m_useShadowDecals alone,
	// so with volume shadows picked trees were the one thing in the scene standing on nothing.
	Bool drawShadows = !sunCamera && !mapped && (!TheWaterRenderObj || !TheWaterRenderObj->isModernFullMirror()) && (TheGlobalData->m_useShadowDecals || TheGlobalData->m_useShadowVolumes);
	Bool silhouetteShadows = drawShadows && treeSilhouetteShadows(m_dwTreeVertexShader);

	// Draw tree shadows.
	// Trees are batched vertices with no render object of their own, so the one shared blob decal
	// is all they can have.
	if (m_shadow && TheW3DProjectedShadowManager && drawShadows && !silhouetteShadows) {
		for (curTree=0; curTree<m_numTrees; curTree++) {
			Int type = m_trees[curTree].treeType;
			if (type<0) { // deleted.
				continue;
			}
			//DoShadow is the tree type's own say, and 27 of the game's 128 tree types never name it at
			//all - the module data defaults it to false, so those stood on clean ground.  With
			//ShadowsForProps on, every tree gets the blob and the flag only decides it when that is off.
			if (!m_trees[curTree].visible || m_trees[curTree].flood != FloodPhysics::TreeState::Standing ||
				(!m_treeTypes[type].m_doShadow && !TheGlobalData->m_shadowsForProps)) {
				continue;
			}
			Real factor = 1.0f;
			if (m_trees[curTree].m_toppleState == TOPPLE_FALLING ||
					m_trees[curTree].m_toppleState == TOPPLE_DOWN) {
				continue;
			}
#if defined(ZH_RENDERER_SDL_GPU)
			if (const auto *pose = reaction(m_trees[curTree]); pose && pose->down) continue;
#endif
			m_shadow->setSize(m_treeTypes[type].m_shadowSize, -m_treeTypes[type].m_shadowSize*factor);
			m_shadow->setPosition(m_trees[curTree].location.X, m_trees[curTree].location.Y, m_trees[curTree].location.Z);
			TheW3DProjectedShadowManager->queueDecal(m_shadow);
		}
		TheW3DProjectedShadowManager->flushDecals(m_shadow->getTexture(0), SHADOW_DECAL);
	}

	// the pushed aside and toppling trees moved in stepTrees, at the sync point

	if (m_lastShadowsForProps != TheGlobalData->m_shadowsForProps) {
		m_lastShadowsForProps = TheGlobalData->m_shadowsForProps;
		m_anythingChanged = true;
	}
	if (m_anythingChanged) {
		const UnsignedInt fillStart = Clock_Milliseconds();
		loadTreesInVertexAndIndexBuffers(pDynamicLightsIterator);
		m_anythingChanged = false;
		if (m_lightRefill) {
			// the day and night cycle steps the trees on its coarse steps only; this is what one costs
			m_lightRefill = false;
			DEBUG_LOG(("TREE LIGHT REFILL: %d trees in %d ms at frame %d\n", m_numTrees,
								 (Int)(Clock_Milliseconds() - fillStart), TheGameLogic ? TheGameLogic->getFrame() : 0));
		}
	} else if (m_anyPushChanged) {
		m_anyPushChanged = false;
		updateVertexBuffer();
	}

//#define DEBUG_TEXTURE 1
#ifdef DEBUG_TEXTURE // Draw the combined texture for debugging. jba. [4/21/2003]
	// Setup the vertex buffer, shader & texture.
	DX8Wrapper::Set_Shader(detailAlphaShader);
	DX8Wrapper::Set_Texture(0,m_treeTexture);
	DynamicIBAccessClass ib_access(BUFFER_TYPE_DYNAMIC_DX8, 6);
	//draw an infinite sky plane
	DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8, DX8_FVF_XYZNDUV2, 4);
	{
		DynamicIBAccessClass::WriteLockClass ibLock(&ib_access);
		UnsignedShort *ndx = ibLock.Get_Index_Array();

		if (ndx) {
			ndx[0] = 0;
			ndx[1] = 1;
			ndx[2] = 2;
			ndx[3] = 1;
			ndx[4] = 3;
			ndx[5] = 2;
		}
		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* verts=lock.Get_Formatted_Vertex_Array();
		if(verts)
		{
			Real width = 300;
			Real origin = 40;
			verts[0].x=origin;
			verts[0].y=origin;
			verts[0].z=15;
			verts[0].u1=0;
			verts[0].v1=0;
			verts[0].diffuse=0xffffffff;
	
			verts[1].x=origin+width;
			verts[1].y=origin;
			verts[1].z=15;
			verts[1].u1=1;
			verts[1].v1=0;
			verts[1].diffuse=0xffffffff;
	
			verts[2].x=origin;
			verts[2].y=origin+width;
			verts[2].z=15;
			verts[2].u1=0;
			verts[2].v1=1;
			verts[2].diffuse=0xffffffff;
	
			verts[3].x=origin+width;
			verts[3].y=origin+width;
			verts[3].z=15;
			verts[3].u1=1;
			verts[3].v1=1;
			verts[3].diffuse=0xffffffff;
		}
	}

	DX8Wrapper::Set_Index_Buffer(ib_access,0);
	DX8Wrapper::Set_Vertex_Buffer(vb_access);

	Matrix3D tm(1);
	DX8Wrapper::Set_Transform(D3DTS_WORLD,tm);

	DX8Wrapper::Draw_Triangles(	0,2, 0,	4);	//draw a quad, 2 triangles, 4 verts
#endif


	Real stretchX, stretchY;
	Bool haveSun = treeShadowStretch(stretchX, stretchY);

	//
	// The trees the map placed as objects are not in this buffer, so they are drawn whether it has
	// anything in it or not - a map can have them with no batched tree in sight at all.  This sits
	// on both sides of the early return rather than before it, and after the tree pass rather than
	// before, so that nothing it leaves on the device can reach the trees: it is its own pass and
	// it ends with Invalidate_Cached_Render_States.
	//
	if (m_curNumTreeIndices[0] == 0) {
		if (drawShadows && haveSun) {
			drawModelShadows(camera, stretchX, stretchY);
		}
		return;
	}

	D3DXMATRIX mat;
	if (m_dwTreeVertexShader) {
		//
		// This has to be applied first, and the trees disappear off the side of the world without it.
		// _Get_DX8_Transform below asks the device for the matrix, while DX8Wrapper::Set_Transform -
		// which is how the caller handed us the terrain's world matrix - only marks its own copy
		// dirty and sends nothing.  Read before the pending state is flushed and what comes back is
		// whatever the last thing drawn happened to leave on the device, which is a different wrong
		// matrix depending on where the camera is standing.  EA read these after two applies for
		// exactly this reason; this is that, made deliberate.
		//
		DX8Wrapper::Apply_Render_State_Changes();
		D3DXMATRIX matProj, matView, matWorld;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_WORLD, *(Matrix4x4*)&matWorld);
		DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, *(Matrix4x4*)&matView);
		DX8Wrapper::_Get_DX8_Transform(D3DTS_PROJECTION, *(Matrix4x4*)&matProj);
		D3DXMatrixMultiply( &mat, &matView, &matProj );
		D3DXMatrixMultiply( &mat, &matWorld, &mat );
	}

	//
	// The tree's own shadow, cast by the tree's own triangles.
	//
	// Trees.nvv already computes h = vertex Z minus the tree's base Z (the base rides in the normal
	// slot as v1.z) and then writes position = h * c[8+swayType] + vertex.  That is a shear about
	// the base, which is exactly what a shadow projected onto a flat ground plane is.  Hand it
	// (sunX, sunY, -1, 0) instead of the breeze and the same instruction lays the tree down: xy
	// slides along the ground by the sun's angle, and z collapses to the base height.  No second
	// shader, which matters here - the .vso files come out of the shipped big files and this fork
	// has no assembler to build a new one.
	//
	// The shape is the tree's own texture alpha, so leaf gaps are holes in the shadow, and the
	// breeze is added on top of the sun so the shadow sways with the tree that casts it.  Toppling
	// and push-aside are already baked into the vertices, so a falling tree's shadow falls with it.
	//
	// What this does not do is follow the terrain: the shadow is flat at the tree's own base
	// height, so on a slope part of it sinks under the ground and is clipped by the depth test.
	//
	if (silhouetteShadows && haveSun) {
		// v * translate(0,0,lift) * worldViewProj, by hand: with row vectors the product's
		// translation row is the lift times row 3, added to row 4.
		D3DXMATRIX shadowMat = mat;
		shadowMat._41 += TREE_SHADOW_LIFT * shadowMat._31;
		shadowMat._42 += TREE_SHADOW_LIFT * shadowMat._32;
		shadowMat._43 += TREE_SHADOW_LIFT * shadowMat._33;
		shadowMat._44 += TREE_SHADOW_LIFT * shadowMat._34;
		D3DXMatrixTranspose( &shadowMat, &shadowMat );
		DX8Wrapper::Set_Vertex_Shader_Constant(  4, &shadowMat,  4 );

		// c8 is the entry a tree with no sway reads, c9 and up are the sway types.
		Vector4 flat(stretchX, stretchY, -1.0f, m_leavesBaked ? -1.f : 0.f);
		DX8Wrapper::Set_Vertex_Shader_Constant(  8, &flat,  1 );
		for	(i=0; i<MAX_SWAY_TYPES; i++) {
			// Project the visible deformation, including its vertical drop. Interpolating back
			// toward c8 in the tree shader removes only wind, never the base shadow projection.
			const TreeWaterSway::Offset projected = TreeWaterSway::silhouette(stretchX, stretchY,
				swayFactor[i].X, swayFactor[i].Y, swayFactor[i].Z);
			Vector4 flatSway(projected.x, projected.y, projected.z, 0);
			DX8Wrapper::Set_Vertex_Shader_Constant(  9+i, &flatSway,  1 );
		}

		DX8Wrapper::Set_Shader(treeShadowShader);
		DX8Wrapper::Set_Texture(0,m_treeTexture);
		DX8Wrapper::Set_Texture(1,NULL);
		DX8Wrapper::Set_Vertex_Shader(m_dwTreeVertexShader);
		DX8Wrapper::Apply_Render_State_Changes();
		drawTreeBuffers(true);
	}

	DX8Wrapper::Set_Shader(detailAlphaShader);

	DX8Wrapper::Set_Texture(0,m_treeTexture);
	DX8Wrapper::Set_Texture(1,NULL);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXCOORDINDEX, 0);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXCOORDINDEX, 1);
	// Draw all the trees.
	DX8Wrapper::Apply_Render_State_Changes();
	if (!sunCamera) W3DShaderManager::setShroudTex(1);
	DX8Wrapper::Apply_Render_State_Changes();
 
	if (m_dwTreeVertexShader) {
		D3DXMatrixTranspose( &mat, &mat );

		// c4  - Composite World-View-Projection Matrix
		DX8Wrapper::Set_Vertex_Shader_Constant(  4, &mat,  4 );

		//
		// The matrix the trees are about to be drawn with, checked against the one the device is
		// actually holding at this moment.  This is not a debugging leftover: reading a transform
		// out of the device before the wrapper has flushed its pending state hands back whatever
		// the last thing drawn left there, the trees go off the side of the world, and nothing about
		// the tree buffer looks wrong while it happens - the vertices are all present and the draw
		// call is made.  Two GetTransforms a frame is a cheap price for never hunting that again.
		//
		{
			D3DXMATRIX nowWorld, nowView, nowProj, nowWvp;
			DX8Wrapper::_Get_DX8_Transform(D3DTS_WORLD, *(Matrix4x4*)&nowWorld);
			DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, *(Matrix4x4*)&nowView);
			DX8Wrapper::_Get_DX8_Transform(D3DTS_PROJECTION, *(Matrix4x4*)&nowProj);
			D3DXMatrixMultiply( &nowWvp, &nowView, &nowProj );
			D3DXMatrixMultiply( &nowWvp, &nowWorld, &nowWvp );
			D3DXMatrixTranspose( &nowWvp, &nowWvp );
			Real worst = 0.0f;
			const Real *a = (const Real *)&mat;
			const Real *b = (const Real *)&nowWvp;
			for (Int e=0; e<16; e++) {
				Real d = a[e] - b[e];
				if (d < 0.0f) d = -d;
				if (d > worst) worst = d;
			}
			if (worst > 0.001f) {
				DEBUG_LOG(("TREEMATRIX the trees are being drawn with the wrong matrix, worst term off by %f\n",
					worst));
			}
		}
		// c8.w flags edge coverage (1) and leaves (2). Negative means
		// restore packed opacity in the shadow pass without the fine motion.
		const float flags = (m_enhancedTreesBaked && !sunCamera ? 1.f : 0.f)
			+ (m_leavesBaked ? (sunCamera ? -1.f : 2.f) : 0.f);
		Vector4 noSway(0,0,0,flags);
		DX8Wrapper::Set_Vertex_Shader_Constant(  8, &noSway,  1 );
		if (m_leavesBaked && !sunCamera) {
			const Vector3 sight = -camera->Get_Transform().Get_Z_Vector();
			const Coord3D &ray = TheGlobalData->m_terrainLightPos[0];
			const RGBColor &sun = TheGlobalData->m_terrainDiffuse[0];
			const float light = FoliagePlacement::Leaves::sunlight(sight.X,sight.Y,ray.x,ray.y,
				(sun.red+sun.green+sun.blue)*.66f);
			const float seconds = TheGameLogic ? (float)TheGameLogic->getFrame()/LOGICFRAMES_PER_SECOND : 0;
			Vector4 leaf(seconds,light,TheGlobalData->m_useTreeSway ? 1.f : 0.f,0);
			DX8Wrapper::Set_Vertex_Shader_Constant(21,&leaf,1);
		}

		// c8 - c8+MAX_SWAY_TYPES - the sway amount.
		for	(i=0; i<MAX_SWAY_TYPES; i++) {
			Vector4 sway4(swayFactor[i].X, swayFactor[i].Y, swayFactor[i].Z, 0);
			DX8Wrapper::Set_Vertex_Shader_Constant(  9+i, &sway4,  1 );
		}

		W3DShroud *shroud;
		if ((shroud=TheTerrainRenderObject->getShroud()) != 0) {
			// Setup shroud texture info [6/6/2003]
			float xoffset = 0;
			float yoffset = 0;
			Real width=shroud->getCellWidth();
			Real height=shroud->getCellHeight();

			xoffset = -(float)shroud->getDrawOriginX() + width;
			yoffset = -(float)shroud->getDrawOriginY() + height;
			Vector4 offset(xoffset, yoffset, 0, 0);
			DX8Wrapper::Set_Vertex_Shader_Constant(  32, &offset,  1 );
			width = 1.0f/(width*shroud->getTextureWidth());
			height = 1.0f/(height*shroud->getTextureHeight());
			offset.Set(width, height, 1, 1);
			DX8Wrapper::Set_Vertex_Shader_Constant(  33, &offset,  1 );

		} else {
			Vector4 offset(0,0,0,0);
			DX8Wrapper::Set_Vertex_Shader_Constant(  32, &offset,  1 );
			DX8Wrapper::Set_Vertex_Shader_Constant(  33, &offset,  1 );
		}

		DX8Wrapper::Set_Vertex_Shader(m_dwTreeVertexShader);
#if 0
		DX8Wrapper::Set_Pixel_Shader(m_dwTreePixelShader);
		// a.c. 6/16 - allow switching between normal and 2X mode for terrain
		Real mulTwoX = 0.5f;
		if(TheGlobalData && TheGlobalData->m_useOverbright)
			mulTwoX = 1.0f;	
		DX8Wrapper::_Get_D3D_Device()->SetPixelShaderConstant(1, D3DXVECTOR4(mulTwoX, mulTwoX, mulTwoX, mulTwoX), 1);
#endif

	} else {
		DX8Wrapper::Set_Vertex_Format(DX8_FVF_XYZNDUV1);
	}


	if (sunCamera) {
		// Leaves are thin cards. Capture both faces with the same alpha cutoff as
		// the visible tree, and never stamp the shroud into their shadow shape.
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
	}
	drawTreeBuffers(false, sunCamera != NULL);

	DX8Wrapper::Set_Vertex_Format(DX8_FVF_XYZNDUV1);
	DX8Wrapper::Set_Pixel_Shader(NULL);
	DX8Wrapper::Invalidate_Cached_Render_States();	//code above mucks around with W3D states so make sure we reset

	//the object trees' shadows, last, after the trees themselves have been drawn and the states reset
	if (drawShadows && haveSun) {
		drawModelShadows(camera, stretchX, stretchY);
	}
}

//-------------------------------------------------------------------------------------------------
///< Start the toppling process by giving a force vector
//-------------------------------------------------------------------------------------------------
void W3DTreeBuffer::applyTopplingForce( TTree *tree, const Coord3D* toppleDirection, Real toppleSpeed,
																			 UnsignedInt options )
{
	if (tree->m_toppleState != TOPPLE_UPRIGHT) {
		return;
	}
	const W3DTreeDrawModuleData* d = m_treeTypes[tree->treeType].m_data;
  // Having a low toppleSpeed is BAD. In particular, if the toppleSpeed is exactly 0, the
  // tree will stay upright forever, frozen in place (because the sway update is dead) 
  // but never dying
  // MinimumToppleSpeed is per retail frame and the tree steps once a logic frame
  const Real minimumToppleSpeed = ConvertRetailPerFrameRate( d->m_minimumToppleSpeed );
  if ( toppleSpeed < minimumToppleSpeed )
  {
    toppleSpeed = minimumToppleSpeed;
  }

	tree->m_toppleDirection = *toppleDirection;
	tree->m_toppleDirection.normalize();
	tree->m_angularAccumulation = 0;

	// toppleSpeed is per logic frame; the acceleration taken from it is per frame squared, so it
	// halves once more, as in ToppleUpdate
	tree->m_angularVelocity = toppleSpeed * d->m_initialVelocityPercent;
	tree->m_angularAcceleration = ConvertRetailPerFrameRate( toppleSpeed * d->m_initialAccelPercent );
	tree->m_toppleState = TOPPLE_FALLING;
	tree->m_options = options;
	Coord3D pos;
	pos.set(tree->location.X, tree->location.Y, tree->location.Z);
	FXList::doFXPos(d->m_toppleFX, &pos);
	m_anyPushChanged = true;
	tree->m_mtx.Make_Identity();
	tree->m_mtx.Set_Translation(tree->location);

}

// this is our "bounce" limit -- slightly less that 90 degrees, to account for slop.
static const Real ANGULAR_LIMIT = PI/2 - PI/64;		

//-------------------------------------------------------------------------------------------------
///< Keep track of rotational fall distance, bounce and/or stop when needed.
//-------------------------------------------------------------------------------------------------
void W3DTreeBuffer::updateTopplingTree(TTree *tree)
{
	//DLOG(Debug::Format("updating W3DTreeBuffer %08lx\n",this));
	DEBUG_ASSERTCRASH(tree->m_toppleState != TOPPLE_UPRIGHT, ("hmm, we should be sleeping here"));
	if ( (tree->m_toppleState == TOPPLE_UPRIGHT)  ||  (tree->m_toppleState == TOPPLE_DOWN) )
		return;

	const W3DTreeDrawModuleData* d = m_treeTypes[tree->treeType].m_data;
	Int localPlayerIndex = ThePlayerList ? TheObserverCamera.getShroudPlayerIndex() : 0;
	Coord3D pos;
	pos.set(tree->location.X, tree->location.Y, tree->location.Z);
	ObjectShroudStatus ss = ThePartitionManager->getPropShroudStatusForPlayer(localPlayerIndex, &pos);
	if (ss==OBJECTSHROUD_FOGGED) {
		// Don't update fogged trees. [8/11/2003]
		tree->m_toppleState = TOPPLE_FOGGED;
		return;
	} else if (tree->m_toppleState == TOPPLE_FOGGED) {
		// was fogged, now isn't.  
		tree->m_angularVelocity = 0;
		tree->m_toppleState = TOPPLE_DOWN;
		tree->m_mtx.In_Place_Pre_Rotate_X(-ANGULAR_LIMIT * tree->m_toppleDirection.y);
		tree->m_mtx.In_Place_Pre_Rotate_Y(ANGULAR_LIMIT * tree->m_toppleDirection.x);
		if (d->m_killWhenToppled) {
			// If got killed in the fog, just remove. jba [8/11/2003]
			tree->m_sinkFramesLeft = 0;
		}
		return;
	}
	const Real VELOCITY_BOUNCE_LIMIT = ConvertRetailPerFrameRate(0.01f);				// if the velocity after a bounce will be this or lower, just stop at zero
	const Real VELOCITY_BOUNCE_SOUND_LIMIT = ConvertRetailPerFrameRate(0.03f);	// and if this low, then skip the bounce sound

	Real curVelToUse = tree->m_angularVelocity;
	if (tree->m_angularAccumulation + curVelToUse > ANGULAR_LIMIT)
		curVelToUse = ANGULAR_LIMIT - tree->m_angularAccumulation;

	tree->m_mtx.In_Place_Pre_Rotate_X(-curVelToUse * tree->m_toppleDirection.y);
	tree->m_mtx.In_Place_Pre_Rotate_Y(curVelToUse * tree->m_toppleDirection.x);

	
	tree->m_angularAccumulation += curVelToUse;
	if ((tree->m_angularAccumulation >= ANGULAR_LIMIT) && (tree->m_angularVelocity > 0))
	{
		// Hit so either bounce or stop if too little remaining velocity.
		tree->m_angularVelocity *= -d->m_bounceVelocityPercent;

		if( BitTest( tree->m_options, W3D_TOPPLE_OPTIONS_NO_BOUNCE ) == TRUE || 
				fabs(tree->m_angularVelocity) < VELOCITY_BOUNCE_LIMIT )
		{
			// too slow, just stop
			tree->m_angularVelocity = 0;
			tree->m_toppleState = TOPPLE_DOWN;
			if (d->m_killWhenToppled) {
				tree->m_sinkFramesLeft = d->m_sinkFrames;
			}
		}
		else if( fabs(tree->m_angularVelocity) >= VELOCITY_BOUNCE_SOUND_LIMIT )
		{
			// fast enough bounce to warrant the bounce fx
			if( BitTest( tree->m_options, W3D_TOPPLE_OPTIONS_NO_FX ) == FALSE ) {
				Vector3 loc(0, 0, 3*TREE_RADIUS_APPROX); // Kinda towards the top of the tree. jba. [7/11/2003]
				Vector3 xloc;
				tree->m_mtx.Transform_Vector(tree->m_mtx, loc, &xloc);
				Coord3D pos;
				pos.set(xloc.X, xloc.Y, xloc.Z);
				FXList::doFXPos(d->m_bounceFX, &pos);
			}
		}
	}
	else
	{
		tree->m_angularVelocity += tree->m_angularAcceleration;
	}

}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void W3DTreeBuffer::crc( Xfer *xfer )
{
	// empty. jba [8/11/2003]	
}  // end CRC

// A fallen tree may have spawned a stump that the pristine map never drew.
// Resolve such models from the current mod's draw modules. addTree will cache
// the type for the remaining instances without creating a gameplay object.
static const W3DTreeDrawModuleData *savedTreeModule(const AsciiString &model, const AsciiString &texture)
{
	if (!TheThingFactory || model.isEmpty())
		return NULL;
	for (const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate()) {
		const ModuleInfo &draw = finalOverrideOf(t)->getDrawModuleInfo();
		for (Int i = 0; i < draw.getCount(); ++i) {
			const ModuleData *module = draw.getNthData(i);
			const W3DTreeDrawModuleData *tree = module ? module->getAsW3DTreeDrawModuleData() : NULL;
			if (tree && tree->m_modelName.compareNoCase(model) == 0 &&
				tree->m_textureName.compareNoCase(texture) == 0)
				return tree;
		}
	}
	return NULL;
}

// ------------------------------------------------------------------------------------------------
/** Xfer
	* Version Info:
	* 1: Initial version */
// ------------------------------------------------------------------------------------------------
void W3DTreeBuffer::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	Int i;
	Int numTrees = m_numTrees;
	xfer->xferInt(&numTrees);
	if (xfer->getXferMode() == XFER_LOAD)	{	
		m_numTrees = 0;
		for (i=0; i<PARTITION_WIDTH_HEIGHT*PARTITION_WIDTH_HEIGHT; i++) {
			m_areaPartition[i] = END_OF_PARTITION;
		}
	}

	// Save trees. [8/11/2003]
	for	(i=0; i<numTrees; i++) {
		TTree tree;
		memset(&tree, 0, sizeof(tree));
		AsciiString modelName;
		AsciiString modelTexture;
		Int treeType = DELETED_TREE_TYPE;
		if (xfer->getXferMode() != XFER_LOAD) {
			tree = m_trees[i];
			treeType = m_trees[i].treeType;
			if (treeType != DELETED_TREE_TYPE) {
				modelName = m_treeTypes[treeType].m_data->m_modelName;
				modelTexture = m_treeTypes[treeType].m_data->m_textureName;
			}
		}
		xfer->xferAsciiString(&modelName);
		xfer->xferAsciiString(&modelTexture);
		if (xfer->getXferMode() == XFER_LOAD) {
			Int j;
			for (j=0; j<m_numTreeTypes; j++) {
				if (m_treeTypes[j].m_data->m_modelName.compareNoCase(modelName)==0 && 
						m_treeTypes[j].m_data->m_textureName.compareNoCase(modelTexture)==0) {
					treeType = j;
					break;
				}
			}
		}
				
		xfer->xferReal(&tree.location.X);
		xfer->xferReal(&tree.location.Y);
		xfer->xferReal(&tree.location.Z);

		xfer->xferReal(&tree.scale);	///< Scale at location.
		xfer->xferReal(&tree.sin);	///< Sine of the rotation angle at location.
		xfer->xferReal(&tree.cos);	///< Cosine of the rotation angle at location.

		xfer->xferDrawableID(&tree.drawableID);	///< Drawable this tree corresponds to.

		// Topple parameters. [7/7/2003]
		xfer->xferReal(&tree.m_angularVelocity);	///< Velocity in degrees per frame (or is it radians per frame?)
		xfer->xferReal(&tree.m_angularAcceleration);	///< Acceleration angularVelocity is increasing
		xfer->xferCoord3D(&tree.m_toppleDirection);	///< Z-less direction we are toppling
		xfer->xferUser(&tree.m_toppleState, sizeof(tree.m_toppleState));	///< Stage this module is in.
		xfer->xferReal(&tree.m_angularAccumulation);	///< How much have I rotated so I know when to bounce.
		xfer->xferUnsignedInt(&tree.m_options);	///< topple options
		xfer->xferMatrix3D(&tree.m_mtx);
		xfer->xferUnsignedInt(&tree.m_sinkFramesLeft);	///< Toppled trees sink into the terrain & disappear, how many frames left.

		if (xfer->getXferMode() == XFER_LOAD) {
			const W3DTreeDrawModuleData *data = treeType >= 0 && treeType < m_numTreeTypes
				? m_treeTypes[treeType].m_data : savedTreeModule(modelName, modelTexture);
			if (!data)
				continue;
			Coord3D pos;
			pos.set(tree.location.X, tree.location.Y, tree.location.Z);
			const Int index = m_numTrees;
			addTree(tree.drawableID, pos, tree.scale, 0, 0, data);
			if (m_numTrees > index) {
				TTree *curTree = &m_trees[index];
				// A saved fall is relative to the tree's original orientation.
				// Preserve the exact basis, including on repeated reloads.
				curTree->sin = tree.sin;
				curTree->cos = tree.cos;
				curTree->m_angularAcceleration = tree.m_angularAcceleration;
				curTree->m_angularVelocity = tree.m_angularVelocity;
				curTree->m_angularAccumulation = tree.m_angularAccumulation;
				curTree->m_toppleDirection = tree.m_toppleDirection;
				curTree->m_toppleState = tree.m_toppleState;
				curTree->m_options = tree.m_options;
				curTree->m_mtx = tree.m_mtx;
				curTree->m_sinkFramesLeft = tree.m_sinkFramesLeft;
			}
		}
	}

}  // end xfer

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void W3DTreeBuffer::loadPostProcess( void )
{
	// empty. jba [8/11/2003]	
}  // end loadPostProcess




