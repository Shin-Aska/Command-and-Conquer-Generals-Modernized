// The partition manager's shape tests, through geomCollidesWithGeom: the same procs decide every
// collision pair, building placement and the would-collide filter, so they are GameLogic and have
// to give the same answer on every machine and in either argument order.

static Bool PartitionCollideTest_hit( const Coord3D &posA, const GeometryInfo &geomA, Real angleA,
	const Coord3D &posB, const GeometryInfo &geomB, Real angleB )
{
	return ThePartitionManager->geomCollidesWithGeom( &posA, geomA, angleA, &posB, geomB, angleB );
}

/** A thin box laid across a wider one with no corner of either inside the other: a wall crossing a
	 hull.  EA's corner test missed it; the separating-axis test does not, and still lets a box that
	 is clear of the wall pass. */
TEST(partition_a_thin_box_crossing_a_box_with_no_corner_inside_collides)
{
	ThePartitionManager = NEW PartitionManager;	// only for its geometry test

	const GeometryInfo wall( GEOMETRY_BOX, FALSE, 10.0f, 50.0f, 1.0f );	// x -50..50, y -1..1
	const GeometryInfo strip( GEOMETRY_BOX, FALSE, 10.0f, 1.0f, 30.0f );	// 2 wide, 60 long
	Coord3D origin; origin.zero();
	Coord3D across; across.set( 10.0f, 0.0f, 0.0f );
	Coord3D clear; clear.set( 60.0f, 0.0f, 0.0f );

	CHECK( PartitionCollideTest_hit( origin, wall, 0.0f, across, strip, 0.0f ) );
	CHECK( PartitionCollideTest_hit( across, strip, 0.0f, origin, wall, 0.0f ) );
	CHECK( !PartitionCollideTest_hit( origin, wall, 0.0f, clear, strip, 0.0f ) );

	// the same crossing with the strip described as a long box turned a quarter
	const GeometryInfo turnedStrip( GEOMETRY_BOX, FALSE, 10.0f, 30.0f, 1.0f );
	CHECK( PartitionCollideTest_hit( origin, wall, 0.0f, across, turnedStrip, PI / 2.0f ) );

	delete ThePartitionManager;
	ThePartitionManager = NULL;
}

/** A circle is a circle: a cylinder of radius 10 whose centre is 11.3 from a box's corner misses it
	 whichever way the cylinder faces.  EA made a square of the circle turned to its facing, so this
	 one touched at facing 0 and the reach along the box's side grew by 41% at 45 degrees. */
TEST(partition_a_cylinder_beside_a_box_corner_is_tested_as_a_circle)
{
	ThePartitionManager = NEW PartitionManager;

	const GeometryInfo box( GEOMETRY_BOX, FALSE, 10.0f, 10.0f, 10.0f );	// x, y -10..10
	const GeometryInfo round( GEOMETRY_CYLINDER, FALSE, 10.0f, 10.0f, 10.0f );
	Coord3D origin; origin.zero();
	Coord3D offCorner; offCorner.set( 18.0f, 18.0f, 0.0f );
	Coord3D nearCorner; nearCorner.set( 17.0f, 17.0f, 0.0f );	// 9.9 from the corner
	Coord3D offSide; offSide.set( 0.0f, 21.0f, 0.0f );

	CHECK( !PartitionCollideTest_hit( origin, box, 0.0f, offCorner, round, 0.0f ) );
	CHECK( !PartitionCollideTest_hit( offCorner, round, 0.0f, origin, box, 0.0f ) );
	CHECK( PartitionCollideTest_hit( origin, box, 0.0f, nearCorner, round, 0.0f ) );
	CHECK( !PartitionCollideTest_hit( origin, box, 0.0f, offSide, round, PI / 4.0f ) );
	CHECK( !PartitionCollideTest_hit( origin, box, 0.0f, offSide, round, 0.0f ) );

	delete ThePartitionManager;
	ThePartitionManager = NULL;
}

/** A sphere's position is its centre.  One centred 4 under a box's base, radius 5, reaches into it,
	 and the answer does not depend on which of the two is asked first; EA's z test left the sphere's
	 lower half out and refused it with the box first. */
