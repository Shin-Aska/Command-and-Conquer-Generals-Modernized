#include "GameClient/OriginalMainMenu.h"
#include "GameClient/Image.h"
#include "GameClient/GUICallbacks.h"

namespace
{
// Supply a single window per layout so the real shell can navigate without game data.
class OptionsTestWindows : public ProductionInputWindows
{
public:
	Int saveScreens = 0, popups = 0;
	GameWindow *winCreateFromScript(AsciiString file, WindowLayoutInfo *info) override
	{
		if (file == "Menus/SaveLoad.wnd") ++saveScreens;
		if (file == "Menus/PopupSaveLoad.wnd") ++popups;
		GameWindow *root = winCreate(NULL, WIN_STATUS_ENABLED, 0, 0, 100, 100, NULL);
		info->windows.push_back(root);
		info->init = [](WindowLayout *layout, void *) { layout->hide(FALSE); };
		info->shutdown = [](WindowLayout *layout, void *) {
			layout->hide(TRUE);
			TheShell->shutdownComplete(layout);
		};
		return root;
	}
};

class OptionsTestUI : public CameraTestUI
{
public:
	void notifyResolutionChange() override {} // no device or command bar in this fixture
};
}

TEST(in_match_hud_and_resolution_changes_keep_the_score_screen_return_path)
{
	CHECK(bootOnce());
	CameraInputFixture engine;
	CinematicCameraDisplay display;
	Display *savedDisplay = TheDisplay;
	TheDisplay = &display;
	static OptionsTestUI *ui = NEW OptionsTestUI;
	TheInGameUI = ui;
	OptionsTestWindows windows;
	TheWindowManager = &windows;
	const Int mode = TheGameLogic->getGameMode();
	for (int changes = 0; changes <= 2; ++changes) // HUD only, resize, resize then revert
	{
		windows.saveScreens = windows.popups = 0;
		TheShell = NEW Shell;
		TheShell->push("Menus/MainMenu.wnd");
		TheShell->push("Menus/SaveLoad.wnd");
		TheShell->hideShell();
		TheGameLogic->setGameMode(GAME_SINGLE_PLAYER);
		TheShell->getSaveLoadMenuLayout()->hide(TRUE);
		RebuildOptionsLayouts(FALSE);
		for (int i = 0; i < changes; ++i)
			RebuildOptionsLayouts(TRUE);
		CHECK(!TheShell->isShellActive());
		CHECK_EQ(TheShell->getScreenCount(), 2);
		CHECK(TheShell->top() && TheShell->top()->isHidden());
		TheShell->getSaveLoadMenuLayout()->hide(TRUE);
		CHECK_EQ(windows.popups, changes ? 2 : 1);

		// clearGameData shows the score screen before resetting the game mode.
		TheShell->push("Menus/ScoreScreen.wnd");
		TheShell->showShell(FALSE);
		CHECK_EQ(windows.saveScreens, 1);
		TheGameLogic->setGameMode(GAME_NONE);
		TheShell->pop();
		CHECK_EQ(windows.saveScreens, changes ? 2 : 1);
		CHECK(TheShell->top() && TheShell->top()->getFilename() == "Menus/SaveLoad.wnd");
		CHECK(TheShell->top() && !TheShell->top()->isHidden());
		TheShell->pop();
		CHECK(TheShell->top() && TheShell->top()->getFilename() == "Menus/MainMenu.wnd");
		delete TheShell;
		TheShell = NULL;
	}
	TheGameLogic->setGameMode(mode);
	TheDisplay = savedDisplay;
}

// Native options preferences. The generator selfcheck owns tab, widget, and geometry checks;
// these cases exercise persistent choices independently of their presentation.

TEST( player_visible_version_is_independent_of_engine_compatibility )
{
	CHECK(bootOnce());
	std::ifstream file(ZH_CODE_DIR "/../../CLASSIC_VERSION");
	std::string release;
	CHECK(file >> release);
	const std::string label = "Generals Modernized v" + release;
	UnicodeString expected;
	expected.translate(AsciiString(label.c_str()));

	Version version;
	CHECK_STR(version.getAsciiVersion().str(), release.c_str());
	CHECK_STR(version.getReleaseVersion().str(), ("v" + release).c_str());
	CHECK_STR(version.getClassicReleaseVersion().str(), (release + "-classic").c_str());
	CHECK_STR(version.getPlayerVisibleVersion().str(), label.c_str());
	CHECK(version.getUnicodeVersion() == expected);
	CHECK(WideCharStr(version.getFullUnicodeVersion().str(), expected.str()) != NULL);
	CHECK_EQ(version.getVersionNumber(), (4U << 16) | 5U);

	version.setVersion(2, 10, 3, 7, "cmake", "Linux", "", "");
	CHECK_STR(version.getPlayerVisibleVersion().str(), "Generals Modernized v2.10.3");
	CHECK_STR(version.getReleaseVersion().str(), "v2.10.3");
	CHECK_STR(version.getClassicReleaseVersion().str(), "2.10.3-classic");
	CHECK_EQ(version.getVersionNumber(), (4U << 16) | 5U);
}

