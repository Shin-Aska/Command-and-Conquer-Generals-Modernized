// Exercise the actual GUI hit testing/button callbacks and strip input translator.
#include "Common/LatchRestore.h"
#include "GameClient/PlaceEventTranslator.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/WindowXlat.h"

namespace
{
class ProductionInputWindow : public GameWindow
{
	MEMORY_POOL_GLUE_WITH_EXPLICIT_CREATE(ProductionInputWindow, "ProductionInputWindow", 16, 16)
public:
	void winDrawBorder() {}
	void winSetFont(GameFont*) {}
};
ProductionInputWindow::~ProductionInputWindow() {}

class ProductionInputWindows : public GameWindowManager
{
public:
	GameWindow *allocateNewWindow() { return newInstance(ProductionInputWindow)(); }
	GameFont *winFindFont(AsciiString, Int, Bool) { return NULL; }
	GameWinDrawFunc getPushButtonImageDrawFunc() { return NULL; }
	GameWinDrawFunc getPushButtonDrawFunc() { return NULL; }
	GameWinDrawFunc getCheckBoxImageDrawFunc() { return NULL; }
	GameWinDrawFunc getCheckBoxDrawFunc() { return NULL; }
	GameWinDrawFunc getRadioButtonImageDrawFunc() { return NULL; }
	GameWinDrawFunc getRadioButtonDrawFunc() { return NULL; }
	GameWinDrawFunc getTabControlImageDrawFunc() { return NULL; }
	GameWinDrawFunc getTabControlDrawFunc() { return NULL; }
	GameWinDrawFunc getListBoxImageDrawFunc() { return NULL; }
	GameWinDrawFunc getListBoxDrawFunc() { return NULL; }
	GameWinDrawFunc getComboBoxImageDrawFunc() { return NULL; }
	GameWinDrawFunc getComboBoxDrawFunc() { return NULL; }
	GameWinDrawFunc getHorizontalSliderImageDrawFunc() { return NULL; }
	GameWinDrawFunc getHorizontalSliderDrawFunc() { return NULL; }
	GameWinDrawFunc getVerticalSliderImageDrawFunc() { return NULL; }
	GameWinDrawFunc getVerticalSliderDrawFunc() { return NULL; }
	GameWinDrawFunc getProgressBarImageDrawFunc() { return NULL; }
	GameWinDrawFunc getProgressBarDrawFunc() { return NULL; }
	GameWinDrawFunc getStaticTextImageDrawFunc() { return NULL; }
	GameWinDrawFunc getStaticTextDrawFunc() { return NULL; }
	GameWinDrawFunc getTextEntryImageDrawFunc() { return NULL; }
	GameWinDrawFunc getTextEntryDrawFunc() { return NULL; }
};

struct ProductionClickCount
{
	Int left = 0, right = 0;
	static WindowMsgHandledType system(GameWindow *window, UnsignedInt msg, WindowMsgData, WindowMsgData)
	{
		ProductionClickCount *count = (ProductionClickCount*)window->winGetUserData();
		if(msg == GBM_SELECTED) ++count->left;
		if(msg == GBM_SELECTED_RIGHT) ++count->right;
		return MSG_HANDLED;
	}
};

struct ProductionButtonFixture
{
	CameraInputFixture engine;
	ProductionInputWindows windows;
	ProductionClickCount count;
	GameWindow *parent, *button;
	ICoord2D pixel = {30, 30};
	ProductionButtonFixture(UnsignedInt layer = 0)
	{
		TheWindowManager = &windows;
		parent = windows.winCreate(NULL, WIN_STATUS_ENABLED | layer, 0, 0, 200, 200,
			ProductionClickCount::system);
		parent->winSetUserData(&count);
		button = windows.winCreate(parent, WIN_STATUS_RIGHT_CLICK | WIN_STATUS_CANCEL_WHEN_DISABLED,
			20, 20, 40, 40, GadgetPushButtonSystem);
		button->winSetInputFunc(GadgetPushButtonInput);
		button->winSetOwner(parent);
		button->winGetInstanceData()->m_status |= WIN_STATUS_RIGHT_CLICK;
	}
	~ProductionButtonFixture()
	{
		// Dispose of windows while their global manager and mouse are still installed.
		windows.winDestroyAll();
	}
	WinInputReturnCode click(GameWindowMessage msg) { return windows.winProcessMouseEvent(msg, &pixel, NULL); }
};

struct ProductionMessageFixture
{
	MessageStream stream;
	CommandList commands;
	MessageStream *savedStream = TheMessageStream;
	CommandList *savedCommands = TheCommandList;
	ProductionMessageFixture()
	{
		TheMessageStream = &stream;
		TheCommandList = &commands;
		stream.attachTranslator(NEW MetaEventTranslator, 20);
		stream.attachTranslator(NEW PlaceEventTranslator, 30);
	}
	~ProductionMessageFixture()
	{
		TheMessageStream = savedStream;
		TheCommandList = savedCommands;
	}
	void append(GameMessage::Type type, Int x, Int y)
	{
		GameMessage *message = stream.appendMessage(type);
		ICoord2D pixel = {x, y};
		message->appendPixelArgument(pixel);
		if(type == GameMessage::MSG_RAW_MOUSE_RIGHT_DRAG)
			message->appendPixelArgument(pixel);
		else
			message->appendIntegerArgument(0); // modifiers
		message->appendIntegerArgument(100); // event time
	}
};
}

