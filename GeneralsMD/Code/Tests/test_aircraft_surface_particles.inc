#include "Common/XferSave.h"
#include "Common/XferLoad.h"
#include "GameClient/AircraftEffects.h"

static void checkSmokeBoundsAgainstParticleWalk( ParticleSystem *system )
{
	Coord3D minimum, maximum;
	Particle *p = system->getFirstParticle();
	CHECK_EQ(system->getSmokeLightBounds(&minimum, &maximum), p != NULL);
	if (!p) return;
	Coord3D referenceMinimum = *p->getPosition(), referenceMaximum = referenceMinimum;
	for (p = p->m_systemNext; p; p = p->m_systemNext)
	{
		const Coord3D *pos = p->getPosition();
		referenceMinimum.x = WWMath::Min(referenceMinimum.x, pos->x);
		referenceMaximum.x = WWMath::Max(referenceMaximum.x, pos->x);
		referenceMinimum.y = WWMath::Min(referenceMinimum.y, pos->y);
		referenceMaximum.y = WWMath::Max(referenceMaximum.y, pos->y);
		referenceMinimum.z = WWMath::Min(referenceMinimum.z, pos->z);
		referenceMaximum.z = WWMath::Max(referenceMaximum.z, pos->z);
	}
	CHECK_MEM(&minimum, &referenceMinimum, sizeof(minimum));
	CHECK_MEM(&maximum, &referenceMaximum, sizeof(maximum));
}

// Real particles, including deaths at either end and in the middle of the list. The reference is
// the renderer's former walk, evaluated after reaping, rather than another copy of the cache.
TEST(particlesys_smoke_bounds_match_the_survivor_walk_bitwise)
{
	GlobalData *savedData = TheWritableGlobalData;
	TheWritableGlobalData = NEW GlobalData;
	TheWritableGlobalData->m_useFX = TRUE;
	TheWritableGlobalData->m_shadowsForParticles = FALSE;
	TheWritableGlobalData->m_smokeFireLighting = TRUE;
	GameClient *savedClient = TheGameClient;
	TheGameClient = getTestGameClient();
	GameLogic *savedLogic = TheGameLogic;
	static GameLogic *logic = NEW GameLogic;
	TheGameLogic = logic;
	ParticleSystemManager *savedManager = TheParticleSystemManager;
	{
		TestParticleSystemManager mgr;
		TheParticleSystemManager = &mgr;
		ParticleSystemTemplate *shared = mgr.newTemplate(AsciiString("SmokeBoundsReference"));
		UnsignedInt random = 0x7b0e1635u;
		for (Int run = 0; run < 64; ++run)
		{
			ParticleSystem *system = mgr.createParticleSystem(shared, FALSE);
			system->m_shaderType = ParticleSystemInfo::ALPHA;
			system->stop();
			Bool keepSystem = TRUE;
			CHECK(system->updateEmission(0, &keepSystem));
			for (Int i = 0; i < 1 + run; ++i)
			{
				ParticleInfo info;
				info.m_lifetime = 8 + (i * 7 + run) % 13;
				info.m_velDamping = info.m_angularDamping = info.m_sizeRateDamping = 1.0f;
				info.m_size = 3.0f;
				for (Int key = 0; key < MAX_KEYFRAMES; ++key)
				{
					info.m_alphaKey[key].frame = 0;
					info.m_alphaKey[key].value = 1.0f;
					info.m_colorKey[key].frame.setRaw(0);
					info.m_colorKey[key].color.red = info.m_colorKey[key].color.green = info.m_colorKey[key].color.blue = 0.5f;
				}
				// Many duplicate coordinates exercise equal extrema; the remaining systems move.
				random = random * 1664525u + 1013904223u;
				info.m_pos.set(Real(Int(random & 15u) - 8), Real(i % 3), Real(i % 5));
				info.m_vel.set(Real(Int((random >> 8) & 15u) - 8) * 0.125f, 0.25f, -0.5f);
				if (run == 0) info.m_pos.x = std::numeric_limits<Real>::infinity();
				if (run == 1 && i == 0) info.m_pos.x = std::numeric_limits<Real>::quiet_NaN();
				if (run == 2 && i == 1) info.m_pos.y = std::numeric_limits<Real>::quiet_NaN();
				CHECK(newInstance(Particle)(system, &info) != NULL);
			}
			Coord3D minimum, maximum;
			CHECK(!system->getSmokeLightBounds(&minimum, &maximum));
			for (Int tick = 0; tick < 22; ++tick)
			{
				system->updateParticlesMark();
				CHECK(!system->getSmokeLightBounds(&minimum, &maximum)); // not published before reap
				system->reapAndFinishUpdate();
				checkSmokeBoundsAgainstParticleWalk(system);
			}
			system->deleteInstance();
		}
		CHECK_EQ(mgr.getParticleCount(), 0u);
	}
	TheParticleSystemManager = savedManager;
	TheGameLogic = savedLogic;
	TheGameClient = savedClient;
	delete TheWritableGlobalData;
	TheWritableGlobalData = savedData;
}

