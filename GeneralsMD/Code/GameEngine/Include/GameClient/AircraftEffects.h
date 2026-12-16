// Aircraft effects the data cannot key (AircraftEffects.cpp): wingtip vortices in a hard turn, a low
// pass's spray, runway smoke and dust, the grey smoke of a hurt jet, the fall of a shot-down one, rotor wash by the ground
// under it, the light under a decoy flare, a hot gun barrel's shimmer, a falling bomb's trail and the
// Aurora's contrail and supersonic vapor cone.  Client only, drawn under the Reforged look.
// Distributed under the repository's GPL-3.0 terms; see LICENSE.md.

#pragma once

#ifndef __AIRCRAFTEFFECTS_H_
#define __AIRCRAFTEFFECTS_H_

enum { AircraftWaterRippleCapacity = 16 };

// These values are part of the Modern water shader packet ABI.
enum AircraftWaterRippleKind
{
	AircraftWaterRotor = 0,
	AircraftWaterJet = 1,
	AircraftWaterImpact = 2
};

/// Client-only ripple packet. Only water impacts emit rings during play. Age is in game seconds.
struct AircraftWaterRipple
{
	float x, y, level, age;
	float directionX, directionY, strength, radius;
	unsigned kind;
};

/// Copies at most 16 entries without advancing or otherwise changing the simulation.
extern unsigned AircraftEffects_copyWaterRipples( AircraftWaterRipple *out, unsigned capacity );

namespace AircraftWaterSurface { struct Snapshot; struct TurnBatch; }
namespace AircraftSurfacePolicy { struct RotorSpray; }
/// One explicitly tagged wet rotor system admitted a positive CPU/GPU particle.
/// Deferred render-side notification; only the next client sync consumes it.
extern void AircraftEffects_rotorSprayBorn(const AircraftSurfacePolicy::RotorSpray &spray);
/// Render-side waterline measurements, applied once by the next client sync.
extern void AircraftEffects_queueWaterTurns(unsigned frame,const AircraftWaterSurface::TurnBatch &turns);
/// Latest client-published aircraft and vessel water surface, read-only during rendering.
extern const AircraftWaterSurface::Snapshot &AircraftEffects_waterSurface();

class Drawable;
/// Supersonic attack state captured at the client sync point for the aircraft's model.
extern bool AircraftEffects_hasVapourCone( const Drawable *draw );
/// Flight-induced surface wash and aircraft crash visuals, including legacy aircraft FX.
extern bool AircraftEffects_surfaceEffectsEnabled();
/// Reforged aircraft crash effects for either water style; Classic Graphics keeps the original FX.
extern bool AircraftEffects_waterCrashEnabled();
/// Client-only admission for a crash at/below a real water surface; bridges above it stay dry.
extern bool AircraftEffects_isWaterImpact( float x, float y, float height, float &level );
/// A waterline crossing, captured before physics can delete the wreck; deferred to the client.
/// directionX/Y are actual horizontal travel in world units per game second; impactSpeed is per second.
extern void AircraftEffects_waterImpact( const Drawable *draw, float x, float y, float level,
	float radius, float directionX, float directionY, float impactSpeed );

/// once a client pass, after the drawables' own update; does its work once a logic frame
extern void AircraftEffects_update( void );

/// forget every aircraft without touching a particle system, from GameClient::reset: a load or a new
/// map restores the system and drawable ids, so the ids held here would name someone else's
extern void AircraftEffects_reset( void );

#endif