TEST(original_main_menu_preference_defaults_and_round_trips_independently)
{
	GlobalData *saved = TheWritableGlobalData;
	GlobalData *scratch = NEW GlobalData;
	TheWritableGlobalData = scratch;
	const OptionDef *menu = findOptionDef("UseOriginalMainMenu");
	CHECK(menu != NULL);
	if (menu) {
		// An existing profile lacks only the new key: its chosen rendering and HD stay intact.
		UserPreferences preferences;
		preferences["ClassicGraphics"] = "no";
		preferences["WaterStyle"] = "1";
		preferences["HDPortraits"] = "yes";
		loadOptionsFromPreferences(preferences);
		CHECK(scratch->m_useOriginalMainMenu);
		CHECK_EQ(menu->kind, OPTION_BOOL);
		CHECK_EQ(menu->apply, APPLY_SHELL_REBUILD);
		CHECK_EQ(optionDefaultValue(*menu), 1);
		CHECK_STR(menu->widgetName, "OptionsMenu.wnd:CheckUseOriginalMainMenu");
		for (const char *choice : {"no", "yes", "no"}) {
			preferences["UseOriginalMainMenu"] = choice;
			loadOptionsFromPreferences(preferences);
			CHECK_EQ(menu->get(), strcmp(choice, "yes") == 0 ? 1 : 0);
			saveOptionsToPreferences(preferences);
			CHECK_STR(preferences["UseOriginalMainMenu"].str(), choice);
			CHECK(!scratch->m_classicGraphics);
			CHECK_EQ(scratch->m_waterStyle, 1);
			CHECK(scratch->m_hdPortraits);
		}
		// Defaults selects Original again; the persisted explicit Zero Hour choice remains no
		// until Accept writes the widgets through the normal catalog path.
		menu->set(optionDefaultValue(*menu));
		CHECK(scratch->m_useOriginalMainMenu);
		CHECK_STR(preferences["UseOriginalMainMenu"].str(), "no");
	}
	delete scratch;
	TheWritableGlobalData = saved;
}

TEST(accepted_water_graphics_can_change_before_startup_resources_reload)
{
	GlobalData *saved = TheWritableGlobalData;
	GlobalData *scratch = NEW GlobalData;
	TheWritableGlobalData = scratch;
	UserPreferences preferences;
	preferences["ClassicGraphics"] = "yes";
	preferences["WaterStyle"] = "1";
	loadOptionsFromPreferences(preferences);
	CHECK(ModernWater::UsesOriginalGraphics());

	ModernWater::ApplyOriginalGraphics(false);
	findOptionDef("UseOriginalMainMenu")->set(0);
	CHECK(!ModernWater::UsesOriginalGraphics());
	CHECK(scratch->m_classicGraphics);
	CHECK_EQ(scratch->m_waterStyle, 1);
	ModernWater::ApplyOriginalGraphics(true);
	CHECK(ModernWater::UsesOriginalGraphics());
	CHECK_EQ(scratch->m_waterStyle, 1);

	preferences["ClassicGraphics"] = "no";
	loadOptionsFromPreferences(preferences);
	CHECK(!ModernWater::UsesOriginalGraphics());
	TheWritableGlobalData = saved;
	delete scratch;
}

TEST( native_options_keep_filter_and_reflection_preferences_independent )
{
	GlobalData *saved = TheWritableGlobalData;
	GlobalData *scratch = NEW GlobalData;
	TheWritableGlobalData = scratch;

	// The original separate controls must keep the latent detail when the parent effect is off.
	UserPreferences preferences;
	preferences["TextureFilter"] = "1";
	preferences["Anisotropy"] = "6";
	preferences["WaterReflectionEnabled"] = "no";
	preferences["WaterReflection"] = "2";
	loadOptionsFromPreferences(preferences);
	saveOptionsToPreferences(preferences);
	CHECK_STR(preferences["TextureFilter"].str(), "1");
	CHECK_STR(preferences["Anisotropy"].str(), "6");
	CHECK_STR(preferences["WaterReflectionEnabled"].str(), "no");
	CHECK_STR(preferences["WaterReflection"].str(), "2");

	preferences["TextureFilter"] = "2";
	preferences["WaterReflectionEnabled"] = "yes";
	loadOptionsFromPreferences(preferences);
	CHECK_EQ(scratch->m_textureFilterMode, 2);
	CHECK_EQ(scratch->m_anisotropyLevel, 6);
	CHECK(scratch->m_waterReflectionEnabled);
	CHECK_EQ(scratch->m_waterReflection, 2);

	delete scratch;
	TheWritableGlobalData = saved;
}

