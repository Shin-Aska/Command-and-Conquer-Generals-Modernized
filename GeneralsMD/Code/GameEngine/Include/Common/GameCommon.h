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

// FILE: GameCommon.h ////////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------
//                                                                          
//                       Westwood Studios Pacific.                          
//                                                                          
//                       Confidential Information					         
//                Copyright (C) 2001 - All Rights Reserved                  
//                                                                          
//-----------------------------------------------------------------------------
//
// Project:    RTS3
//
// File name:  GameCommon.h
//
// Created:    Steven Johnson, October 2001
//
// Desc:			 This is a catchall header for some basic types and definitions
//							needed by various bits of the GameLogic/GameClient, but that
//							we haven't found a good place for yet. Hopefully this file
//							should go away someday, but for now is a convenient spot.
//
//-----------------------------------------------------------------------------

#pragma once

#ifndef _GAMECOMMON_H_
#define _GAMECOMMON_H_



#define DONT_ALLOW_DEBUG_CHEATS_IN_RELEASE ///< Take of the DONT to get cheats back in to release

//#define _CAMPEA_DEMO

// ----------------------------------------------------------------------------------------------
#include "Lib/BaseType.h"
#include <limits.h>
#include <stddef.h>
#include <string.h>
#include <type_traits>

// ----------------------------------------------------------------------------------------------
#if defined(_INTERNAL) || defined(_DEBUG)
	#define DUMP_PERF_STATS
#else
	#define NO_DUMP_PERF_STATS
#endif

// ----------------------------------------------------------------------------------------------
enum
{
	LOGICFRAMES_PER_SECOND = 30,				///< default tick rate and network protocol clock
	RETAIL_LOGICFRAMES_PER_SECOND = 30,	///< the rate every hard-coded frame count and per-frame amount in EA's code and data was written for
	MSEC_PER_SECOND = 1000
};
const Real LOGICFRAMES_PER_MSEC_REAL = (((Real)LOGICFRAMES_PER_SECOND) / ((Real)MSEC_PER_SECOND));
const Real MSEC_PER_LOGICFRAME_REAL = (((Real)MSEC_PER_SECOND) / ((Real)LOGICFRAMES_PER_SECOND));
const Real LOGICFRAMES_PER_SECONDS_REAL = (Real)LOGICFRAMES_PER_SECOND;
const Real SECONDS_PER_LOGICFRAME_REAL = 1.0f / LOGICFRAMES_PER_SECONDS_REAL;

// ----------------------------------------------------------------------------------------------
// Legacy wall-clock conversions use the protocol clock. Match-specific durations
// and rates use GameSpeedState below.
enum { LOGICFRAMES_PER_RETAIL_FRAME = LOGICFRAMES_PER_SECOND / RETAIL_LOGICFRAMES_PER_SECOND };
static_assert( LOGICFRAMES_PER_SECOND == LOGICFRAMES_PER_RETAIL_FRAME * RETAIL_LOGICFRAMES_PER_SECOND
	&& ( LOGICFRAMES_PER_RETAIL_FRAME == 1 || LOGICFRAMES_PER_RETAIL_FRAME == 2 ),
	"unsupported protocol clock" );

// ----------------------------------------------------------------------------------------------
// A skirmish chooses its simulation frequency and speed independently. The wall pacer
// can temporarily change (replay controls, cinematics) without changing the value of a
// simulation tick. Campaign and network selectors keep their original indices.
#define NATIVE_GAME_SPEED_PERCENT 150
#define RETAIL_GAME_SPEED_PERCENT 100
static constexpr Int PLAYER_GAME_SPEED_PERCENTS[] = { 100, 125, 150, 200 };
enum { PLAYER_GAME_SPEED_COUNT = sizeof( PLAYER_GAME_SPEED_PERCENTS ) / sizeof( PLAYER_GAME_SPEED_PERCENTS[ 0 ] ) };
enum
{
	SKIRMISH_HALF_SPEED_PERCENT = 50,
	GAME_SPEED_FACTOR_ONE = 1 << 16,
	SKIRMISH_MIN_TICK_RATE = 15,
	SKIRMISH_MAX_TICK_RATE = 60,
	MAX_LOGICFRAMES_PER_GAME_SECOND = SKIRMISH_MAX_TICK_RATE * 100 / SKIRMISH_HALF_SPEED_PERCENT
};

constexpr Bool GameSpeed_validTickRate( Int hz )
{
	return hz >= SKIRMISH_MIN_TICK_RATE && hz <= SKIRMISH_MAX_TICK_RATE;
}

constexpr Bool GameSpeed_isRoomSpeed( Int percent )
{
	for( Int speed : PLAYER_GAME_SPEED_PERCENTS )
		if( speed == percent )
			return true;
	return false;
}

constexpr Bool GameSpeed_isAllowed( Int percent )
{
	return percent == SKIRMISH_HALF_SPEED_PERCENT || GameSpeed_isRoomSpeed( percent );
}

// The legacy rate must still encode every original speed exactly in old save headers.
// All supported timer increments are multiples of 1/2 retail frames per second.
constexpr Bool GameSpeed_allAllowedHold()
{
	for( Int percent : PLAYER_GAME_SPEED_PERCENTS )
		if( percent < 100 || percent % 25 != 0 || LOGICFRAMES_PER_SECOND * 100 % percent != 0 )
			return false;
	return true;
}
static_assert( GameSpeed_allAllowedHold() && GameSpeed_isRoomSpeed( NATIVE_GAME_SPEED_PERCENT )
	&& GameSpeed_isRoomSpeed( RETAIL_GAME_SPEED_PERCENT ) && 2 * SKIRMISH_MAX_TICK_RATE <= 256,
	"game speeds must preserve legacy timing and the saved script timer phase must fit in a byte" );

struct GameSpeedState
{
	Int percent;
	Int tickRate;							///< simulation ticks per wall second at normal playback
	Int ticksPerGameSecond;		///< nearest whole tick for periodic counters and buckets
	Real ticksPerGameSecondReal;	///< durations scale before rounding, including fractional rates
	Real gameSecondsPerTick;
	Real gameMsecPerTick;
	Real ticksPerGameMsec;
	Real gameSecondsPerTickSqr;
	Real radsPerTickPerDegPerSec;
	Real retailFrameRatio;
	Real perFrameRate;
	Real perFrameSquared;
	Int retailStep;						///< retail frames per tick as the fraction retailStep / retailPeriod
	Int retailPeriod;
	Int factorExponent;				///< fixed point, 16 fractional bits for non-dyadic rates
};