TEST(particlesys_smoke_bounds_invalidate_on_list_changes_serial_updates_and_load)
{
	GlobalData *savedData = TheWritableGlobalData;
	TheWritableGlobalData = NEW GlobalData;
	TheWritableGlobalData->m_useFX = TRUE;
	TheWritableGlobalData->m_shadowsForParticles = FALSE;
	TheWritableGlobalData->m_smokeFireLighting = TRUE;
	GameClient *savedClient = TheGameClient;
	TheGameClient = getTestGameClient();
	GameLogic *savedLogic = TheGameLogic;
	static GameLogic *logic = NEW GameLogic;
	TheGameLogic = logic;
	ParticleSystemManager *savedManager = TheParticleSystemManager;
	{
		TestParticleSystemManager mgr;
		TheParticleSystemManager = &mgr;
		ParticleSystemTemplate *shared = mgr.newTemplate(AsciiString("SmokeBoundsLifecycle"));
		ParticleSystem *system = mgr.createParticleSystem(shared, FALSE);
		system->m_shaderType = ParticleSystemInfo::ALPHA;
		system->stop();
		Bool keepSystem = TRUE;
		CHECK(system->updateEmission(0, &keepSystem));
		ParticleInfo info;
		info.m_lifetime = 100;
		info.m_velDamping = info.m_angularDamping = info.m_sizeRateDamping = 1.0f;
		info.m_size = 1;
		for (Int key = 0; key < MAX_KEYFRAMES; ++key)
		{
			info.m_alphaKey[key].frame = 0;
			info.m_alphaKey[key].value = 1;
			info.m_colorKey[key].frame.setRaw(0);
			info.m_colorKey[key].color.red = info.m_colorKey[key].color.green = info.m_colorKey[key].color.blue = 0.5f;
		}
		Particle *first = newInstance(Particle)(system, &info);
		Coord3D minimum, maximum;
		system->updateParticlesMark(); system->reapAndFinishUpdate();
		checkSmokeBoundsAgainstParticleWalk(system);
		info.m_pos.set(-50, 100, 23);
		Particle *added = newInstance(Particle)(system, &info);
		CHECK(!system->getSmokeLightBounds(&minimum, &maximum));
		system->updateParticlesMark(); system->reapAndFinishUpdate();
		checkSmokeBoundsAgainstParticleWalk(system);
		added->deleteInstance();
		CHECK(!system->getSmokeLightBounds(&minimum, &maximum));
		system->updateParticlesMark(); system->reapAndFinishUpdate();
		checkSmokeBoundsAgainstParticleWalk(system);
		// Public membership operations between the split passes must cancel pending bounds too.
		system->updateParticlesMark();
		added = newInstance(Particle)(system, &info);
		system->reapAndFinishUpdate();
		CHECK(!system->getSmokeLightBounds(&minimum, &maximum));
		system->updateParticlesMark(); system->reapAndFinishUpdate();
		checkSmokeBoundsAgainstParticleWalk(system);
		system->updateParticlesMark();
		added->deleteInstance();
		system->reapAndFinishUpdate();
		CHECK(!system->getSmokeLightBounds(&minimum, &maximum));
		system->updateParticlesMark(); system->reapAndFinishUpdate();
		checkSmokeBoundsAgainstParticleWalk(system);

		// Derived bounds add no snapshot bytes, and saving does not invalidate the cache.
		std::vector<char> before, after;
		XferSave save;
		save.openInMemory(AsciiString("SmokeBoundsSystem"), 1024);
		save.xferSnapshot(system); save.takeMemory(before);
		CHECK(system->getSmokeLightBounds(&minimum, &maximum));
		system->invalidateSmokeLightBounds();
		XferSave saveAgain;
		saveAgain.openInMemory(AsciiString("SmokeBoundsSystem"), 1024);
		saveAgain.xferSnapshot(system); saveAgain.takeMemory(after);
		CHECK_EQ(before.size(), after.size());
		CHECK_MEM(before.data(), after.data(), before.size());

		// Load into an already cached particle, as well as the ordinary system-load path.
		std::vector<char> particleBytes;
		XferSave particleSave;
		particleSave.openInMemory(AsciiString("SmokeBoundsParticle"), 1024);
		particleSave.xferSnapshot(first); particleSave.takeMemory(particleBytes);
		system->updateParticlesMark(); system->reapAndFinishUpdate();
		const std::string path = (std::filesystem::temp_directory_path() / "zh_smoke_bounds_particle.bin").string();
		{ std::ofstream file(path, std::ios::binary); file.write(particleBytes.data(), particleBytes.size()); }
		XferLoad particleLoad;
		particleLoad.setOptions(XO_NO_POST_PROCESSING);
		system->updateParticlesMark();
		particleLoad.open(AsciiString(path.c_str())); particleLoad.xferSnapshot(first); particleLoad.close();
		CHECK(!system->getSmokeLightBounds(&minimum, &maximum));
		system->reapAndFinishUpdate();
		CHECK(!system->getSmokeLightBounds(&minimum, &maximum));
		system->updateParticlesMark(); system->reapAndFinishUpdate();
		checkSmokeBoundsAgainstParticleWalk(system);

		CHECK(system->update(0)); // serial/linked path retains the original renderer walk
		CHECK(!system->getSmokeLightBounds(&minimum, &maximum));
		system->updateParticlesMark(); system->reapAndFinishUpdate();
		checkSmokeBoundsAgainstParticleWalk(system);
		TheWritableGlobalData->m_smokeFireLighting = FALSE;
		system->updateParticlesMark(); system->reapAndFinishUpdate();
		CHECK(!system->getSmokeLightBounds(&minimum, &maximum));
		// Re-enabling lighting before another update leaves the renderer's exact fallback active.
		TheWritableGlobalData->m_smokeFireLighting = TRUE;
		CHECK(!system->getSmokeLightBounds(&minimum, &maximum));
		system->updateParticlesMark(); system->reapAndFinishUpdate();
		checkSmokeBoundsAgainstParticleWalk(system);
		system->m_shaderType = ParticleSystemInfo::ADDITIVE;
		system->updateParticlesMark(); system->reapAndFinishUpdate();
		CHECK(!system->getSmokeLightBounds(&minimum, &maximum));
		system->deleteInstance();

		{ std::ofstream file(path, std::ios::binary); file.write(before.data(), before.size()); }
		ParticleSystem *loaded = mgr.createParticleSystem(shared, FALSE);
		XferLoad systemLoad;
		systemLoad.setOptions(XO_NO_POST_PROCESSING);
		systemLoad.open(AsciiString(path.c_str())); systemLoad.xferSnapshot(loaded); systemLoad.close();
		CHECK(!loaded->getSmokeLightBounds(&minimum, &maximum));
		CHECK(loaded->updateEmission(0, &keepSystem));
		loaded->updateParticlesMark(); loaded->reapAndFinishUpdate();
		checkSmokeBoundsAgainstParticleWalk(loaded);
		loaded->deleteInstance();
		std::filesystem::remove(path);
		CHECK_EQ(mgr.getParticleCount(), 0u);
	}
	TheParticleSystemManager = savedManager;
	TheGameLogic = savedLogic;
	TheGameClient = savedClient;
	delete TheWritableGlobalData;
	TheWritableGlobalData = savedData;
}