TEST(production_listbox_visible_range_stays_within_populated_rows)
{
	CHECK(bootOnce());
	ProductionButtonFixture f;
	GameWindow *window = f.windows.winCreate(f.parent, WIN_STATUS_ENABLED, 0, 0, 100, 100, NULL);
	ListboxData list = {};
	window->winSetUserData(&list);
	list.displayHeight = 10;
	CHECK(GadgetListBoxGetTopVisibleEntry(window) == 0);
	CHECK(GadgetListBoxGetBottomVisibleEntry(window) == 0);
	CHECK(!GadgetListBoxIsFull(window));

	ListEntryRow rows[2] = {};
	list.listData = rows;
	list.listLength = 2;
	CHECK(GadgetListBoxGetTopVisibleEntry(window) == 0);
	CHECK(GadgetListBoxGetBottomVisibleEntry(window) == 0);
	CHECK(!GadgetListBoxIsFull(window));

	// One row taller than the viewport must not scan backwards past row zero.
	list.endPos = 1;
	rows[0].listHeight = 30;
	CHECK(GadgetListBoxGetBottomVisibleEntry(window) == 0);
	CHECK(GadgetListBoxIsFull(window));
	list.endPos = 2;
	rows[1].listHeight = 60;
	CHECK(GadgetListBoxGetBottomVisibleEntry(window) == 0);
	list.displayPos = 30;
	CHECK(GadgetListBoxGetTopVisibleEntry(window) == 1);
	CHECK(GadgetListBoxGetBottomVisibleEntry(window) == 1);
	list.displayHeight = 30;
	CHECK(GadgetListBoxGetBottomVisibleEntry(window) == 1);
	// No unused row is available after this fully populated allocation.
	list.displayPos = 60;
	CHECK(GadgetListBoxGetTopVisibleEntry(window) == 0);
	window->winSetUserData(NULL);
}

