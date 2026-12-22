// Aircraft effects the data cannot key (AircraftEffects.h).  EA's aircraft hang their particle
// systems on model condition states, which know damage, exhaust and afterburner but not how fast a
// jet flies, how hard it turns, how high it is or what lies under it, and the Object INI that holds
// those states is in the multiplayer checksum.  This walks the aircraft once a logic frame, works
// those out from the object's own position and orientation, and places systems from
// ParticleSystemReforged.ini (outside the checksum) by name: a name the data lacks places nothing.
//
// Thread: LOGIC-THREAD.md.  It runs from GameClient::update after the drawables' walk, at the sync
// point, where that walk reads the objects too; inside the overlap window it does nothing.  It only
// reads, places client particle systems, light pulses and scorches, and draws its chances from the
// client's random stream, so no logic state and no CRC moves.  Classic graphics and -headless skip it.
// Distributed under the repository's GPL-3.0 terms; see LICENSE.md.

#include "PreRTS.h"	// This must go first in EVERY cpp file int the GameEngine

#include "GameClient/AircraftEffects.h"
#include "GameClient/AircraftWaterRipples.h"
#include "GameClient/AircraftWaterImpact.h"
#include "GameClient/AircraftWaterSurface.h"
#include "GameClient/AircraftSurfacePolicy.h"
#include "Platform/ModernWaterBuild.h"

#include <map>
#include <cstdio>
#include <cstdlib>
#include <string.h>

#include "Common/GameCommon.h"
#include "Common/GlobalData.h"
#include "Common/KindOf.h"
#include "Common/LogicThread.h"
#include "Common/ModelState.h"
#include "Common/TerrainTypes.h"
#include "Common/ThingTemplate.h"
#include "GameClient/ClientRandomValue.h"
#include "GameClient/Display.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameClient/ObserverCamera.h"
#include "GameClient/ParticleSys.h"
#include "GameClient/TerrainVisual.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/PolygonTrigger.h"
#include "GameLogic/TerrainLogic.h"

namespace
{
	// speeds in world units a game second, turn and pitch rates in radians a game second
	const Real VORTEX_TURN = 1.0f;					///< a turn this hard draws the wingtip ribbons (TurnRate 120 to 180 degrees is 2.1 to 3.1)
	const Real VORTEX_MIN_SPEED = 90.0f;
	const UnsignedInt VORTEX_HOLD = 6;			///< logic frames the ribbons stay after the turn eases
	const Real JET_SURFACE_HEIGHT = AircraftSurfacePolicy::JetSurfaceHeight;
	const Real SPRAY_MIN_SPEED = 120.0f;
	const Real FAST_JET_SURFACE_HEIGHT = AircraftSurfacePolicy::FastJetSurfaceHeight;
	const Real GROUND_HEIGHT = 4.0f;				///< on the ground, rolling
	const Real AIRBORNE_HEIGHT = 8.0f;
	const Real ROLL_MIN_SPEED = 45.0f;			///< a takeoff roll fast enough to blow the tarmac's dust
	const Real CONTRAIL_HEIGHT = 40.0f;
	const Real ROTOR_STRENGTH_HEIGHT = AircraftSurfacePolicy::RotorStrengthHeight;
	const Real BARREL_HOT_SECONDS = 2.0f;		///< a burst this long heats the barrels
	const Real BARREL_COOL_SECONDS = 2.5f;	///< and they shimmer this long after it
	const UnsignedInt BURST_GAP = 12;				///< logic frames between shots that still count as one burst

	struct AirState
	{
		Coord3D pos;
		Real heading, pitch, speed;
		UnsignedInt at;			///< the logic frame pos was read on
		Bool known, overWater,rotor;
		Bool supersonicRun;
		UnsignedInt seen;
		UnsignedInt turnedAt;
		UnsignedInt airborneAt;
		Bool touchedDown;
		Bool scorched;
		Bool waterImpacted;
		UnsignedInt burstStart, lastShot, heatUntil;
		ParticleSystemID vortex[ 2 ], contrail[ 2 ], damaged, fall, heat, trail;
		Coord3D tip[ 2 ];
		Bool tipsKnown;
		Bool rotorWaterKnown;
		UnsignedInt rotorWaterFirstFrame;
		// This pass harvests before creating the only tagged, zero-delay,
		// one-update wash systems. The particle manager runs once/frame
		// afterward; repeated drawAgain passes do not emit again. Thus one
		// pending birth interval per owner is sufficient between harvests.
		Bool rotorSprayPending;
		AircraftSurfacePolicy::RotorSpray rotorSpray;
		Real peakTurn, peakPull, peakSpeed;	///< since the last AIRFX line, for tuning the thresholds above
	};

	typedef std::map< DrawableID, AirState > AirMap;
	AirMap s_air;
	UnsignedInt s_lastFrame = 0;
	AircraftWaterRippleBuffer s_water;
	AircraftWaterSurface::Field s_waterSurface;
	Bool s_waterEnabled = FALSE;
	Bool s_surfaceEffectsEnabled = TRUE;
    unsigned s_sprayGeneration=1,s_rotorSprayCount=0;
    AircraftSurfacePolicy::RotorSpray s_rotorSprays[AircraftWaterSurface::MaxFoamSources+AircraftWaterSurface::MaxSources];
    Bool s_traceAirborne=FALSE;
    unsigned long long s_rotorAirborneSystems=0,s_jetAirborneSystems=0;

	Bool modernWaterEnabled()
	{
#if ZH_VULKAN_WATER
		return AircraftEffects_surfaceEffectsEnabled() && !TheGlobalData->m_classicGraphics
			&& TheGlobalData->m_waterStyle == 1;
#else
		return FALSE;
#endif
	}

	void waterImpactRipple( const Coord3D &pos, Real dx, Real dy, Real strength, Real radius )
	{
		if( !modernWaterEnabled() || !TheGameLogic ) return;
		// Deferred impacts may arrive before the first client update after enabling Modern water.
		if( !s_waterEnabled )
		{
			s_water.reset();
			s_waterSurface.Reset();
			s_waterEnabled = TRUE;
		}
		const Real length = WWMath::Sqrt(dx * dx + dy * dy);
		const AircraftWaterRipple ripple = {pos.x, pos.y, pos.z, 0.0f, length > 0.001f ? dx / length : 1.0f,
			length > 0.001f ? dy / length : 0.0f, strength, radius, AircraftWaterImpact};
		s_water.add(ripple, TheGameLogic->getFrame());
	}