TEST(particlesys_water_lighting_skips_the_smoke_tint_for_spray_and_foam)
{
	GlobalData *savedData = TheWritableGlobalData;
	TheWritableGlobalData = NEW GlobalData;
	TheWritableGlobalData->m_useFX = TRUE;
	GameClient *savedClient = TheGameClient;
	TheGameClient = getTestGameClient();
	ParticleSystemManager *savedManager = TheParticleSystemManager;
	{
		TestParticleSystemManager mgr;
		TheParticleSystemManager = &mgr;
		ParticleSystemTemplate *shared = mgr.newTemplate(AsciiString("SharedWaterPlume"));
		ParticleSystem *spray = mgr.createParticleSystem(shared, FALSE);
		ParticleSystem *foam = mgr.createParticleSystem(shared, FALSE);
		ParticleSystem *steam = mgr.createParticleSystem(shared, FALSE);
		ParticleSystem *crash = mgr.createParticleSystem(shared, FALSE);
		for (auto *sys : {spray, foam, steam, crash})
			sys->m_shaderType = ParticleSystemInfo::ALPHA;
		CHECK(spray->usesSmokeTint());
		spray->m_colorKey[0].color.red = .5f;
		spray->applyWaterLighting(.6f);
		spray->setAircraftWaterImpact(25.f, {0, 0, 0});
		foam->applyWaterLighting(.6f);
		foam->setAircraftWaterFoam(25.f, 28.f);
		steam->applyWaterLighting(.6f, TRUE);
		crash->setAircraftSurfaceEffect();
		crash->setAircraftWaterImpact(25.f, {0, 0, 0});
		CHECK(spray->m_colorKey[0].color.red == .3f);
		CHECK(!spray->usesSmokeTint());
		CHECK(!foam->usesSmokeTint());
		CHECK(steam->usesSmokeTint());
		CHECK(crash->usesSmokeTint());
		crash->m_shaderType = ParticleSystemInfo::ADDITIVE;
		CHECK(!crash->usesSmokeTint());
		crash->deleteInstance();
		steam->deleteInstance();
		foam->deleteInstance();
		spray->deleteInstance();
	}
	TheParticleSystemManager = savedManager;
	TheGameClient = savedClient;
	delete TheWritableGlobalData;
	TheWritableGlobalData = savedData;
}