constexpr GameSpeedState GameSpeed_compute( Int percent, Int tickRate = LOGICFRAMES_PER_SECOND )
{
	// At 30 Hz retain the script phase byte in hundredths for existing saves. At
	// other rates 2*Hz is an exact denominator for all five speeds (at most 120).
	const Int step = tickRate == RETAIL_LOGICFRAMES_PER_SECOND ? percent : percent * RETAIL_LOGICFRAMES_PER_SECOND / 50;
	const Int period = tickRate == RETAIL_LOGICFRAMES_PER_SECOND ? 100 : 2 * tickRate;
	const Real ticks = (Real)( tickRate * 100 ) / (Real)percent;
	const Real secondsPerTick = 1.0f / ticks;
	return GameSpeedState{
		percent, tickRate, ( tickRate * 100 + percent / 2 ) / percent, ticks,
		secondsPerTick,
		(Real)MSEC_PER_SECOND / ticks,
		ticks / (Real)MSEC_PER_SECOND,
		secondsPerTick * secondsPerTick,
		secondsPerTick * ( PI / 180.0f ),
		(Real)period / (Real)step,
		(Real)step / (Real)period,
		(Real)( step * step ) / (Real)( period * period ),
		step, period, ( step * GAME_SPEED_FACTOR_ONE + period / 2 ) / period
	};
}

extern GameSpeedState TheGameSpeed;
void GameSpeed_set( Int percent, Int tickRate = LOGICFRAMES_PER_SECOND );	///< between matches only

// A debug build counts reads that happen before main, where only a dynamic initialiser can be
// reading, and main asserts there were none once the debug system is up: such a read caches the
// speed it saw for the process.  main calls GameSpeed_markMainStarted first thing.
#if defined(_DEBUG)
const GameSpeedState &GameSpeed_countedRead();
void GameSpeed_markMainStarted();
Int GameSpeed_readsBeforeMain();
const void *GameSpeed_firstReaderBeforeMain();	///< the code address of the first, to look up in the map file
#define GAME_SPEED_READ ( GameSpeed_countedRead() )
#else
inline void GameSpeed_markMainStarted() {}
inline Int GameSpeed_readsBeforeMain() { return 0; }
inline const void *GameSpeed_firstReaderBeforeMain() { return NULL; }
#define GAME_SPEED_READ ( static_cast<const GameSpeedState &>( TheGameSpeed ) )
#endif

#define GAME_SPEED_PERCENT ( GAME_SPEED_READ.percent )
#define LOGICFRAMES_PER_GAME_SECOND ( GAME_SPEED_READ.ticksPerGameSecond )
#define LOGICFRAMES_PER_GAME_SECOND_REAL ( GAME_SPEED_READ.ticksPerGameSecondReal )
#define GAME_SECONDS_PER_LOGICFRAME_REAL ( GAME_SPEED_READ.gameSecondsPerTick )
#define GAME_MSEC_PER_LOGICFRAME_REAL ( GAME_SPEED_READ.gameMsecPerTick )
#define SIMULATION_TICK_RATE ( GAME_SPEED_READ.tickRate )

// The Wall forms convert for the logic rate only: a frame count or rate tied to the wall clock
// (frame pacing, the network's run-ahead, -fps). Everything in game time takes the plain forms.
// A frame count past half the type's range is a sentinel (a "never" or "forever"), and stays one
constexpr Int ConvertRetailFramesWall( Int frames )
{
	if( frames > INT_MAX / LOGICFRAMES_PER_RETAIL_FRAME ) return INT_MAX;
	if( frames < INT_MIN / LOGICFRAMES_PER_RETAIL_FRAME ) return INT_MIN;
	return frames * LOGICFRAMES_PER_RETAIL_FRAME;
}
constexpr UnsignedInt ConvertRetailFramesWall( UnsignedInt frames )
{
	if( frames > UINT_MAX / LOGICFRAMES_PER_RETAIL_FRAME ) return UINT_MAX;
	return frames * LOGICFRAMES_PER_RETAIL_FRAME;
}
constexpr Real ConvertRetailFramesWall( Real frames ) { return frames * (Real)LOGICFRAMES_PER_RETAIL_FRAME; }

// Round the complete duration once, half away from zero. Keep sentinels and
// saturate long durations that grow beyond the type at low speeds.
inline Int ConvertRetailFrames( Int frames )
{
	if( frames > INT_MAX / 2 || frames < INT_MIN / 2 ) return frames;
	const GameSpeedState &s = GAME_SPEED_READ;
	const Int64 n = (Int64)frames * s.retailPeriod;
	const Int64 scaled = ( n >= 0 ? n + s.retailStep / 2 : n - s.retailStep / 2 ) / s.retailStep;
	if( scaled > INT_MAX ) return INT_MAX;
	if( scaled < INT_MIN ) return INT_MIN;
	return scaled != 0 ? (Int)scaled : ( frames > 0 ? 1 : frames < 0 ? -1 : 0 );
}
inline UnsignedInt ConvertRetailFrames( UnsignedInt frames )
{
	if( frames > UINT_MAX / 2 ) return frames;
	const GameSpeedState &s = GAME_SPEED_READ;
	const UnsignedInt64 scaled = ( (UnsignedInt64)frames * s.retailPeriod + s.retailStep / 2 ) / s.retailStep;
	if( scaled > UINT_MAX ) return UINT_MAX;
	return scaled != 0 || frames == 0 ? (UnsignedInt)scaled : 1;
}
inline Real ConvertRetailFrames( Real frames )
{
	const Real wall = ConvertRetailFramesWall( frames );
	const Real scaled = frames * GAME_SPEED_READ.retailFrameRatio;
	const Real least = wall < 1.0f ? wall : 1.0f;
	return scaled < least ? least : scaled;
}
// The other way: the retail count ConvertRetailFrames makes this many frames of, for code that
// overrides a template's retail count with frames during a match.  The integer one is the nearest
// count (exact for the counts the game passes), the Real one may land an ulp off.
inline UnsignedInt ConvertFramesToRetail( UnsignedInt frames )
{
	const GameSpeedState &s = GAME_SPEED_READ;
	return (UnsignedInt)( ( (UnsignedInt64)frames * s.retailStep + s.retailPeriod / 2 ) / s.retailPeriod );
}
inline Real ConvertFramesToRetail( Real frames ) { return frames / GAME_SPEED_READ.retailFrameRatio; }
// A multiplier in frames rather than a count (frames of prone time per point of damage, frames of
// velocity to lead a target by): scaled like any duration, with no one-tick floor, which would make
// a ratio between 1 and the speed's share longer in game time than retail's.
inline Real ConvertRetailFrameRatio( Real framesPerUnit )
{
	return framesPerUnit * GAME_SPEED_READ.retailFrameRatio;
}