TEST(partition_a_sphere_under_a_box_base_collides_in_either_order)
{
	ThePartitionManager = NEW PartitionManager;

	const GeometryInfo ball( GEOMETRY_SPHERE, FALSE, 5.0f, 5.0f, 5.0f );
	const GeometryInfo box( GEOMETRY_BOX, FALSE, 10.0f, 10.0f, 10.0f );
	Coord3D ballPos; ballPos.set( 0.0f, 0.0f, 0.0f );
	Coord3D boxPos; boxPos.set( 0.0f, 0.0f, 4.0f );
	Coord3D boxHigh; boxHigh.set( 0.0f, 0.0f, 6.0f );

	CHECK( PartitionCollideTest_hit( ballPos, ball, 0.0f, boxPos, box, 0.0f ) );
	CHECK( PartitionCollideTest_hit( boxPos, box, 0.0f, ballPos, ball, 0.0f ) );
	CHECK( !PartitionCollideTest_hit( ballPos, ball, 0.0f, boxHigh, box, 0.0f ) );
	CHECK( !PartitionCollideTest_hit( boxHigh, box, 0.0f, ballPos, ball, 0.0f ) );

	delete ThePartitionManager;
	ThePartitionManager = NULL;
}

// These tests exercise the real contact queue. In particular, a callback can unregister a
// PartitionData which is also present in pairs that have not been dispatched yet.
#include "Common/LatchRestore.h"
#include "Common/Team.h"
#include "GameClient/Snow.h"
#include "GameLogic/Module/CollideModule.h"

