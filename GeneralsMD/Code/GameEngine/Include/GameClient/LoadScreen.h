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

// FILE: LoadScreen.h /////////////////////////////////////////////////////////////////////////////////
// Author: Chris Huybregts, March 2002
// Desc:   The file will hold the LoadScreen Base class and it's derived classes
///////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#ifndef _LOADSCREEN_H_
#define _LOADSCREEN_H_

// SYSTEM INCLUDES ////////////////////////////////////////////////////////////

// USER INCLUDES //////////////////////////////////////////////////////////////
#include "Lib/BaseType.h"
#include "Common/SubsystemInterface.h"
#include "GameClient/GameWindow.h"
#include "GameNetwork/GameInfo.h"
#include "GameClient/CampaignManager.h"
#include "GameClient/ChallengeGenerals.h"
#include <list>

// FORWARD REFERENCES /////////////////////////////////////////////////////////

// TYPE DEFINES ///////////////////////////////////////////////////////////////
class VideoBuffer;
class VideoStreamInterface;
class WindowVideoManager;
class LoadScreenBoard;
class DisplayString;
class AudioManager;
class LoadingSpeechQueue;

/// A disk save still has snapshots to restore even when the renderer skips warmup.
struct LoadScreenTransition
{
	Bool hasScreen;
	Bool shellGame;
	Bool warmingMap;

	Bool deferForSave(Bool loadingSaveGame, Bool rejoining) const
	{
		return loadingSaveGame && hasScreen && !shellGame && !rejoining;
	}

	Bool refreshDuringFade(Bool singlePlayer, Bool classicGraphics) const
	{
		return warmingMap && hasScreen && (singlePlayer || shellGame) && !classicGraphics;
	}
};

/// Only a continuous press during the movie counts. Time is independent of the video's frame rate.
class MovieSkipHold
{
public:
	enum { DURATION_MS = 1000 };
	void setDown(Bool down, UnsignedInt now)
	{
		if (down && !m_down)
			m_startedAt = now;
		m_down = down;
	}
	Bool isDown() const { return m_down; }
	UnsignedInt elapsed(UnsignedInt now) const { return m_down ? now - m_startedAt : 0; }
	Bool complete(UnsignedInt now) const { return elapsed(now) >= DURATION_MS; }
private:
	Bool m_down = FALSE;
	UnsignedInt m_startedAt = 0;
};

/// Blocking campaign movies pump events outside the normal input and rendering loop.
class CampaignMovie
{
public:
	CampaignMovie(GameWindow *parent, VideoStreamInterface *stream, LoadingSpeechQueue *speech = NULL);
	~CampaignMovie();
	Bool waitForFrame();
	Bool interrupted() const { return m_interrupted; }
private:
	static void drawHint(GameWindow *window, WinInstanceData *data);
	VideoStreamInterface *m_stream;
	LoadingSpeechQueue *m_speech;
	GameWindow *m_hint;
	DisplayString *m_text;
	MovieSkipHold m_hold;
	UnsignedInt m_focusLosses;
	Bool m_interrupted;
};

/// UI-only narration timing. A movie may end before its separately configured briefing voice.
class CampaignBriefingPlayback
{
public:
	typedef UnsignedInt (*Clock)();
	explicit CampaignBriefingPlayback(Clock clock = NULL);
	void reset();
	void setQueue(LoadingSpeechQueue &queue) { m_queue = &queue; }
	void update(AudioManager &audio, const AudioEventRTS &voice, Int configuredSeconds, Int movieFrame, Bool skipMovie = FALSE);
	void cancel() { m_cancelled = TRUE; }
	UnsignedInt remainingMS() const;

private:
	LoadingSpeechQueue *m_queue;
	Clock m_clock;
	Bool m_attempted;
	Bool m_cancelled;
	UnsignedInt m_startedAt;
	UnsignedInt m_budgetMS;
};