// Scale per-frame rates by elapsed game time and accelerations by its square.
inline Real ConvertRetailPerFrameRate( Real perFrame ) { return perFrame * GAME_SPEED_READ.perFrameRate; }
inline Real ConvertRetailPerFrameSquared( Real perFrameSqr ) { return perFrameSqr * GAME_SPEED_READ.perFrameSquared; }

// Raise a per-frame factor to the retail frames in this tick. Binary roots keep
// the original multiply order for the legacy speeds without platform-specific pow.
inline Real ConvertRetailPerFrameFactor( Real factor )
{
	const Int exponent = GAME_SPEED_READ.factorExponent;
	if( exponent == GAME_SPEED_FACTOR_ONE ) return factor;
	const Real f = factor > 0.0f ? factor : 0.0f;
	Real result = 1.0f;
	for( Int i = 0; i < exponent / GAME_SPEED_FACTOR_ONE; ++i )
		result *= f;
	Real root = f;
	for( Int bit = GAME_SPEED_FACTOR_ONE / 2; bit >= 1 && ( exponent & ( bit * 2 - 1 ) ) != 0; bit /= 2 )
	{
		root = sqrtf( root );
		if( exponent & bit )
			result *= root;
	}
	return result;
}

// ----------------------------------------------------------------------------------------------
// The default and the original mission/room speed list.
enum { PLAYER_GAME_SPEED_PERCENT_DEFAULT = RETAIL_GAME_SPEED_PERCENT };
// the allowed percent nearest the one asked for, the lower on a tie
inline Int ClampPlayerGameSpeedPercent( Int percent )
{
	Int best = PLAYER_GAME_SPEED_PERCENTS[ 0 ];
	for( Int i = 1; i < PLAYER_GAME_SPEED_COUNT; ++i )
	{
		const Int candidate = PLAYER_GAME_SPEED_PERCENTS[ i ];
		const Int bestGap = best > percent ? best - percent : percent - best;
		const Int gap = candidate > percent ? candidate - percent : percent - candidate;
		if( gap < bestGap )
			best = candidate;
	}
	return best;
}

inline Int ClampSkirmishGameSpeedPercent( Int percent )
{
	return percent == SKIRMISH_HALF_SPEED_PERCENT ? percent : ClampPlayerGameSpeedPercent( percent );
}

// Defaults and saves reserve INT_MAX and above for frame sentinels. Keep positive INI
// durations in the range that still converts from milliseconds at the current match speed.
constexpr UnsignedInt DURATION_NEVER = INT_MAX;
constexpr Int MAX_INI_DURATION_MSEC = DURATION_NEVER - 1;

// A long delay (including a stored UINT_MAX) must never put a deadline in the past.
constexpr UnsignedInt FrameAfterDelay( UnsignedInt now, UnsignedInt delay )
{
	return delay > UINT_MAX - now ? UINT_MAX : now + delay;
}

// ----------------------------------------------------------------------------------------------
// note that this returns a REAL value, not an int... most callers will want to
// call ceil() on the result, so that partial frames get converted to full frames!
// These four take game time (data durations and speeds). At 30 Hz and 100% each is the
// wall-rate expression it always was, bit for bit.
inline Real ConvertDurationFromMsecsToFrames(Real msec)
{
	const GameSpeedState &s = GAME_SPEED_READ;
	// Keep old replays bit-identical. At custom rates do the division last so an
	// exact whole number of ticks cannot round slightly up before ceil().
	if( s.tickRate == LOGICFRAMES_PER_SECOND )
		return msec * s.ticksPerGameMsec;
	return ( msec * s.tickRate ) / ( ( MSEC_PER_SECOND / 100 ) * s.percent );
}

// ----------------------------------------------------------------------------------------------
inline Real ConvertVelocityInSecsToFrames(Real distPerMsec)
{
	// this looks wrong, but is the correct conversion factor.
	return (distPerMsec * GAME_SECONDS_PER_LOGICFRAME_REAL);
}

// ----------------------------------------------------------------------------------------------
inline Real ConvertAccelerationInSecsToFrames(Real distPerSec2)
{
	// this looks wrong, but is the correct conversion factor.
	return (distPerSec2 * GAME_SPEED_READ.gameSecondsPerTickSqr);
}

// ----------------------------------------------------------------------------------------------
inline Real ConvertAngularVelocityInDegreesPerSecToRadsPerFrame(Real degPerSec)
{
	return (degPerSec * GAME_SPEED_READ.radsPerTickPerDegPerSec);
}

// ----------------------------------------------------------------------------------------------
// An INI field whose number the game reads in frames of game time: a duration in msec, a speed per
// second, a count of retail frames, an amount or factor applied every retail frame.  It keeps the
// number as the INI wrote it and converts on every read with the expression its parser used to bake
// it at load, so the same template serves a match at any speed.  Layout and size are the raw type's.
// There is no constructor from a number: every write the compiler sees fails, and a default is
// written as the raw INI number through fromRaw or setRaw, chosen so that it converts at the native
// speed to the frame value the old default wrote.  The parse tables name the field with SPEED_FIELD.
// A crc() takes the converted value (TAiData::crc), a save the raw one (rawData).
enum SpeedKind
{
	SPEED_DURATION,							///< msec -> frames (INI::parseDuration*)
	SPEED_VELOCITY,							///< dist/sec -> dist/frame
	SPEED_ACCELERATION,					///< dist/sec^2 -> dist/frame^2
	SPEED_ANGULAR_VELOCITY,			///< deg/sec -> rad/frame
	SPEED_RETAIL_FRAMES,				///< retail frames -> frames
	SPEED_RETAIL_FRAME_RATIO,		///< frames per unit, no one-tick floor
	SPEED_RETAIL_PER_FRAME,			///< an amount added every retail frame
	SPEED_RETAIL_PER_FRAME_SQUARED,	///< an acceleration per retail frame
	SPEED_RETAIL_PER_FRAME_FACTOR,	///< a factor multiplied in every retail frame
	SPEED_RETAIL_BURST_DELAY		///< a particle burst delay in retail frames: comes BurstDelay + 1 frames apart
};