namespace
{
struct PartitionContactProbe
{
	enum Action { NONE, REMOVE_SELF, REMOVE_OTHER, REMOVE_LATER, REMOVE_FIXED, RESIZE_LATER, DESTROY_OTHER,
		NESTED_UPDATE_REMOVE_LATER, UNINDEX_LATER, NESTED_UPDATE_RESIZE_LATER } action = NONE;
	struct Call { ObjectID self, other; };
	std::vector<Call> calls;
	Object *objects[3] = {NULL, NULL, NULL};
	Object *changed = NULL;
	ObjectID firstSelf = INVALID_ID, firstOther = INVALID_ID;
	Int destructors = 0;
	Bool acted = FALSE;
};
PartitionContactProbe *partitionContactProbe = NULL;

class PartitionProbeCollide : public CollideModule
{
	MEMORY_POOL_GLUE_WITH_EXPLICIT_CREATE(PartitionProbeCollide, "PartitionProbeCollide", 8, 8)
	MAKE_STANDARD_MODULE_DATA_MACRO_ABC(PartitionProbeCollide, CollideModuleData)
public:
	PartitionProbeCollide(Thing *thing, const ModuleData *data) : CollideModule(thing, data) {}
	NameKeyType getModuleNameKey() const { return NAMEKEY("PartitionProbeCollide"); }
	void onCollide(Object *other, const Coord3D *, const Coord3D *)
	{
		PartitionContactProbe &p = *partitionContactProbe;
		Object *self = getObject();
		p.calls.push_back({self->getID(), other->getID()});
		// Read the embedded position even if another callback marked this object destroyed.
		CHECK_EQ(self->getPosition()->x, 100.0f);
		CHECK_EQ(other->getPosition()->x, 100.0f);
		if (p.acted || p.action == PartitionContactProbe::NONE) return;
		p.acted = TRUE;
		p.firstSelf = self->getID(); p.firstOther = other->getID();
		Object *later = NULL;
		for (Object *obj : p.objects) if (obj != self && obj != other) later = obj;
		switch (p.action)
		{
		case PartitionContactProbe::REMOVE_SELF:
			p.changed = self;
			ThePartitionManager->unRegisterObject(self);
			break;
		case PartitionContactProbe::REMOVE_OTHER:
			p.changed = other;
			ThePartitionManager->unRegisterObject(other);
			break;
		case PartitionContactProbe::REMOVE_LATER:
			p.changed = later;
			ThePartitionManager->unRegisterObject(later);
			break;
		case PartitionContactProbe::REMOVE_FIXED:
			ThePartitionManager->unRegisterObject(p.changed);
			break;
		case PartitionContactProbe::RESIZE_LATER:
			p.changed = later;
			later->setGeometryInfo(GeometryInfo(GEOMETRY_SPHERE, FALSE, 6.0f, 6.0f, 6.0f));
			break;
		case PartitionContactProbe::DESTROY_OTHER:
			p.changed = other;
			TheGameLogic->destroyObject(other);
			break;
		case PartitionContactProbe::NESTED_UPDATE_REMOVE_LATER:
			p.changed = later;
			ThePartitionManager->update();
			ThePartitionManager->unRegisterObject(later);
			break;
		case PartitionContactProbe::UNINDEX_LATER:
			// Object removal takes the ID out of the lookup table before the
			// object's destructor unregisters its partition.
			p.changed = later;
			TheGameLogic->removeObjectFromLookupTable(later);
			break;
		case PartitionContactProbe::NESTED_UPDATE_RESIZE_LATER:
			p.changed = later;
			later->setGeometryInfo(GeometryInfo(GEOMETRY_SPHERE, FALSE, 6.0f, 6.0f, 6.0f));
			ThePartitionManager->update();
			break;
		default: break;
		}
	}
};
PartitionProbeCollide::~PartitionProbeCollide()
{
	if (partitionContactProbe) ++partitionContactProbe->destructors;
}

class PartitionProbeModules : public ModuleFactory
{
public:
	void init()
	{
		ModuleFactory::init();
		addModuleInternal([](Thing *thing, const ModuleData *data) -> Module *
			{ return newInstance(PartitionProbeCollide)(thing, data); },
			PartitionProbeCollide::friend_newModuleData, MODULETYPE_BEHAVIOR,
			AsciiString("PartitionProbeCollide"), MODULEINTERFACE_COLLIDE);
	}
};

class PartitionProbeTerrain : public TerrainLogic
{
public:
	void getExtent(Region3D *extent) const
	{ extent->lo.set(0, 0, 0); extent->hi.set(256, 256, 0); }
	Real getGroundHeight(Real, Real, Coord3D *normal = NULL) const
	{ if (normal) normal->set(0, 0, 1); return 0; }
};

class PartitionProbeRadar : public Radar
{
public:
	void draw(Int, Int, Int, Int) {}
	void clearShroud() {}
	void setShroudLevel(Int, Int, CellShroudStatus) {}
};

class PartitionProbeGhost : public GhostObject
{
public:
	void snapShot(Int) {}
	void freeSnapShot(Int) {}
	Bool hasSnapShot(Int) const { return TRUE; }
	void updateParentObject(Object *object, PartitionData *data)
	{
		if (object)
		{
			const GeometryInfo &geometry = object->getGeometryInfo();
			m_parentGeometryType = geometry.getGeomType();
			m_parentGeometryIsSmall = geometry.getIsSmall();
			m_parentGeometryMajorRadius = geometry.getMajorRadius();
			m_parentGeometryminorRadius = geometry.getMinorRadius();
			m_parentPosition = *object->getPosition();
			m_parentAngle = object->getOrientation();
		}
		m_parentObject = object; m_partitionData = data;
	}
};

class PartitionProbeGhosts : public GhostObjectManager
{
	std::vector<GhostObject *> ghosts;
public:
	~PartitionProbeGhosts() { reset(); }
	GhostObject *addGhostObject(Object *object, PartitionData *data)
	{
		GhostObject *ghost = NEW PartitionProbeGhost;
		ghost->updateParentObject(object, data);
		ghosts.push_back(ghost);
		return ghost;
	}
	void removeGhostObject(GhostObject *ghost)
	{
		if (!ghost) return;
		ghosts.erase(std::remove(ghosts.begin(), ghosts.end(), ghost), ghosts.end());
		delete ghost;
	}
	void reset()
	{
		for (GhostObject *ghost : ghosts)
		{
			if (ghost->friend_getPartitionData()) ThePartitionManager->unRegisterGhostObject(ghost);
			delete ghost;
		}
		ghosts.clear();
	}
};

struct PartitionContactWorld
{
	CinematicCameraDisplay display;
	LatchRestore<Display *> displayBinding{TheDisplay, &display};
	LatchRestore<GlobalData *> globals{TheWritableGlobalData, NULL};
	LatchRestore<GameLogic *> logic{TheGameLogic, NULL};
	LatchRestore<TerrainLogic *> terrain{TheTerrainLogic, NULL};
	LatchRestore<GhostObjectManager *> ghosts{TheGhostObjectManager, NULL};
	LatchRestore<PartitionManager *> partition{ThePartitionManager, NULL};
	LatchRestore<decltype(TheScriptActions)> actions{TheScriptActions, NULL};
	LatchRestore<decltype(TheScriptConditions)> conditions{TheScriptConditions, NULL};
	LatchRestore<ScriptEngine *> scripts{TheScriptEngine, NULL};
	LatchRestore<AI *> ai{TheAI, NULL};
	LatchRestore<PlayerList *> players{ThePlayerList, NULL};
	LatchRestore<RankInfoStore *> ranks{TheRankInfoStore, NULL};
	LatchRestore<Radar *> radar{TheRadar, NULL};
	LatchRestore<ModuleFactory *> modules{TheModuleFactory, NULL};
	LatchRestore<ThingFactory *> things{TheThingFactory, NULL};
	LatchRestore<GameClient *> client{TheGameClient, NULL};
	LatchRestore<GameEngine *> engine{TheGameEngine, NULL};
	LatchRestore<StatsCollector *> stats{TheStatsCollector, NULL};
	LatchRestore<InGameUI *> ui{TheInGameUI, NULL};
	LatchRestore<ControlBar *> bar{TheControlBar, NULL};
	LatchRestore<decltype(TheWaterTransparency)> water{TheWaterTransparency, NULL};
	LatchRestore<decltype(TheWeatherSetting)> weather{TheWeatherSetting, NULL};
	LatchRestore<PartitionContactProbe *> probeBinding{partitionContactProbe, NULL};
	PartitionContactProbe probe;
	TeamPrototype *prototype = NULL;
	Team *team = NULL;

