// SPDX-License-Identifier: GPL-3.0-or-later
TEST(mod_maps_use_local_then_vanilla_then_steam_as_whole_folders)
{
	CHECK(bootOnce());
	namespace fs = std::filesystem;
	const auto root = fs::temp_directory_path() /
		("gm-map-layers-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	if (!fs::create_directory(root)) { CHECK(false); return; }
	auto &index = TheFileSystem->steamMaps;
	struct Cleanup
	{
		fs::path root;
		~Cleanup()
		{
			TheFileSystem->steamMaps.refresh(root.string(), {});
			std::error_code ec;
			fs::remove_all(root, ec);
		}
	} cleanup{root};
	const auto local = root / "Mod A/Maps";
	const auto shared = root / "Vanilla/Maps";
	const auto game = root / "steamapps/common/Zero Hour";
	const auto steam = game / "Command and Conquer Generals Zero Hour Data/Maps";
	fs::create_directories(local);
	for (const auto &source : {shared, steam})
	{
		fs::create_directories(source / "Ridge");
		std::ofstream(source / "Ridge/Ridge.map") << "level";
		std::ofstream(source / "Ridge/Ridge.tga") << "preview";
		std::ofstream(source / "Ridge/map.ini") << "rules";
	}
	const auto refresh = [&]() { return index.refresh(local.string(), {game.string()}, shared.string()); };
	const auto file = [&](const char *leaf) { return index.readPath((local.string() + "\\RIDGE\\" + leaf).c_str()); };
	CHECK_EQ(refresh().size(), 1);
	CHECK(file("ridge.map") == (shared / "Ridge/Ridge.map").make_preferred().string());
	CHECK(file("ridge.tga") == (shared / "Ridge/Ridge.tga").make_preferred().string());
	CHECK(file("MAP.INI") == (shared / "Ridge/map.ini").make_preferred().string());
	std::ofstream(shared / "Ridge/map.str") << "MAP:Title\n\"The Ridge\"\nEND\n";
	const auto localized = refresh();
	CHECK(localized.size() == 1 && localized[0].title.empty());
	CHECK(file("MAP.STR") == (shared / "Ridge/map.str").make_preferred().string());
	fs::remove(shared / "Ridge/map.ini");
	CHECK_EQ(refresh().size(), 1);
	CHECK(file("map.ini").empty());
	CHECK(fs::is_empty(local));
	fs::create_directory(local / "ridge");
	std::ofstream(local / "ridge/ridge.map") << "override";
	CHECK(refresh().empty());
	CHECK(file("ridge.map").empty() && file("ridge.tga").empty() && file("map.ini").empty() && file("map.str").empty());
	fs::remove_all(local / "ridge");
	fs::remove_all(shared / "Ridge");
	CHECK_EQ(refresh().size(), 1);
	CHECK(file("ridge.map") == (steam / "Ridge/Ridge.map").make_preferred().string());
	CHECK(file("map.ini") == (steam / "Ridge/map.ini").make_preferred().string());
	index.refresh(shared.string(), {});
	CHECK(file("ridge.map").empty() && file("map.ini").empty());
}

// Exercise Steam's on-disk layout without a client, subscriptions or game data.
TEST(steam_maps_keep_workshop_files_together_and_refresh_installed_items)
{
	CHECK(bootOnce());
	namespace fs = std::filesystem;
	const auto root = fs::temp_directory_path() /
		("gm-steam-maps-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	if (!fs::create_directory(root)) { CHECK(false); return; }
	struct Cleanup
	{
		fs::path root;
		~Cleanup()
		{
			TheFileSystem->steamMaps.refresh(root.string(), {});
			std::error_code error;
			fs::remove_all(root, error);
		}
	} cleanup{root};

	const auto maps = root / "Profile" / "Maps";
	const auto zh = root / "Steam library" / "steamapps";
	const auto base = root / "Second" / "steamapps";
	const auto game = zh / "common" / "Zero Hour";
	const auto generals = base / "common" / "Generals";
	const auto workshop = zh / "workshop";
	const auto content = workshop / "content" / "2732960";
	const auto item = content / "3485000123";
	const auto pack = base / "workshop/content/2229870/44/Maps";
	const auto profile = game / "Command and Conquer Generals Zero Hour Data/Maps";
	const auto manifest = workshop / "appworkshop_2732960.acf";
	for (const auto &dir : {maps, generals, profile / "Old Map", profile / "Other Map",
		maps / "OTHER MAP", item, content / "999", content / "staging", pack / "A", pack / "B"})
		fs::create_directories(dir);
	std::ofstream(profile / "Old Map/Old Map.map") << "profile";
	std::ofstream(profile / "Other Map/Other Map.map") << "shadowed";
	std::ofstream(profile / "Other Map/map.ini") << "wrong rules";
	std::ofstream(maps / "OTHER MAP/OTHER MAP.map") << "local";
	std::ofstream(item / "RandomPrefix_Field.MAP") << "field";
	std::ofstream(item / "RandomPrefix_Field.tga") << "preview";
	std::ofstream(item / "RandomPrefix_Field.WAK") << "water";
	std::ofstream(item / "MAP.ini") << "rules";
	std::ofstream(item / "map.str") << "labels";
	std::ofstream(item / "solo.ini") << "solo";
	std::ofstream(item / "steam.ini") << "[Steam]\r\nTitle=The Field\r\n[Description]\r\nTitle=wrong\r\n"
		"0=Meet the convoy\r\nat the crossing.\r\n1=Keep it moving.\r\n[Tags]\r\n0=Map\r\n";
	std::ofstream(item / "Extra.big") << "archive";
	std::ofstream(content / "999/Stale.map") << "old";
	std::ofstream(content / "staging/Partial.map") << "partial";
	std::ofstream(pack / "B/B.map") << "b";
	std::ofstream(pack / "A/A.map") << "a";
	std::ofstream(manifest) << "\"AppWorkshop\"\n{\n\"WorkshopItemsInstalled\"\n{\n"
		"\t\"3485000123\"\n\t{\n\t\t\"size\" \"5\"\n\t}\n}\n"
		"\"WorkshopItemDetails\"\n{\n\"999\"\n{\n}\n}\n}\n";
#ifndef _WIN32
	const auto proton = zh / "compatdata/2732960/pfx/drive_c/users/steamuser/Documents/Command and Conquer Generals Zero Hour Data";
	fs::create_directories(proton);
	fs::create_directory_symlink(profile, proton / "Maps");
	fs::create_symlink(item / "RandomPrefix_Field.MAP", item / "Link.map");
#endif

	auto &steam = TheFileSystem->steamMaps;
	const auto refresh = [&]() {
		return steam.refresh(maps.string(), {game.string() + "/", generals.string(), game.string()});
	};
	const auto entries = refresh();
	CHECK_EQ(entries.size(), 4);
	std::set<std::string> titles;
	for (const auto &entry : entries) titles.insert(entry.title);
	CHECK(titles.count("Old Map") && titles.count("The Field [Steam]"));
	CHECK(titles.count("A [Steam]") && titles.count("B [Steam]"));
	const std::string dir = maps.string() + "\\workshop_3485000123\\";
	const std::string level = dir + "workshop_3485000123.map";
	CHECK(steam.readPath(level.c_str()) == (item / "RandomPrefix_Field.MAP").string());
	CHECK(steam.description(level.c_str()) == "Meet the convoy at the crossing. Keep it moving.");
	CHECK(steam.readPath((dir + "workshop_3485000123.tga").c_str()) == (item / "RandomPrefix_Field.tga").string());
	CHECK(!steam.readPath((dir + "workshop_3485000123.wak").c_str()).empty());
	CHECK(!steam.readPath((dir + "map.str").c_str()).empty());
	CHECK(!steam.readPath((dir + "solo.ini").c_str()).empty());
	CHECK(steam.readPath((dir + "steam.ini").c_str()).empty());
	CHECK(steam.readPath((dir + "Extra.big").c_str()).empty());
	CHECK(steam.readPath((dir + "../map.ini").c_str()).empty());
	CHECK(steam.readPath((maps.string() + "/other map/map.ini").c_str()).empty());
	CHECK(!steam.readPath((maps.string() + "/OLD MAP/old map.map").c_str()).empty());
	const std::string rules = dir + "map.ini";
	CHECK(TheFileSystem->doesFileExist(rules.c_str()));
	File *file = TheFileSystem->openFile(rules.c_str(), File::READ | File::BINARY);
	CHECK(file != NULL);
	if (file)
	{
		char data[5];
		CHECK_EQ(file->read(data, sizeof(data)), 5);
		CHECK_MEM(data, "rules", sizeof(data));
		file->close();
	}
	CHECK(!fs::exists(maps / "workshop_3485000123"));
	const AsciiString portable("userdata\\maps\\workshop_3485000123\\workshop_3485000123.map");
	CHECK(GameInfoMapPathFromField(GameInfoLobbyMapField(portable)) == portable);

#ifndef _WIN32
	// Linux play roots can be directories of individually linked BIG files.
	const auto staged = root / "play-root";
	fs::create_directory(staged);
	std::ofstream(game / "MapsZH.big") << "archive";
	fs::create_symlink(game / "MapsZH.big", staged / "MapsZH.big");
	CHECK_EQ(steam.refresh(maps.string(), {staged.string()}).size(), 2);
	CHECK(steam.readPath(level.c_str()) == (item / "RandomPrefix_Field.MAP").string());
	CHECK(steam.description(level.c_str()) == "Meet the convoy at the crossing. Keep it moving.");
#endif

	std::ofstream(manifest) << "\"WorkshopItemsInstalled\"\n{\n}\n";
	CHECK_EQ(refresh().size(), 3);
	CHECK(steam.readPath(level.c_str()).empty());
	CHECK(steam.description(level.c_str()).empty());
	CHECK(!TheFileSystem->doesFileExist(rules.c_str()));
	CHECK(fs::exists(item / "RandomPrefix_Field.MAP"));
	fs::remove(manifest);
	fs::remove_all(content / "999");
	fs::remove(item / "MAP.ini");
	CHECK_EQ(refresh().size(), 4);
	CHECK(!steam.readPath(level.c_str()).empty());
	CHECK(steam.readPath(rules.c_str()).empty());

	// Both publishers picked the same display name. Distinguish them in
	// the picker without changing either map's path in saves and replays.
	fs::create_directories(content / "4567");
	std::ofstream(content / "4567/The Field.map") << "second";
	titles.clear();
	for (const auto &entry : refresh()) titles.insert(entry.title);
	CHECK(titles.count("The Field [Steam #3485000123]"));
	CHECK(titles.count("The Field [Steam #4567]"));
	CHECK(steam.readPath(level.c_str()) == (item / "RandomPrefix_Field.MAP").string());
	fs::create_directory(maps / "Workshop_4567");
	std::ofstream(maps / "Workshop_4567/Workshop_4567.map") << "local transfer";
	titles.clear();
	for (const auto &entry : refresh()) titles.insert(entry.title);
	CHECK(titles.count("The Field [Steam]"));
	CHECK(steam.readPath((maps / "Workshop_4567/Workshop_4567.map").string().c_str()).empty());
	CHECK(steam.readPath((maps / "Workshop_4567/map.ini").string().c_str()).empty());
	CHECK(steam.refresh(maps.string(), {(root / "Non-Steam").string()}).empty());
	CHECK(steam.readPath(level.c_str()).empty());
}

TEST(custom_missions_offer_local_and_workshop_solo_maps_only)
{
	CHECK(bootOnce());
	GlobalData *savedGlobals = TheWritableGlobalData;
	if (!savedGlobals) TheWritableGlobalData = NEW GlobalData;
	MapCache *savedCache = TheMapCache;
	MapCache cache;
	TheMapCache = &cache;
	auto add = [&](AsciiString dir, const char *name, Int players, Bool official) {
		AsciiString path;
		path.format("%s\\%s\\%s.map", dir.str(), name, name);
		path.toLower();
		auto &md = cache[path];
		md.m_displayName.translate(AsciiString(name));
		md.m_numPlayers = players;
		md.m_isMultiplayer = players >= 2;
		md.m_isOfficial = official;
	};
	// countMapListMaps and populateMapListboxNoReset share the filter.
	add(cache.getMapDir(), "Campaign", 1, TRUE);
	add(cache.getUserMapDir(), "Skirmish", 2, FALSE);
	add(cache.getUserMapDir(), "workshop_44", 4, FALSE);
	CHECK_EQ(countMapListMaps(FALSE, FALSE), 0);
	add(cache.getUserMapDir(), "Outpost", 1, FALSE);
	add(cache.getUserMapDir(), "workshop_55", 1, FALSE);
	CHECK_EQ(countMapListMaps(FALSE, FALSE), 2);
	CHECK_EQ(countMapListMaps(FALSE, TRUE), 2);
	CHECK_EQ(countMapListMaps(TRUE, FALSE), 1);
	TheMapCache = savedCache;
	if (!savedGlobals) { delete TheWritableGlobalData; TheWritableGlobalData = NULL; }
}
