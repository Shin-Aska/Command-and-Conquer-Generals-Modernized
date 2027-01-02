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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: FXList.h /////////////////////////////////////////////////////////////////////////////////
// Author: Steven Johnson, December 2001
// Desc:   General Effects Descriptions
///////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#ifndef _FXList_H_
#define _FXList_H_

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "Common/GameMemory.h"
#include "Common/GameType.h"
#include "Common/NameKeyGenerator.h"
#include "Common/STLTypedefs.h"
#include "WWMath/matrix3d.h"

// FORWARD REFERENCES /////////////////////////////////////////////////////////////////////////////
class Drawable;
class FXNugget;
class FXList;
class FXListStore;
struct FXDeathContext;
class INI;
class Object;

// UseCallersRadius controls particle placement. A cloud can have a different
// damaging radius (including secondary-only damage) even in the same FX list.
struct FXRadii
{
	Real caller, hazard;
	FXRadii(Real callerRadius = 0.f, Real hazardRadius = 0.f)
		: caller(callerRadius), hazard(hazardRadius) {}
};

//-------------------------------------------------------------------------------------------------
/**
	What an FX nugget reads of an object, taken when the FX was asked for.  An FX logic plays inside
	a tick runs after the tick (LOGIC-THREAD.md phase 2, M5), when the object may have moved on or
	been destroyed; it plays where and as the object stood at the call.
*/
struct FXObjectView
{
	ObjectID				id;
	Coord3D					position;
	Coord3D					velocity;					///< captured physics velocity, world units per logic frame
	Matrix3D				transform;
	Int							playerIndex;					///< of the controlling player, -1 without one
	Real						boundingCircleRadius;
	/// half the hull's length along the object's +X and half its width along +Y: a BOX geometry's
	/// major and minor radius, the radius both ways for a round one
	Coord2D					footprint;
	/// the object answers clear for every player: always visible, or out of the partition (garrisoned)
	Bool						alwaysClear;
	/// for the bones an FX reads; a drawable the tick destroyed is deleted only after the tick's FX ran
	const Drawable	*drawable;

	void take( const Object *obj );
};

//-------------------------------------------------------------------------------------------------
/**
	An FXNugget encapsulates a particular type of audio/video effect. FXNuggets are virtually
	never used on their own, but rather, as a component of an FXList (see below).
	
	Important notes:

	-- FXNugget is an ABC; all the implementations are (currently) located in FXList.cpp,
	thought they will probably be spread out more as we add more implementations.

	-- As part of an FXList, an FXNugget is shared between multiple units. The implication is that 
	an FXNugget should not require private data storage to do what it needs to do, aside from stuff 
	initialized at FXNugget instantiation time (eg, parameters from an INI file). To help 
	enforce this, all it's methods are declared 'const'. If you can't implement what you
	need within this framework, please *don't* simply de-const things, because it could lead to very
	strange side-effects. Instead, the system will have to be enhanced to allow for multiple instances
	of each FXNugget.

	-- an individual FXNugget is generally not directly accessible to anyone outside of the	
	FXList system; in fact, it could probably be a private class, but isn't, mainly for coding convenience.

	-- Unlike most other game systems, FXNuggets can't be overridden by subsequent INI file 
	loads. This isn't really a problem, because all you really need to do to "override" one is to
	specify a different one.
*/
class FXNugget : public MemoryPoolObject
{
	MEMORY_POOL_GLUE_ABC(FXNugget)
public:

	FXNugget() { }
	//virtual ~FXNugget() { }

	/**
		The main guts of the system: actually perform the sound and/or video effects
		needed. Note that primary and/or secondary can be null, so you must check for this.
	*/
	virtual void doFXPos(const Coord3D *primary, const Matrix3D* primaryMtx = NULL, const Real primarySpeed = 0.0f, const Coord3D *secondary = NULL, FXRadii radii = {}) const = 0;

	/**
		the object-based version... by default, just call the location-based implementation.
		Note that primary and/or secondary can be null, so you must check for this.
	*/
	virtual void doFXObj(const FXObjectView* primary, const FXObjectView* secondary = NULL) const;
	virtual Bool isVisual() const { return TRUE; }
	enum ContactLayer : unsigned { NoContact = 0, WaterImpact = 1, DirtImpact = 2, RiverWake = 4 };
	virtual ContactLayer contactLayer() const { return NoContact; }
	virtual AsciiString getAudioEventName() const { return AsciiString::TheEmptyString; }