TEST(production_listbox_removing_selection_stays_within_allocation)
{
	CHECK(bootOnce());
	ProductionButtonFixture f;
	GameWindow *window = f.windows.winCreate(f.parent, WIN_STATUS_ENABLED, 0, 0, 100, 100, NULL);
	ListboxData list = {};
	ListEntryCell cells[2] = {};
	ListEntryRow rows[3] = {};
	Int selections[3] = {0, 1, -1};
	rows[0].cell = &cells[0];
	rows[1].cell = &cells[1];
	list.listData = rows;
	list.listLength = 3;
	list.endPos = 2;
	list.multiSelect = TRUE;
	list.selections = selections;
	window->winSetUserData(&list);
	CHECK(GadgetListBoxSystem(window, GLM_TOGGLE_MULTI_SELECTION, 0, 0) == MSG_HANDLED);
	CHECK(selections[0] == 1 && selections[1] == -1 && selections[2] == -1);
	CHECK(GadgetListBoxSystem(window, GLM_TOGGLE_MULTI_SELECTION, 1, 0) == MSG_HANDLED);
	CHECK(selections[0] == -1 && selections[1] == -1 && selections[2] == -1);
	window->winSetUserData(NULL);
}

TEST(production_cancel_disabled_button_accepts_only_right_click_once)
{
	CHECK(bootOnce());
	ProductionButtonFixture f;
	CHECK(!(f.button->winGetStatus() & WIN_STATUS_ENABLED));
	CHECK(f.click(GWM_RIGHT_DOWN) == WIN_INPUT_USED);
	CHECK(f.count.right == 1 && f.count.left == 0);
	CHECK(f.click(GWM_RIGHT_UP) == WIN_INPUT_USED);
	CHECK(f.count.right == 1 && f.count.left == 0);
	f.click(GWM_LEFT_DOWN);
	f.click(GWM_LEFT_UP);
	CHECK(f.count.right == 1 && f.count.left == 0);
	CHECK(!(f.button->winGetStatus() & WIN_STATUS_ENABLED));
}

TEST(production_cancel_respects_hidden_disabled_parents_and_ordinary_buttons)
{
	CHECK(bootOnce());
	ProductionButtonFixture f;
	f.button->winClearStatus(WIN_STATUS_CANCEL_WHEN_DISABLED);
	f.click(GWM_RIGHT_DOWN); f.click(GWM_RIGHT_UP);
	CHECK(f.count.right == 0);
	f.button->winSetStatus(WIN_STATUS_CANCEL_WHEN_DISABLED);
	f.button->winHide(TRUE);
	f.click(GWM_RIGHT_DOWN); f.click(GWM_RIGHT_UP);
	CHECK(f.count.right == 0);
	f.button->winHide(FALSE);
	f.parent->winEnable(FALSE);
	f.click(GWM_RIGHT_DOWN); f.click(GWM_RIGHT_UP);
	CHECK(f.count.right == 0);
	f.parent->winEnable(TRUE);
	f.click(GWM_RIGHT_DOWN); f.click(GWM_RIGHT_UP);
	CHECK(f.count.right == 1);
}

TEST(production_cancel_works_in_above_below_modal_and_captured_windows)
{
	CHECK(bootOnce());
	for(UnsignedInt layer : {WIN_STATUS_ABOVE, WIN_STATUS_BELOW})
	{
		ProductionButtonFixture f(layer);
		CHECK(f.click(GWM_RIGHT_DOWN) == WIN_INPUT_USED);
		f.click(GWM_RIGHT_UP);
		CHECK(f.count.right == 1);
	}
	ProductionButtonFixture f;
	f.windows.winSetModal(f.parent);
	CHECK(f.click(GWM_RIGHT_DOWN) == WIN_INPUT_USED);
	f.click(GWM_RIGHT_UP);
	CHECK(f.count.right == 1);
	f.windows.winUnsetModal(f.parent);
	f.windows.winCapture(f.parent);
	CHECK(f.click(GWM_RIGHT_DOWN) == WIN_INPUT_USED);
	f.click(GWM_RIGHT_UP);
	CHECK(f.count.right == 2);
}

TEST(production_cancel_reusing_a_button_clears_disabled_cancellation)
{
	CHECK(bootOnce());
	ProductionButtonFixture f;
	GadgetButtonSetData(f.button, &f.count);
	CHECK(!(f.button->winGetStatus() & WIN_STATUS_CANCEL_WHEN_DISABLED));
	f.click(GWM_RIGHT_DOWN); f.click(GWM_RIGHT_UP);
	CHECK(f.count.right == 0);
}

