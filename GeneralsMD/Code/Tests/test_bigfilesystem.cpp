/*
**	Copyright 2026 İlyas Akın
**	Additional terms under GNU GPL section 7 apply: see LICENSE.md.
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

// The BIG archive reader on POSIX, against a real Zero Hour and Generals install (C1 (f)).
//
// Win32BIGFileSystem is built here as it is on Windows - one source - so this checks what the
// platform underneath it gives it: the listing (PosixLocalFileSystem), the files (LocalFile, RAMFile),
// the mount order they produce, and the bytes that come out.  Two things are compared with an
// independent reading of the archives, written here from the rules rather than from the code:
//   - for every path in every archive, which archive the game resolves it to (the root's *.big in
//     name order, first claim kept; the Patch*.big again, each overwriting; the base game's *.big
//     filling what is left; in Art\Textures, the larger of TexturesZH.big's and Textures.big's copy);
//   - for every path the game can open, the bytes it reads, against the bytes at the owning
//     archive's offset.
// It prints a hash of every path and its bytes: a Windows run should print the same one.
//
// RULE 9: the engine never runs with the real install as its root.  The test builds a farm of
// symbolic links to the install's archives under $TMPDIR, makes it read-only, and mounts that.  The
// install itself is only read. Needs ZH_DATA_DIR with zerohour/ and either generals/ or
// zerohour/ZH_Generals/; without it the test exits 77, which ctest reports as Skipped.

#include "test_harness.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <map>
#include <fstream>
#include <filesystem>
#include "Common/ModManager.h"
#include <string>
#include <vector>

#include "Common/ArchiveFile.h"
#include "Common/HDPackSelection.h"
#include "Common/ArchiveFileSystem.h"
#include "Common/AsciiString.h"
#include "Common/file.h"
#include "Common/GameMemory.h"
#include "Common/FileSystem.h"
#include "Common/LocalFileSystem.h"
#include "PosixDevice/Common/PosixLocalFileSystem.h"
#include "Win32Device/Common/Win32BIGFileSystem.h"

#include "posixpath.h"

extern int g_messageBoxes;

namespace {

void ensure_memory()
{
	static bool booted = false;
	if (!booted) { initMemoryManager(); booted = true; }
}

std::string lower(std::string s)
{
	for (size_t i = 0; i < s.size(); ++i) {
		if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] - 'A' + 'a');
	}
	return s;
}

bool ends_with_nocase(const std::string & s, const std::string & tail)
{
	return s.size() >= tail.size() && lower(s.substr(s.size() - tail.size())) == lower(tail);
}

struct Entry
{
	std::string path;		// as stored, lowercased, '/' as '\'
	unsigned int offset;
	unsigned int size;
};

struct Archive
{
	std::string name;		// as the game names it: relative to the root, '\' joined
	std::string real;		// where the test reads it
	std::vector<Entry> entries;
	std::map<std::string, size_t> byPath;
};

unsigned int big_endian(const unsigned char * p)
{
	return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) | ((unsigned int)p[2] << 8) | p[3];
}

// A BIG archive's directory, read straight from the file: "BIGF", size, count (big-endian), header
// size, then offset, size (both big-endian) and a NUL-terminated name per entry.  False when the file
// does not start with "BIGF".
bool read_directory(Archive & archive)
{
	FILE * fp = fopen(archive.real.c_str(), "rb");
	if (fp == NULL) return false;
	unsigned char header[16];
	bool ok = fread(header, 1, 16, fp) == 16 && memcmp(header, "BIGF", 4) == 0;
	if (ok) {
		const unsigned int count = big_endian(header + 8);
		for (unsigned int i = 0; i < count && ok; ++i) {
			unsigned char pair[8];
			ok = fread(pair, 1, 8, fp) == 8;
			std::string name;
			int c;
			while (ok && (c = fgetc(fp)) != 0) {
				if (c == EOF) { ok = false; break; }
				name += (char)(c == '/' ? '\\' : c);
			}
			if (!ok) break;
			Entry entry;
			entry.path = lower(name);
			entry.offset = big_endian(pair);
			entry.size = big_endian(pair + 4);
			archive.byPath[entry.path] = archive.entries.size();
			archive.entries.push_back(entry);
		}
	}
	fclose(fp);
	return ok;
}

std::string bytes_at(const std::string & real, unsigned int offset, unsigned int size)
{
	std::string out(size, '\0');
	const int fd = open(real.c_str(), O_RDONLY);
	if (fd < 0) return "(unreadable)";
	size_t done = 0;
	while (done < size) {
		const ssize_t got = pread(fd, &out[done], size - done, (off_t)(offset + done));
		if (got <= 0) break;
		done += (size_t)got;
	}
	close(fd);
	out.resize(done);
	return out;
}

std::string read_through_game(const std::string & path)
{
	File * file = TheArchiveFileSystem->openFile(path.c_str(), File::READ | File::BINARY);
	if (file == NULL) return "(not opened)";
	std::string out;
	char buffer[65536];
	Int got;
	while ((got = file->read(buffer, sizeof(buffer))) > 0) out.append(buffer, got);
	file->close();
	return out;
}

// The *.big names in a real directory, case-insensitively sorted as the engine's FilenameList sorts.
std::vector<std::string> big_names_in(const std::string & directory)
{
	std::vector<std::string> names;
	DIR * dir = opendir(directory.c_str());
	if (dir == NULL) return names;
	while (struct dirent * e = readdir(dir)) {
		const std::string name = e->d_name;
		if (name != "." && name != ".." && ends_with_nocase(name, ".big")) names.push_back(name);
	}
	closedir(dir);
	std::sort(names.begin(), names.end(), [](const std::string & a, const std::string & b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
	return names;
}

std::string temp_root(const char * name)
{
	const char * temp = getenv("TMPDIR");
	std::string base = (temp != NULL && *temp) ? temp : "/tmp";
	if (!base.empty() && base[base.size() - 1] == '/') base.erase(base.size() - 1);
	char unique[64];
	snprintf(unique, sizeof(unique), "/%s_%d", name, (int)getpid());
	return base + unique;
}

// Links every *.big (the AppleDouble "._" ones too, as the install has them) from `from` into `to`.
void link_archives(const std::string & from, const std::string & to)
{
	mkdir(to.c_str(), 0777);
	const std::vector<std::string> names = big_names_in(from);
	for (size_t i = 0; i < names.size(); ++i) {
		if (symlink((from + "/" + names[i]).c_str(), (to + "/" + names[i]).c_str()) != 0) {
			printf("  could not link %s\n", names[i].c_str());
		}
	}
}

unsigned long long fnv1a(unsigned long long hash, const std::string & bytes)
{
	for (size_t i = 0; i < bytes.size(); ++i) {
		hash ^= (unsigned char)bytes[i];
		hash *= 1099511628211ULL;
	}
	return hash;
}

const char * game_data()
{
	const char * data = getenv("ZH_DATA_DIR");
	if (data == NULL || data[0] == 0) {
		printf("skip: no game data (ZH_DATA_DIR)\n");
		exit(77);
	}
	return data;
}

// The whole check, with the farm made under `root`.
void run_suite(const std::string & root, const char * where)
{
	const char * data = game_data();
	const std::string zerohour = std::string(data) + "/zerohour";
	// A copied Steam install may carry the base game inside its Zero Hour folder.
	std::string generals = std::string(data) + "/generals";
	if (big_names_in(generals).empty())
		generals = zerohour + "/ZH_Generals";
	if (big_names_in(zerohour).empty() || big_names_in(generals).empty()) {
		fprintf(stderr, "test_bigfilesystem: required .big archives missing; expected %s and either %s/generals or %s/ZH_Generals\n",
			zerohour.c_str(), data, zerohour.c_str());
		exit(1);
	}
	printf("  %s: %s\n", where, root.c_str());

	// The farm: the root's archives, Data\INI's stray INIZH.big, and the base game as ZH_Generals.
	const std::string farm = root + "/zerohour";
	mkdir(root.c_str(), 0777);
	link_archives(zerohour, farm);
	mkdir((farm + "/Data").c_str(), 0777);
	link_archives(zerohour + "/Data/INI", farm + "/Data/INI");
	link_archives(generals, farm + "/ZH_Generals");
	chmod((farm + "/ZH_Generals").c_str(), 0555);
	chmod((farm + "/Data/INI").c_str(), 0555);
	chmod((farm + "/Data").c_str(), 0555);
	chmod(farm.c_str(), 0555);
	setenv("ZH_USER_DATA_DIR", (root + "/userdata").c_str(), 1);		// no Options.ini, no Registry.ini; decided once a process

	// ---- the independent reading ----
	std::vector<Archive> archives;
	int notBig = 0;
	const std::vector<std::string> rootNames = big_names_in(farm);
	const std::vector<std::string> baseNames = big_names_in(farm + "/ZH_Generals");
	std::vector<size_t> rootOrder, patchOrder, baseOrder;
	for (size_t i = 0; i < rootNames.size() + baseNames.size(); ++i) {
		const bool base = i >= rootNames.size();
		Archive archive;
		archive.name = base ? "ZH_Generals\\" + baseNames[i - rootNames.size()] : rootNames[i];
		archive.real = base ? farm + "/ZH_Generals/" + baseNames[i - rootNames.size()] : farm + "/" + rootNames[i];
		if (HDPacks::isArtArchive(archive.name.c_str()) || ArchiveFileSystem::isHDPortraitArchive(archive.name.c_str()))
			continue; // optional content is never part of the ordinary retail discovery pass
		if (!read_directory(archive)) {
			++notBig;
			continue;
		}
		(base ? baseOrder : rootOrder).push_back(archives.size());
		if (!base && strncasecmp(archive.name.c_str(), "patch", 5) == 0) patchOrder.push_back(archives.size());
		archives.push_back(archive);
	}
	std::map<std::string, size_t> owner;
	for (size_t i = 0; i < rootOrder.size(); ++i) {
		for (size_t e = 0; e < archives[rootOrder[i]].entries.size(); ++e) owner.insert(std::make_pair(archives[rootOrder[i]].entries[e].path, rootOrder[i]));
	}
	for (size_t i = 0; i < patchOrder.size(); ++i) {
		for (size_t e = 0; e < archives[patchOrder[i]].entries.size(); ++e) owner[archives[patchOrder[i]].entries[e].path] = patchOrder[i];
	}
	for (size_t i = 0; i < baseOrder.size(); ++i) {
		for (size_t e = 0; e < archives[baseOrder[i]].entries.size(); ++e) owner.insert(std::make_pair(archives[baseOrder[i]].entries[e].path, baseOrder[i]));
	}
	size_t superior = archives.size();
	for (size_t i = 0; i < archives.size(); ++i) {
		if (ends_with_nocase(archives[i].name, "Textures.big") && superior == archives.size()) superior = i;
	}
	int texturesMoved = 0;
	if (superior < archives.size()) {
		for (std::map<std::string, size_t>::iterator it = owner.begin(); it != owner.end(); ++it) {
			const std::string & path = it->first;
			if (path.compare(0, 13, "art\\textures\\") != 0 || path.find('\\', 13) != std::string::npos) continue;
			if (!ends_with_nocase(archives[it->second].name, "TexturesZH.big")) continue;
			std::map<std::string, size_t>::iterator there = archives[superior].byPath.find(path);
			if (there == archives[superior].byPath.end()) continue;
			const Archive & inferior = archives[it->second];
			if (archives[superior].entries[there->second].size > inferior.entries[inferior.byPath.find(path)->second].size) {
				it->second = superior;
				++texturesMoved;
			}
		}
	}
	printf("  %zu archives (%d files named .big that are not archives), %zu paths, %d textures moved to the larger copy\n",
		archives.size(), notBig, owner.size(), texturesMoved);
	CHECK(archives.size() >= 30);
	CHECK(baseOrder.size() > 0);

	// ---- the game's reading ----
	char previous[4096];
	CHECK(getcwd(previous, sizeof(previous)) != NULL);
	CHECK_EQ(chdir(farm.c_str()), 0);
	ensure_memory();
	delete TheArchiveFileSystem;
	delete TheLocalFileSystem;
	PosixPath_Forget_All();
	TheLocalFileSystem = NEW PosixLocalFileSystem;
	TheArchiveFileSystem = NEW Win32BIGFileSystem;
	const int messageBoxesBefore = g_messageBoxes;
	TheArchiveFileSystem->init();
	CHECK_EQ(g_messageBoxes, messageBoxesBefore);		// the base game was found in ZH_Generals, as the fallback list says

	// Original shell resources bypass only their own archive reads. Ordinary ZH ownership must
	// remain byte-for-byte identical after reading the base layout and private texture namespace.
	const AsciiString menuOwner = TheArchiveFileSystem->getArchiveFilenameForFile("Window\\Menus\\MainMenu.wnd");
	const char *members[] = { "Window\\Menus\\MainMenu.wnd", "Art\\Textures\\SCSmShellUserInterface512_001.tga" };
	const char *providers[] = { "Window.big", "Textures.big" };
	for (Int member = 0; member < 2; ++member)
	{
		File *file = member == 0 ? TheArchiveFileSystem->openBaseGameFile(members[member], providers[member])
			: TheArchiveFileSystem->openOriginalMenuFile("Art\\Textures\\__generals_menu__SCSmShellUserInterface512_001.tga");
		CHECK(file != NULL);
		std::string got;
		if (file) {
			char buffer[4096]; Int count;
			while ((count = file->read(buffer, sizeof(buffer))) > 0) got.append(buffer, count);
			file->close();
		}
		bool comparedBase = false;
		for (size_t i = 0; i < baseOrder.size(); ++i) {
			const Archive &base = archives[baseOrder[i]];
			// Require a complete basename. Steam also ships PatchWindow.big,
			// with a different MainMenu.wnd from the private Window.big member.
			if (!ends_with_nocase(base.name, std::string("\\") + providers[member])) continue;
			const std::map<std::string, size_t>::const_iterator entry = base.byPath.find(lower(members[member]));
			if (entry == base.byPath.end()) continue;
			const Entry &expected = base.entries[entry->second];
			CHECK(got == bytes_at(base.real, expected.offset, expected.size));
			comparedBase = true;
		}
		CHECK(comparedBase);
	}
	CHECK(TheArchiveFileSystem->getArchiveFilenameForFile("Window\\Menus\\MainMenu.wnd") == menuOwner);
	CHECK(TheArchiveFileSystem->openBaseGameFile("Window\\Menus\\MissingMenu.wnd", "Window.big") == NULL);
	CHECK(ArchiveFileSystem::isOriginalMenuFile("Art\\Textures\\__generals_menu__SCSmShellUserInterface512_001.tga"));
	CHECK(!ArchiveFileSystem::isOriginalMenuFile("Art\\Textures\\SCSmShellUserInterface512_001.tga"));
	CHECK(!ArchiveFileSystem::isOriginalMenuFile("Maps\\__generals_menu__Mission.map"));
	CHECK(!ArchiveFileSystem::isOriginalMenuFile("Save\\Art\\Textures\\__generals_menu__Shared.tga"));
	CHECK(!ArchiveFileSystem::isOriginalMenuFile("Maps\\__generals_menu__Shared.tga"));
	CHECK(!ArchiveFileSystem::isOriginalMenuFile("__generals_menu__Data\\INI\\GameData.ini"));
	CHECK(ArchiveFileSystem::isOriginalMenuFile("__generals_menu__Data\\INI\\MappedImages\\TextureSize_512\\SCSmShellUserInterface512.INI"));


	// A name whose last component has no '.' is never filed as a file: the directory walk takes every
	// token without a '.' for a directory (as openFile's does - defect 12), on Windows as here.  So the
	// game cannot open such an entry at all; the rules leave it out, and it is counted.
	int unaddressable = 0;
	for (std::map<std::string, size_t>::iterator it = owner.begin(); it != owner.end(); ) {
		const std::string & path = it->first;
		const size_t slash = path.rfind('\\');
		const std::string leaf = slash == std::string::npos ? path : path.substr(slash + 1);
		if (leaf.find('.') == std::string::npos) {
			printf("  not addressable, as on Windows: %s (in %s)\n", path.c_str(), archives[it->second].name.c_str());
			++unaddressable;
			owner.erase(it++);
		} else {
			++it;
		}
	}
	CHECK(unaddressable < 10);

	int wrongOwner = 0;
	for (std::map<std::string, size_t>::iterator it = owner.begin(); it != owner.end(); ++it) {
		const AsciiString got = TheArchiveFileSystem->getArchiveFilenameForFile(AsciiString(it->first.c_str()));
		if (std::string(got.str()) != archives[it->second].name) {
			if (++wrongOwner <= 10) printf("  %s: the game has %s, the rules say %s\n", it->first.c_str(), got.str(), archives[it->second].name.c_str());
		}
	}
	CHECK_EQ(wrongOwner, 0);

	// The bytes: every file the game can open, in path order.
	int compared = 0, differing = 0;
	unsigned long long hash = 1469598103934665603ULL;
	for (std::map<std::string, size_t>::iterator it = owner.begin(); it != owner.end(); ++it) {
		const std::string & path = it->first;
		const Archive & archive = archives[it->second];
		const Entry & entry = archive.entries[archive.byPath.find(path)->second];
		const std::string expected = bytes_at(archive.real, entry.offset, entry.size);
		const std::string got = read_through_game(path);
		++compared;
		if (got != expected) {
			if (++differing <= 10) printf("  %s: %zu bytes read, %zu expected\n", path.c_str(), got.size(), expected.size());
		}
		hash = fnv1a(fnv1a(hash, path), got);
	}
	CHECK_EQ(differing, 0);
	CHECK_EQ(compared, (int)owner.size());
	printf("  compared all %d files byte for byte; hash of paths and bytes %016llx (a Windows run should match)\n", compared, hash);

	CHECK_EQ(chdir(previous), 0);
	chmod(farm.c_str(), 0755);
	chmod((farm + "/Data").c_str(), 0755);
	chmod((farm + "/Data/INI").c_str(), 0755);
	chmod((farm + "/ZH_Generals").c_str(), 0755);
	const std::string command = "rm -rf '" + root + "'";
	if (system(command.c_str()) != 0) printf("  could not remove %s\n", root.c_str());
}

} // namespace

// Synthetic archives exercise the actual decoder and shared mount without any installed data.
namespace {
class HDGateLocalFileSystem : public PosixLocalFileSystem
{
public:
	unsigned opens = 0;
	File *openFile(const Char *name, Int access = 0) override { ++opens; return PosixLocalFileSystem::openFile(name, access); }
};
class HDGateBigFileSystem : public Win32BIGFileSystem
{
public:
	explicit HDGateBigFileSystem(unsigned) { m_hdPackSelection = HDPacks::None; }
	void mount(ArchiveFile *archive, const char *name) { loadIntoDirectoryTree(archive, AsciiString(name), TRUE); m_archiveFileMap[AsciiString(name)] = archive; }
	void mountPortraits(ArchiveFile *archive, const char *name) { mountHDPortraitArchive(archive, AsciiString(name)); }
};
class BaseMemberProbeArchive : public ArchiveFile
{
public:
	BaseMemberProbeArchive(const char *label, std::vector<std::string> &probes) : m_label(label), m_probes(probes)
	{ m_file = NULL; }
	std::set<std::string> members;
	unsigned opens = 0;
	Bool getFileInfo(const AsciiString &name, FileInfo *info) const override
	{
		m_probes.push_back(m_label);
		if (!members.count(lower(name.str()))) return FALSE;
		*info = FileInfo{};
		info->sizeLow = 64 * 1024 * 1024; // a large member still needs no payload allocation/read
		return TRUE;
	}
	File *openFile(const Char *, Int = 0) override { ++opens; return NULL; }
	void closeAllFiles() override {}
	AsciiString getName() override { return m_label.c_str(); }
	AsciiString getPath() override { return m_label.c_str(); }
	void setSearchPriority(Int) override {}
	void close() override {}
private:
	std::string m_label;
	std::vector<std::string> &m_probes;
};

void write_hd_gate_big(const std::string &path, bool portraits = false)
{
	const char *const names[] = {portraits ? "Art\\Textures\\HDPortrait_Synthetic.tga" : "Art\\Textures\\chosen.dds", "Data\\INI\\forbidden.ini"};
	unsigned data = 16;
	for (const char *name : names) data += 8 + (unsigned)strlen(name) + 1;
	std::vector<unsigned char> bytes(16, 0);
	memcpy(bytes.data(), "BIGF", 4);
	bytes[11] = 2;
	auto append32 = [&](unsigned value) { for (int i = 3; i >= 0; --i) bytes.push_back((unsigned char)(value >> (8 * i))); };
	for (const char *name : names) {
		append32(data); append32(3); data += 3;
		bytes.insert(bytes.end(), name, name + strlen(name) + 1);
	}
	bytes.insert(bytes.end(), {'a','b','c','b','a','d'});
	FILE *fp = fopen(path.c_str(), "wb");
	CHECK(fp != NULL);
	if (fp) { CHECK_EQ(fwrite(bytes.data(), 1, bytes.size(), fp), bytes.size()); fclose(fp); }
}
}

TEST(large_big_reads_both_sides_of_the_signed_offset_limit)
{
	ensure_memory();
	const std::string root = temp_root("large_big_fixture");
	CHECK_EQ(mkdir(root.c_str(), 0700), 0);
	const std::string path = root + "/Large.big";
	// Sparse BIG at the 3.5 GiB limit. Only the first and last blocks occupy disk.
	constexpr unsigned length = 0xe0000000u, start = 128, movieSize = length - start - 4;
	std::ofstream out(path, std::ios::binary);
	auto be = [&](unsigned n) { for (int i = 3; i >= 0; --i) out.put(char(n >> (8*i))); };
	out << "BIGF";
	for (int i = 0; i < 4; ++i) out.put(char(length >> (8*i)));
	be(2); be(start);
	be(start); be(movieSize); out << "Data\\Movies\\Large.bik" << '\0';
	be(length - 4); be(4); out << "Data\\Tail.ini" << '\0';
	out.seekp(start);
	out << "head";
	out.seekp(length - 8);
	out << "lasttail";
	out.close();
	CHECK(out.good());
	const auto inventory = Mods::inspect(root, nullptr, false, {}, false);
	CHECK_EQ(inventory.members.size(), 2u);

	HDGateLocalFileSystem local;
	LocalFileSystem *saved = TheLocalFileSystem;
	TheLocalFileSystem = &local;
	File *backing = local.openFile(path.c_str(), File::READ | File::BINARY);
	CHECK(backing != NULL);
	if (backing) {
		CHECK_EQ(backing->seek64(length - 4, File::START), Int64(length) - 4);
		CHECK_EQ(backing->size64(), Int64(length));
		CHECK_EQ(backing->size(), 0);
		char bytes[5] = {};
		CHECK_EQ(backing->read(bytes, 4), 4);
		CHECK_STR(bytes, "tail");
		backing->close();
	}
	HDGateBigFileSystem fs(0);
	ArchiveFile *archive = fs.openArchiveFile(path.c_str());
	CHECK(archive != NULL);
	if (archive) {
		File *movie = archive->openFile("Data\\Movies\\Large.bik", File::READ);
		CHECK(movie != NULL);
		if (movie) {
			CHECK(movie->getAccess() & File::STREAMING);
			char bytes[8] = {};
			CHECK_EQ(movie->read(bytes, 4), 4);
			CHECK_STR(bytes, "head");
			CHECK_EQ(movie->seek64(-4, File::END), Int64(movieSize) - 4);
			CHECK_EQ(movie->size64(), Int64(movieSize));
			CHECK(!movie->eof());
			CHECK_EQ(movie->read(bytes, sizeof(bytes)), 4);
			CHECK_STR(bytes, "last");
			CHECK(movie->eof());
			movie->close();
		}
		for (int access : {int(File::READ), File::READ | File::STREAMING}) {
			File *tail = archive->openFile("Data\\Tail.ini", access);
			CHECK(tail != NULL);
			if (!tail) continue;
			char bytes[5] = {};
			CHECK_EQ(tail->read(bytes, 4), 4);
			CHECK_STR(bytes, "tail");
			tail->close();
		}
		delete archive;
	}
	TheLocalFileSystem = saved;
	remove(path.c_str());
	rmdir(root.c_str());
}

TEST(mod_layers_share_one_index_for_reads_case_variants_loose_files_and_listings)
{
    ensure_memory();
    namespace path = std::filesystem;
    const path::path root=temp_root("mod_layer_index_fixture");
    path::create_directories(root/"user");
    auto put=[](const path::path &file,const std::string &bytes) {
        path::create_directories(file.parent_path());
        std::ofstream out(file,std::ios::binary);out.write(bytes.data(),bytes.size());
    };
    auto big=[](const std::vector<std::pair<std::string,std::string>> &files) {
        std::vector<unsigned char> bytes(16,0);
        memcpy(bytes.data(),"BIGF",4);
        unsigned directory=16;
        for (const auto &f:files) directory+=8+unsigned(f.first.size())+1;
        auto setBE=[&](size_t at,unsigned value) {for(unsigned i=0;i<4;++i)bytes[at+i]=static_cast<unsigned char>(value>>(8*(3-i)));};
        auto append=[&](unsigned value) {for(int i=3;i>=0;--i)bytes.push_back(static_cast<unsigned char>(value>>(8*i)));};
        setBE(8,unsigned(files.size()));setBE(12,directory);
        unsigned offset=directory;
        for(const auto &f:files) {
            append(offset);append(unsigned(f.second.size()));offset+=unsigned(f.second.size());
            bytes.insert(bytes.end(),f.first.begin(),f.first.end());bytes.push_back(0);
        }
        for(const auto &f:files)bytes.insert(bytes.end(),f.second.begin(),f.second.end());
        for(unsigned i=0;i<4;++i)bytes[4+i]=static_cast<unsigned char>(bytes.size()>>(8*i));
        return std::string(bytes.begin(),bytes.end());
    };
    put(root/"parent/parent.big",big({{"Data\\INI\\Object\\ModTestDup.ini","parent"},{"Data\\INI\\ModTestKeep.ini","keep"}}));
    put(root/"parent/obsolete.big",big({{"Data\\INI\\Object\\ModTestExcluded.ini","obsolete"}}));
    auto patch=big({{"Data\\*",""},{"Data\\INI\\ModTestPatch.ini","patch"}});
    patch.replace(16,4,4,'\0'); // Project Raptor's empty marker also has zero offset.
    put(root/"parent/PatchZH.big",patch);
    put(root/"child/!!!ZHECommandSet.big",big({{"\\Data\\INI\\ModTestVirtual.ini","virtual"}}));
    put(root/"child/child.big",big({{"data\\ini\\object\\ModTestDup.INI","child"},{"Data\\INI\\ModTestShared.ini","archived"}}));
    put(root/"child/Data/INI/ModTestShared.ini","loose");
    Mods::Manager manager(root/"user/generals-modernized",root/"user");
    Mods::Progress progress;
    const auto parent=manager.importMod(root/"parent",progress), child=manager.importMod(root/"child",progress);
    Mods::PackageRules rules;rules.digest=child.digest;rules.requirements={{parent.digest,""}};
    rules.exclusions={{parent.digest,"obsolete.big"}};
    manager.configure(child.id,rules);manager.select(child.id);
    const char *forced=getenv("ZH_USER_DATA_DIR");
    const bool hadForced=forced!=NULL;const std::string previousForced=forced ? forced : "";
    setenv("ZH_USER_DATA_DIR",(root/"user").c_str(),1);
    Mods::startup((root/"user").string(),false);
    CHECK_EQ(Mods::running(),child.id);
    HDGateLocalFileSystem local;
    LocalFileSystem *savedLocal=TheLocalFileSystem;
    ArchiveFileSystem *savedArchives=TheArchiveFileSystem;
    TheLocalFileSystem=&local;
    {
        HDGateBigFileSystem mounted(0);TheArchiveFileSystem=&mounted;
        const auto &archives=Mods::current().archives;
        for(auto it=archives.rbegin();it!=archives.rend();++it) {
            ArchiveFile *archive=mounted.openArchiveFile(it->c_str());CHECK(archive!=NULL);
            if(!archive)continue;
            FileInfo info;
            if(path::path(*it).filename()=="parent.big") CHECK(!archive->getFileInfo("Data\\INI\\Object\\ModTestDup.ini",&info));
            if(path::path(*it).filename()=="child.big") CHECK(!archive->getFileInfo("Data\\INI\\ModTestShared.ini",&info));
            mounted.mount(archive,it->c_str());
        }
        auto read=[&](const char *name) {
            File *file=mounted.openFile(name,File::READ|File::BINARY);CHECK(file!=NULL);
            std::string bytes;
            if(file) {char data[32];Int n;while((n=file->read(data,sizeof(data)))>0)bytes.append(data,n);file->close();}
            return bytes;
        };
        CHECK_STR(read("Data\\INI\\Object\\ModTestDup.ini").c_str(),"child");
        CHECK_STR(read("Data\\INI\\ModTestKeep.ini").c_str(),"keep");
        CHECK_STR(read("Data\\INI\\ModTestPatch.ini").c_str(),"patch");
        CHECK_STR(read("Data\\INI\\ModTestVirtual.ini").c_str(),"virtual");
        CHECK(!mounted.doesFileExist("Data\\*"));
        const auto loosePath=Mods::current().loose.at("data/ini/modtestshared.ini");
        CHECK(Mods::current().members.count("data/ini/modtestshared.ini"));
        CHECK(mounted.getArchiveFilenameForFile("data/ini/modtestshared.ini").isEmpty());
        File *looseFile=local.openFile(loosePath.c_str(),File::READ|File::BINARY);
        CHECK(looseFile!=NULL);
        if(looseFile) {char bytes[6]={};CHECK_EQ(looseFile->read(bytes,5),5);CHECK_STR(bytes,"loose");looseFile->close();}
        CHECK(!mounted.doesFileExist("Data\\INI\\Object\\ModTestExcluded.ini"));
        FilenameList files;
        mounted.getFileListInDirectory("","Data\\INI\\","*.ini",files,TRUE);
        unsigned duplicates=0, loose=0, excluded=0;
        for(const auto &file:files) {
            const auto name=lower(file.str());
            if(name.find("modtestdup.ini")!=std::string::npos)++duplicates;
            if(name.find("modtestshared.ini")!=std::string::npos)++loose;
            if(name.find("modtestexcluded.ini")!=std::string::npos)++excluded;
        }
        CHECK_EQ(duplicates,1u);CHECK_EQ(loose,0u);CHECK_EQ(excluded,0u);
        const auto winner=Mods::current().members.at("data/ini/object/modtestdup.ini");
        CHECK_STR(mounted.getArchiveFilenameForFile("Data\\INI\\Object\\ModTestDup.ini").str(),archives.at(winner).c_str());
        TheArchiveFileSystem=savedArchives;
    }
    TheLocalFileSystem=savedLocal;
    Mods::menuReady();Mods::startup((root/"user").string(),true);
    if(hadForced)setenv("ZH_USER_DATA_DIR",previousForced.c_str(),1);else unsetenv("ZH_USER_DATA_DIR");
    path::remove_all(root);
}

TEST(base_game_menu_preflight_uses_metadata_and_preserves_selected_provider_fallback)
{
	ensure_memory();
	std::vector<std::string> probes;
	HDGateBigFileSystem fs(0);
	fs.m_baseGameDirectory = "Selected\\";
	BaseMemberProbeArchive *selected = new BaseMemberProbeArchive("selected", probes);
	BaseMemberProbeArchive *fallback = new BaseMemberProbeArchive("fallback", probes);
	BaseMemberProbeArchive *expansion = new BaseMemberProbeArchive("expansion", probes);
	BaseMemberProbeArchive *other = new BaseMemberProbeArchive("other", probes);
	selected->members.insert("art\\textures\\present.tga");
	fallback->members.insert("art\\textures\\present.tga");
	fallback->members.insert("art\\textures\\fallback.tga");
	expansion->members.insert("art\\textures\\zh-only.tga");
	other->members.insert("art\\textures\\mod-only.tga");
	fs.mount(selected, "Selected\\Textures.big");
	fs.mount(fallback, "Other/tExTuReS.BIG");
	fs.mount(expansion, "TexturesZH.big");
	fs.mount(other, "MyTextures.big");
	CHECK(fs.baseGameFileExists("Art\\Textures\\present.tga", "Textures.big"));
	CHECK_EQ(probes.size(), (size_t)1);
	CHECK_STR(probes[0].c_str(), "selected");
	probes.clear();
	CHECK(fs.baseGameFileExists("Art\\Textures\\fallback.tga", "Textures.big"));
	CHECK_EQ(probes.size(), (size_t)2);
	CHECK_STR(probes[0].c_str(), "selected");
	CHECK_STR(probes[1].c_str(), "fallback");
	CHECK(!fs.baseGameFileExists("Art\\Textures\\zh-only.tga", "Textures.big"));
	CHECK(!fs.baseGameFileExists("Art\\Textures\\mod-only.tga", "Textures.big"));
	CHECK(!fs.baseGameFileExists("Art\\Textures\\missing.tga", "Textures.big"));
	CHECK_EQ(selected->opens + fallback->opens + expansion->opens + other->opens, 0u);
	// Real reads still try the selected provider and exact-basename fallbacks, even on open failure.
	CHECK(fs.openBaseGameFile("Art\\Textures\\missing.tga", "Textures.big") == NULL);
	CHECK_EQ(selected->opens, 2u);
	CHECK_EQ(fallback->opens, 1u);
	CHECK_EQ(expansion->opens + other->opens, 0u);
}

TEST(base_game_metadata_rejects_truncated_member_and_uses_complete_base_fallback)
{
	ensure_memory();
	const std::string root = temp_root("base_member_truncated_fixture");
	CHECK_EQ(mkdir(root.c_str(), 0700), 0);
	CHECK_EQ(mkdir((root + "/Selected").c_str(), 0700), 0);
	CHECK_EQ(mkdir((root + "/Other").c_str(), 0700), 0);
	const std::string selectedPath = root + "/Selected/INI.big";
	const std::string fallbackPath = root + "/Other/INI.big";
	write_hd_gate_big(selectedPath);
	write_hd_gate_big(fallbackPath);
	struct stat full;
	CHECK_EQ(stat(selectedPath.c_str(), &full), 0);
	CHECK_EQ(truncate(selectedPath.c_str(), full.st_size - 1), 0); // directory intact; last 3-byte member lacks one byte
	HDGateLocalFileSystem local;
	LocalFileSystem *saved = TheLocalFileSystem;
	TheLocalFileSystem = &local;
	{
		HDGateBigFileSystem fs(0);
		fs.m_baseGameDirectory = (root + "/Selected/").c_str();
		ArchiveFile *selected = fs.openArchiveFile(selectedPath.c_str());
		CHECK(selected != NULL);
		if (selected) fs.mount(selected, selectedPath.c_str());
		const unsigned before = local.opens;
		CHECK(fs.baseGameFileExists("Art\\Textures\\chosen.dds", "INI.big")); // earlier complete member survives
		CHECK(!fs.baseGameFileExists("Data\\INI\\forbidden.ini", "INI.big"));
		CHECK_EQ(local.opens, before); // metadata preflight did not open/read either member
		ArchiveFile *fallback = fs.openArchiveFile(fallbackPath.c_str());
		CHECK(fallback != NULL);
		if (fallback) fs.mount(fallback, fallbackPath.c_str());
		CHECK(fs.baseGameFileExists("Data\\INI\\forbidden.ini", "INI.big"));
		File *file = fs.openBaseGameFile("Data\\INI\\forbidden.ini", "INI.big");
		CHECK(file != NULL);
		if (file)
		{
			char bytes[4] = {};
			CHECK_EQ(file->read(bytes, 3), 3);
			CHECK_STR(bytes, "bad");
			file->close();
		}
	}
	TheLocalFileSystem = saved;
	remove(selectedPath.c_str()); remove(fallbackPath.c_str());
	rmdir((root + "/Selected").c_str()); rmdir((root + "/Other").c_str()); rmdir(root.c_str());
}

TEST(hd_packs_reject_direct_opens_before_content_and_preserve_unrelated_mods)
{
	ensure_memory();
	HDGateLocalFileSystem local;
	LocalFileSystem *saved = TheLocalFileSystem;
	TheLocalFileSystem = &local;
	static const char *const optional[] = {"rEfOrGeDtExTuReS.BIG", "ReforgedTerrain.big", "ReforgedUSA.big",
		"ReforgedChina.big", "ReforgedGLA.big", "ReforgedNeutralA.big", "ReforgedNeutralB.big", "ReforgedNeutralC.big",
		"ReforgedNeutralD.big", "ReforgedNeutralE.big", "ReforgedNeutralF.big", "ReforgedNeutralG.big", "ReforgedSkins.big",
		"ReforgedTurkiye.big", "ReforgedFracture.big", "ReforgedOptionPreviews.big", "ReforgedNormals.big", "ReforgedUnknown.big"};
	for (unsigned mask = 0; mask < 16; ++mask) {
		HDGateBigFileSystem fs(mask);
		for (const char *name : optional) {
			const unsigned before = local.opens;
			CHECK(fs.openArchiveFile((std::string("/tmp/MixedCaseOverlay/") + name).c_str()) == NULL);
			CHECK_EQ(local.opens, before);
		}
	}
	const std::string root = temp_root("hd_pack_fixture");
	CHECK_EQ(mkdir(root.c_str(), 0700), 0);
	const std::string pack = root + "/rEfOrGeDuSa.BIG", normal = root + "/UnrelatedMod.big";
	write_hd_gate_big(pack); write_hd_gate_big(normal);
	{
		HDGateBigFileSystem stock(0);
		// Directory listing takes a Win32 search prefix, including its trailing separator.
		CHECK(stock.loadBigFilesFromDirectory(AsciiString((root + "/").c_str()), AsciiString("*.big"), TRUE, FALSE));
		CHECK(!stock.hasHDPortraitArchive());
		CHECK(stock.getArchiveFileMap().find(AsciiString(pack.c_str())) == stock.getArchiveFileMap().end());
		CHECK_STR(stock.getArchiveFilenameForFile(AsciiString("Data\\INI\\forbidden.ini")).str(), normal.c_str());
	}
	{
        HDGateBigFileSystem selected(HDPacks::Units); // stale preference grants no automatic entitlement
        const unsigned before=local.opens;
        CHECK(selected.openArchiveFile(pack.c_str()) == NULL);
        CHECK_EQ(local.opens,before);
        ArchiveFile *retail=selected.openArchiveFile(normal.c_str());
        CHECK(retail != NULL);
        if (retail) selected.mount(retail,normal.c_str());
        CHECK(selected.doesFileExist("Art\\Textures\\chosen.dds"));
        CHECK(selected.doesFileExist("Data\\INI\\forbidden.ini"));

	}
	remove(pack.c_str()); remove(normal.c_str()); rmdir(root.c_str());
	TheLocalFileSystem = saved;
}

TEST(legacy_art_is_not_discovered_from_root_or_split_base_and_retail_still_mounts)
{
	ensure_memory();
	const std::string root = temp_root("hd_pack_split_fixture");
	CHECK_EQ(mkdir(root.c_str(), 0700), 0);
	CHECK_EQ(mkdir((root + "/ZH_Generals").c_str(), 0700), 0);
	write_hd_gate_big(root + "/ReforgedUSA.big");
	write_hd_gate_big(root + "/ZH_Generals/rEfOrGeDuSa.BIG");
	write_hd_gate_big(root + "/ZH_Generals/Textures.big");
	write_hd_gate_big(root + "/ZH_Generals/UnrelatedMod.big");
	char previous[4096];
	CHECK(getcwd(previous, sizeof(previous)) != NULL);
	CHECK_EQ(chdir(root.c_str()), 0);
	PosixPath_Forget_All();
	HDGateLocalFileSystem local;
	LocalFileSystem *saved = TheLocalFileSystem;
	TheLocalFileSystem = &local;
	{
		HDGateBigFileSystem fs(HDPacks::Units);
		fs.loadBigFilesFromDirectory(AsciiString(""), AsciiString("*.big"), FALSE, FALSE);
		CHECK(fs.getArchiveFileMap().find(AsciiString("ReforgedUSA.big")) == fs.getArchiveFileMap().end());
		CHECK_EQ(local.opens, 0u); // legacy root art is never opened
		CHECK(fs.loadBigFilesFromDirectory(AsciiString("ZH_Generals\\"), AsciiString("*.big"), FALSE, FALSE));
		CHECK(fs.getArchiveFileMap().find(AsciiString("ReforgedUSA.big")) == fs.getArchiveFileMap().end());
		CHECK_EQ(local.opens, 2u); // ordinary base-game and unrelated mod archives still open
		CHECK(fs.getArchiveFileMap().find(AsciiString("ZH_Generals\\Textures.big")) != fs.getArchiveFileMap().end());
		CHECK(fs.getArchiveFileMap().find(AsciiString("ZH_Generals\\UnrelatedMod.big")) != fs.getArchiveFileMap().end());
	}
	TheLocalFileSystem = saved;
	CHECK_EQ(chdir(previous), 0);
	PosixPath_Forget_All();
	remove((root + "/ReforgedUSA.big").c_str());
	remove((root + "/ZH_Generals/rEfOrGeDuSa.BIG").c_str());
	remove((root + "/ZH_Generals/Textures.big").c_str());
	remove((root + "/ZH_Generals/UnrelatedMod.big").c_str());
	rmdir((root + "/ZH_Generals").c_str()); rmdir(root.c_str());
}

TEST(portrait_archive_requires_explicit_private_mount_and_close_clears_provider)
{
	ensure_memory();
	const std::string root = temp_root("portrait_private_fixture");
	CHECK_EQ(mkdir(root.c_str(), 0700), 0);
	const std::string path = root + "/modernizedimageportraits.big";
	write_hd_gate_big(path, true);
	HDGateLocalFileSystem local;
	LocalFileSystem *saved = TheLocalFileSystem;
	TheLocalFileSystem = &local;
	{
		HDGateBigFileSystem fs(0);
		const unsigned before = local.opens;
		CHECK(!fs.loadBigFilesFromDirectory((root + "/").c_str(), "*.big", TRUE, FALSE));
		CHECK_EQ(local.opens, before); // even a root-level archive copy is never discovered
		CHECK(!fs.hasHDPortraitArchive());
		ArchiveFile *archive = fs.openArchiveFile(path.c_str());
		CHECK(archive != NULL);
		if (archive) fs.mountPortraits(archive, path.c_str());
		CHECK(fs.hasHDPortraitArchive());
		CHECK(!fs.doesFileExist("Data\\INI\\forbidden.ini"));
		CHECK(!fs.doesFileExist("Art\\Textures\\HDPortrait_Synthetic.tga"));
		CHECK(fs.doesFileExist("Art\\Textures\\__modernized_portrait__Synthetic.tga"));
		CHECK(!fs.doesFileExist("__modernized_portrait__Synthetic.dds"));
		File *file = fs.openHDPortraitFile("__modernized_portrait__Synthetic.tga");
		CHECK(file != NULL);
		if (file) { char bytes[4] = {}; CHECK_EQ(file->read(bytes, 3), 3); CHECK_STR(bytes, "abc"); file->close(); }
		FilenameList entries;
		fs.getFileListInDirectory("", "", "*", entries, TRUE);
		CHECK(entries.empty());
		fs.closeArchiveFile(path.c_str());
		CHECK(!fs.hasHDPortraitArchive());
		CHECK(fs.openHDPortraitFile("__modernized_portrait__Synthetic.tga") == NULL);
	}
	TheLocalFileSystem = saved;
	remove(path.c_str()); rmdir(root.c_str());
}

// ArchiveFileSystem's retail texture recognition must use the same language rules
// as the full file system, even though this fixture does not link gameengine.
TEST(retail_archive_languages_match_installed_language_rules)
{
	static const char *const languages[] = {
		"english", "german", "french", "spanish", "italian",
		"korean", "chinese", "brazilian", "polish", "russian"
	};
	for (size_t i = 0; i < sizeof(languages) / sizeof(languages[0]); ++i) {
		CHECK(FileSystem::isRetailLanguage(languages[i]));
		std::string mixed = languages[i];
		for (size_t j = 0; j < mixed.size(); j += 2)
			mixed[j] = (char)(mixed[j] - 'a' + 'A');
		CHECK(FileSystem::isRetailLanguage(mixed.c_str()));
	}
	CHECK(!FileSystem::isRetailLanguage(""));
	CHECK(!FileSystem::isRetailLanguage("turkish"));
	CHECK(!FileSystem::isRetailLanguage("W3DEnglish"));
	CHECK(!FileSystem::isRetailLanguage("englishZH"));
	CHECK(!FileSystem::isRetailLanguage("english.big"));
}

TEST(big_archives_mount_as_windows_mounts_them_on_this_volume)
{
	run_suite(temp_root("test_bigfilesystem"), "default volume");
}

// The archives' names come off the disk and the engine asks for them again in its own spelling
// ("ZH_Generals\\Textures.big", "Patch*.big"), so a case-sensitive volume is where a mismatch would
// show.  A small case-sensitive APFS image holds the farm; the links in it point at the install.
TEST(big_archives_mount_as_windows_mounts_them_on_a_case_sensitive_volume)
{
	game_data();
#if defined(__APPLE__)
	const std::string image_root = temp_root("test_bigfilesystem_image");
	const std::string image = image_root + ".sparseimage";
	const std::string mount = image_root + "_mount";
	mkdir(mount.c_str(), 0777);
	const std::string create = "hdiutil create -quiet -size 16m -type SPARSE -fs 'Case-sensitive APFS' -volname ZHBIG '" + image_root + "' 2>&1";
	const std::string attach = "hdiutil attach -quiet -nobrowse -mountpoint '" + mount + "' '" + image + "' 2>&1";
	if (system(create.c_str()) != 0 || system(attach.c_str()) != 0) {
		printf("  FAILED to create or attach a case-sensitive APFS image at %s; hdiutil is required on macOS\n", mount.c_str());
		CHECK(false);
		remove(image.c_str());
		rmdir(mount.c_str());
		return;
	}
	run_suite(mount + "/root", "case-sensitive APFS image");
	const std::string detach = "hdiutil detach -quiet '" + mount + "' 2>&1";
	if (system(detach.c_str()) != 0) printf("  could not detach %s\n", mount.c_str());
	remove(image.c_str());
	rmdir(mount.c_str());
#else
	printf("  not needed off macOS: the default-volume run is already case-sensitive here\n");
#endif
}