template < SpeedKind K > Real SpeedConvertReal( Real raw );
template <> inline Real SpeedConvertReal< SPEED_DURATION >( Real raw ) { return ConvertDurationFromMsecsToFrames( raw ); }
template <> inline Real SpeedConvertReal< SPEED_VELOCITY >( Real raw ) { return ConvertVelocityInSecsToFrames( raw ); }
template <> inline Real SpeedConvertReal< SPEED_ACCELERATION >( Real raw ) { return ConvertAccelerationInSecsToFrames( raw ); }
template <> inline Real SpeedConvertReal< SPEED_ANGULAR_VELOCITY >( Real raw ) { return ConvertAngularVelocityInDegreesPerSecToRadsPerFrame( raw ); }
template <> inline Real SpeedConvertReal< SPEED_RETAIL_FRAMES >( Real raw ) { return ConvertRetailFrames( raw ); }
template <> inline Real SpeedConvertReal< SPEED_RETAIL_FRAME_RATIO >( Real raw ) { return ConvertRetailFrameRatio( raw ); }
template <> inline Real SpeedConvertReal< SPEED_RETAIL_PER_FRAME >( Real raw ) { return ConvertRetailPerFrameRate( raw ); }
template <> inline Real SpeedConvertReal< SPEED_RETAIL_PER_FRAME_SQUARED >( Real raw ) { return ConvertRetailPerFrameSquared( raw ); }
template <> inline Real SpeedConvertReal< SPEED_RETAIL_PER_FRAME_FACTOR >( Real raw ) { return ConvertRetailPerFrameFactor( raw ); }
// A burst waits the delay plus one tick. Scale the extra tick as well when
// a retail frame spans multiple simulation ticks.
inline Real BurstDelayExtraTicks()
{
	const Real ratio = GAME_SPEED_READ.retailFrameRatio;
	return ratio > 1.0f ? ratio - 1.0f : 0.0f;
}
template <> inline Real SpeedConvertReal< SPEED_RETAIL_BURST_DELAY >( Real raw ) { return ConvertRetailFrames( raw ) + BurstDelayExtraTicks(); }

// one per (kind, type) a parser ever wrote; the integer ones round as their parsers did
template < SpeedKind K, typename T > struct SpeedConvert;
template < SpeedKind K > struct SpeedConvert< K, Real > { static Real get( Real raw ) { return SpeedConvertReal< K >( raw ); } };
template <> struct SpeedConvert< SPEED_DURATION, UnsignedInt > { static UnsignedInt get( UnsignedInt raw ) { return raw >= DURATION_NEVER ? raw : floatToUnsignedAsMsvc( ceilf( ConvertDurationFromMsecsToFrames( (Real)raw ) ) ); } };	// S8
template <> struct SpeedConvert< SPEED_DURATION, Int > { static Int get( Int raw ) { return (Int)SpeedConvert< SPEED_DURATION, UnsignedInt >::get( (UnsignedInt)raw ); } };	// an Int field the UnsignedInt parser wrote
template <> struct SpeedConvert< SPEED_DURATION, UnsignedShort > { static UnsignedShort get( UnsignedShort raw ) { return floatToUnsignedShortAsMsvc( ceilf( ConvertDurationFromMsecsToFrames( (Real)raw ) ) ); } };	// S8
template <> struct SpeedConvert< SPEED_RETAIL_FRAMES, UnsignedInt > { static UnsignedInt get( UnsignedInt raw ) { return ConvertRetailFrames( raw ); } };
template <> struct SpeedConvert< SPEED_RETAIL_FRAMES, Int > { static Int get( Int raw ) { return ConvertRetailFrames( raw ); } };
template < SpeedKind K > struct SpeedConvert< K, Coord3D >
{
	static Coord3D get( const Coord3D &raw ) { Coord3D v; v.x = SpeedConvertReal< K >( raw.x ); v.y = SpeedConvertReal< K >( raw.y ); v.z = SpeedConvertReal< K >( raw.z ); return v; }
};

// The other way, for a save written when the files kept the converted value (an old particle system,
// a payload's drop delay): the INI number that reads back as this value at the current speed.  The
// integer forms are exact.  A Real starts from the plain quotient (a factor from a bisection of the
// forward conversion) and steps a few ulps to a raw that converts back to the value exactly, where
// there is one.
template < SpeedKind K > Real SpeedInverseReal( Real converted )
{
	const GameSpeedState &s = GAME_SPEED_READ;
	Real raw = converted;
	switch( K )
	{
		case SPEED_DURATION: raw = converted / s.ticksPerGameMsec; break;
		case SPEED_VELOCITY: raw = converted / s.gameSecondsPerTick; break;
		case SPEED_ACCELERATION: raw = converted / s.gameSecondsPerTickSqr; break;
		case SPEED_ANGULAR_VELOCITY: raw = converted / s.radsPerTickPerDegPerSec; break;
		case SPEED_RETAIL_FRAMES: case SPEED_RETAIL_FRAME_RATIO: raw = converted / s.retailFrameRatio; break;
		case SPEED_RETAIL_PER_FRAME: raw = converted / s.perFrameRate; break;
		case SPEED_RETAIL_PER_FRAME_SQUARED: raw = converted / s.perFrameSquared; break;
		case SPEED_RETAIL_PER_FRAME_FACTOR:
			// no pow in the simulation's headers: the least factor whose conversion reaches the value,
			// found on the bits of a non-negative float, which order as the floats do
			if( converted > 0.0f )
			{
				UnsignedInt lo = 0, hi = 0x7f800000u;
				while( lo < hi )
				{
					const UnsignedInt mid = lo + ( hi - lo ) / 2;
					Real m;
					memcpy( &m, &mid, sizeof( m ) );
					if( SpeedConvertReal< K >( m ) < converted )
						lo = mid + 1;
					else
						hi = mid;
				}
				memcpy( &raw, &lo, sizeof( raw ) );
			}
			break;
		case SPEED_RETAIL_BURST_DELAY: raw = ( converted - BurstDelayExtraTicks() ) / s.retailFrameRatio; break;
	}
	for( Int i = 0; i < 8; ++i )
	{
		const Real back = SpeedConvertReal< K >( raw );
		if( back == converted || back != back )
			break;
		raw = nextafterf( raw, back < converted ? HUGE_VALF : -HUGE_VALF );
	}
	return raw;
}
template < SpeedKind K, typename T > struct SpeedInverse;
template < SpeedKind K > struct SpeedInverse< K, Real > { static Real raw( Real v ) { return SpeedInverseReal< K >( v ); } };
template <> struct SpeedInverse< SPEED_DURATION, UnsignedInt >
{
	// msec of game time, floored: ceil of it times the ticks a msec gives the frames back
	static UnsignedInt raw( UnsignedInt frames ) { return frames >= DURATION_NEVER ? frames : (UnsignedInt)( (UnsignedInt64)frames * MSEC_PER_SECOND * GAME_SPEED_PERCENT / ( 100 * SIMULATION_TICK_RATE ) ); }
};
template <> struct SpeedInverse< SPEED_DURATION, Int > { static Int raw( Int frames ) { return (Int)SpeedInverse< SPEED_DURATION, UnsignedInt >::raw( (UnsignedInt)frames ); } };
template <> struct SpeedInverse< SPEED_DURATION, UnsignedShort >
{
	static UnsignedShort raw( UnsignedShort frames ) { const UnsignedInt msec = SpeedInverse< SPEED_DURATION, UnsignedInt >::raw( frames ); return (UnsignedShort)( msec > 0xFFFF ? 0xFFFF : msec ); }
};
template <> struct SpeedInverse< SPEED_RETAIL_FRAMES, UnsignedInt > { static UnsignedInt raw( UnsignedInt frames ) { return frames > UINT_MAX / 2 ? frames : ConvertFramesToRetail( frames ); } };
template <> struct SpeedInverse< SPEED_RETAIL_FRAMES, Int >
{
	static Int raw( Int frames )
	{
		if( frames > INT_MAX / 2 || frames < INT_MIN / 2 ) return frames;
		const UnsignedInt back = ConvertFramesToRetail( (UnsignedInt)( frames < 0 ? -frames : frames ) );
		return frames < 0 ? -(Int)back : (Int)back;
	}
};
template < SpeedKind K > struct SpeedInverse< K, Coord3D >
{
	static Coord3D raw( const Coord3D &v ) { Coord3D r; r.x = SpeedInverseReal< K >( v.x ); r.y = SpeedInverseReal< K >( v.y ); r.z = SpeedInverseReal< K >( v.z ); return r; }
};

