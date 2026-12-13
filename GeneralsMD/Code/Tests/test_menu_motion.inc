// Player launch flags retain authored menu timing; automation can still explicitly skip it.
#include "GameClient/Shell.h"
#include "GameClient/WindowLayout.h"

TEST(player_launch_flags_keep_animations_and_explicit_skip_flags_still_disable_them)
{
	GlobalData *saved = TheWritableGlobalData;
	TheWritableGlobalData = NEW GlobalData;
	char exe[] = "generals";
	char noSizzle[] = "-nosizzle";
	char noShellMap[] = "-noshellmap";
	char *playerArgs[] = { exe, noSizzle, noShellMap };
	parseCommandLine( 3, playerArgs );
	CHECK( TheGlobalData->m_animateWindows );
	CHECK( !TheGlobalData->m_playSizzle );
	CHECK( !TheGlobalData->m_shellMapOn );
	CHECK_EQ( TheGlobalData->m_menuTransitionSpeed, 100 );

	char noAnimation[] = "-noShellAnim";
	char *skipArgs[] = { exe, noAnimation };
	parseCommandLine( 2, skipArgs );
	CHECK( !TheGlobalData->m_animateWindows );

	TheWritableGlobalData->m_animateWindows = TRUE;
	char quickStart[] = "-quickstart";
	char *quickArgs[] = { exe, quickStart };
	parseCommandLine( 2, quickArgs );
	CHECK( !TheGlobalData->m_animateWindows );
	delete TheWritableGlobalData;
	TheWritableGlobalData = saved;
}

// The shutdown callback deliberately stays pending, as a real outgoing animation does.
static Int timedMenuShutdownCalls;
static void timedMenuShutdown( WindowLayout *, void * ) { ++timedMenuShutdownCalls; }

class TimedMenuShell : public Shell
{
public:
	void attach( WindowLayout *layout ) { linkScreen( layout ); }
	void detach( WindowLayout *layout ) { unlinkScreen( layout ); m_pendingPush = m_pendingPop = FALSE; }
	Bool pushing() const { return m_pendingPush; }
	Bool popping() const { return m_pendingPop; }
};

TEST(timed_menu_shutdown_runs_once_despite_repeated_or_conflicting_navigation)
{
	// A filtered test run has not bootstrapped the engine pools through another test.
	if( !bootOnce() )
	{
		CHECK( FALSE );
		return;
	}
	// Reuse the fixed 800x600 concrete display supplied by test_cinematic_camera.inc.
	// Spiral animation construction reads TheDisplay before any windows are registered.
	CinematicCameraDisplay display;
	Display *savedDisplay = TheDisplay;
	TheDisplay = &display;
	{
		TimedMenuShell shell;
		// Use the same pool allocator as GameWindowManager::winCreateLayout.
		WindowLayout *layout = newInstance(WindowLayout);
		layout->setShutdown( timedMenuShutdown );
		shell.attach( layout );
		timedMenuShutdownCalls = 0;
		shell.pop();
		shell.pop();
		shell.push( AsciiString("Menus/OptionsMenu.wnd") );
		CHECK_EQ( timedMenuShutdownCalls, 1 );
		CHECK( shell.popping() );
		CHECK( !shell.pushing() );
		shell.detach( layout );

		shell.attach( layout );
		timedMenuShutdownCalls = 0;
		shell.push( AsciiString("Menus/OptionsMenu.wnd") );
		shell.push( AsciiString("Menus/CreditsMenu.wnd") );
		shell.pop();
		CHECK_EQ( timedMenuShutdownCalls, 1 );
		CHECK( shell.pushing() );
		CHECK( !shell.popping() );
		shell.detach( layout );
		layout->deleteInstance();
	} // Destroy Shell and all animation processors while the display is still available.
	TheDisplay = savedDisplay;
}

TEST(shell_update_survives_return_from_score_screen_past_lan_room)
{
	CHECK(bootOnce());
	Display *savedDisplay = TheDisplay;
	GlobalData *savedData = TheWritableGlobalData;
	Shell *savedShell = TheShell;
	CinematicCameraDisplay display;
	TheDisplay = &display;
	TheWritableGlobalData = NEW GlobalData;
	{
		TimedMenuShell shell;
		TheShell = &shell;
		WindowLayout *menu = newInstance(WindowLayout);
		WindowLayout *lobby = newInstance(WindowLayout);
		WindowLayout *room = newInstance(WindowLayout);
		WindowLayout *score = newInstance(WindowLayout);
		static Int order;
		order = 0;
		menu->setUpdate([](WindowLayout *, void *) { order = order * 10 + 1; });
		lobby->setUpdate([](WindowLayout *, void *) { order = order * 10 + 2; });
		// LanGameOptionsMenuInit immediately returns to the lobby after a match.
		room->setInit([](WindowLayout *, void *) { TheShell->popImmediate(); });
		room->setUpdate([](WindowLayout *, void *) { CHECK(FALSE); });
		// The score screen processes OK from its update callback.
		score->setUpdate([](WindowLayout *, void *) { TheShell->pop(); });
		score->setShutdown([](WindowLayout *layout, void *) { TheShell->shutdownComplete(layout); });
		shell.attach(menu);
		shell.attach(lobby);
		shell.attach(room);
		shell.attach(score);
		// The first call can just start the shell's 30 Hz clock.
		const UnsignedInt start = Clock_Milliseconds();
		do {
			shell.update();
			if (shell.getScreenCount() == 2) break;
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		} while (Clock_Milliseconds() - start < 1000);
		CHECK_EQ(shell.getScreenCount(), 2);
		CHECK(shell.top() == lobby);
		CHECK_EQ(order, 21);
	}
	TheShell = savedShell;
	delete TheWritableGlobalData;
	TheWritableGlobalData = savedData;
	TheDisplay = savedDisplay;
}