/// Serial loading dialogue. Assets and playback advance independently; completion joins them.
class LoadingSpeechQueue
{
public:
	explicit LoadingSpeechQueue(CampaignBriefingPlayback::Clock clock = NULL);
	void enqueue(const AudioEventRTS &voice, Real measuredLengthMS = -1.0f);
	void update(AudioManager &audio);
	void seal();
	void markAssetsReady();
	Bool isFinished() const { return m_finished; }
	Bool hasPending() const { return m_handle != 0 || !m_pending.empty(); }
	Int displayProgress(Int percent) const { return percent >= 100 && !m_finished ? 99 : percent; }
	void cancel(AudioManager &audio);
	void reset(AudioManager &audio);

private:
	struct Speech
	{
		AudioEventRTS event;
		Real lengthMS;
		Speech(const AudioEventRTS &voice, Real length) : event(voice), lengthMS(length) {}
	};
	void updateCompletion();
	CampaignBriefingPlayback::Clock m_clock;
	std::list<Speech> m_pending;
	AudioHandle m_handle;
	UnsignedInt m_startedAt;
	UnsignedInt m_budgetMS;
	Bool m_waiting;
	Bool m_stopRequested;
	Bool m_sealed;
	Bool m_assetsReady;
	Bool m_finished;
};



///////////////////////////////////////////////////////////////////////////////////////////////////
// Class LoadScreen is the parent class for each other kind of load screen
///////////////////////////////////////////////////////////////////////////////////////////////////
class LoadScreen
{
public:
	LoadScreen( void );
	virtual ~LoadScreen( void );

	virtual void init( GameInfo *game ) = 0;		///< Init the loadscreen
	virtual void reset( void ) = 0;		///< Reset the system
	virtual void update( void ) = 0;  ///< Update the state of the slider bars
	virtual void update( Int percent ); ///< Update the state of the slider bars
	void refresh(); ///< Pump events and repaint without announcing a new progress value.
	virtual void processProgress(Int playerId, Int percentage) = 0;
	virtual void setProgressRange( Int min, Int max ) = 0;
	virtual void showRejoin( Int percent, Bool waitingForLog ) { }	///< a returning seat catches up behind the board
	virtual Bool isShowingTitle() const { return FALSE; }
	virtual void finishLoading();	///< Finish any remaining title time or dialogue before fading out.
protected:
	void setLoadScreen( GameWindow *g ) { m_loadScreen = g; }
	GameWindow *m_loadScreen;		///< The GameWindow that is our loadscreen
	LoadingSpeechQueue m_loadingSpeech;

private:

};

///////////////////////////////////////////////////////////////////////////////////////////////////
// class SinglePlayerLoadScreen is to be used only when we're loading a single player mission
///////////////////////////////////////////////////////////////////////////////////////////////////
class SinglePlayerLoadScreen : public LoadScreen
{
public:
	SinglePlayerLoadScreen( void );
	virtual ~SinglePlayerLoadScreen( void );

	virtual void init( GameInfo *game );		///< Init the loadscreen
	virtual void reset( void );		///< Reset the system
	virtual void update( void )
	{	
		DEBUG_CRASH(("Call update(Int) instead.  This update isn't supported"));
	}; 
	virtual void update(Int percent);		 ///< Update the state of the progress bar
	virtual void processProgress(Int playerId, Int percentage)
	{
		DEBUG_CRASH(("We Got to a single player load screen throw the Network..."));
	}

	virtual void setProgressRange( Int min, Int max );

private:
	GameWindow *m_progressBar;				///< Pointer to the Progress Bar on the window
	GameWindow *m_percent;

	GameWindow *m_objectiveWin;
	GameWindow *m_objectiveLines[MAX_OBJECTIVE_LINES];
	GameWindow *m_unitDesc[MAX_DISPLAYED_UNITS];
	GameWindow *m_location;
	
	Int m_currentObjectiveLine;
	Int m_currentObjectiveLineCharacter;
	Int m_currentObjectiveWidthOffset;
	Bool m_finishedObjectiveText;
	
	UnicodeString m_unicodeObjectiveLines[MAX_OBJECTIVE_LINES];

