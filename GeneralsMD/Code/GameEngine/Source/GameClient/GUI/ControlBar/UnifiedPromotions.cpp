// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms under GNU GPL section 7 apply: see LICENSE.md.

#include "PreRTS.h"
#include "Common/NameKeyGenerator.h"
#include "Common/Player.h"
#include "GameClient/UnifiedPromotions.h"
#include "GameClient/ControlBar.h"
#include "GameClient/DisplayStringManager.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/Image.h"

#include <algorithm>
#include <vector>

namespace
{
using Layout = UnifiedPromotionLayout;
constexpr Int firstMiddle = MAX_PURCHASE_SCIENCE_RANK_1;
constexpr Int firstLast = firstMiddle + MAX_PURCHASE_SCIENCE_RANK_3;
constexpr Int buttonCount = firstLast + MAX_PURCHASE_SCIENCE_RANK_8;
static_assert( Int( Layout::COLUMNS ) == PURCHASE_SCIENCE_COLUMNS, "The five promotion columns must still fit" );

IRegion2D localRect( GameWindow *window )
{
	IRegion2D rect;
	window->winGetPosition( &rect.lo.x, &rect.lo.y );
	window->winGetSize( &rect.hi.x, &rect.hi.y );
	rect.hi.x += rect.lo.x;
	rect.hi.y += rect.lo.y;
	return rect;
}

void place( GameWindow *window, const IRegion2D &rect )
{
	window->winSetPosition( rect.lo.x, rect.lo.y );
	window->winSetSize( rect.width(), rect.height() );
}

GameWindow *child( GameWindow *panel, const char *name )
{
	AsciiString id = "GeneralsExpPoints.wnd:";
	id.concat( name );
	return TheWindowManager->winGetWindowFromId( panel, TheNameKeyGenerator->nameToKey( id ) );
}

struct Slot
{
	GameWindow *button;
	IRegion2D original, socket;
	GameWinDrawFunc draw;
	Int column, row;
	ScienceType science;
	Bool owned;
	Bool styled, hadBorder;
	Color border;
	Int count;
};

// Identify the rows from the loaded controls, before moving any of them.
// In particular EPA assigns two alternative commands to one physical socket.
// An unfamiliar arrangement or a new interactive child keeps the native WND.
struct Tree
{
	Slot slots[buttonCount] = {};
	GameWindow *close = nullptr;
	GameWindow *title = nullptr, *balance = nullptr;
	Layout::Tree kind = Layout::TIERS;