/* Todo 524: Options' Accept right after a pick from the HUD Layout combo destroyed the box while it was
   still the lone window, and the rebuilt shell and command bar took their windows from the same pool:
   the lone pointer could name a live full-screen window, which then got the first look at every press,
   and the world took none.  Destroying the lone window has to let go of it. */
TEST(destroying_the_lone_window_lets_the_world_have_the_next_click)
{
	CHECK(bootOnce());
	ProductionButtonFixture f;
	GameWindow *combo = f.windows.winCreate(NULL, WIN_STATUS_ENABLED, 300, 300, 100, 20, NULL);
	f.windows.winSetLoneWindow(combo);
	CHECK(f.windows.winGetLoneWindow() == combo);
	f.windows.winDestroy(combo);
	CHECK(f.windows.winGetLoneWindow() == NULL);
	f.windows.update();		// the destroy pass frees it
	ICoord2D world = {600, 600};
	CHECK(f.windows.winProcessMouseEvent(GWM_LEFT_DOWN, &world, NULL) != WIN_INPUT_USED);
	CHECK(f.windows.winProcessMouseEvent(GWM_LEFT_UP, &world, NULL) != WIN_INPUT_USED);
}

TEST(production_cancel_disabled_button_release_outside_does_not_create_world_click)
{
	CHECK(bootOnce());
	ProductionButtonFixture engine;
	ProductionMessageFixture f;
	f.stream.attachTranslator(NEW WindowTranslator, 10);
	f.append(GameMessage::MSG_RAW_MOUSE_RIGHT_BUTTON_DOWN, 30, 30);
	f.append(GameMessage::MSG_RAW_MOUSE_RIGHT_DRAG, 300, 300);
	f.append(GameMessage::MSG_RAW_MOUSE_RIGHT_BUTTON_UP, 300, 300);
	f.stream.propagateMessages();
	CHECK(engine.count.right == 1 && engine.count.left == 0);
	CHECK(f.commands.getFirstMessage() == NULL);
}

TEST(classic_radar_click_passes_through_its_visual_only_foreground_leaf)
{
	CHECK(bootOnce());
	ProductionButtonFixture f;
	TheWritableGlobalData->m_hudLayout = HUD_LAYOUT_RETAIL;
	ControlBar bar;
	LatchRestore<ControlBar *> barBinding(TheControlBar, &bar);
	f.button->winEnable(TRUE);
	f.button->winGetInstanceData()->m_decoratedNameString.set("ControlBar.wnd:LeftHUD");
	GameWindow *paint = f.windows.winCreate(f.parent, WIN_STATUS_ENABLED | WIN_STATUS_NO_INPUT,
		20, 20, 40, 40, NULL);
	paint->winGetInstanceData()->m_decoratedNameString.set("ControlBar.wnd:OnTopDraw");
	// This overlaps the same corner that the stock drawing leaf covers at
	// 3440x1440 / 75% scale / 16:9 width. The actual button callback must run.
	CHECK(f.parent->winPointInChild(30, 30) == f.button);
	f.click(GWM_LEFT_DOWN); f.click(GWM_LEFT_UP);
	CHECK_EQ(f.count.left, 1);
	// An ordinary input blocker keeps its behavior.
	paint->winGetInstanceData()->m_decoratedNameString.set("ControlBar.wnd:OrdinaryBlocker");
	CHECK(f.parent->winPointInChild(30, 30) == paint);
	// A mod may use the stock name for a container with interactive children.
	paint->winGetInstanceData()->m_decoratedNameString.set("ControlBar.wnd:OnTopDraw");
	GameWindow *control = f.windows.winCreate(paint, WIN_STATUS_ENABLED, 0, 0, 20, 20, NULL);
	CHECK(f.parent->winPointInChild(30, 30) == control);
}