	PartitionContactWorld(Bool immobileThird = FALSE)
	{
		TheWritableGlobalData = NEW GlobalData;
		TheWritableGlobalData->m_partitionCellSize = 32.0f;
		TheGameLogic = NEW GameLogic;
		TheTerrainLogic = NEW PartitionProbeTerrain;
		TheGhostObjectManager = NEW PartitionProbeGhosts;
		ThePartitionManager = NEW PartitionManager;
		TheScriptEngine = NEW ScriptEngine;
		TheAI = NEW AI;
		TheRadar = NEW PartitionProbeRadar;
		TheRankInfoStore = NEW RankInfoStore;
		// Player's initial rank lookup permits an empty store, as in the input fixtures.
		ThePlayerList = NEW PlayerList;
		// InGameUI's production destructor needs a graphics device; reuse the lightweight input UI.
		static CameraTestUI *testUI = NEW CameraTestUI;
		TheInGameUI = testUI;
		static WaterTransparencySetting *testWater = newInstance(WaterTransparencySetting);
		static WeatherSetting *testWeather = newInstance(WeatherSetting);
		TheWaterTransparency = testWater; TheWeatherSetting = testWeather;
		TheGameLogic->reset();
		ThePartitionManager->init();
		TheModuleFactory = NEW PartitionProbeModules;
		TheModuleFactory->init();
		TheThingFactory = NEW ThingFactory;
		writeFile(TEST_INI,
			"Object PartitionContactProbeObject\n"
			" KindOf = INERT SHRUBBERY\n"
			" RadarPriority = NOT_ON_RADAR\n"
			" VisionRange = 0\n ShroudClearingRange = 0\n"
			" Geometry = SPHERE\n GeometryMajorRadius = 10\n GeometryHeight = 10\n"
			" Body = InactiveBody ModuleTag_Body\n End\n"
			" Behavior = PartitionProbeCollide ModuleTag_Probe\n End\nEnd\n"
			"Object PartitionContactProbeImmobile\n"
			" KindOf = INERT SHRUBBERY IMMOBILE\n"
			" RadarPriority = NOT_ON_RADAR\n"
			" VisionRange = 0\n ShroudClearingRange = 0\n"
			" Geometry = SPHERE\n GeometryMajorRadius = 10\n GeometryHeight = 10\n"
			" Body = InactiveBody ModuleTag_Body\n End\n"
			" Behavior = PartitionProbeCollide ModuleTag_Probe\n End\nEnd\n");
		CHECK(loadIni(TEST_INI));
		Dict properties;
		prototype = newInstance(TeamPrototype)(NULL, AsciiString("PartitionProbeTeam"),
			ThePlayerList->getNeutralPlayer(), FALSE, &properties, 1);
		team = newInstance(Team)(prototype, 1);
		partitionContactProbe = &probe;
		for (Int i = 0; i < 3; ++i)
		{
			Object *obj = TheGameLogic->friend_createObject(
				TheThingFactory->findTemplate(i == 2 && immobileThird
					? "PartitionContactProbeImmobile" : "PartitionContactProbeObject"), ObjectStatusMaskType(), team);
			probe.objects[i] = obj;
			Coord3D pos = {100, 100, 0};
			obj->setPosition(&pos);
			ThePartitionManager->registerObject(obj);
		}
	}
	~PartitionContactWorld()
	{
		TheGameLogic->reset();
		team->deleteInstance(); prototype->deleteInstance();
		delete TheRadar; // its destructor walks GameLogic's (now empty) object list
		TheRadar = NULL;
		delete ThePlayerList; delete TheRankInfoStore;
		delete TheGameLogic; // owns terrain, ghosts, partition, scripts
		delete TheAI;
		delete TheThingFactory; delete TheModuleFactory;
		delete TheWritableGlobalData;
	}
};
}