// Exercise actual particle instances rather than relying on shared template names.
TEST(aircraft_surface_particles_live_toggle_is_selective_and_clears_descendants)
{
	GlobalData *savedData = TheWritableGlobalData;
	TheWritableGlobalData = NEW GlobalData;
	TheWritableGlobalData->m_useFX = TRUE;
	TheWritableGlobalData->m_aircraftSurfaceEffects = TRUE;
	GameClient *savedClient = TheGameClient;
	TheGameClient = getTestGameClient();
	ParticleSystemManager *savedManager = TheParticleSystemManager;
	{
		TestParticleSystemManager mgr;
		TheParticleSystemManager = &mgr;
		ParticleSystemTemplate *shared = mgr.newTemplate(AsciiString("SharedAircraftAndVehicleSmoke"));
		ParticleSystem *wash = mgr.createParticleSystem(shared, FALSE);
		ParticleSystem *ordinary = mgr.createParticleSystem(shared, FALSE);
		ParticleSystem *slave = mgr.createParticleSystem(shared, FALSE);
		wash->setSlave(slave);
		slave->setMaster(wash);
		wash->setAircraftSurfaceEffect();
		// A later slave models descendants built after the logic tick's deferred shell.
		ParticleSystem *lateSlave = mgr.createParticleSystem(shared, FALSE);
		slave->setSlave(lateSlave);
		lateSlave->setMaster(slave);
		CHECK(wash->isSaveable() && slave->isSaveable() && lateSlave->isSaveable());
		CHECK(ordinary->isSaveable());
		ParticleInfo particle;
		particle.m_lifetime = 100;
		CHECK(newInstance(Particle)(wash, &particle) != NULL);
		CHECK(newInstance(Particle)(ordinary, &particle) != NULL);
		CHECK_EQ(mgr.getParticleCount(), 2u);
		wash->setInitialDelay(100);
		ordinary->setInitialDelay(100);
		slave->setInitialDelay(100);
		lateSlave->setInitialDelay(100);
		TheWritableGlobalData->m_aircraftSurfaceEffects = FALSE;
		CHECK(!wash->update(0));
		CHECK(!slave->update(0));
		CHECK(!lateSlave->update(0));
		CHECK(ordinary->update(0));
		// The manager deletes instances whose update returns false, clearing existing particles too.
		wash->deleteInstance();
		slave->deleteInstance();
		lateSlave->deleteInstance();
		CHECK_EQ(mgr.getParticleCount(), 1u);
		CHECK_EQ(mgr.getParticleSystemCount(), 1u);
		CHECK_EQ(ordinary->getInitialDelayLeft(), 99u);
		TheWritableGlobalData->m_aircraftSurfaceEffects = TRUE;
		ParticleSystem *resumed = mgr.createParticleSystem(shared, FALSE);
		resumed->setAircraftSurfaceEffect();
		resumed->setInitialDelay(100);
		CHECK(resumed->update(0));
		CHECK_EQ(resumed->getInitialDelayLeft(), 99u);
		resumed->deleteInstance();
		ordinary->deleteInstance();
		CHECK_EQ(mgr.getParticleCount(), 0u);

		// A saveable OCL crash emitter must still exist after a save/load with effects on,
		// and retain its ownership for a later live switch off.
		ParticleSystem *saved = mgr.createParticleSystem(shared, FALSE);
		saved->setAircraftSurfaceEffect();
		saved->setInitialDelay(100);
		XferSave save;
		save.openInMemory(AsciiString("AircraftSurfaceParticles"), 1024);
		save.xferSnapshot(saved);
		std::vector<char> bytes;
		save.takeMemory(bytes);
		CHECK_EQ((unsigned char)bytes[0], 2u);
		saved->deleteInstance();
		const std::string path = (std::filesystem::temp_directory_path() / "zh_aircraft_surface_particles.bin").string();
		for (unsigned version = 2; version > 0; --version)
		{
			if (version == 1)
			{
				bytes[0] = 1;
				bytes.resize(bytes.size() - sizeof(Bool)); // Version 1 ended before the ownership field.
			}
			{ std::ofstream file(path, std::ios::binary); file.write(bytes.data(), bytes.size()); }
			// A direct load shell is registered by ParticleSystemManager::xfer after it
			// restores the ID. Use the manager here so the isolated snapshot has that ownership.
			ParticleSystem *loaded = mgr.createParticleSystem(shared, FALSE);
			XferLoad load;
			load.setOptions(XO_NO_POST_PROCESSING);
			load.open(AsciiString(path.c_str()));
			load.xferSnapshot(loaded);
			load.close();
			CHECK(loaded->isSaveable());
			TheWritableGlobalData->m_aircraftSurfaceEffects = FALSE;
			CHECK_EQ(loaded->update(0), version == 1); // Unknown legacy provenance stays independent.
			loaded->deleteInstance();
		}
		std::filesystem::remove(path);

		// Client-sync cleanup also runs before the Classic/no-logic early return,
		// so paused or repeated logic frames cannot leave old tagged particles visible.
		GameLogic *savedLogic = TheGameLogic;
		TheGameLogic = NULL;
		TheWritableGlobalData->m_classicGraphics = TRUE;
		TheWritableGlobalData->m_aircraftSurfaceEffects = TRUE;
		AircraftEffects_reset();
		ParticleSystem *pausedWash = mgr.createParticleSystem(shared, FALSE);
		pausedWash->setAircraftSurfaceEffect();
		const ParticleSystemID pausedID = pausedWash->getSystemID();
		ParticleSystem *pausedOrdinary = mgr.createParticleSystem(shared, FALSE);
		TheWritableGlobalData->m_aircraftSurfaceEffects = FALSE;
		AircraftEffects_update();
		CHECK(mgr.findParticleSystem(pausedID) == NULL);
		CHECK_EQ(mgr.getParticleSystemCount(), 1u);
		AircraftEffects_update();
		CHECK_EQ(mgr.getParticleSystemCount(), 1u);
		TheWritableGlobalData->m_aircraftSurfaceEffects = TRUE;
		AircraftEffects_update();
		ParticleSystem *secondWash = mgr.createParticleSystem(shared, FALSE);
		secondWash->setAircraftSurfaceEffect();
		TheWritableGlobalData->m_aircraftSurfaceEffects = FALSE;
		AircraftEffects_update();
		CHECK_EQ(mgr.getParticleSystemCount(), 1u);
		pausedOrdinary->deleteInstance();
		TheGameLogic = savedLogic;
		AircraftEffects_reset();
	}
	TheParticleSystemManager = savedManager;
	TheGameClient = savedClient;
	delete TheWritableGlobalData;
	TheWritableGlobalData = savedData;
}