class INI;
template < SpeedKind K, typename T >
class SpeedScaled
{
public:
	SpeedScaled() = default;
	static SpeedScaled fromRaw( T raw ) { SpeedScaled s; s.m_raw = raw; return s; }
	void setRaw( T raw ) { m_raw = raw; }		///< a default, in the INI's own units
	void setConverted( T value ) { m_raw = SpeedInverse< K, T >::raw( value ); }	///< an old save's converted value
	operator T() const { return SpeedConvert< K, T >::get( m_raw ); }
	/// a cast to an enum such as UpdateSleepTime, as the plain field took one
	template < typename E, typename = typename std::enable_if< std::is_enum< E >::value >::type >
	explicit operator E() const { return (E)get(); }
	T get() const { return SpeedConvert< K, T >::get( m_raw ); }
	T raw() const { return m_raw; }
	T *rawData() { return &m_raw; }		///< for an Xfer: a save keeps the INI's number, as the template does
	/// the INI field parser: stores the number as written; INI.cpp
	static void parse( INI *ini, void *instance, void *store, const void *userData );
private:
	T m_raw;
};

typedef SpeedScaled< SPEED_DURATION, UnsignedInt > DurationFrames;						///< was INI::parseDurationUnsignedInt
typedef SpeedScaled< SPEED_DURATION, Int > DurationFramesInt;										///< was INI::parseDurationUnsignedInt into an Int
typedef SpeedScaled< SPEED_DURATION, UnsignedShort > DurationFramesShort;				///< was INI::parseDurationUnsignedShort
typedef SpeedScaled< SPEED_DURATION, Real > DurationFramesReal;									///< was INI::parseDurationReal
typedef SpeedScaled< SPEED_VELOCITY, Real > VelocityPerFrame;										///< was INI::parseVelocityReal
typedef SpeedScaled< SPEED_ACCELERATION, Real > AccelerationPerFrame;						///< was INI::parseAccelerationReal
typedef SpeedScaled< SPEED_ANGULAR_VELOCITY, Real > AngularVelocityPerFrame;		///< was INI::parseAngularVelocityReal
typedef SpeedScaled< SPEED_RETAIL_FRAMES, UnsignedInt > RetailFrames;						///< was INI::parseRetailFramesUnsignedInt
typedef SpeedScaled< SPEED_RETAIL_FRAMES, Int > RetailFramesInt;								///< was INI::parseRetailFramesInt
typedef SpeedScaled< SPEED_RETAIL_FRAMES, Real > RetailFramesReal;							///< was INI::parseRetailFramesReal
typedef SpeedScaled< SPEED_RETAIL_FRAME_RATIO, Real > RetailFrameRatio;					///< was INI::parseRetailFrameRatioReal
typedef SpeedScaled< SPEED_RETAIL_PER_FRAME, Real > RetailPerFrame;							///< was INI::parseRetailPerFrameReal
typedef SpeedScaled< SPEED_RETAIL_PER_FRAME_SQUARED, Real > RetailPerFrameSquared;
typedef SpeedScaled< SPEED_RETAIL_PER_FRAME_FACTOR, Real > RetailPerFrameFactor;	///< was INI::parseRetailPerFrameFactorReal

// A random range read from INI in raw units (GameClientRandomVariable or GameLogicRandomVariable):
// both ends convert on read, then the draw is the variable's own, so it takes the same numbers off
// the same stream as a range converted at load.  No constructor, like the variables, for unions.
template < SpeedKind K, typename RV >
class SpeedScaledRandom
{
public:
	RV get() const
	{
		RV v = m_raw;
		v.setRange( SpeedConvertReal< K >( m_raw.getMinimumValue() ), SpeedConvertReal< K >( m_raw.getMaximumValue() ), m_raw.getDistributionType() );
		return v;
	}
	Real getValue() const { return get().getValue(); }
	Real getMinimumValue() const { return SpeedConvertReal< K >( m_raw.getMinimumValue() ); }
	Real getMaximumValue() const { return SpeedConvertReal< K >( m_raw.getMaximumValue() ); }
	typename RV::DistributionType getDistributionType() const { return m_raw.getDistributionType(); }
	RV &raw() { return m_raw; }
	const RV &raw() const { return m_raw; }
	/// an old save's range, written converted
	void setConverted( const RV &converted )
	{
		m_raw = converted;
		m_raw.setRange( SpeedInverseReal< K >( converted.getMinimumValue() ), SpeedInverseReal< K >( converted.getMaximumValue() ), converted.getDistributionType() );
	}
	/// the INI field parser: the range as written (INI::parseGameClientRandomVariable's form)
	static void parse( INI *ini, void *instance, void *store, const void *userData );
private:
	RV m_raw;
};

// a parse table entry for a SpeedScaled field: the parser comes from the field's own type, so a
// field and its table cannot disagree, and a field that is not SpeedScaled does not compile
#define SPEED_FIELD( cls, member ) \
	std::remove_reference< decltype( ((cls *)0)->member ) >::type::parse, NULL, offsetof( cls, member )

// ----------------------------------------------------------------------------------------------
// Every Player takes a seat: the neutral player at 0, the map's own sides (civilian and the like),
// one per occupied game slot (MAX_SLOTS, 32) and the replay observer.  48 leaves the map fourteen sides
// beside a full lobby.  Every per-player array in logic is this long, a PartitionCell's among them,
// so it is not free; PlayerMaskType below caps it at 64.
enum
{
	MAX_PLAYER_COUNT = 48											///< max number of Players.
};