	Bool read( GameWindow *panel );
};

Bool Tree::read( GameWindow *panel )
{
	close = child( panel, "ButtonExit" );
	if( !close || close->winGetParent() != panel || !BitTest( close->winGetStyle(), GWS_PUSH_BUTTON ) )
		return FALSE;

	title = child( panel, "StaticTextTitle" );
	balance = child( panel, "StaticTextRankPointsAvailable" );
	if( !title || !balance || !BitTest( title->winGetStyle(), GWS_STATIC_TEXT ) ||
			!BitTest( balance->winGetStyle(), GWS_STATIC_TEXT ) )
		return FALSE;

	Int buttons = 0, labels = 0, decorations = 0, meters = 0;
	for( GameWindow *w = panel->winGetChild(); w; w = w->winGetNext() )
	{
		if( w->winGetChild() )
			return FALSE;
		if( BitTest( w->winGetStyle(), GWS_PUSH_BUTTON ) )
			++buttons;
		else if( BitTest( w->winGetStyle(), GWS_STATIC_TEXT ) )
			++labels;
		else if( BitTest( w->winGetStyle(), GWS_PROGRESS_BAR ) )
			++meters;
		else if( BitTest( w->winGetStyle(), GWS_USER_WINDOW ) && w->winGetInputFunc() == TheWindowManager->getDefaultInput() )
			++decorations;
		else
			return FALSE;
	}
	if( buttons != buttonCount + 1 || meters != 1 )
		return FALSE;

	for( Int i = 0; i < buttonCount; ++i )
	{
		const Int rank = i < firstMiddle ? 1 : i < firstLast ? 3 : 8;
		const Int number = i < firstMiddle ? i : i < firstLast ? i - firstMiddle : i - firstLast;
		AsciiString name;
		name.format( "ButtonRank%dNumber%d", rank, number );
		GameWindow *w = child( panel, name.str() );
		if( !w || w->winGetParent() != panel || !BitTest( w->winGetStyle(), GWS_PUSH_BUTTON ) )
			return FALSE;
		slots[i].button = w;
		slots[i].original = localRect( w );
		slots[i].draw = w->winGetDrawFunc();
	}

	const Slot *mid = slots + firstMiddle;
	if( child( panel, "StaticTextSub1Required" ) )
	{
		if( !child( panel, "StaticTextSub2Required" ) || !child( panel, "StaticTextSub3Required" ) )
			return FALSE;
		kind = Layout::BRANCHES;
	}
	else if( slots[3].original.lo.y > mid[5].original.lo.y )
		kind = Layout::FIVE_RANKS;
	// A custom legend or extra control carries information we cannot reproduce.
	const Int ranks = kind == Layout::BRANCHES ? 6 : kind == Layout::FIVE_RANKS ? 5 : 3;
	// EPA and the brigade panel omit both of the stock XP decorations.
	if( labels != ranks + 3 || (decorations != 0 && decorations != 2) )
		return FALSE;

	// The middle block establishes the five columns. A few original buttons
	// are several authored pixels outside their column, so allow rounding.
	const Int x = mid[0].original.lo.x;
	const Int width = mid[12].original.lo.x - x;
	if( width <= 0 )
		return FALSE;
	const Int last = kind == Layout::BRANCHES ? 5 : 4;
	Int y[Layout::MAX_ROWS] = { slots[0].original.lo.y, mid[0].original.lo.y,
		mid[4].original.lo.y, mid[5].original.lo.y, mid[1].original.lo.y };
	y[last] = slots[firstLast].original.lo.y;
	for( Int i = 1; i <= last; ++i )
		if( y[i] <= y[i - 1] )
			return FALSE;

	Bool used[Layout::MAX_ROWS][Layout::COLUMNS] = {};
	for( Slot &slot : slots )
	{
		const Int dx = (slot.original.lo.x - x) * (Layout::COLUMNS - 1);
		slot.column = (dx + width / 2) / width;
		if( slot.column < 0 || slot.column >= Layout::COLUMNS || abs( dx - slot.column * width ) > width / 4 )
			return FALSE;
		Int row = 0;
		while( row <= last && abs( slot.original.lo.y - y[row] ) > slot.original.height() / 4 )
			++row;
		if( row > last )
			return FALSE;
		if( used[row][slot.column] && !(row == 0 && slot.column == 4 && &slot == &slots[buttonCount - 1]) )
			return FALSE;
		slot.row = row;
		used[row][slot.column] = TRUE;
	}
	return TRUE;
}

// A view of an existing mapped image. The metal and accent come from the
// command plate. Some mod authors put insignia and category text in the art
// itself, so keep just those parts in their original language.
struct Artwork
{
	std::vector<Image *> views;
	~Artwork()
	{
		for( Image *image : views )
			image->deleteInstance();
	}

	const Image *part( const Image *source, Int x, Int y, Int w, Int h )
	{
		const Region2D &uv = *source->getUV();
		const Real dx = (uv.hi.x - uv.lo.x) / source->getImageWidth();
		const Real dy = (uv.hi.y - uv.lo.y) / source->getImageHeight();
		Region2D crop = { { uv.lo.x + x * dx, uv.lo.y + y * dy },
			{ uv.lo.x + (x + w) * dx, uv.lo.y + (y + h) * dy } };
		Image *image = newInstance( Image );
		views.push_back( image );
		image->setName( source->getName() );
		image->setFilename( source->getFilename() );
		image->setTextureWidth( source->getTextureSize()->x );
		image->setTextureHeight( source->getTextureSize()->y );
		ICoord2D size = { w, h };
		image->setImageSize( &size );
		image->setUV( &crop );
		return image;
	}
};

struct Plate
{
	const Image *header, *left, *right, *base;
	void load( Artwork &art, const Image *image )
	{
		header = art.part( image, 0, 0, 892, 120 );
		left = art.part( image, 0, 120, 16, 200 );
		right = art.part( image, 876, 120, 16, 200 );
		base = art.part( image, 0, 324, 892, 18 );
	}
};

struct Panel
{
	Tree tree;
	Layout layout;
	Color accent;
	Artwork art;
	Plate steel, trim;
	const Image *well, *clock, *star, *meterTrim, *stripe;
	const Image *arrows[3];
	const Image *branches[3] = {};
	const Image *badges[3] = {};
	const Image *crests[2] = {};
	IRegion2D panelRect, closeRect;
	GameWinDrawFunc originalDraw, closeDraw;
	std::vector<GameWindow *> hidden;
	std::vector<std::pair<Int, Int>> links;
	FittedLabel title = {}, points = {}, labels[3] = {};
	UnicodeString requirements[3];