	ParticleSystem *create( const char *name )
	{
		const ParticleSystemTemplate *tmp = TheParticleSystemManager->findTemplate( name );
		return tmp ? TheParticleSystemManager->createParticleSystem( tmp ) : NULL;
	}

	/// a one-off system placed in the world
	bool spawn( const char *name, const Coord3D &pos, Bool surfaceEffect = FALSE )
	{
		ParticleSystem *sys = create( name );
		if( sys )
		{
			if( surfaceEffect ) sys->setAircraftSurfaceEffect();
			sys->setPosition( &pos );
			sys->setSaveable( FALSE );
            return true;
		}
        return false;
	}

	void splashLighting(ParticleSystem *sys, Real brightness)
	{
		for (Int key = 0; key < MAX_KEYFRAMES; ++key)
		{
			sys->m_colorKey[key].color.red *= brightness;
			sys->m_colorKey[key].color.green *= brightness;
			sys->m_colorKey[key].color.blue *= brightness;
		}
	}

	ParticleSystem *crashSpray(const char *name, const Coord3D &at, Real surface, Real heading,
		Real scale, Real count, const Coord3D &carry, Real brightness)
	{
		ParticleSystem *sys = create(name);
		if (sys)
		{
			sys->setAircraftSurfaceEffect();
			sys->rotateLocalTransformZ(heading);
			sys->setPosition(&at);
			sys->setSizeMultiplier(scale);
			sys->setBurstCountMultiplier(count);
			sys->setAircraftWaterImpact(surface, carry);
			splashLighting(sys, brightness);
			sys->setSaveable(FALSE);
		}
		return sys;
	}

	void crashFoam(const char *name, const Coord3D &at, Real scale, UnsignedInt delay, Real brightness)
	{
		if (ParticleSystem *sys = create(name))
		{
			sys->setAircraftSurfaceEffect();
			sys->setPosition(&at);
			sys->setSizeMultiplier(scale);
			sys->setInitialDelay(delay);
			sys->setAircraftWaterFoam(at.z, aircraftWaterFoamRadius(scale, TheGlobalData->m_particleScale));
			splashLighting(sys, brightness);
			sys->setSaveable(FALSE);
		}
	}

	/// a system riding the drawable at a point of its model, kept by id until released
	void hold( ParticleSystemID &id, const char *name, Drawable *draw, const Coord3D &local )
	{
		if( id != INVALID_PARTICLE_SYSTEM_ID && TheParticleSystemManager->findParticleSystem( id ) )
			return;
		id = INVALID_PARTICLE_SYSTEM_ID;
		ParticleSystem *sys = create( name );
		if( sys == NULL )
			return;
		sys->setPosition( &local );
		sys->attachToDrawable( draw );
		sys->setSaveable( FALSE );
		id = sys->getSystemID();
	}

	/// stop it emitting; what it already laid lives out its life
	void release( ParticleSystemID &id )
	{
		if( id == INVALID_PARTICLE_SYSTEM_ID )
			return;
		if( ParticleSystem *sys = TheParticleSystemManager->findParticleSystem( id ) )
			sys->destroy();
		id = INVALID_PARTICLE_SYSTEM_ID;
	}

	void releaseAll( AirState &s )
	{
		release( s.vortex[ 0 ] );
		release( s.vortex[ 1 ] );
		release( s.contrail[ 0 ] );
		release( s.contrail[ 1 ] );
		release( s.damaged );
		release( s.fall );
		release( s.heat );
		release( s.trail );
	}

	/// the ground's surface under a point, and whether it is water
	Real surfaceUnder( Real x, Real y, Bool &water )
	{
		// isUnderwater already samples the bed on both its wet and dry paths.
		// Keep its virtual dispatch, sharing that result instead of sampling twice.
		Real ground = 0.0f, waterZ = 0.0f;
		water = TheTerrainLogic->isUnderwater( x, y, &waterZ, &ground ) && waterZ > ground;
		return water ? waterZ : ground;
	}

	/// the name with the ground's kind on it: <base>Water, Snow, Sand, Grass or Dirt
	const char *byGround( char *buffer, size_t size, const char *base, Real x, Real y, Bool water )
	{
		const char *kind = "Dirt";
		if( water )
			kind = "Water";
		else if( TerrainType *tile = TheTerrainVisual ? TheTerrainVisual->getTerrainTile( x, y ) : NULL )
		{
			switch( tile->getClass() )
			{
				case TERRAIN_SNOW_1: case TERRAIN_SNOW_2: case TERRAIN_SNOW_3: case TERRAIN_RUGGED_SNOW: case TERRAIN_FLAT_SNOW:
					kind = "Snow"; break;
				case TERRAIN_DESERT_1: case TERRAIN_DESERT_2: case TERRAIN_DESERT_3: case TERRAIN_SAND: case TERRAIN_LIVE_DESERT:
				case TERRAIN_DRY_DESERT: case TERRAIN_ACCENT_SAND: case TERRAIN_TROPICAL_BEACH: case TERRAIN_BEACH_PARK:
					kind = "Sand"; break;
				case TERRAIN_GRASS: case TERRAIN_SWISS_1: case TERRAIN_SWISS_2: case TERRAIN_SWISS_3: case TERRAIN_EASTERN_EUROPE_1:
				case TERRAIN_EASTERN_EUROPE_2: case TERRAIN_EASTERN_EUROPE_3: case TERRAIN_COBBLESTONE_GRASS: case TERRAIN_ACCENT_GRASS:
				case TERRAIN_FIELD: case TERRAIN_WOOD:
					kind = "Grass"; break;
				default:
					break;
			}
		}
		snprintf( buffer, size, "%s%s", base, kind );
		return buffer;
	}

    // One client-random decision for airborne particles. Rotor pressure and
    // foam consume the same actual wet birth; jet forcing stays separate.
    Bool groundEffectNow(Real height)
    {
        return AircraftSurfacePolicy::EmitGroundEffect(height,[]() {return GameClientRandomValueReal(0.0f,1.0f);});
    }

	Real wrapAngle( Real a )
	{
		while( a > PI ) a -= 2.0f * PI;
		while( a < -PI ) a += 2.0f * PI;
		return a;
	}

	/// a point in the model's own space, along its nose (x), left wing (y) and up (z)
	Coord3D local( Real x, Real y, Real z )
	{
		Coord3D c;
		c.set( x, y, z );
		return c;
	}