//
// A player index that arrives from outside this machine - off the wire, or out of a replay file -
// is only a number, and nothing on the way in bounds it.  Everything that turns one into a Player
// asks this first; a number that fails it names nobody and the command carrying it is dropped.
//
inline Bool isValidPlayerIndex( Int playerIndex )
{
	return playerIndex >= 0 && playerIndex < MAX_PLAYER_COUNT;
}

// ----------------------------------------------------------------------------------------------
/**
	a bitmask that can uniquely represent each player.
*/
typedef UnsignedInt64 PlayerMaskType;
const PlayerMaskType PLAYERMASK_ALL = ~(PlayerMaskType)0;
const PlayerMaskType PLAYERMASK_NONE = 0x0;
static_assert( MAX_PLAYER_COUNT <= sizeof( PlayerMaskType ) * 8, "PlayerMaskType needs a bit for every player" );

/// The one bit of a player index.  Shift a PlayerMaskType, never an Int: 1 << 32 is undefined.
inline PlayerMaskType playerIndexToMask( Int playerIndex )
{
	return (PlayerMaskType)1 << playerIndex;
}

// ----------------------------------------------------------------------------------------------
enum 
{ 
	MAX_GLOBAL_GENERAL_TYPES = 9,		///< number of playable General Types, not including the boss)
	
	/// The start of the playable global generals playertemplates
	GLOBAL_GENERAL_BEGIN = 5,
	
	/// The end of the playable global generals
	GLOBAL_GENERAL_END = (GLOBAL_GENERAL_BEGIN + MAX_GLOBAL_GENERAL_TYPES - 1)
};

//-------------------------------------------------------------------------------------------------
enum GameDifficulty
{
	DIFFICULTY_EASY,
	DIFFICULTY_NORMAL,
	DIFFICULTY_HARD,

	DIFFICULTY_COUNT
};

//-------------------------------------------------------------------------------------------------
enum PlayerType
{
	PLAYER_HUMAN,				///< player is human-controlled
	PLAYER_COMPUTER,		///< player is computer-controlled

	PLAYERTYPE_COUNT
};

//-------------------------------------------------------------------------------------------------
/// A PartitionCell can be one of three states for Shroud
enum CellShroudStatus
{
	CELLSHROUD_CLEAR,
	CELLSHROUD_FOGGED,
	CELLSHROUD_SHROUDED,

	CELLSHROUD_COUNT
};

//-------------------------------------------------------------------------------------------------
/// Since an object can take up more than a single PartitionCell, this is a status that applies to the whole Object
enum ObjectShroudStatus
{
	OBJECTSHROUD_INVALID,				///< indeterminate state, will recompute
	OBJECTSHROUD_CLEAR,					///< object is not shrouded at all (ie, completely visible)
	OBJECTSHROUD_PARTIAL_CLEAR,	///< object is partly clear (rest is shroud or fog)
	OBJECTSHROUD_FOGGED,				///< object is completely fogged
	OBJECTSHROUD_SHROUDED,			///< object is completely shrouded
	OBJECTSHROUD_INVALID_BUT_PREVIOUS_VALID,			///< indeterminate state, will recompute, BUT previous status is valid, don't reset (used for save/load)

	OBJECTSHROUD_COUNT
};

//-------------------------------------------------------------------------------------------------
enum GuardMode
{
	GUARDMODE_NORMAL,
	GUARDMODE_GUARD_WITHOUT_PURSUIT,	// no pursuit out of guard area
	GUARDMODE_GUARD_FLYING_UNITS_ONLY	// ignore nonflyers
};

// ---------------------------------------------------
enum 
{ 
	NEVER				= 0,
	FOREVER			= 0x3fffffff			// (we use 0x3fffffff so that we can add offsets and not overflow...
																//		at 30fps we're still pretty safe!)
};

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------

/// Veterancy level define needed by several files that don't need the full Experience code.
// NOTE NOTE NOTE: Keep TheVeterencyNames in sync with these.
enum VeterancyLevel
{
	LEVEL_REGULAR = 0,
	LEVEL_VETERAN,
	LEVEL_ELITE,
	LEVEL_HEROIC,

	LEVEL_COUNT,
	LEVEL_INVALID,

	LEVEL_FIRST = LEVEL_REGULAR,
	LEVEL_LAST = LEVEL_HEROIC
};

// TheVeterancyNames is defined in GameCommon.cpp
extern const char *TheVeterancyNames[]; 

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
enum CommandSourceType : Int 
{ 

	CMD_FROM_PLAYER = 0, 
	CMD_FROM_SCRIPT, 
	CMD_FROM_AI,
	CMD_FROM_DOZER,							// Special rare command when the dozer originates a command to attack a mine. Mines are not ai-attackable, and it seems deceitful for the dozer to generate a player or script command. jba.
	CMD_DEFAULT_SWITCH_WEAPON,	// Special case: A weapon that can be chosen -- this is the default case (machine gun vs flashbang).

};		///< the source of a command

//-------------------------------------------------------------------------------------------------
enum AbleToAttackType
{
	_ATTACK_FORCED			= 0x01,
	_ATTACK_CONTINUED		= 0x02,
	_ATTACK_TUNNELNETWORK_GUARD = 0x04,

	/**
		can we attack if this is a new target?
	*/
	ATTACK_NEW_TARGET = (0),

	/**
		can we attack if this is a new target, via force-fire?
		(The only current difference between this and ATTACK_NEW_TARGET is that disguised units
		are force-attackable even when stealthed.)
	*/
	ATTACK_NEW_TARGET_FORCED= (_ATTACK_FORCED),	

	/**
		can we attack if this is continuation of an existing attack?
		(The only current difference between this and ATTACK_NEW_TARGET is you are allowed to follow
		immobile shrouded units into the fog)
	*/
	ATTACK_CONTINUED_TARGET = (_ATTACK_CONTINUED),

	/**
		can we attack if this is continuation of an existing attack?
		(The only current difference between this and ATTACK_NEW_TARGET is you are allowed to follow
		immobile shrouded units into the fog)
	*/
	ATTACK_CONTINUED_TARGET_FORCED = (_ATTACK_FORCED | _ATTACK_CONTINUED),

	/**
		Special case that bypasses some of the checks for units guarding from within tunnel networks!
		For example, a unit inside couldn't normally see outside and would fail.
	*/
	ATTACK_TUNNEL_NETWORK_GUARD = (_ATTACK_TUNNELNETWORK_GUARD)
	
};

//-------------------------------------------------------------------------------------------------
inline Bool isForcedAttack(AbleToAttackType t)
{
	return (((Int)t) & _ATTACK_FORCED) != 0;
}

