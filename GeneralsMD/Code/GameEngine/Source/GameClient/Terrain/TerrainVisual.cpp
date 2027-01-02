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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: TerrainVisual.cpp ////////////////////////////////////////////////////////////////////////
// Interface for visual representation of terrain on the client
// Author: Colin Day, April 2001
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file int the GameEngine
#include "Common/Xfer.h"
#include "Common/ModProfile.h"
#include "Common/Module.h"
#include "Common/ThingFactory.h"
#include "Common/ThingSort.h"
#include "Common/ThingTemplate.h"
#include "GameClient/TerrainVisual.h"
#include "GameClient/WaterInteractions.h"
#include <cmath>


#ifdef _INTERNAL
// for occasional debugging...
//#pragma optimize("", off)
//#pragma MESSAGE("************************************** WARNING, optimization disabled for debugging purposes")
#endif



// GLOBALS ////////////////////////////////////////////////////////////////////////////////////////
TerrainVisual *TheTerrainVisual = NULL;

///////////////////////////////////////////////////////////////////////////////////////////////////
// DEFINITIONS
///////////////////////////////////////////////////////////////////////////////////////////////////

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
TerrainVisual::TerrainVisual()
{

}  // end TerrainVisual

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
TerrainVisual::~TerrainVisual()
{

}  // end ~TerrainVisual

//-------------------------------------------------------------------------------------------------
/** initialize the device independent functionality of the visual terrain */
//-------------------------------------------------------------------------------------------------
void TerrainVisual::init( void )
{

}  // end init

//-------------------------------------------------------------------------------------------------
/** Reset */ 
//-------------------------------------------------------------------------------------------------
void TerrainVisual::reset( void )
{

	nuclearScars.clear();
	weaponScars.clear();
	areaScars.clear();
	WaterInteractions::reset();
	m_treeWind = {};
	m_filenameString.clear();

}  // end reset

void TerrainVisual::NuclearScars::xfer(Xfer *xfer)
{
	XferVersion version=1;
	xfer->xferVersion(&version,1);
	xfer->xferInt(&observer);
	UnsignedInt count=UnsignedInt(strikes.size());
	xfer->xferUnsignedInt(&count);
	if (xfer->getXferMode()==XFER_LOAD) {
		if (count>65535) throw XFER_INVALID_PARAMETERS;
		strikes.resize(count);
	}
	for (auto &mark:strikes) {
		xfer->xferReal(&mark.x);
		xfer->xferReal(&mark.y);
		xfer->xferReal(&mark.radius);
		if (!std::isfinite(mark.x) || !std::isfinite(mark.y) || !(mark.radius>=100 && mark.radius<=300))
			throw XFER_INVALID_PARAMETERS;
	}
}

//-------------------------------------------------------------------------------------------------
void TerrainVisual::WeaponScars::xfer(Xfer *xfer)
{
	// Area v2 stores the impact frame so a load between damage stages
	// can finish the original strike. The SCUD/beam block stays at v1.
	const XferVersion current = areaOnly ? 2 : 1;
	XferVersion version = current;
	xfer->xferVersion(&version, current);
	xfer->xferInt(&observer);
	UnsignedInt count = UnsignedInt(marks.size());
	xfer->xferUnsignedInt(&count);
	if (xfer->getXferMode() == XFER_LOAD) {
		if (count > WeaponMark::MaxMarks) throw XFER_INVALID_PARAMETERS;
		marks.resize(count);
	}
	for (auto &mark : marks) {
		UnsignedByte kind = mark.kind;
		xfer->xferUnsignedByte(&kind);
		xfer->xferReal(&mark.x);
		xfer->xferReal(&mark.y);
		xfer->xferReal(&mark.radius);
		const bool validKind = areaOnly ? (kind == WeaponMark::Heavy || kind == WeaponMark::Heat)
		                                : kind <= WeaponMark::Beam;
		if (!validKind || !std::isfinite(mark.x) || !std::isfinite(mark.y) ||
			!(mark.radius >= 4 && mark.radius <= 96)) throw XFER_INVALID_PARAMETERS;
		mark.kind = WeaponMark::Kind(kind);
		const bool hasOwner = !areaOnly && mark.kind != WeaponMark::Demolition;
		if (hasOwner) xfer->xferUnsignedInt(&mark.owner);
		if (hasOwner || (areaOnly && version >= 2)) {
			xfer->xferInt(&mark.tick);
			if (mark.tick < 0) throw XFER_INVALID_PARAMETERS;
		}
		if (mark.kind == WeaponMark::Beam) xfer->xferUnsignedInt(&mark.launcher);
	}
}

//-------------------------------------------------------------------------------------------------
/** Update */
//-------------------------------------------------------------------------------------------------
void TerrainVisual::update( void )
{
	// All the interesting stuff happens in load.  jba.
}  // end update