	/// the same point in the world
	Coord3D toWorld( const Object *obj, const Coord3D &l )
	{
		const Matrix3D *m = obj->getTransformMatrix();
		Vector3 v;
		Matrix3D::Transform_Vector( *m, Vector3( l.x, l.y, l.z ), &v );
		Coord3D c;
		c.set( v.X, v.Y, v.Z );
		return c;
	}

	void findTips( Drawable *draw, const Object *obj, AirState &s )
	{
		if( s.tipsKnown )
			return;
		s.tipsKnown = TRUE;
		Coord3D bones[ 2 ];
		if( draw->getPristineBonePositions( "WINGTIP", 1, bones, NULL, 2 ) == 2 )
		{
			s.tip[ 0 ] = bones[ 0 ];
			s.tip[ 1 ] = bones[ 1 ];
			return;
		}
		const Real r = obj->getGeometryInfo().getMajorRadius();
		s.tip[ 0 ] = local( -0.3f * r, 0.7f * r, 0.0f );
		s.tip[ 1 ] = local( -0.3f * r, -0.7f * r, 0.0f );
	}

	Bool nameHas( const Object *obj, const char *part )
	{
		return strstr( obj->getTemplate()->getName().str(), part ) != NULL;
	}

	Bool fliesOnWings( const Object *obj )
	{
		const AIUpdateInterface *ai = obj->getAI();
		const Locomotor *loco = ai ? ai->getCurLocomotor() : NULL;
		// The Kargu quadcopter borrows the MiG's winged flight for its scripted launch.
		return loco && loco->getAppearance() == LOCO_WINGS && (loco->getLegalSurfaces() & LOCOMOTORSURFACE_AIR)
			&& obj->getTemplate()->getName() != "TurkiyeKarguDrone";
	}

	void updateJet( Drawable *draw, Object *obj, AirState &s, UnsignedInt now, Real turnRate,
		Real speed, Real accel, Real height, Bool water, Real surface, Bool fixedWingPass )
	{
		const Coord3D *pos = obj->getPosition();
		const Real r = obj->getGeometryInfo().getMajorRadius();
		const Bool dead = obj->isEffectivelyDead();
		char name[ 64 ];
		findTips( draw, obj, s );

		if( height > AIRBORNE_HEIGHT )
		{
			s.airborneAt = now;
			s.touchedDown = FALSE;
		}

		// wingtip vortices, only in a hard turn (EA's always-on JetContrail is switched off in the data)
		if( !dead && height > 20.0f && speed > VORTEX_MIN_SPEED && fabs( turnRate ) > VORTEX_TURN )
			s.turnedAt = now;
		if( s.turnedAt != 0 && now - s.turnedAt <= VORTEX_HOLD )
		{
			hold( s.vortex[ 0 ], "ReforgedWingtipVortex", draw, s.tip[ 0 ] );
			hold( s.vortex[ 1 ], "ReforgedWingtipVortex", draw, s.tip[ 1 ] );
		}
		else
		{
			release( s.vortex[ 0 ] );
			release( s.vortex[ 1 ] );
		}

		// a low pass over water throws spray behind it
		const Bool modern = modernWaterEnabled();
        if( AircraftEffects_surfaceEffectsEnabled() && water && !dead && height>=0 && speed>SPRAY_MIN_SPEED
            && (!modern || (fixedWingPass && TheGlobalData->m_waterSplashes)) && groundEffectNow(height) )
		{
			Coord3D behind = toWorld( obj, local( -r, 0.0f, 0.0f ) );
			Bool behindWet = TRUE;
			behind.z = (modern ? surfaceUnder(behind.x, behind.y, behindWet) : surface) + 0.5f;
			if( behindWet && spawn("ReforgedJetSprayWater",behind,TRUE) && s_traceAirborne ) ++s_jetAirborneSystems;
		}

		// the runway: tyre smoke on touchdown, the tarmac's dust blown back on the takeoff roll
		if( AircraftEffects_surfaceEffectsEnabled() && !dead && height < GROUND_HEIGHT )
		{
			if( !s.touchedDown && s.airborneAt != 0 && now - s.airborneAt < LOGICFRAMES_PER_SECOND && speed > 30.0f )
			{
				s.touchedDown = TRUE;
				spawn( "ReforgedTyreSmoke", toWorld( obj, local( -0.2f * r, 0.15f * r, -1.0f ) ), TRUE );
				spawn( "ReforgedTyreSmoke", toWorld( obj, local( -0.2f * r, -0.15f * r, -1.0f ) ), TRUE );
			}
			if( speed > ROLL_MIN_SPEED && accel > 0.0f && ( now & 1 ) == 0 )
			{
				Coord3D behind = toWorld( obj, local( -1.2f * r, 0.0f, 0.0f ) );
				behind.z = surface + 0.5f;
				spawn( byGround( name, sizeof( name ), "ReforgedRunwayBlast", behind.x, behind.y, FALSE ), behind, TRUE );
			}
		}
		else if( height < GROUND_HEIGHT )
			s.touchedDown = TRUE; // Enabling the option later must not replay a missed landing.

		// the grey smoke of a hurt jet, the step below EA's REALLYDAMAGED black
		const ModelConditionFlags &flags = draw->getModelConditionFlags();
		if( !dead && height > AIRBORNE_HEIGHT && flags.test( MODELCONDITION_DAMAGED ) && !flags.test( MODELCONDITION_REALLY_DAMAGED ) )
			hold( s.damaged, "ReforgedJetDamagedSmokeGrey", draw, local( -0.8f * r, 0.0f, 0.0f ) );
		else
			release( s.damaged );

		// the fall: a smoke line off one wingtip, which the jet's own roll winds into a spiral, parts
		// breaking off, and a furrow of scorches where it hits
		if( dead && AircraftEffects_surfaceEffectsEnabled() )
		{
			if( height > GROUND_HEIGHT )
			{
				hold( s.fall, "ReforgedJetFallSmoke", draw, s.tip[ 0 ] );
				if( ParticleSystem *sys = TheParticleSystemManager->findParticleSystem(s.fall) )
					sys->setAircraftSurfaceEffect();
				if( now % 10 == 0 )
					spawn( "ReforgedJetFallDebris", *pos, TRUE );
			}
			else
			{
				// Water suppresses the scorch, but the wreck must stop emitting fall smoke.
				release( s.fall );
				if( !s.scorched && (!water || !modernWaterEnabled()) )
				{
					s.scorched = TRUE;
					const Matrix3D *m = obj->getTransformMatrix();
					Vector3 ahead = m->Get_X_Vector();
					ahead.Z = 0.0f;
					if( ahead.Length2() > 0.0f )
						ahead.Normalize();
					for( Int i = 0; i < 3; ++i )
					{
						Coord3D at = *pos;
						at.x -= ahead.X * r * ( 0.9f * i );
						at.y -= ahead.Y * r * ( 0.9f * i );
						TheGameClient->addScorch( &at, r * ( 0.55f - 0.1f * i ), SCORCH_1 );
					}
				}
			}
		}
		else if( dead )
		{
			release(s.fall);
			if( height <= GROUND_HEIGHT ) s.scorched = TRUE;
		}

		const Bool flyingAurora = !dead && nameHas( obj, "Aurora" ) && height > AIRBORNE_HEIGHT;
		const AIUpdateInterface *ai = obj->getAI();
		s.supersonicRun = flyingAurora && ai && ai->getCurLocomotorSetType() == LOCOMOTORSET_SUPERSONIC;

		// the Aurora's own contrail, high and straight; the built jets keep none in level flight
		if( flyingAurora && height > CONTRAIL_HEIGHT && speed > 60.0f )
		{
			hold( s.contrail[ 0 ], "ReforgedAuroraContrail", draw, s.tip[ 0 ] );
			hold( s.contrail[ 1 ], "ReforgedAuroraContrail", draw, s.tip[ 1 ] );
		}
		else
		{
			release( s.contrail[ 0 ] );
			release( s.contrail[ 1 ] );
		}
	}