	Panel( const Tree &source, const ClassicHudLayout &hud, Color color ) :
		tree( source ), layout( hud, source.kind ), accent( color ) {}
	~Panel();
	Bool load( GameWindow *root );
	void install( GameWindow *root );
	void restore( GameWindow *root );
	void refresh( Player *player );
	void draw( GameWindow *root );
};

Panel::~Panel()
{
	for( FittedLabel *text : { &title, &points, &labels[0], &labels[1], &labels[2] } )
		if( text->string && TheDisplayStringManager )
			TheDisplayStringManager->freeDisplayString( text->string );
}

Bool Panel::load( GameWindow *root )
{
	auto get = []( const char *name ){ return TheMappedImageCollection->findImageByName( name ); };
	const Image *plate = get( "UnifiedCommands" ), *light = get( "UnifiedCommandsAccent" );
	const Image *meter = get( "UnifiedExperience" );
	well = get( "UnifiedQueue" );
	clock = get( "UnifiedClock" );
	arrows[0] = get( "UnifiedDown" );
	arrows[1] = get( "UnifiedDownH" );
	arrows[2] = get( "UnifiedDownP" );
	if( !plate || !light || !meter || !well || !clock || !arrows[0] || !arrows[1] || !arrows[2] ||
		meter->getImageWidth() < 39 || meter->getImageHeight() < 34 ||
		clock->getImageWidth() < 200 || clock->getImageHeight() < 52 )
		return FALSE;
	for( const Image *image : { plate, light } )
		if( image->getImageWidth() != 892 || image->getImageHeight() != 342 )
			return FALSE;
	steel.load( art, plate );
	trim.load( art, light );
	star = art.part( meter, 3, 0, 36, 34 );
	meterTrim = art.part( plate, 117, 70, 5, 32 );
	stripe = art.part( clock, 24, 6, 176, 46 );
	if( tree.kind != Layout::FIVE_RANKS )
	{
		requirements[0] = TheGameText->fetch( "GUI:Rank1Required" );
		requirements[1] = TheGameText->fetch( "GUI:Rank3Required" );
		requirements[2] = TheGameText->fetch( "GUI:Rank8Required" );
	}

	const Image *image = root->winGetEnabledImage( 0 );
	if( tree.kind == Layout::BRANCHES )
	{
		// The End of Days paints these six items into a 542 x 804 menu.
		if( !image || image->getImageWidth() != 542 || image->getImageHeight() != 804 )
			return FALSE;
		for( Int i = 0; i < 3; ++i )
		{
			branches[i] = art.part( image, 16, 264 + 124 * i, 510, 28 );
			badges[i] = art.part( image, 18, 300 + 124 * i, 98, 80 );
		}
	}
	else if( tree.kind == Layout::FIVE_RANKS )
	{
		if( !image || image->getImageWidth() != 486 || image->getImageHeight() != 432 )
			return FALSE;
		// Operation Firestorm places two non-interactive insignia between
		// its first three buttons. Enhanced reserves those spaces for links.
		if( image->getName().startsWith( "GeneralsPowerWindow_USA_" ) ||
				image->getName().startsWith( "GeneralsPowerMenu_China_" ) ||
				image->getName().startsWith( "GeneralsPowerMenu_GLA_" ) )
		{
			crests[0] = art.part( image, 165, 59, 65, 59 );
			crests[1] = art.part( image, 312, 59, 65, 59 );
		}
	}
	return TRUE;
}

void drawPanel( GameWindow *window, WinInstanceData * )
{
	static_cast<Panel *>( window->winGetUserData() )->draw( window );
}

void drawClose( GameWindow *window, WinInstanceData *inst )
{
	Panel *panel = static_cast<Panel *>( window->winGetParent()->winGetUserData() );
	const Int state = inst->getState();
	const Int index = BitTest( state, WIN_STATE_SELECTED ) ? 2 : BitTest( state, WIN_STATE_HILITED ) ? 1 : 0;
	ICoord2D pos, size;
	window->winGetScreenPosition( &pos.x, &pos.y );
	window->winGetSize( &size.x, &size.y );
	TheDisplay->drawImage( panel->arrows[index], pos.x, pos.y, pos.x + size.x, pos.y + size.y );
}

// Preserve the mod's cameo, then mark ownership independently of colour.
void drawPurchased( GameWindow *window, WinInstanceData *inst )
{
	Panel *panel = static_cast<Panel *>( window->winGetParent()->winGetUserData() );
	for( const Slot &slot : panel->tree.slots )
		if( slot.button == window && slot.draw )
		{
			slot.draw( window, inst );
			break;
		}

	ICoord2D pos, size;
	window->winGetScreenPosition( &pos.x, &pos.y );
	window->winGetSize( &size.x, &size.y );
	const Int side = panel->layout.pixels( 13 );
	const Int left = pos.x + size.x - side, top = pos.y + size.y - side;
	const Int width = MAX( 2, side / 7 );
	const Color mint = GameMakeColor( 134, 253, 187, 255 );
	TheDisplay->drawFillRect( left, top, side, side, GameMakeColor( 6, 31, 31, 242 ) );
	TheDisplay->drawLine( left + side/5, top + side/2, left + 2*side/5, top + 3*side/4, width, mint );
	TheDisplay->drawLine( left + 2*side/5, top + 3*side/4, left + 4*side/5, top + side/4, width, mint );
}

void Panel::install( GameWindow *root )
{
	originalDraw = root->winGetDrawFunc();
	closeDraw = tree.close->winGetDrawFunc();
	panelRect = localRect( root );
	closeRect = localRect( tree.close );
	// Only the presentation changes. The original children still handle
	// purchases, hover descriptions, the close button and keyboard focus.
	for( GameWindow *w = root->winGetChild(); w; w = w->winGetNext() )
		if( !BitTest( w->winGetStyle(), GWS_PUSH_BUTTON ) && !w->winIsHidden() )
		{
			hidden.push_back( w );
			w->winHide( TRUE );
		}

	place( root, layout.bounds );
	place( tree.close, layout.closeButton() );
	for( Slot &slot : tree.slots )
	{
		slot.socket = layout.slot( slot.column, slot.row );
		place( slot.button, slot.socket );
	}

	root->winSetUserData( this );
	root->winSetDrawFunc( drawPanel );
	tree.close->winSetDrawFunc( drawClose );
}

void Panel::restore( GameWindow *root )
{
	root->winSetDrawFunc( originalDraw );
	root->winSetUserData( nullptr );
	tree.close->winSetDrawFunc( closeDraw );
	place( root, panelRect );
	place( tree.close, closeRect );
	for( const Slot &slot : tree.slots )
	{
		slot.button->winSetDrawFunc( slot.draw );
		if( slot.styled )
		{
			GadgetButtonSetBorder( slot.button, slot.border, slot.hadBorder );
			GadgetButtonSetCount( slot.button, slot.count );
		}
		place( slot.button, slot.original );
	}
	for( GameWindow *w : hidden )
		w->winHide( FALSE );
}

void Panel::refresh( Player *player )
{
	// Rebuild the visible dependency edges only when the command set is
	// populated. Adjacent choices need not depend on one another.
	links.clear();
	Int first[Layout::MAX_ROWS], last[Layout::MAX_ROWS];
	std::fill_n( first, Layout::MAX_ROWS, Layout::COLUMNS );
	std::fill_n( last, Layout::MAX_ROWS, -1 );
	auto group = [&]( Int row )
	{
		return tree.kind == Layout::TIERS && row >= 1 && row <= 3 ? 1 : row;
	};
	for( Slot &slot : tree.slots )
	{
		GameWindow *button = slot.button;
		button->winSetDrawFunc( slot.draw );
		slot.science = SCIENCE_INVALID;
		slot.owned = FALSE;
		if( button->winIsHidden() )
			continue;
		const Int tier = group( slot.row );
		first[tier] = MIN( first[tier], slot.column );
		last[tier] = MAX( last[tier], slot.column );
		const auto *command = static_cast<const CommandButton *>( GadgetButtonGetData( button ) );
		if( !command || command->getScienceVec().empty() )
			continue;
		slot.science = command->getScienceVec().front();
		slot.owned = player->hasScience( slot.science );
		if( slot.owned )
			button->winSetDrawFunc( drawPurchased );
		// setControlCommand resets these on each population. Restore the
		// command's own decoration when switching back to the native WND.
		const auto *data = static_cast<const PushButtonData *>( button->winGetUserData() );
		slot.styled = TRUE;
		slot.hadBorder = data->drawBorder;
		slot.border = slot.hadBorder ? data->colorBorder : GAME_COLOR_UNDEFINED;
		slot.count = data->drawCount;
		const Int cost = TheScienceStore->getSciencePurchaseCost( slot.science );
		if( cost > 1 && !slot.owned )
			GadgetButtonSetCount( button, cost );
		GadgetButtonSetBorder( button, slot.owned ? GameMakeColor( 112, 234, 173, 255 ) :
			BitTest( button->winGetStatus(), WIN_STATUS_ENABLED ) ? GameMakeColor( 255, 206, 97, 255 ) :
			GameMakeColor( 69, 85, 99, 255 ) );
	}

	for( Int i = 0; i < buttonCount; ++i )
	{
		Slot &to = tree.slots[i];
		// The first column of each branch is painted, not a button.
		const Int tier = group( to.row );
		if( tree.kind != Layout::BRANCHES || to.row < 2 || to.row > 4 )
		{
			to.socket = layout.slot( to.column, to.row, first[tier], last[tier] );
			if( !to.button->winIsHidden() )
				place( to.button, to.socket );
		}
		if( to.science == SCIENCE_INVALID )
			continue;
		for( ScienceType prerequisite : TheScienceStore->getPrerequisites( to.science ) )
			for( Int j = 0; j < buttonCount; ++j )
			{
				const Slot &from = tree.slots[j];
				if( from.science == prerequisite && from.row < to.row &&
					(tree.kind == Layout::FIVE_RANKS || group( from.row ) == tier) )
					links.emplace_back( j, i );
			}
	}
}

void Panel::draw( GameWindow *root )
{
	ICoord2D origin;
	root->winGetScreenPosition( &origin.x, &origin.y );
	auto screen = [&]( IRegion2D r )
	{
		r.lo.x += origin.x; r.hi.x += origin.x;
		r.lo.y += origin.y; r.hi.y += origin.y;
		return r;
	};
	auto rect = [&]( Int x, Int y, Int w, Int h ){ return screen( layout.rect( x, y, w, h ) ); };
	auto image = []( const Image *part, const IRegion2D &r, Color tint = 0xffffffff )
	{
		TheDisplay->drawImage( part, r.lo.x, r.lo.y, r.hi.x, r.hi.y, tint );
	};
	auto fill = []( const IRegion2D &r, Color color )
	{
		TheDisplay->drawFillRect( r.lo.x, r.lo.y, r.width(), r.height(), color );
	};
	const Int w = Layout::WIDTH, h = layout.height();
	const Color ink = GameMakeColor( 10, 17, 24, 255 );
	const Color gold = GameMakeColor( 255, 217, 133, 255 );
	const Color light = GameMakeColor( 218, 230, 237, 255 );
	const Color muted = GameMakeColor( 69, 87, 101, 255 );
	fill( rect( 6, 51, w - 12, h - 58 ), ink );
	auto frame = [&]( const Plate &plate, Color tint )
	{
		image( plate.header, rect( 0, 0, w, 53 ), tint );
		image( plate.left, rect( 0, 53, 7, h - 61 ), tint );
		image( plate.right, rect( w - 7, 53, 7, h - 61 ), tint );
		image( plate.base, rect( 0, h - 8, w, 8 ), tint );
	};
	frame( steel, 0xffffffff );
	frame( trim, accent );

	Player *player = TheControlBar->getWatchedPlayer();
	if( !player )
		return;
	// Use the watched player's existing localized title and point balance.
	drawFittedLabel( title, GadgetStaticTextGetText( tree.title ), layout.pixels( 12 ),
		rect( 145, 9, 102, 18 ), gold, FALSE );
	image( clock, rect( 50, 4, 53, 23 ) );
	image( star, rect( 55, 8, 16, 16 ) );
	drawFittedLabel( points, GadgetStaticTextGetText( tree.balance ), layout.pixels( 12 ),
		rect( 71, 6, 28, 20 ), gold, FALSE );
	// The shared command plate has a lightning bolt here. This meter is XP.
	image( meterTrim, rect( 54, 31, 14, 14 ) );
	image( star, rect( 54, 31, 14, 14 ) );
	const IRegion2D xp = rect( 73, 35, 246, 6 );
	const Int end = xp.lo.x + xp.width() * player->getRankProgressPercent() / 100;
	if( end > xp.lo.x )
		fill( { xp.lo, { end, xp.hi.y } }, gold );

	if( tree.kind == Layout::FIVE_RANKS )
	{
		if( crests[0] && crests[1] )
		{
			image( crests[0], rect( 143, 68, 42, 39 ) );
			image( crests[1], rect( 263, 68, 42, 39 ) );
		}
		for( Int row = 0; row < layout.rows(); ++row )
		{
			const Int cy = layout.rowTop( row ) + 22;
			const Int count = row + 1;
			for( Int i = 0; i < count; ++i )
			{
				const Int perLine = count > 3 ? 2 : count;
				const Int line = i / perLine;
				const Int length = MIN( count - line * perLine, perLine );
				const Int x = 43 + (2 * (i % perLine) + 1 - length) * 7;
				const Int y = cy + (2 * line - (count - 1) / perLine) * 7;
				image( star, rect( x - 7, y - 7, 14, 14 ) );
			}
			if( row != 0 )
				fill( rect( 19, layout.rowTop( row ) - 8, w - 38, 1 ), muted );
		}
	}
	else
	{
		for( Int row = 0; row < layout.rows(); ++row )
		{
			const Int y = layout.rowTop( row );
			if( tree.kind == Layout::BRANCHES && row >= 2 && row <= 4 )
			{
				image( branches[row - 2], rect( 55, y - 18, 282, 15 ) );
				image( badges[row - 2], screen( layout.slot( 0, row ) ) );
				continue;
			}
			if( row > 1 && row != layout.rows() - 1 )
				continue;
			const Int index = row < 2 ? row : 2;
			const Int bar = y - (tree.kind == Layout::BRANCHES ? 19 : 22);
			image( stripe, rect( 16, bar, w - 32, 16 ) );
			fill( rect( 16, bar + 3, 2, 10 ), accent );
			fill( rect( w - 18, bar + 3, 2, 10 ), accent );
			drawFittedLabel( labels[index], requirements[index], layout.pixels( 8 ),
				rect( 23, bar, w - 46, 16 ), light, FALSE );
		}
	}

	for( const auto &edge : links )
	{
		const Slot &from = tree.slots[edge.first], &to = tree.slots[edge.second];
		const IRegion2D a = screen( from.socket );
		const IRegion2D b = screen( to.socket );
		const Int x1 = (a.lo.x + a.hi.x) / 2, x2 = (b.lo.x + b.hi.x) / 2;
		const Int y = (a.hi.y + b.lo.y) / 2;
		const Color line = from.owned ? accent : muted;
		const Int width = MAX( 1, layout.pixels( 2 ) );
		TheDisplay->drawLine( x1, a.hi.y, x1, y, width, line );
		if( x1 != x2 )
			TheDisplay->drawLine( x1, y, x2, y, width, line );
		TheDisplay->drawLine( x2, y, x2, b.lo.y, width, line );
	}

	for( const Slot &slot : tree.slots )
	{
		if( slot.button->winIsHidden() )
			continue;
		IRegion2D socket = screen( slot.socket );
		const Int rim = layout.pixels( 3 );
		socket.lo.x -= rim; socket.lo.y -= rim;
		socket.hi.x += rim; socket.hi.y += rim;
		image( well, socket );
	}
}
} // namespace

Bool UnifiedPromotions::active( GameWindow *panel )
{
	return panel && panel->winGetDrawFunc() == drawPanel;
}

void UnifiedPromotions::restore( GameWindow *panel )
{
	if( active( panel ) )
	{
		Panel *state = static_cast<Panel *>( panel->winGetUserData() );
		state->restore( panel );
		delete state;
	}
}

Bool UnifiedPromotions::apply( GameWindow *panel, const ClassicHudLayout &hud, Color accent )
{
	Tree tree;
	if( !panel || !hud.isUnified() || panel->winGetUserData() || !tree.read( panel ) )
		return FALSE;
	Panel *state = NEW Panel( tree, hud, accent );
	if( !state->load( panel ) )
	{
		delete state;
		return FALSE;
	}
	state->install( panel );
	return TRUE;
}

void UnifiedPromotions::refresh( GameWindow *panel, Player *player )
{
	if( active( panel ) )
		static_cast<Panel *>( panel->winGetUserData() )->refresh( player );
}