//-------------------------------------------------------------------------------------------------
// The factory has already resolved reskins and map overrides. Inspect module
// definitions, independently of the player's Swaying Trees setting. Only the
// Modern renderer consumes this cache, including after a graphics mode change.
static TreeWind mapTreeWind()
{
	TreeWind wind;
	if (!Mods::active() || !TheThingFactory)
		return wind;

	auto hasModule = [](const ModuleInfo &info, const char *name) {
		for (Int i = 0; i < info.getCount(); ++i)
			if (info.getNthName(i).compareNoCase(name) == 0) return true;
		return false;
	};
	unsigned total = 0;
	TreeWind::IDs stationary, bare;
	for (const ThingTemplate *t = TheThingFactory->firstTemplate(); t; t = t->friend_getNextTemplate()) {
		const ThingTemplate *tree = finalOverrideOf(t);
		if (!tree->isKindOf(KINDOF_SHRUBBERY) || !tree->isKindOf(KINDOF_IMMOBILE) || tree->isKindOf(KINDOF_STRUCTURE))
			continue;
		const ModuleInfo &draw = tree->getDrawModuleInfo();
		bool model = false, batched = false;
		for (Int i = 0; i < draw.getCount(); ++i) {
			const ModuleData *data = draw.getNthData(i);
			if (!data) continue;
			batched |= data->getAsW3DTreeDrawModuleData() != nullptr;
			model |= data->getAsW3DModelDrawModuleData() != nullptr;
		}
		if (!model && !batched) continue;

		const bool sways = hasModule(tree->getClientUpdateModuleInfo(), "SwayClientUpdate");
		const ModuleInfo &behavior = tree->getBehaviorModuleInfo();
		const bool woody = batched || sways || tree->getEditorSorting() == ES_SHRUBBERY ||
			(hasModule(behavior, "ToppleUpdate") && hasModule(behavior, "FlammableUpdate"));
		AsciiString name = tree->getName();
		name.toLower();
		if (!TreeWind::isTree(name.str(), tree->getTemplateGeometryInfo().getMaxHeightAbovePosition(), woody))
			continue;

		const bool leafless = TreeWind::isBare(name.str());
		if (!leafless) ++total;
		// Batched trees get wind directly from the tree buffer.
		if (!batched && !sways)
			(leafless ? bare : stationary).push_back(tree->getTemplateID());
	}
	wind.resolve(total, stationary, bare);
	return wind;
}

//-------------------------------------------------------------------------------------------------
/** device independent implementation for common terrain visual systems */
//-------------------------------------------------------------------------------------------------
Bool TerrainVisual::load( AsciiString filename )
{

	// save the filename
	if (filename.isEmpty())
		return FALSE;

	m_filenameString = filename;
	m_treeWind = mapTreeWind();

	return TRUE;;  // success

}  // end load

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void TerrainVisual::crc( Xfer *xfer )
{

}  // end CRC

// ------------------------------------------------------------------------------------------------
/** Xfer
	* Version Info:
	* 1: Initial version */
// ------------------------------------------------------------------------------------------------
void TerrainVisual::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

}  // end xfer

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void TerrainVisual::loadPostProcess( void )
{

}  // end loadPostProcess







SeismicSimulationFilterBase::SeismicSimStatusCode DomeStyleSeismicFilter::filterCallback( WorldHeightMapInterfaceClass *heightMap, const SeismicSimulationNode *node )
{

  Int life = node->m_life;

  if ( heightMap == NULL )
    return SEISMIC_STATUS_INVALID;


  if ( life == 0 )
    return SEISMIC_STATUS_ACTIVE;
  if ( life < 15 )
  {
    // ADD HEIGHT BECAUSE THE EXPLOSION IS PUSHING DIRT UP

    Real magnitude = node->m_magnitude;

    Real offsScalar =  magnitude / (Real)life; // real-life, get it?
    Int radius = node->m_radius;
    Int border = heightMap->getBorderSize();
    Int centerX = node->m_center.x + border ;
    Int centerY = node->m_center.y + border ;

    UnsignedInt workspaceWidth = radius*2;
    Real *workspace = NEW( Real[ sqr(workspaceWidth) ] );
    Real *workspaceEnd = workspace + sqr(workspaceWidth);


    for ( Real *t = workspace; t < workspaceEnd; ++t ) *t = 0.0f;// clear the workspace

    // x is used after the loop; VC6 for-scope let it escape.
    Int x;
    for (x = 0; x < radius; ++x)
    {
      for (Int y = 0; y < radius; ++y)
      {

        Real distance = sqrt( sqr(x) + sqr(y) );//Pythagoras
    
        if ( distance < radius )
        {
          Real distScalar = cos( ( distance / radius * (PI/2) ) );
          Real height = (offsScalar * distScalar); 

          workspace[ (radius + x) +  workspaceWidth * (radius + y) ] = height + heightMap->getBilinearSampleSeismicZVelocity( centerX + x,  centerY + y ) ;//kaleidoscope
          
          if ( x != 0 ) // non-zero test prevents cross-shaped double stamp 
          {
      			workspace[ (radius - x) + workspaceWidth * (radius + y) ] = height + heightMap->getBilinearSampleSeismicZVelocity( centerX - x,  centerY + y ) ;
            if ( y != 0 )
              workspace[ (radius - x) + workspaceWidth * (radius - y) ] =  height + heightMap->getBilinearSampleSeismicZVelocity( centerX - x,  centerY - y ) ;
          }
          if ( y != 0 )
      			workspace[ (radius + x) + workspaceWidth * (radius - y) ] = height + heightMap->getBilinearSampleSeismicZVelocity( centerX + x,  centerY - y ) ;
        }
      }
    }

    // stuff the values from the workspace into the heightmap's velocities
    for (x = 0; x < workspaceWidth; ++x)
      for (Int y = 0; y < workspaceWidth; ++y)
    		heightMap->setSeismicZVelocity( centerX - radius + x, centerY - radius + y,  MIN( 9.0f, workspace[  x + workspaceWidth * y ])  );

    delete [] workspace;

    return SEISMIC_STATUS_ACTIVE;
  }
  else
    return SEISMIC_STATUS_ZERO_ENERGY;
}

Real DomeStyleSeismicFilter::applyGravityCallback( Real velocityIn )
{
  Real velocityOut = velocityIn;
  velocityOut -= 1.5f;
  return velocityOut;
}