TEST(partition_contact_queue_dispatches_each_overlapping_pair_once)
{
	CHECK(bootOnce());
	PartitionContactWorld world;
	ThePartitionManager->update();
	CHECK_EQ(world.probe.calls.size(), 6u);
	for (Object *self : world.probe.objects)
		for (Object *other : world.probe.objects)
			if (self != other)
			{
				Int count = 0;
				for (const auto &call : world.probe.calls)
					if (call.self == self->getID() && call.other == other->getID()) ++count;
				CHECK_EQ(count, 1);
			}
}

TEST(partition_contact_callback_unregisters_current_or_later_pairs_safely)
{
	CHECK(bootOnce());
	for (auto action : {PartitionContactProbe::REMOVE_SELF, PartitionContactProbe::REMOVE_OTHER, PartitionContactProbe::REMOVE_LATER})
	{
		PartitionContactWorld world;
		world.probe.action = action;
		ThePartitionManager->update();
		CHECK(world.probe.acted);
		CHECK(world.probe.changed->friend_getPartitionData() == NULL);
		CHECK_EQ(world.probe.calls.size(), action == PartitionContactProbe::REMOVE_LATER ? 2u : 4u);
		CHECK_EQ(world.probe.destructors, 0);
	}
}

TEST(partition_contact_nested_update_preserves_outer_removal_tracking)
{
	CHECK(bootOnce());
	PartitionContactWorld world;
	world.probe.action = PartitionContactProbe::NESTED_UPDATE_REMOVE_LATER;
	ThePartitionManager->update();
	CHECK(world.probe.acted);
	CHECK(world.probe.changed->friend_getPartitionData() == NULL);
	CHECK_EQ(world.probe.calls.size(), 2u);
	world.probe.calls.clear();
	ThePartitionManager->update();
	CHECK_EQ(world.probe.calls.size(), 2u);
	CHECK_EQ(world.probe.destructors, 0);
}

TEST(partition_contact_nested_update_defers_new_geometry_until_next_pass)
{
	CHECK(bootOnce());
	PartitionContactWorld world;
	world.probe.action = PartitionContactProbe::NESTED_UPDATE_RESIZE_LATER;
	ThePartitionManager->update();
	CHECK(world.probe.acted);
	CHECK_EQ(world.probe.calls.size(), 2u);
	world.probe.calls.clear();
	ThePartitionManager->update();
	CHECK_EQ(world.probe.calls.size(), 6u);
}