	void updateHelicopter( Drawable *draw,Object *obj,AirState &s,Real height,Bool water,Real surface,UnsignedInt now,const WaterHandle *receiver )
	{
        if(obj->isEffectivelyDead() || !groundEffectNow(height)) return;
        // Exactly one unchanged-template puff per admitted update.
		const Coord3D *pos = obj->getPosition();
		Coord3D under = *pos;
		under.z = surface + 1.0f;
		char name[ 64 ];
		byGround( name, sizeof( name ), "ReforgedRotorWash", pos->x, pos->y, water );
        if(ParticleSystem *sys=create(name)) {
            sys->setAircraftSurfaceEffect();sys->setPosition(&under);sys->setSaveable(FALSE);
            if(s_waterEnabled && water
                && receiver && receiver->m_polygon && !receiver->m_polygon->isRiver()) {
                const AircraftSurfacePolicy::RotorSpray spray={static_cast<unsigned>(draw->getID()),now,s.rotorWaterFirstFrame,s_sprayGeneration,
                    pos->x,pos->y,surface,std::clamp(max(58.0f,obj->getGeometryInfo().getMajorRadius()*3.5f),32.0f,112.0f),
                    .2f+.65f*(1-height/ROTOR_STRENGTH_HEIGHT)};
                sys->setRotorWaterSpray(spray);
            }
            if(s_traceAirborne) ++s_rotorAirborneSystems;
        }
#if !ZH_VULKAN_WATER
        if(water && TheGameLogic->getFrame()%4==0) {
            Coord3D rotor=*pos;
            rotor.z+=.8f*obj->getGeometryInfo().getMaxHeightAbovePosition();
            spawn("ReforgedRotorTipRing",rotor,TRUE);
        }
#endif
	}

	/// a Comanche's or a Spectre's gun after a long burst: an invisible heat source at the muzzle
	void updateBarrels( Drawable *draw, Object *obj, AirState &s, UnsignedInt now )
	{
		if( !nameHas( obj, "Comanche" ) && !nameHas( obj, "SpectreGunship" ) )
			return;
		const ModelConditionFlags &flags = draw->getModelConditionFlags();
		if( flags.test( MODELCONDITION_FIRING_A ) || flags.test( MODELCONDITION_FIRING_B ) )
		{
			if( s.lastShot == 0 || now - s.lastShot > BURST_GAP )
				s.burstStart = now;
			s.lastShot = now;
			if( now - s.burstStart >= (UnsignedInt)( BARREL_HOT_SECONDS * LOGICFRAMES_PER_GAME_SECOND ) )
				s.heatUntil = now + (UnsignedInt)( BARREL_COOL_SECONDS * LOGICFRAMES_PER_GAME_SECOND );
		}
		// heat only: nothing to place unless the Heat Haze option draws it
		if( now < s.heatUntil && TheGlobalData->m_useHeatEffects && !TheGlobalData->m_classicGraphics )
		{
			Coord3D muzzle;
			if( draw->getPristineBonePositions( "MUZZLE", 1, &muzzle, NULL, 1 ) != 1 )
				muzzle = local( 0.7f * obj->getGeometryInfo().getMajorRadius(), 0.0f, -2.0f );
			hold( s.heat, "ReforgedBarrelHeat", draw, muzzle );
		}
		else
			release( s.heat );
	}
}

void AircraftEffects_reset( void )
{
	s_air.clear();
	s_water.reset();
	s_waterSurface.Reset();
	s_waterEnabled = FALSE;
	s_surfaceEffectsEnabled = TRUE;
    s_traceAirborne=FALSE;s_rotorAirborneSystems=s_jetAirborneSystems=0;
	s_lastFrame = 0;
    ++s_sprayGeneration;if(!s_sprayGeneration) ++s_sprayGeneration;
    s_rotorSprayCount=0;
}

bool AircraftEffects_hasVapourCone( const Drawable *draw )
{
	const auto it = s_air.find( draw->getID() );
	return it != s_air.end() && it->second.known && it->second.supersonicRun;
}

void AircraftEffects_rotorSprayBorn(const AircraftSurfacePolicy::RotorSpray &spray)
{
    if(spray.generation!=s_sprayGeneration || !s_waterEnabled) return;
    auto it=s_air.find(static_cast<DrawableID>(spray.owner));
    if(it==s_air.end()) return;
    AirState &state=it->second;
    if(!state.rotorSprayPending) {
        state.rotorSpray=spray;
        state.rotorSprayPending=TRUE;
    }
}

bool AircraftEffects_surfaceEffectsEnabled()
{
	return TheGlobalData && TheGlobalData->m_aircraftSurfaceEffects && !TheGlobalData->m_headless;
}