	/// How wide a burn this nugget's blast asks for under Battle Marks: 0 has no say, below 0 scorches the ground itself, as wide as the value's size.
	virtual Real blastMarkRadius() const { return 0.0f; }

	/// Dry ground material and sustained surface flashes replaced when an aircraft enters water.
	/// crashBlast scopes extra large-fireball suppression to the two generated impact helpers.
	virtual Bool isDryGroundVisual(Bool = FALSE) const { return FALSE; }

private:

};
EMPTY_DTOR(FXNugget)

//-------------------------------------------------------------------------------------------------
/**
	An FXList is a way of encapsulating a particular set of audio/video effect(s).
	Lots of other game systems (eg, DamageFX) use FXLists to abstract AV effects into data files
	(rather than hardcoding them, which would be suboptimal).
	
	Important notes:

	-- an FXList is specified solely by name, and the only parameters it receives when performing
	its AV effects are a primary (and optional secondary) object position.
	
	-- There is no inheritance or overriding of FXLists; if you need an FXList that is nearly-but-not-quite
	identical to an existing one, you must simply make an entirely new FXList. Realistically, this shouldn't
	be a problem, since they are pretty simple to specify, and don't consume a lot of memory.

	-- an FXList is shared between multiple units. To help 
	enforce this, all it's methods are declared 'const'. If you can't implement the stuff you
	need within this framework, please *don't* simply de-const things, because it could lead to very
	strange side-effects. Instead, the system will have to be enhanced to allow for multiple instances
	of each FXNugget.

	-- Unlike most other game systems, FXList can't be overridden by subsequent INI file 
	loads. This isn't really a problem, because all you really need to do to "override" one is to
	specify a different one.
*/
class FXList
{

public:

	FXList();
	virtual ~FXList();

	/**
		Toss the contents.
	*/
	void clear();
	void collectAudioEvents(std::vector<AsciiString>& events) const;

	/**
		add a nugget to the list. It belongs to the FXList, who is responsible for freeing it.
	*/
	void addFXNugget(FXNugget *fxn)
	{
		m_nuggets.push_back(fxn);
		m_contactLayers |= fxn->contactLayer();
	}

	/// trade contents; the nuggets are owned, so a list cannot be copied
	void swap(FXList &that)
	{
		m_nuggets.swap(that.m_nuggets);
		std::swap(m_contactLayers, that.m_contactLayers);
		std::swap(m_markRadius, that.m_markRadius);
		std::swap(m_splashRadius, that.m_splashRadius);
		std::swap(m_craterRadius, that.m_craterRadius);
		std::swap(m_pressesVegetation, that.m_pressesVegetation);
	}

	/// Battle Marks and Water Splashes: told the list's name once it is parsed, decides whether it is a blast on the ground.
	void noteBlastByName(const char *name);

	/// How wide this list splashes in water under Water Splashes, 0 for not at all.
	Real getSplashRadius() const { return m_splashRadius; }
	bool hasWaterImpact() const { return (m_contactLayers & FXNugget::WaterImpact) != 0; }

	/// inline convenience method to avoid having to check for null.
	inline static void doFXPos(const FXList* fx, const Coord3D *primary, const Matrix3D* primaryMtx = NULL, const Real primarySpeed = 0.0f, const Coord3D *secondary = NULL, FXRadii radii = {}, ObjectID source = INVALID_ID)
	{
		if (fx) fx->doFXPos(primary, primaryMtx, primarySpeed, secondary, radii, FALSE, source);
	}

	/// inline convenience method to avoid having to check for null.
	inline static void doFXObj(const FXList* fx, const Object* primary, const Object* secondary = NULL)
	{
		if (fx)
		{
			fx->doFXObj(primary, secondary);

			//if (fx->)				// here we need to cal doFXRicochet, if fx calls for it

		}

	}

	/// Keep the projectile ID of a water-only death through deferred playback.
	static void doFXWaterImpact(const FXList *fx, const Object *source);
	/// A projectile or checker with a dedicated splash owns its Classic Water contact.
	static bool ownsClassicSplash(const Object *source);

	/// Carries ownership across the deferred draw-module and weapon-bone callbacks.
	class ClassicSplashScope
	{
		bool m_previous;
	public:
		explicit ClassicSplashScope(bool authored);
		~ClassicSplashScope();
	};