TEST(hd_portraits_catalog_matches_early_reader_and_ignores_legacy_pack_keys)
{
	CHECK(bootOnce());
	GlobalData *saved = TheWritableGlobalData;
	GlobalData *scratch = NEW GlobalData;
	TheWritableGlobalData = scratch;
	const OptionDef *portraits = findOptionDef("HDPortraits");
	CHECK(portraits != NULL);
	CHECK(scratch->m_hdPortraits);
	CHECK(getEarlyHDPortraitsEnabledIn(NULL));
	UserPreferences preferences;
	preferences["HDPackTextures"] = "yes";
	preferences["HDPackUnits"] = "yes";
	preferences["HDTextures"] = "no";
	loadOptionsFromPreferences(preferences);
	CHECK(scratch->m_hdPortraits);
	if (portraits) {
		CHECK_EQ(portraits->kind, OPTION_BOOL);
		CHECK_EQ(portraits->apply, APPLY_RESTART);
		CHECK_EQ(optionDefaultValue(*portraits), 1);
		CHECK_EQ(findGraphicsQualityRow("CheckHDPortraits")->values[GRAPHICS_QUALITY_STEPS-1], 1);
		for (const char *choice : {"yes", "True", "ON", "y", "t", "1", "no", "false", "off", "0", "invalid"}) {
			FILE *fp = ::tmpfile();
			CHECK(fp != NULL);
			if (!fp) continue;
			::fprintf(fp, "HDPackUnits = yes\nHDPortraits = %s\n", choice);
			preferences["HDPortraits"] = choice;
			loadOptionsFromPreferences(preferences);
			CHECK_EQ(getEarlyHDPortraitsEnabledIn(fp), scratch->m_hdPortraits != FALSE);
			::fclose(fp);
			const Bool selected = scratch->m_hdPortraits;
			findOptionDef("ClassicGraphics")->set(0);
			CHECK_EQ(scratch->m_hdPortraits, selected);
			findOptionDef("ClassicGraphics")->set(1);
			CHECK_EQ(scratch->m_hdPortraits, selected);
			saveOptionsToPreferences(preferences);
			CHECK_STR(preferences["HDPortraits"].str(), selected ? "yes" : "no");
		}
	}
	FILE *missing = ::tmpfile();
	CHECK(missing != NULL);
	if (missing) {
		::fputs("HDPackTextures = yes\nHDPackUnits = yes\nClassicGraphics = no\n", missing);
		CHECK(getEarlyHDPortraitsEnabledIn(missing));
		::fseek(missing, 0, SEEK_END);
		::fputs("hdportraits = yes\nHDPortraits = no\n", missing);
		CHECK(!getEarlyHDPortraitsEnabledIn(missing));
		::fseek(missing, 0, SEEK_END);
		::fputs("HDPortraits =   \n", missing);
		CHECK(!getEarlyHDPortraitsEnabledIn(missing)); // empty lines do not discard the preceding choice
		::fclose(missing);
	}
	delete scratch;
	TheWritableGlobalData = saved;
}

TEST(original_menu_missing_assets_do_not_rewrite_the_saved_preference)
{
	GlobalData *savedData = TheWritableGlobalData;
	ImageCollection *savedImages = TheMappedImageCollection;
	GlobalData *scratch = NEW GlobalData;
	TheWritableGlobalData = scratch;
	TheMappedImageCollection = NULL;
	for (const char *choice : {"yes", "no"})
	{
		UserPreferences preferences;
		preferences["UseOriginalMainMenu"] = choice;
		loadOptionsFromPreferences(preferences);
		CHECK(!OriginalMainMenuAvailable());
		CHECK_EQ(scratch->m_useOriginalMainMenu, strcmp(choice, "yes") == 0);
		saveOptionsToPreferences(preferences);
		CHECK_STR(preferences["UseOriginalMainMenu"].str(), choice);
	}
	TheMappedImageCollection = savedImages;
	TheWritableGlobalData = savedData;
	delete scratch;
}