bool AircraftEffects_waterCrashEnabled()
{
#if ZH_VULKAN_WATER
	return AircraftEffects_surfaceEffectsEnabled() && !TheGlobalData->m_classicGraphics
		&& (TheGlobalData->m_waterStyle == 0 || TheGlobalData->m_waterStyle == 1);
#else
	return false;
#endif
}

bool AircraftEffects_isWaterImpact( float x, float y, float height, float &level )
{
	if( !AircraftEffects_waterCrashEnabled() || !TheTerrainLogic ) return false;
	Bool water;
	level = surfaceUnder(x, y, water);
	if( !water || height > level + 1.0f ) return false;
	const Coord3D at = {x, y, height};
	return height <= level || TheTerrainLogic->findBridgeAt(&at) == NULL;
}

void AircraftEffects_waterImpact( const Drawable *draw, float x, float y, float level,
	float radius, float directionX, float directionY, float impactSpeed )
{
	LOGIC_AFTER_TICK( [=]() { AircraftEffects_waterImpact(draw, x, y, level, radius, directionX, directionY, impactSpeed); } );
	// Drawables survive through the tick's deferred effects, even if their object was destroyed.
	if( !AircraftEffects_waterCrashEnabled() || !draw || !TheTerrainLogic || !TheParticleSystemManager ) return;
	AirState &s = s_air[draw->getID()];
	if( s.waterImpacted ) return;

	Bool water;
	const Real surface = surfaceUnder(x, y, water);
	if( !water || fabs(surface - level) > 1.0f ) return;
	s.waterImpacted = TRUE;
	if( draw->getFullyObscuredByShroud() || draw->isDrawableEffectivelyHidden() ) return;
	const Coord3D at = {x, y, surface};
	// The actual crossing can lie in fog even when the wreck's endpoint is visible. This gates
	// surface ripples independently of Water Splashes; delayed foam rechecks at its own birth.
	if( !ThePartitionManager ||
		ThePartitionManager->getShroudStatusForPlayer(TheObserverCamera.getShroudPlayerIndex(), &at) != CELLSHROUD_CLEAR ) return;
	const Real force = WWMath::Clamp(impactSpeed / 100.0f, 0.25f, 1.0f);
	waterImpactRipple(at, directionX, directionY, 0.55f + 0.45f * force, max(65.0f, radius * 4.0f));
	if( !TheGlobalData->m_waterSplashes || !TheGameClient ) return;
	Real brightness = 1.0f;
	if( !TheGameClient->getAircraftWaterSplashLighting(&at, brightness) ) return;

	// A symmetric local fan is rotated into actual travel. Carry is in world units per game
	// second, converted once here; a vertical entry has no arbitrary eastward throw.
	const AircraftWaterTravel travel = aircraftWaterTravel(directionX, directionY);
	const Real heading = WWMath::Atan2(travel.y, travel.x);
	const Coord3D carry = {travel.x * travel.inheritedSpeed / LOGICFRAMES_PER_GAME_SECOND,
		travel.y * travel.inheritedSpeed / LOGICFRAMES_PER_GAME_SECOND, 0};
	const Real scale = WWMath::Clamp(radius / 15.0f, 1.0f, 1.5f);
	const Real foamScale = WWMath::Clamp(radius / 15.0f, 0.65f, 1.1f);
	const Real lift = 0.75f;
	Coord3D sprayAt = at; sprayAt.z += lift;
	const Real count = WWMath::Clamp(radius / 15.0f, 0.75f, 1.5f) * (0.8f + 0.2f * force);
	ParticleSystem *spray = crashSpray("ReforgedAircraftWaterPlume", sprayAt, surface, heading, scale, count, carry, brightness);
	crashSpray("ReforgedAircraftWaterSheet", sprayAt, surface, heading, scale, count, carry, brightness);
	if( spray )
	{
		// Independent along/lateral/vertical samples produce four compact, staggered returns.
		// Existing finite systems delay foam until those drops return; their birth admission
		// rechecks the live water sheet, a compact wet footprint and the option.
		for( unsigned i = 0; i < AircraftWaterReturnCount; ++i )
		{
			const AircraftWaterReturnSample sample = aircraftWaterReturnSample(i);
			Coord3D returned;
			UnsignedInt delay = 0;
			if( spray->getAircraftWaterReturn(sample.along, sample.lateral, sample.vertical, &returned, &delay) )
				crashFoam("ReforgedAircraftWaterFoam", returned, sample.size * foamScale,
					delay + 2 * LOGICFRAMES_PER_RETAIL_FRAME, brightness);
		}
	}
	crashFoam("ReforgedAircraftWaterFoam", at, foamScale, 0, brightness);
	crashFoam("ReforgedAircraftWaterEntryFoam", at, scale, 0, brightness);

	// Modern keeps its existing shader ripple. Reforged Classic keeps its authored expanding
	// rings at the previous effective scale and center-depth cutoff, including shallow shores.
	Real waterLevel = 0, groundLevel = 0;
	if( !modernWaterEnabled() && radius >= 3.0f && TheTerrainLogic->isUnderwater(x, y, &waterLevel, &groundLevel)
		&& waterLevel-groundLevel >= 1.0f )
	{
		const Real ringScale = WWMath::Clamp(radius / 15.0f, 1.8f, 3.5f);
		const Coord3D ringVelocity = {ringScale, ringScale, ringScale};
		const char *rings[] = {"WaterSplashRing", "WaterSplashRingLate"};
		for( unsigned i = 0; i < 2; ++i )
			if( ParticleSystem *ring = create(rings[i]) )
			{
				ring->setAircraftSurfaceEffect();
				ring->setPosition(&at);
				ring->setSizeMultiplier(ringScale);
				ring->setVelocityMultiplier(&ringVelocity);
				splashLighting(ring, brightness);
				ring->setSaveable(FALSE);
			}
	}
}

unsigned AircraftEffects_copyWaterRipples( AircraftWaterRipple *out, unsigned capacity )
{
	if( !AircraftEffects_surfaceEffectsEnabled() ) return 0;
	return s_water.copy(out, capacity);
}

void AircraftEffects_queueWaterTurns(unsigned frame,const AircraftWaterSurface::TurnBatch &turns)
{
	s_waterSurface.QueueTurns(frame,turns);
}