TEST(partition_contact_removed_from_object_lookup_cannot_receive_queued_contacts)
{
	CHECK(bootOnce());
	PartitionContactWorld world;
	world.probe.action = PartitionContactProbe::UNINDEX_LATER;
	ThePartitionManager->update();
	CHECK(world.probe.acted);
	CHECK_EQ(world.probe.calls.size(), 2u);
	CHECK(world.probe.changed->friend_getPartitionData() != NULL);
	TheGameLogic->addObjectToLookupTable(world.probe.changed);
	world.probe.calls.clear();
	ThePartitionManager->update();
	CHECK_EQ(world.probe.calls.size(), 6u);
}

TEST(partition_contact_callback_geometry_reregistration_invalidates_old_pairs)
{
	CHECK(bootOnce());
	PartitionContactWorld world;
	world.probe.action = PartitionContactProbe::RESIZE_LATER;
	ThePartitionManager->update();
	CHECK(world.probe.acted);
	CHECK(world.probe.changed->friend_getPartitionData() != NULL);
	CHECK_EQ(world.probe.calls.size(), 2u);
	world.probe.calls.clear();
	ThePartitionManager->update();
	CHECK_EQ(world.probe.calls.size(), 6u); // the new registration participates next update
	CHECK_EQ(world.probe.destructors, 0);
}

TEST(partition_contact_callback_destroy_defers_object_and_module_deletion)
{
	CHECK(bootOnce());
	PartitionContactWorld world;
	world.probe.action = PartitionContactProbe::DESTROY_OTHER;
	ThePartitionManager->update();
	CHECK(world.probe.acted);
	CHECK(world.probe.changed->isDestroyed());
	CHECK(TheGameLogic->findObjectByID(world.probe.firstOther) == world.probe.changed);
	CHECK_EQ(world.probe.destructors, 0);
	for (const auto &call : world.probe.calls)
		CHECK(!(call.self == world.probe.firstOther && call.other == world.probe.firstSelf));
	TheGameLogic->reset(); // drains the production destroy list through its public lifecycle API
	CHECK(TheGameLogic->findObjectByID(world.probe.firstOther) == NULL);
	CHECK_EQ(world.probe.destructors, 3);
}

TEST(partition_contact_callback_retaining_a_fog_ghost_invalidates_live_pairs)
{
	CHECK(bootOnce());
	PartitionContactWorld world(TRUE);
	ThePartitionManager->update(); // populate coverage before asking for shroud status
	Object *building = world.probe.objects[2];
	PartitionData *data = building->friend_getPartitionData();
	CHECK(data->getGhostObject() != NULL);
	const PlayerMaskType mask = ThePlayerList->getNeutralPlayer()->getPlayerMask();
	ThePartitionManager->doShroudReveal(100, 100, 50, mask);
	CHECK_EQ(data->getShroudedStatus(0), OBJECTSHROUD_CLEAR);
	ThePartitionManager->undoShroudReveal(100, 100, 50, mask);
	CHECK_EQ(data->getShroudedStatus(0), OBJECTSHROUD_FOGGED);
	CHECK(data->wasSeenByAnyPlayers() < MAX_PLAYER_COUNT);
	world.probe.calls.clear();
	world.probe.changed = building;
	world.probe.action = PartitionContactProbe::REMOVE_FIXED;
	ThePartitionManager->update();
	CHECK(world.probe.acted);
	CHECK(world.probe.changed == building);
	CHECK(building->friend_getPartitionData() == NULL);
	CHECK(data->getObject() == NULL); // retained partition now belongs exclusively to its ghost
	CHECK(data->getGhostObject() != NULL);
	const Bool inCurrentPair = world.probe.firstSelf == building->getID() || world.probe.firstOther == building->getID();
	CHECK_EQ(world.probe.calls.size(), inCurrentPair ? 4u : 2u);
	for (size_t i = 2; i < world.probe.calls.size(); ++i)
	{
		CHECK(world.probe.calls[i].self != building->getID());
		CHECK(world.probe.calls[i].other != building->getID());
	}
	world.probe.calls.clear();
	ThePartitionManager->update(); // ghost coverage must never be queued as a live Object contact
	CHECK_EQ(world.probe.calls.size(), 2u);
	CHECK_EQ(world.probe.destructors, 0);
}