//-------------------------------------------------------------------------------------------------
inline Bool isContinuedAttack(AbleToAttackType t)
{
	return (((Int)t) & _ATTACK_CONTINUED) != 0;
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------

typedef UnsignedInt VeterancyLevelFlags;

const VeterancyLevelFlags VETERANCY_LEVEL_FLAGS_ALL = 0xffffffff;
const VeterancyLevelFlags VETERANCY_LEVEL_FLAGS_NONE = 0x00000000;

/* A level's bit in VeterancyLevelFlags: bit (level - 1), as EA wrote it, the shift count taken modulo 32.
	 LEVEL_REGULAR is 0, so EA's `1UL << (dt - 1)` shifted by -1.  Built as it shipped, with a 32-bit
	 unsigned long and x86's shl reading the count's low five bits, that is bit 31, which ALL includes and
	 "+REGULAR" sets.  With a 64-bit unsigned long (macOS, Linux) it was bit 63, outside the flags, so no
	 die module with default flags ever ran for a regular unit.  The mask gives Windows' bit everywhere. */
inline VeterancyLevelFlags veterancyLevelFlagBit(VeterancyLevel dt)
{
	return (VeterancyLevelFlags)1 << (((Int)dt - 1) & 31);
}

inline Bool getVeterancyLevelFlag(VeterancyLevelFlags flags, VeterancyLevel dt)
{
	return (flags & veterancyLevelFlagBit(dt)) != 0;
}

inline VeterancyLevelFlags setVeterancyLevelFlag(VeterancyLevelFlags flags, VeterancyLevel dt)
{
	return (flags | veterancyLevelFlagBit(dt));
}

inline VeterancyLevelFlags clearVeterancyLevelFlag(VeterancyLevelFlags flags, VeterancyLevel dt)
{
	return (flags & ~veterancyLevelFlagBit(dt));
}

// ----------------------------------------------------------------------------------------------
#define BOGUSPTR(p) ((((unsigned int)(p)) & 1) != 0)

// ----------------------------------------------------------------------------------------------
#define MAKE_DLINK_HEAD(OBJCLASS, LISTNAME)																						\
public:																																								\
	inline DLINK_ITERATOR<OBJCLASS> iterate_##LISTNAME() const													\
	{																																										\
		DEBUG_ASSERTCRASH(!BOGUSPTR(m_dlinkhead_##LISTNAME.m_head), ("bogus head ptr"));	\
		return DLINK_ITERATOR<OBJCLASS>(m_dlinkhead_##LISTNAME.m_head, &OBJCLASS::dlink_next_##LISTNAME);	\
	}																																										\
	inline OBJCLASS *getFirstItemIn_##LISTNAME() const																	\
	{																																										\
		DEBUG_ASSERTCRASH(!BOGUSPTR(m_dlinkhead_##LISTNAME.m_head), ("bogus head ptr"));	\
		return m_dlinkhead_##LISTNAME.m_head;																							\
	}																																										\
	inline Bool isInList_##LISTNAME(OBJCLASS* o) const																	\
	{																																										\
		DEBUG_ASSERTCRASH(!BOGUSPTR(m_dlinkhead_##LISTNAME.m_head), ("bogus head ptr"));	\
		return o->dlink_isInList_##LISTNAME(&m_dlinkhead_##LISTNAME.m_head);							\
	}																																										\
	inline void prependTo_##LISTNAME(OBJCLASS* o)																				\
	{																																										\
		DEBUG_ASSERTCRASH(!BOGUSPTR(m_dlinkhead_##LISTNAME.m_head), ("bogus head ptr"));	\
		if (!isInList_##LISTNAME(o))																											\
			o->dlink_prependTo_##LISTNAME(&m_dlinkhead_##LISTNAME.m_head);									\
	}																																										\
	inline void removeFrom_##LISTNAME(OBJCLASS* o)																			\
	{																																										\
		DEBUG_ASSERTCRASH(!BOGUSPTR(m_dlinkhead_##LISTNAME.m_head), ("bogus head ptr"));	\
		if (isInList_##LISTNAME(o))																												\
			o->dlink_removeFrom_##LISTNAME(&m_dlinkhead_##LISTNAME.m_head);									\
	}																																										\
	typedef void (*RemoveAllProc_##LISTNAME)(OBJCLASS* o);															\
	inline void removeAll_##LISTNAME(RemoveAllProc_##LISTNAME p = NULL)									\
	{																																										\
		while (m_dlinkhead_##LISTNAME.m_head)																							\
		{																																									\
			DEBUG_ASSERTCRASH(!BOGUSPTR(m_dlinkhead_##LISTNAME.m_head), ("bogus head ptr"));\
			OBJCLASS *tmp = m_dlinkhead_##LISTNAME.m_head;																	\
			removeFrom_##LISTNAME(tmp);																											\
			if (p) (*p)(tmp);																																\
		}																																									\
	}																																										\
	inline void reverse_##LISTNAME()																										\
	{																																										\
		OBJCLASS* cur = m_dlinkhead_##LISTNAME.m_head;																		\
		OBJCLASS* prev = NULL;																														\
		while (cur)																																				\
		{																																									\
			OBJCLASS* originalNext = cur->dlink_next_##LISTNAME();													\
			cur->dlink_swapLinks_##LISTNAME();																							\
			prev = cur;																																			\
			cur = originalNext;																															\
		}																																									\
		m_dlinkhead_##LISTNAME.m_head = prev;																							\
	}																																										\
private:																																							\
	/* a trick: init head to zero */																										\
	struct DLINKHEAD_##LISTNAME																													\
	{																																										\
	public:																																							\
		OBJCLASS* m_head;																																	\
		inline DLINKHEAD_##LISTNAME() :																										\
			m_head(0) { }																																		\
		inline ~DLINKHEAD_##LISTNAME()																										\
			{ DEBUG_ASSERTCRASH(!m_head,("destroying dlinkhead still in a list " #LISTNAME)); }				\
	};																																									\
	DLINKHEAD_##LISTNAME m_dlinkhead_##LISTNAME;	

// ----------------------------------------------------------------------------------------------
#define MAKE_DLINK(OBJCLASS, LISTNAME)	\
public:																	\
	OBJCLASS* dlink_prev_##LISTNAME() const { return m_dlink_##LISTNAME.m_prev; }										\
	OBJCLASS* dlink_next_##LISTNAME() const	{ return m_dlink_##LISTNAME.m_next; }										\
	void dlink_swapLinks_##LISTNAME()																									\
	{																																													\
		OBJCLASS* originalNext = m_dlink_##LISTNAME.m_next;																			\
		m_dlink_##LISTNAME.m_next = m_dlink_##LISTNAME.m_prev;																	\
		m_dlink_##LISTNAME.m_prev = originalNext;																								\
	}																																													\
	Bool dlink_isInList_##LISTNAME(OBJCLASS* const* pListHead) const										\
	{																																													\
		DEBUG_ASSERTCRASH(!BOGUSPTR(*pListHead) && !BOGUSPTR(m_dlink_##LISTNAME.m_next) && !BOGUSPTR(m_dlink_##LISTNAME.m_prev), ("bogus ptrs")); \
		return *pListHead == this || m_dlink_##LISTNAME.m_prev || m_dlink_##LISTNAME.m_next;		\
	}																																													\
	void dlink_prependTo_##LISTNAME(OBJCLASS** pListHead)															\
	{																																													\
		DEBUG_ASSERTCRASH(!dlink_isInList_##LISTNAME(pListHead), ("already in list " #LISTNAME));					\
		DEBUG_ASSERTCRASH(!BOGUSPTR(*pListHead) && !BOGUSPTR(m_dlink_##LISTNAME.m_next) && !BOGUSPTR(m_dlink_##LISTNAME.m_prev), ("bogus ptrs")); \
		m_dlink_##LISTNAME.m_next = *pListHead;																									\
		if (*pListHead)																																					\
			(*pListHead)->m_dlink_##LISTNAME.m_prev = this;																				\
		*pListHead = this;																																			\
		DEBUG_ASSERTCRASH(!BOGUSPTR(*pListHead) && !BOGUSPTR(m_dlink_##LISTNAME.m_next) && !BOGUSPTR(m_dlink_##LISTNAME.m_prev), ("bogus ptrs")); \
	}																																													\
	void dlink_removeFrom_##LISTNAME(OBJCLASS** pListHead)															\
	{																																													\
		DEBUG_ASSERTCRASH(dlink_isInList_##LISTNAME(pListHead), ("not in list" #LISTNAME));			\
		DEBUG_ASSERTCRASH(!BOGUSPTR(*pListHead) && !BOGUSPTR(m_dlink_##LISTNAME.m_next) && !BOGUSPTR(m_dlink_##LISTNAME.m_prev), ("bogus ptrs")); \
		if (m_dlink_##LISTNAME.m_next)																													\
			m_dlink_##LISTNAME.m_next->m_dlink_##LISTNAME.m_prev = m_dlink_##LISTNAME.m_prev;			\
		if (m_dlink_##LISTNAME.m_prev)																													\
			m_dlink_##LISTNAME.m_prev->m_dlink_##LISTNAME.m_next = m_dlink_##LISTNAME.m_next;			\
		else																																										\
			*pListHead = m_dlink_##LISTNAME.m_next;																								\
		m_dlink_##LISTNAME.m_prev = 0;																													\
		m_dlink_##LISTNAME.m_next = 0;																													\
		DEBUG_ASSERTCRASH(!BOGUSPTR(*pListHead) && !BOGUSPTR(m_dlink_##LISTNAME.m_next) && !BOGUSPTR(m_dlink_##LISTNAME.m_prev), ("bogus ptrs")); \
	}																																													\
private:																\
	/* a trick: init links to zero */			\
	struct DLINK_##LISTNAME								\
	{																			\
	public:																\
		OBJCLASS* m_prev;										\
		OBJCLASS* m_next;										\
		inline DLINK_##LISTNAME() :					\
			m_prev(0), m_next(0) { }					\
		inline ~DLINK_##LISTNAME()					\
			{ DEBUG_ASSERTCRASH(!m_prev && !m_next,("destroying dlink still in a list "  #LISTNAME)); } \
	};																		\
	DLINK_##LISTNAME m_dlink_##LISTNAME;	

// ------------------------------------------------------------------------
// this is the weird C++ syntax for "call pointer-to-member-function"... see C++ FAQ LITE for details.
#define callMemberFunction(object,ptrToMember)  ((object).*(ptrToMember)) 

// ------------------------------------------------------------------------
template<class OBJCLASS>
class DLINK_ITERATOR
{
public:
	// this is the weird C++ syntax for "pointer-to-member-function"
	typedef OBJCLASS* (OBJCLASS::*GetNextFunc)() const;	
private:
	OBJCLASS* m_cur;
	GetNextFunc m_getNextFunc;	// this is the weird C++ syntax for "pointer-to-member-function"
public:
	DLINK_ITERATOR(OBJCLASS* cur, GetNextFunc getNextFunc) : m_cur(cur), m_getNextFunc(getNextFunc) 
	{ 
	}
	
	void advance()
	{ 
		if (m_cur)
			m_cur = callMemberFunction(*m_cur, m_getNextFunc)();
	}
	
	Bool done() const
	{ 
		return m_cur == NULL; 
	}

	OBJCLASS* cur() const 
	{ 
		return m_cur; 
	}

};

// ------------------------------------------------------------------------

enum WhichTurretType
{
	TURRET_INVALID = -1,

	TURRET_MAIN = 0,
	TURRET_ALT,

	MAX_TURRETS
};

// ------------------------------------------------------------------------
// this normalizes an angle to the range -PI...PI.
extern Real normalizeAngle(Real angle);

// ------------------------------------------------------------------------
// this returns the difference between a1 and a2, normalized.
inline Real stdAngleDiff(Real a1, Real a2)
{
	return normalizeAngle(a1 - a2);
}

// ------------------------------------------------------------------------
// NOTE NOTE NOTE: Keep TheRelationShipNames in sync with this enum
enum Relationship
{
	ENEMIES = 0,
	NEUTRAL,
	ALLIES
};


// TheRelationShipNames is defined in Common/GameCommon.cpp
extern const char *TheRelationshipNames[];

// ------------------------------------------------------------------------
/** strtoul( text, NULL, 10 ) as Windows answers it, where unsigned long is 32 bits: a number past
	* 0xFFFFFFFF is 0xFFFFFFFF, and a negative one is its magnitude negated modulo 2^32.  A 64-bit
	* unsigned long keeps the low 32 bits of a big number instead, so text from the network, a replay
	* or a preferences file ("SC=4294967296") would give another amount off Windows. */
#if defined(_WIN32)
inline UnsignedInt strtoulAsWindows( const char *text )
{
	return strtoul( text, NULL, 10 );
}
#else
inline UnsignedInt strtoulAsWindows( const char *text )
{
	while (*text == ' ' || (*text >= '\t' && *text <= '\r'))
		++text;
	Bool negative = FALSE;
	if (*text == '+' || *text == '-')
		negative = (*text++ == '-');
	unsigned long long magnitude = 0;
	for (; *text >= '0' && *text <= '9'; ++text)
	{
		magnitude = magnitude * 10 + (unsigned long long)(*text - '0');
		if (magnitude > 0xFFFFFFFFull)
			return 0xFFFFFFFFu;			// out of range, whatever the sign: ULONG_MAX
	}
	return negative ? 0u - (UnsignedInt)magnitude : (UnsignedInt)magnitude;
}
#endif

#endif // _GAMECOMMON_H_