	/// The normal jet/helicopter ground and final phases, with a client-only wet-surface replacement.
	inline static void doFXAircraftImpact(const FXList *fx, const Object *aircraft)
	{
		if (fx) fx->doFXObj(aircraft, NULL, TRUE, TRUE, TRUE);
	}

	/// All aircraft death phases, without treating a midair burst as a surface impact.
	inline static void doFXAircraftCrash(const FXList *fx, const Object *aircraft, const Object *secondary = NULL)
	{
		if (fx) fx->doFXObj(aircraft, secondary, FALSE, TRUE, TRUE);
	}
	inline static void doFXAircraftCrashPos(const FXList *fx, const Coord3D *at, const Matrix3D *mtx = NULL)
	{
		if (fx) fx->doFXPos(at, mtx, 0.0f, NULL, 0.0f, TRUE);
	}

	/// Capture a generated crash helper before it disappears. Its gameplay weapon is untouched.
	static Bool doFXAircraftCrashBlast(const FXList *fx, const Object *helper);

protected:


	/**
		The main guts of the system: actually perform the sound and/or video effects
		needed. Note that primary and/or secondary can be null, so you must check for this.
	*/
	void doFXPos(const Coord3D *primary, const Matrix3D* primaryMtx = NULL, const Real primarySpeed = 0.0f, const Coord3D *secondary = NULL, FXRadii radii = {}, Bool aircraftCrash = FALSE, ObjectID source = INVALID_ID) const;

	/**
		the object-based version... by default, just call the location-based implementation.
		Note that primary and/or secondary can be null, so you must check for this.
	*/
	// emitSplash=FALSE is reserved for doFXAircraftCrashBlast: its surface was already checked.
	void doFXObj(const Object* primary, const Object* secondary = NULL, Bool aircraftImpact = FALSE, Bool emitSplash = TRUE, Bool aircraftCrash = FALSE) const;

private:

	/// what the two above do, at once outside a tick and after it for one a tick asked for
	void doFXPosNow(const Coord3D *primary, const Matrix3D* primaryMtx, const Real primarySpeed, const Coord3D *secondary, FXRadii radii, FXDeathContext death, ObjectID source) const;
	void doFXObjNow(const FXObjectView* primary, const FXObjectView* secondary, const Object* primaryObject, Bool aircraftImpact, Bool emitSplash, FXDeathContext death) const;
	void leaveBlastMark(const Coord3D *at) const;

	typedef std::list< FXNugget* > FXNuggetList;

	FXNuggetList m_nuggets;
	unsigned m_contactLayers = 0; ///< particle layers present in this list, classified at load time
	Real m_markRadius;	///< the burn this list leaves on the ground under Battle Marks, 0 for none
	Real m_splashRadius;	///< how wide it splashes in water under Water Splashes, 0 for not at all
	Bool m_pressesVegetation; ///< physical blast or substantial ground scorch, never a chemical spill
	Real m_craterRadius;	///< the dent it digs under Battle Marks, one a spot, 0 for none

};  

//-------------------------------------------------------------------------------------------------
/**
	The "store" used to hold all the FXLists in existence. 
*/
class FXListStore : public SubsystemInterface
{

public:

	FXListStore();
	~FXListStore();

	void init() { }
	void reset();
	void update() { }

	/**
		return the FXList with the given namekey.
		return NULL if no such FXList exists.
	*/
	const FXList *findFXList( const char* name ) const;
	void collectAudioEvents(std::vector<AsciiString>& events) const;
	
	static void parseFXListDefinition(INI* ini);

	/** FXListReforged.ini under Classic Graphics: the file is read, and so checksummed, like anyone's, and
		* its blocks go nowhere. */
	void setClassicDropsBlocks( Bool drops ) { m_classicDropsBlocks = drops; }

private:

	// use the hashing function for Ints. 
	typedef std::hash_map< NameKeyType, FXList, rts::hash<NameKeyType>, rts::equal_to<NameKeyType> > FXListMap;

	FXListMap m_fxmap;

	FXListMap m_beforeMapOverrides;					///< a map.ini's edited lists, as they were before it
	std::vector<NameKeyType> m_addedByMap;	///< names a map.ini brought
	Bool m_classicDropsBlocks = FALSE;
	Bool m_classicDroppedGeneralCopies = FALSE;	///< SupW_ names now answer with EA's plain list

};

// EXTERNALS //////////////////////////////////////////////////////////////////////////////////////
extern FXListStore *TheFXListStore;

#endif // _FXList_H_