	VideoBuffer *m_videoBuffer;
	VideoStreamInterface *m_videoStream;
	LoadScreenBoard *m_board;					///< the mission's name, briefing and tip, over the picture once the movie is done
	CampaignBriefingPlayback m_briefingPlayback;

	void moveWindows( Int frame );
	void startBriefingAudio(const Mission &mission, Int movieFrame, Bool skipMovie = FALSE);

	AudioEventRTS m_ambientLoop;
	AudioHandle m_ambientLoopHandle;
};



///////////////////////////////////////////////////////////////////////////////////////////////////
// class ChallengeLoadScreen is to be used only when we're loading a Generals' Challenge mission
///////////////////////////////////////////////////////////////////////////////////////////////////
class ChallengeLoadScreen : public LoadScreen
{
public:
	ChallengeLoadScreen( void );
	virtual ~ChallengeLoadScreen( void );

	virtual void init( GameInfo *game );		///< Init the loadscreen
	virtual void reset( void );		///< Reset the system
	virtual void update( void )
	{	
		DEBUG_CRASH(("Call update(Int) instead.  This update isn't supported"));
	}; 
	virtual void update(Int percent);		 ///< Update the state of the progress bar
	virtual void processProgress(Int playerId, Int percentage)
	{
		DEBUG_CRASH(("We Got to a single player load screen throw the Network..."));
	}

	virtual void setProgressRange( Int min, Int max );

private:
	GameWindow *m_progressBar;				///< Pointer to the Progress Bar on the window

	VideoBuffer *m_videoBuffer;
	VideoStreamInterface *m_videoStream;

	WindowVideoManager *m_wndVideoManager;

	AudioEventRTS m_ambientLoop;
	AudioHandle m_ambientLoopHandle;

	GameWindow *m_bioNameLeft;
	GameWindow *m_bioAgeLeft;
	GameWindow *m_bioBirthplaceLeft;
	GameWindow *m_bioStrategyLeft;
	GameWindow *m_bioBigNameEntryLeft;
	GameWindow *m_bioNameEntryLeft;
	GameWindow *m_bioAgeEntryLeft;
	GameWindow *m_bioBirthplaceEntryLeft;
	GameWindow *m_bioStrategyEntryLeft;
	GameWindow *m_bioNameRight;
	GameWindow *m_bioAgeRight;
	GameWindow *m_bioBirthplaceRight;
	GameWindow *m_bioStrategyRight;
	GameWindow *m_bioBigNameEntryRight;
	GameWindow *m_bioNameEntryRight;
	GameWindow *m_bioAgeEntryRight;
	GameWindow *m_bioBirthplaceEntryRight;
	GameWindow *m_bioStrategyEntryRight;

	GameWindow *m_portraitLeft;
	GameWindow *m_portraitRight;
	GameWindow *m_portraitMovieLeft;
	GameWindow *m_portraitMovieRight;

//	GameWindow *m_overlayReticleCrosshairs;
	GameWindow *m_overlayReticleCircleLineOuter;
	GameWindow *m_overlayReticleCircleLineInner;
	GameWindow *m_overlayReticleCircleAlphaOuter;
	GameWindow *m_overlayReticleCircleAlphaInner;
	GameWindow *m_overlayVsBackdrop;
	GameWindow *m_overlayVs;

	void activatePieces( Int frame, const GeneralPersona *generalPlayer, const GeneralPersona *generalOpponent );
	void activatePiecesMinSpec(const GeneralPersona *generalPlayer, const GeneralPersona *generalOpponent);
};



///////////////////////////////////////////////////////////////////////////////////////////////////
// class ShellGameLoadScreen is to be used for the Shell Game loadscreen
////	///////////////////////////////////////////////////////////////////////////////////////////////
class ShellGameLoadScreen : public LoadScreen
{
public:
	ShellGameLoadScreen( void );
	virtual ~ShellGameLoadScreen( void );