const AircraftWaterSurface::Snapshot &AircraftEffects_waterSurface()
{
	static const AircraftWaterSurface::Snapshot empty;
	// Air Wash/Crash only gates aircraft. Its old field is cleared at the
	// setting change, and boats can keep using the pool with air effects off.
	if( !AircraftEffects_surfaceEffectsEnabled() && (s_waterEnabled || !s_waterSurface.Published().turnTileMask) ) return empty;
	return s_waterSurface.Published();
}

void AircraftEffects_update( void )
{
	if( LogicThread::isInsideWindow() ) return;
	const Bool surfaceEffectsEnabled = AircraftEffects_surfaceEffectsEnabled();
    s_traceAirborne=std::getenv("ZH_AIRCRAFT_WATER_FOAM_TRACE")!=NULL;
	if( !surfaceEffectsEnabled && s_surfaceEffectsEnabled && TheParticleSystemManager )
	{
		// A live preference can change while the logic frame is paused/unchanged.
		// Retire only owned wash/crash systems now, before the same-frame return below.
		auto &systems = TheParticleSystemManager->getAllParticleSystems();
		for( auto it = systems.begin(); it != systems.end(); )
		{
			ParticleSystem *sys = *it++;
			if( sys && sys->isAircraftSurfaceEffect() ) sys->deleteInstance();
		}
	}
	s_surfaceEffectsEnabled = surfaceEffectsEnabled;
	const Bool enabled = modernWaterEnabled();
	if( enabled != s_waterEnabled ) {
        s_water.reset();s_waterSurface.Reset();
        ++s_sprayGeneration;if(!s_sprayGeneration) ++s_sprayGeneration;
        s_rotorSprayCount=0;
        for(auto &entry:s_air) {entry.second.rotorSprayPending=FALSE;entry.second.rotorWaterKnown=FALSE;}
    }
	s_waterEnabled = enabled;
	if( TheGlobalData == NULL || TheGlobalData->m_classicGraphics || TheGlobalData->m_headless
			|| TheGameLogic == NULL || TheGameClient == NULL || TheParticleSystemManager == NULL || TheTerrainLogic == NULL )
		return;
	const UnsignedInt now = TheGameLogic->getFrame();
	if( now < s_lastFrame ) {
		s_air.clear();	// a new match: the ids start over
        s_rotorAirborneSystems=s_jetAirborneSystems=0;
        ++s_sprayGeneration;if(!s_sprayGeneration) ++s_sprayGeneration;
    }
	if( now == s_lastFrame )
		return;
	s_lastFrame = now;
    s_rotorSprayCount=0;
    for(auto &entry:s_air) {
        AirState &state=entry.second;
        if(state.rotorSprayPending && state.rotorSpray.frame<now) {
            if(enabled && s_rotorSprayCount<sizeof(s_rotorSprays)/sizeof(s_rotorSprays[0]))
                s_rotorSprays[s_rotorSprayCount++]=state.rotorSpray;
            state.rotorSprayPending=FALSE;
        }
    }
    bool accepted[sizeof(s_rotorSprays)/sizeof(s_rotorSprays[0])]={};
    struct SpraySurface {Bool water;Real level;const WaterHandle *receiver;};
    SpraySurface spraySurfaces[sizeof(s_rotorSprays)/sizeof(s_rotorSprays[0])]={};
    if(enabled) {
        for(unsigned i=0;i<s_rotorSprayCount;++i) {
            const auto &spray=s_rotorSprays[i];
            Bool water=FALSE;
            const Real level=surfaceUnder(spray.x,spray.y,water);
            const WaterHandle *receiver=water?TheTerrainLogic->getWaterHandle(spray.x,spray.y):NULL;
            spraySurfaces[i]={water,level,receiver};
            accepted[i]=water && std::fabs(level-spray.level)<.25f && receiver && receiver->m_polygon && !receiver->m_polygon->isRiver();
            if(!accepted[i]) s_waterSurface.StopSource(spray.owner);
        }
        s_waterSurface.BeginRotorSprays(s_rotorSprays,s_rotorSprayCount,now,accepted);
    }

	const Real perSecond = (Real)LOGICFRAMES_PER_GAME_SECOND;

	for( Drawable *draw = TheGameClient->getDrawableList(); draw; draw = draw->getNextDrawable() )
	{
		Object *obj = draw->getObject();
		if( obj == NULL || obj->getDrawable() != draw )
			continue;
		const Bool aircraft = obj->isKindOf( KINDOF_AIRCRAFT );
		const Bool flare = !aircraft && obj->getTemplate()->getName() == "CountermeasureFlare";
		const Bool bomb = !aircraft && ( nameHas( obj, "AuroraBomb" ) || nameHas( obj, "CarpetBomb" ) );
		if( !aircraft && !flare && !bomb )
			continue;

		AirState &s = s_air[ draw->getID() ];
		if( !s.known )
		{
			const Bool impacted = s.waterImpacted;
			memset( &s, 0, sizeof( s ) );
			s.waterImpacted = impacted;
			for( Int i = 0; i < 2; ++i )
				s.vortex[ i ] = s.contrail[ i ] = INVALID_PARTICLE_SYSTEM_ID;
			s.damaged = s.fall = s.heat = s.trail = INVALID_PARTICLE_SYSTEM_ID;
		}
		s.seen = now;
        const Bool rotor=aircraft && obj->isKindOf(KINDOF_PRODUCED_AT_HELIPAD);
        s.rotor=rotor;

        // The receipt array is harvested in owner order. Register at this
        // drawable's usual admission position, while retaining old owners.
        unsigned lo=0,hi=s_rotorSprayCount;
        const unsigned owner=static_cast<unsigned>(draw->getID());
        while(lo<hi) {const unsigned mid=(lo+hi)/2;if(s_rotorSprays[mid].owner<owner) lo=mid+1;else hi=mid;}
        if(lo<s_rotorSprayCount && s_rotorSprays[lo].owner==owner && accepted[lo]) {
            s_waterSurface.AddRotorSpray(s_rotorSprays[lo],now,true);accepted[lo]=false;
        }

		if( draw->getFullyObscuredByShroud() || draw->isDrawableEffectivelyHidden() )
		{
			releaseAll( s );
			if( enabled && !rotor ) s_waterSurface.StopSource(draw->getID());
			s.known = FALSE;
			continue;
		}

		if( rotor && !AircraftEffects_surfaceEffectsEnabled() )
		{
			// Rotor surface work is the only consumer of terrain/flight samples here.
			// Gun heat remains an independent ordinary aircraft effect.
			updateBarrels(draw, obj, s, now);
			s.pos = *obj->getPosition();
			s.at = now;
			s.overWater = FALSE;
			s.known = TRUE;
			continue;
		}
		const Coord3D *pos = obj->getPosition();
		Bool water = FALSE;
        const bool sampled=lo<s_rotorSprayCount && s_rotorSprays[lo].owner==owner
            && s_rotorSprays[lo].x==pos->x && s_rotorSprays[lo].y==pos->y;
        const Real surface=sampled?spraySurfaces[lo].level:surfaceUnder(pos->x,pos->y,water);
        if(sampled) water=spraySurfaces[lo].water;
		const Real height = pos->z - surface;

		if( flare )
		{
			// A flare lights nearby surfaces. A fixed reach lets the ground fall out of range at altitude.
			if( height > 1.0f && ( (now + draw->getID()) & 1 ) == 0 )
			{
				RGBColor warm;
				warm.red = 0.36f; warm.green = 0.29f; warm.blue = 0.20f;
				TheDisplay->createLightPulse( pos, &warm, 1.0f, 48.0f, 0, 3 );
			}
			s.known = TRUE;
			continue;
		}
		if( bomb )
		{
			if( height > GROUND_HEIGHT )
				hold( s.trail, "ReforgedBombTrail", draw, local( 0.0f, 0.0f, 0.0f ) );
			else
				release( s.trail );
			s.known = TRUE;
			continue;
		}

		// Physics catches crossings even on the tick the wreck is deleted; this also covers
		// scripted/held helicopter movement between the physics steps.
		if( AircraftEffects_waterCrashEnabled() && s.known && water && pos->z < s.pos.z && s.pos.z > surface && pos->z <= surface
			&& (obj->isEffectivelyDead() || draw->getModelConditionFlags().test(MODELCONDITION_DYING)) )
			AircraftEffects_waterImpact(draw, pos->x, pos->y, surface, obj->getGeometryInfo().getMajorRadius(),
				(pos->x-s.pos.x) * perSecond / (Real)(now > s.at ? now-s.at : 1),
				(pos->y-s.pos.y) * perSecond / (Real)(now > s.at ? now-s.at : 1),
				(s.pos.z-pos->z) * perSecond / (Real)(now > s.at ? now-s.at : 1));

		if( enabled && !rotor && (!water || obj->isEffectivelyDead()) ) s_waterSurface.StopSource(draw->getID());
		const Matrix3D *m = obj->getTransformMatrix();
		const Vector3 nose = m->Get_X_Vector();
		const Real heading = WWMath::Atan2( nose.Y, nose.X );
		// The object's matrix carries the heading only: an aircraft's pitch and bank are the drawable's
		// (Drawable::calcPhysicsXform*), so the nose's Z was always 0 and a pull-out never showed. The
		// pull is read off the flight path instead, its climb angle from one step to the next.
		Real pitch = s.pitch;
		Real speed = 0.0f, turnRate = 0.0f, pitchRate = 0.0f, accel = 0.0f;
		Real horizontalSpeed = 0.0f, elapsed = 0.0f;
		if( s.known )
		{
			// a pass that caught up several ticks at once divides by all of them
			const Real ticks = (Real)( now > s.at ? now - s.at : 1 );
			Coord3D step = *pos;
			step.sub( &s.pos );
			speed = step.length() * perSecond / ticks;
			turnRate = wrapAngle( heading - s.heading ) * perSecond / ticks;
			// under two units a tick (a hover, a helicopter slowing) a hair of height swings the angle wide:
			// a stopping Comanche logged 47 rad/s
			const Real across = WWMath::Sqrt( step.x * step.x + step.y * step.y );
			horizontalSpeed = across * perSecond / ticks;
			elapsed = ticks / perSecond;
			if( across > 2.0f * ticks )
			{
				pitch = WWMath::Atan2( step.z, across );
				// only against a climb angle the last step measured too
				if( s.speed > 2.0f * perSecond )
					pitchRate = ( pitch - s.pitch ) * perSecond / ticks;
			}
			accel = speed - s.speed;
		}

		const Bool fixedWingPass = enabled && water && !rotor && fliesOnWings(obj);
		const Bool rotorWater=enabled && rotor && water && AircraftSurfacePolicy::GroundEffectShare(height)>0;
		const WaterHandle *rotorReceiver=rotorWater?(sampled?spraySurfaces[lo].receiver:TheTerrainLogic->getWaterHandle(pos->x,pos->y)):NULL;
		const Bool planarRotorWater=rotorWater && rotorReceiver && rotorReceiver->m_polygon && !rotorReceiver->m_polygon->isRiver();
		if(planarRotorWater && !s.rotorWaterKnown) s.rotorWaterFirstFrame=now;
		s.rotorWaterKnown=planarRotorWater;
		if( rotor && AircraftEffects_surfaceEffectsEnabled() )
			updateHelicopter( draw,obj,s,height,water,surface,now,rotorReceiver );
		else if( !rotor && s.known )
			updateJet( draw, obj, s, now, turnRate, speed, accel, height, water, surface, fixedWingPass );
		if( enabled && water && height >= 0.0f && !obj->isEffectivelyDead()
			&& !draw->getModelConditionFlags().test(MODELCONDITION_DYING) )
		{
			if( fixedWingPass && s.overWater && elapsed > 0 && elapsed <= .20f && height > GROUND_HEIGHT && horizontalSpeed > 45.0f )
			{
				const Real boom = AircraftWaterSurface::Smooth((horizontalSpeed-220.0f)/145.0f);
				const Real ceiling = JET_SURFACE_HEIGHT + (FAST_JET_SURFACE_HEIGHT-JET_SURFACE_HEIGHT)*boom;
				const Real strength = AircraftWaterSurface::Smooth((horizontalSpeed-45.0f)/105.0f)
					* AircraftWaterSurface::Smooth((ceiling-height)/(.55f*ceiling));
				if( strength > 0 )
				{
					const Real distance = horizontalSpeed*elapsed;
					const AircraftWaterSurface::JetPass pass = {(pos->x-s.pos.x)/distance, (pos->y-s.pos.y)/distance,
						horizontalSpeed, boom, distance};
					s_waterSurface.AddSource(draw->getID(),pos->x,pos->y,surface,
						obj->getGeometryInfo().getMajorRadius(),strength,now,pass);
				}
			}
		}
		s.overWater = water;
		updateBarrels( draw, obj, s, now );

		// the peaks every five seconds, so the thresholds above are tuned to what play reaches
		if( s.known )
		{
			if( fabs( turnRate ) > s.peakTurn ) s.peakTurn = (Real)fabs( turnRate );
			if( pitchRate > s.peakPull ) s.peakPull = pitchRate;
			if( speed > s.peakSpeed ) s.peakSpeed = speed;
			if( now % ( 5 * LOGICFRAMES_PER_GAME_SECOND ) == 0 && s.peakSpeed > 0.0f )
			{
				DEBUG_LOG(( "AIRFX frame %d %s turn %.2f pull %.2f speed %.0f height %.0f\n", now,
					obj->getTemplate()->getName().str(), s.peakTurn, s.peakPull, s.peakSpeed, height ));
				s.peakTurn = s.peakPull = s.peakSpeed = 0.0f;
			}
		}

		s.pos = *pos;
		s.heading = heading;
		s.pitch = pitch;
		s.speed = speed;
		s.at = now;
		s.known = TRUE;
	}

	// what left the map, or this player's sight, lets its systems go
	for( AirMap::iterator it = s_air.begin(); it != s_air.end(); )
	{
		if( it->second.seen != now )
		{
			releaseAll( it->second );
			if( enabled && !it->second.rotor ) s_waterSurface.StopSource(it->first);
			s_air.erase( it++ );
		}
		else
			++it;
	}
	if( enabled || s_waterSurface.HasTurnWork() )
	{
        // A system already born at a fixed patch survives its owner leaving.
        for(unsigned i=0;i<s_rotorSprayCount;++i) if(accepted[i]) s_waterSurface.AddRotorSpray(s_rotorSprays[i],now,true);

		s_waterSurface.Advance(now, LOGICFRAMES_PER_GAME_SECOND, [](float x,float y,float level) {
			Real waterLevel=0,ground=0;
			if(!TheTerrainLogic->isUnderwater(x,y,&waterLevel,&ground) || fabs(waterLevel-level)>=.25f) return 0.0f;
			return max(0.0f,waterLevel-ground);
		});
        if(std::getenv("ZH_WATER_SLOT_TRACE")) {
            const auto &surface=s_waterSurface.Published();
            std::fprintf(stderr,"water-slots: frame=%u total=%u air=%u boats=%u wet=%u tiles=%u\n",now,
                surface.physicalSourceCount,surface.physicalSourceCount-surface.turnSourceCount,
                surface.turnSourceCount,surface.admittedPhysicalSourceCount,surface.count);
        }
        if(std::getenv("ZH_AIRCRAFT_ROTOR_FOAM_TRACE")) {
            const auto &surface=s_waterSurface.Published();
            std::fprintf(stderr,"aircraft-rotor-foam: frame=%u births=[",now);
            for(unsigned i=0;i<s_rotorSprayCount;++i) std::fprintf(stderr,"%s%u",i?",":"",s_rotorSprays[i].owner);
            std::fprintf(stderr,"] deposits=[");
            for(unsigned i=0;i<surface.foamDepositCount;++i) std::fprintf(stderr,"%s%u",i?",":"",surface.foamDepositOwners[i]);
            std::fprintf(stderr,"] physical=%u overflow=%u\n",surface.drivingCount,surface.foamSurface.depositCount);
            for(unsigned i=0;i<s_rotorSprayCount;++i) {
                const auto &spray=s_rotorSprays[i];
                std::fprintf(stderr,"aircraft-rotor-spray: frame=%u owner=%u born=%u patch=(%.3f,%.3f) level=%.3f radius=%.3f strength=%.6f\n",
                    now,spray.owner,spray.frame,spray.x,spray.y,spray.level,spray.radius,spray.strength);
            }
        }
        // Opt-in native evidence counts real positive wet-cell deposits rather
        // than source submissions. It never changes source/solver admission.
        if( std::getenv("ZH_AIRCRAFT_WATER_FOAM_TRACE") && now % LOGICFRAMES_PER_GAME_SECOND == 0 )
        {
            const auto &surface=s_waterSurface.Published();
            std::fprintf(stderr,"aircraft-water-foam: frame=%u physical=%u deposited=%u overflow=%u tiles=%zu owners=[",
                now,surface.drivingCount,surface.foamDepositCount,surface.foamSurface.depositCount,surface.foamSurface.Tiles().size());
            for(unsigned i=0;i<surface.foamDepositCount;++i)
                std::fprintf(stderr,"%s%u",i?",":"",surface.foamDepositOwners[i]);
            std::fprintf(stderr,"] physical_sources=%u physical_jet=%u overflow_jet=%u jet_foam_pieces=%u jet_pieces=%u jet_owners=[",
                surface.physicalSourceCount,surface.physicalJetDepositCount,surface.foamSurface.jetDepositCount,
                surface.foamSurface.jetFoamPieceCount,surface.foamSurface.JetWakeCount());
            for(unsigned i=0;i<surface.physicalJetDepositCount;++i)
                std::fprintf(stderr,"%s%u",i?",":"",surface.physicalJetDepositOwners[i]);
            for(unsigned i=0;i<surface.foamSurface.jetDepositCount;++i)
                std::fprintf(stderr,"%s%u",i || surface.physicalJetDepositCount?",":"",surface.foamSurface.jetDepositOwners[i]);
            std::fprintf(stderr,"]\n");
            std::fprintf(stderr,"aircraft-airborne: frame=%u rotor_systems=%llu jet_systems=%llu\n",
                now,s_rotorAirborneSystems,s_jetAirborneSystems);
            surface.foamSurface.ForEachJetWave([&](const AircraftWaterSurface::JetWave &wave) {
                if(std::fabs(wave.end-double(now)/LOGICFRAMES_PER_GAME_SECOND)>.001) return;
                std::fprintf(stderr,"aircraft-water-jet-pass: frame=%u owner=%u end=(%.3f,%.3f) level=%.3f axis=(%.6f,%.6f) length=%.3f speed=%.3f boom=%.3f\n",
                    now,wave.owner,wave.x,wave.y,wave.level,wave.pass.forwardX,wave.pass.forwardY,wave.pass.length,wave.pass.speed,wave.pass.boom);
            });
        }
		s_water.publish(now, LOGICFRAMES_PER_GAME_SECOND);
	}
}