	virtual void init( GameInfo *game );		///< Init the loadscreen
	virtual void reset( void );		///< Reset the system
	virtual void update( void )
	{	
		DEBUG_CRASH(("Call update(Int) instead.  This update isn't supported"));
	}; 
	virtual void update(Int percent);		 ///< Update the state of the progress bar
	virtual void processProgress(Int playerId, Int percentage)
	{
		DEBUG_CRASH(("We Got to a single player load screen throw the Network..."));
	}
	virtual void setProgressRange( Int min, Int max ) { }
	Bool isShowingTitle() const override { return m_showingTitle; }
	void finishLoading() override;

private:
	void waitForTitle();
	UnsignedInt m_titleStart = 0;
	Bool m_showingTitle = FALSE;
	GameWindow *m_progressBar	;				///< Pointer to the Progress Bar on the window
	LoadScreenBoard *m_board;					///< a replay's players, map and tip, or a saved campaign game's mission; NULL for a boot

};


///////////////////////////////////////////////////////////////////////////////////////////////////
// class MultiPlayerLoadScreen is to be used for multiplayer communication on the loadscreens
////	///////////////////////////////////////////////////////////////////////////////////////////////
class MultiPlayerLoadScreen : public LoadScreen
{
public:
	MultiPlayerLoadScreen( void );
	virtual ~MultiPlayerLoadScreen( void );

	virtual void init( GameInfo *game );		///< Init the loadscreen
	virtual void reset( void );		///< Reset the system
	virtual void update( void )
	{	
		DEBUG_CRASH(("Call update(Int) instead.  This update isn't supported"));
	}; 
	virtual void update(Int percent);		 ///< Update the state of the progress bar
	void processProgress(Int playerId, Int percentage);
	virtual void setProgressRange( Int min, Int max ) { }
	virtual void showRejoin( Int percent, Bool waitingForLog );
private:
	LoadScreenBoard *m_board;

};

///////////////////////////////////////////////////////////////////////////////////////////////////
// class MultiPlayerLoadScreen is to be used for multiplayer communication on the loadscreens
////	///////////////////////////////////////////////////////////////////////////////////////////////
class GameSpyLoadScreen : public LoadScreen
{
public:
	GameSpyLoadScreen( void );
	virtual ~GameSpyLoadScreen( void );

	virtual void init( GameInfo *game );		///< Init the loadscreen
	virtual void reset( void );		///< Reset the system
	virtual void update( void )
	{	
		DEBUG_CRASH(("Call update(Int) instead.  This update isn't supported"));
	}; 
	virtual void update(Int percent);		 ///< Update the state of the progress bar
	void processProgress(Int playerId, Int percentage);
	virtual void setProgressRange( Int min, Int max ) { }
	virtual void showRejoin( Int percent, Bool waitingForLog );
private:
	LoadScreenBoard *m_board;
};

///////////////////////////////////////////////////////////////////////////////////////////////////
// class MapTransferLoadScreen is to be used for map transfers before multiplayer game load screens
////	///////////////////////////////////////////////////////////////////////////////////////////////
class MapTransferLoadScreen : public LoadScreen
{
public:
	MapTransferLoadScreen( void );
	virtual ~MapTransferLoadScreen( void );

	virtual void init( GameInfo *game );		///< Init the loadscreen
	virtual void reset( void );							///< Reset the system
	virtual void update( void )
	{	
		DEBUG_CRASH(("Call update(Int) instead.  This update isn't supported"));
	}; 
	virtual void update(Int percent);				///< Update the state of the progress bar
	virtual void processProgress(Int playerId, Int percentage)
	{
		DEBUG_CRASH(("Call processProgress(Int, Int, AsciiString) instead."));
	}
	void processProgress(Int playerId, Int percentage, AsciiString stateStr);
	virtual void setProgressRange( Int min, Int max ) { }
	void processTimeout(Int secondsLeft);
	void setCurrentFilename(AsciiString filename);
private:
	LoadScreenBoard *m_board;								///< every human on the board's rows, as many as the room seats
	Int m_oldProgress[MAX_SLOTS];						///< old vals, so we can call processProgress() every frame and not touch the GUI
	Int m_oldTimeout;												///< old val, so we can call processTimeout() every frame and not touch the GUI
};

#endif //_LOADSCREEN_H_
