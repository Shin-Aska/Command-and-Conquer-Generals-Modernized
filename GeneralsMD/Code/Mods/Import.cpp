// SPDX-License-Identifier: GPL-3.0-or-later
#include "Common/ModManager.h"
#include "Common/CommandSetLimits.h"
#include "sha256.h"
#include "Lzma.h"
#include "ZLib/zlib.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Mods {
using ByteSink = std::function<void(const unsigned char *, size_t)>;
void decodeBzip(std::istream &, size_t, size_t, const ByteSink &);

std::string key(std::string s)
{
    for (char &c : s) {
        if (c == '\\') c = '/';
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    }
    return s;
}

bool Mount::contains(const std::string &path) const
{
    const auto name = key(path);
    return loose.count(name) || members.count(name);
}

// Called during scene culling, so compare the W3D names without allocating.
static int upper(char c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : int(c);
}

static bool consumePrefix(const char *&model, const char *prefix)
{
    while (*prefix)
        if (upper(*model++) != *prefix++) return false;
    return true;
}

bool isReduxCloudOverlay(const char *model)
{
    return model && consumePrefix(model, "BLOOMBOX") && !*model;
}

// Exact W3D model names for the six ocean and six inland planes, day and night.
bool isReduxWaterOverlay(const char *model)
{
    if (!model) return false;
    const char *prefix;
    switch (*model) {
        case 'O': case 'o': prefix = "OCNWATRREF"; break;
        case 'W': case 'w': prefix = "WATERREFLECT"; break;
        default: return false;
    }
    if (!consumePrefix(model, prefix)) return false;
    if (!*model) return true;
    if (*model++ != '_' || !*model) return false;
    switch (upper(*model++)) {
        case 'N': return !*model;
        case 'S': case 'L': case 'M': case 'B': case 'H':
            return !*model || (upper(*model) == 'N' && !model[1]);
        default: return false;
    }
}

// These planes cover the map. They never need a generated ground shadow,
// even when the player keeps the mod's original cloud and water effects.
bool Mount::suppressPropShadow(const char *model) const
{
    return reduxArt && (isReduxCloudOverlay(model) || isReduxWaterOverlay(model));
}

// The water obstacle pass reads template names on the logic side, before
// the renderer has selected a day/night model for each plane.
bool isReduxWaterPlane(const char *objectTemplate)
{
    if (!objectTemplate) return false;
    std::string_view name(objectTemplate);
    if (name.substr(0, 5) == "Ocean") name.remove_prefix(5);
    constexpr std::string_view base = "WaterReflectionPlane";
    if (name.substr(0, base.size()) != base) return false;
    name.remove_prefix(base.size());
    return name.empty() || name == "Small" || name == "Long" || name == "Medium" ||
           name == "Big" || name == "Huge";
}

bool Mount::hasTexture(const std::string &filename, const std::string &language) const
{
    // Mapped images name the TGA even when the mod ships only its DDS.
    const auto name = key(filename);
    const auto dot = name.rfind('.');
    if (dot == name.npos || (name.substr(dot) != ".tga" && name.substr(dot) != ".dds")) return false;
    const auto texture = "art/textures/" + name.substr(0,dot);
    const auto localized = "data/" + key(language) + "/" + texture;
    return contains(texture + ".dds") || contains(texture + ".tga") ||
           contains(localized + ".dds") || contains(localized + ".tga");
}

bool matches(const std::string &name, const std::string &pattern)
{
    size_t i=0, j=0, star=std::string::npos, retry=0;
    while (i<name.size()) {
        if (j<pattern.size() && (pattern[j]=='?' || name[i]==pattern[j])) { ++i; ++j; }
        else if (j<pattern.size() && pattern[j]=='*') { star=j++; retry=i; }
        else if (star!=std::string::npos) { j=star+1; i=++retry; }
        else return false;
    }
    return pattern.find_first_not_of('*',j)==std::string::npos;
}

bool protectedAsset(const std::string &s)
{
    return s == "window/menus/optionsmenu.wnd" || s == "window/menus/optionsmenuclassic.wnd" ||
           s == "window/menus/mainmenu.wnd" || s == "data/patch.str";
}

namespace {
constexpr uint64_t GiB = 1024ull * 1024 * 1024;
constexpr size_t MaxFiles = 100000;
using Bytes = std::vector<unsigned char>;

void require(bool ok, const char *what = "Truncated or damaged mod package.")
{
    if (!ok) throw std::runtime_error(what);
}

void poll(const Progress *p)
{
    if (p && p->cancel) throw std::runtime_error("Import cancelled.");
}

uint32_t le16(const unsigned char *p) { return p[0] | (p[1] << 8); }
uint32_t le32(const unsigned char *p) { return le16(p) | (le16(p + 2) << 16); }
uint32_t be32(const unsigned char *p)
{
    return (uint32_t(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
}

Bytes read(std::istream &in, uint64_t offset, size_t size)
{
    Bytes data(size);
    require(bool(in.seekg(offset)));
    if (size) require(bool(in.read(reinterpret_cast<char *>(data.data()), size)));
    return data;
}

std::string safe(std::string path)
{
    std::replace(path.begin(), path.end(), '\\', '/');
    require(!path.empty() && path.size() <= 240 && path.back() != '/', "Invalid game path.");
    for (unsigned char b : path)
        require(b >= 32 && b != 127 && !std::strchr(":*?\"<>|", b), "Unsafe game filename.");
    std::istringstream parts(key(path));
    std::string part;
    while (std::getline(parts, part, '/')) {
        require(!part.empty() && part.back() != ' ' && part.back() != '.', "Unsafe path in mod.");
        std::string stem = part.substr(0, part.find('.'));
        require(stem != "aux" && stem != "prn" && stem != "nul" && stem != "con" &&
            !(stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0)
              && stem[3] >= '0' && stem[3] <= '9'), "Reserved device name in mod.");
    }
    return path;
}

std::string ext(const std::string &s)
{
    size_t dot = s.rfind('.');
    return dot == std::string::npos ? "" : key(s.substr(dot));
}

bool archive(const std::string &name)
{
    auto e = ext(name);
    return e == ".big" || e == ".gib" || e == ".pak" || e == ".tdr";
}

bool dataFile(const std::string &file)
{
    if (archive(file)) return true;
    static const std::set<std::string> allowed = {
        ".ini", ".inc", ".csf", ".str", ".map", ".tga", ".dds", ".bmp", ".jpg", ".png",
        ".wnd", ".w3d", ".wav", ".mp3", ".bik", ".scb", ".ani", ".cur", ".txt", ".srt", ".vpt"
    };
    std::string name = key(file);
    auto root = name.substr(0, name.find('/'));
    if (root != "data" && root != "maps" && root != "art" && root != "window" && root != "audio")
        return false;
    return allowed.count(ext(name)) && name.find("lnchr/") == std::string::npos && !protectedAsset(name);
}

void regular(const fs::path &file)
{
    auto type = fs::symlink_status(file);
    require(fs::is_regular_file(type) || fs::is_directory(type), "Links and devices cannot be imported.");
#ifdef _WIN32
    require(!(GetFileAttributesW(file.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT),
            "Junctions and links cannot be imported.");
#endif
}

void copy(std::istream &in, uint64_t bytes, const ByteSink &sink)
{
    std::array<unsigned char, 32768> buffer;
    while (bytes) {
        auto count = size_t(std::min<uint64_t>(bytes, buffer.size()));
        require(bool(in.read(reinterpret_cast<char *>(buffer.data()), count)));
        sink(buffer.data(), count);
        bytes -= count;
    }
}

// Never let the compressed input choose the size of an allocation.
void inflateData(std::istream &in, size_t packed, size_t expected, bool raw, const ByteSink &write)
{
    std::array<unsigned char, 32768> input, output;
    z_stream stream{};
    require(inflateInit2(&stream, raw ? -15 : 15) == Z_OK);
    struct Cleanup { z_stream *s; ~Cleanup() { inflateEnd(s); } } cleanup{&stream};
    for (;;) {
        if (stream.avail_in == 0 && packed) {
            size_t n = std::min(input.size(), packed);
            require(bool(in.read(reinterpret_cast<char *>(input.data()), n)));
            stream.next_in = input.data();
            stream.avail_in = unsigned(n);
            packed -= n;
        }
        stream.next_out = output.data();
        stream.avail_out = unsigned(output.size());
        int result = inflate(&stream, Z_NO_FLUSH);
        size_t got = output.size() - stream.avail_out;
        require(got <= expected, "Invalid decompressed file size.");
        if (got) write(output.data(), got);
        expected -= got;
        if (result == Z_STREAM_END) {
            require(!expected && !packed && !stream.avail_in, "Incomplete deflate stream.");
            return;
        }
        require(result == Z_OK && (got || (packed && !stream.avail_in)), "Damaged deflate stream.");
    }
}

struct Writer {
    fs::path root;
    Progress &progress;
    std::set<std::string> seen;
    uint64_t total = 0;

    void put(const std::string &name, uint64_t size, const std::function<void(const ByteSink &)> &produce)
    {
        poll(&progress);
        require(size < 2*GiB && (total += size) <= 6*GiB && seen.size() < MaxFiles, "Mod is too large.");
        require(seen.insert(key(name)).second, "Duplicate filename or ambiguous case in mod.");
        auto path = root / fs::u8path(safe(name));
        fs::create_directories(path.parent_path());
        require(!fs::exists(path), "Two game paths resolve to the same file.");
        require(fs::space(root).available >= size, "Not enough free space for this mod.");
        std::ofstream out(path, std::ios::binary);
        require(bool(out), "Cannot create the staged file.");
        produce([&](const unsigned char *bytes, size_t n) {
            poll(&progress);
            require(n <= size);
            require(bool(out.write(reinterpret_cast<const char *>(bytes), n)), "Cannot write mod files.");
            size -= n;
            progress.bytes += n;
        });
        out.close();
        require(!size && bool(out), "Incomplete mod file.");
    }
};

struct Entry {
    std::string name;
    uint64_t size = 0, packed = 0, offset = 0;
    unsigned method = 0, checksum = 0;
};

// Strip one enclosing mod directory, but never flatten unrelated packages.
std::string prefix(const std::vector<Entry> &files)
{
    std::string result;
    bool found = false;
    for (const auto &item : files) {
        std::string lower = key(item.name);
        size_t pos = 0;
        while (pos < lower.size()) {
            auto rest = lower.substr(pos);
            if (archive(rest) ? rest.find('/') == rest.npos : dataFile(rest)) {
                auto dir = lower.substr(0,pos);
                require(!found || result == dir, "Multiple mod roots. Select a single mod folder.");
                result = dir;
                found = true;
                break;
            }
            auto slash = lower.find('/',pos);
            if (slash == lower.npos) break;
            pos = slash+1;
        }
    }
    return result;
}

uint64_t le64(const unsigned char *p)
{
    return le32(p) | (uint64_t(le32(p+4)) << 32);
}

// Inno 6.7 Unicode, single data slice, default compression. Metadata blocks
// use CRC-protected pages. Do not treat other record layouts as interchangeable.
Bytes innoTable(std::istream &input, uint64_t &at)
{
    auto h = read(input,at,13);
    uint64_t length = le64(h.data()+4);
    require(le32(h.data())==crc32(0,h.data()+4,9) && h[12]==1 && length <= 16*1024*1024);
    auto packed = read(input,at+13,size_t(length));
    at += 13 + length;
    Bytes raw;
    for (size_t pos=0; pos<packed.size(); pos+=4100) {
        size_t n = std::min<size_t>(4100,packed.size()-pos);
        require(n > 4 && le32(&packed[pos])==crc32(0,&packed[pos+4],unsigned(n-4)),
                "Inno metadata checksum mismatch.");
        raw.insert(raw.end(),packed.begin()+pos+4,packed.begin()+pos+n);
    }
    return unpackHeader(raw.data(),raw.size());
}

void inno(std::ifstream &input, std::string_view stub, Writer &dest)
{
    const char *unsupported = "Unsupported installer. Choose an extracted mod folder.";
    const auto loader = stub.find("rDlPtS");
    require(loader!=stub.npos && loader+56<=stub.size(),unsupported);
    auto p = reinterpret_cast<const unsigned char *>(stub.data()+loader);
    uint64_t metadata = le64(p+40), start = le64(p+48);
    require(start < metadata && metadata < 4*GiB,unsupported);
    auto head = read(input,metadata,117);
    const char format[] = "Inno Setup Setup Data (6.7.0)";
    require(!std::memcmp(head.data(),format,sizeof(format)),unsupported);
    metadata += head.size();
    auto info = innoTable(input,metadata);
    auto locations = innoTable(input,metadata);
    constexpr size_t record = 89;
    require(!locations.empty() && locations.size()%record==0 && locations.size()/record<=MaxFiles,unsupported);
    // Counted UTF-16 destinations with the file location index in the fixed
    // record tail. Accept the simple {app} destinations with no optional fields.
    std::map<unsigned,std::string> names;
    for (size_t k=4; k+113 < info.size(); ++k) {
        auto *s = info.data()+k;
        if (s[0]!='{' || s[1]) continue;
        auto length = le32(s-4);
        if (length<14 || length>500 || length%2 || k+length+113>info.size()) continue;
        std::string name;
        for (unsigned i=0; i<length && s[i]>=32 && s[i]<127 && !s[i+1]; i+=2)
            name += char(s[i]);
        if (name.size()*2!=length || name.compare(0,6,"{app}\\")!=0) continue;
        auto index = le32(s+length+109);
        if (index >= locations.size()/record) continue;
        name = name.substr(6);
        if (!archive(name) && !dataFile(name) && !dataFile(name.substr(name.find('\\')+1))) continue;
        require(names.emplace(index,safe(name)).second,unsupported);
    }
    std::vector<Entry> files;
    for (auto &item : names) files.push_back({item.second});
    require(!files.empty(),unsupported);
    auto root = prefix(files);
    auto signature = read(input,start,5);
    require(!std::memcmp(signature.data(),"zlb\x1a",4),unsupported);
    SolidStream stream(input,signature[4]);
    for (const auto &item : names) {
        if (key(item.second).compare(0,root.size(),root)) continue;
        auto name = item.second.substr(root.size());
        if (!dataFile(name)) continue;
        auto *location = locations.data()+item.first*record;
        require(!le64(location) && !le64(location+8) && location[88]==16,unsupported);
        uint64_t offset = le64(location+16), size = le64(location+24);
        require(offset <= 6*GiB && size < 2*GiB);
        stream.until(offset,[&](const unsigned char *,size_t){poll(&dest.progress);});
        dest.put(name,size,[&](const ByteSink &sink) {
            Sha256 sha;
            stream.until(offset+size,[&](const unsigned char *data, size_t n) {
                sha.Update(data,n);
                sink(data,n);
            });
            unsigned char digest[32];
            sha.Final(digest);
            require(!std::memcmp(digest,location+40,sizeof(digest)), "Inno content checksum mismatch.");
        });
    }
}

void installer(const fs::path &file, Writer &dest)
{
    std::ifstream input(file, std::ios::binary);
    const auto size = fs::file_size(file);
    auto header = read(input, 0, size_t(std::min<uint64_t>(size, 4*1024*1024)));
    std::string_view view(reinterpret_cast<char *>(header.data()), header.size());
    if (view.find("Inno Setup Setup Data") != view.npos || view.find("Inno Setup") != view.npos)
        return inno(input,view,dest);
    auto offset = view.find("wwgT");
    require(view.substr(0,2) == "MZ" && offset != view.npos && view.find("www.clickteam.com") != view.npos,
            "Unknown installer. Import an extracted data folder instead.");
    offset += 6;
    Bytes table;
    for (;;) {
        require(offset + 8 <= view.size());
        auto *p = header.data() + offset;
        auto length = le32(p + 4);
        offset += 8;
        require(length <= view.size() - offset);
        if (le16(p) == 0x143a) {
            require(length > 5 && p[12] == 1 && le32(p+8) <= 8*1024*1024);
            input.seekg(offset + 5);
            inflateData(input, length - 5, le32(p+8), false,
                [&](const unsigned char *b, size_t n){ table.insert(table.end(), b, b+n); });
            offset += length;
            break;
        }
        offset += length;
    }
    require(offset + 12 <= view.size() && le16(header.data()+offset) == 0x7f7f && table.size() >= 4);
    offset += 12;
    const unsigned count = le32(table.data());
    require(count && count <= MaxFiles);
    size_t at = 4;
    for (unsigned i = 0; i < count; ++i) {
        require(at + 4 <= table.size());
        const auto *record = table.data() + at;
        const size_t length = le32(record);
        require(length > 40 && length <= table.size() - at);
        at += length;
        // Clickteam 0x143a records may have version/language data and three
        // FILETIMEs between the fixed header and the filename.
        size_t prefix = 40;
        if (record[8] & 0x06) prefix += 20;
        if (record[8] & 0x08) prefix += 24;
        require(length > prefix);
        auto *end = std::find(record + prefix, record + length, 0);
        require(end != record + length);
        auto name = safe(std::string(record + prefix, end));
        if (!dataFile(name)) continue;
        uint64_t start = offset + uint64_t(le32(record+28));
        unsigned unpacked = le32(record+24), packed = le32(record+32);
        require(packed && start + packed <= size);
        dest.put(name, unpacked, [&](const ByteSink &sink) {
            input.seekg(start);
            int mode = input.get();
            if (mode == 2) decodeBzip(input, packed-1, unpacked, sink);
            else if (mode == 1) inflateData(input, packed-1, unpacked, false, sink);
            else if (!mode && packed-1 == unpacked) copy(input, unpacked, sink);
            else throw std::runtime_error("Unsupported Clickteam compression.");
        });
    }
}


void zip(const fs::path &file, Writer &dest)
{
    std::ifstream input(file, std::ios::binary);
    const uint64_t size = fs::file_size(file);
    auto tail = read(input, size > 65557 ? size-65557 : 0, size_t(std::min<uint64_t>(size,65557)));
    require(tail.size() >= 22);
    size_t at = tail.size()-22;
    while (at && le32(&tail[at]) != 0x06054b50) --at;
    const auto *end = &tail[at];
    require(le32(end) == 0x06054b50 && at + 22 + le16(end+20) == tail.size() && le32(end+4) == 0 &&
            le16(end+8) == le16(end+10) && le16(end+10) < 65535, "Unsupported or damaged ZIP.");
    const uint64_t directory = le32(end+16);
    uint64_t pos = directory;
    require(pos + le32(end+12) == size-tail.size()+at);
    std::vector<Entry> files;
    size_t installers = 0;
    for (unsigned i = 0; i < le16(end+10); ++i) {
        auto h = read(input, pos, 46);
        require(le32(h.data()) == 0x02014b50 && !(h[8]&1) && (h[41]&0xf0) != 0xa0,
                "Encrypted ZIPs and links cannot be imported.");
        unsigned n = le16(&h[28]);
        require(n && n <= 240);
        auto bytes = read(input, pos+46,n);
        pos += 46 + n + le16(&h[30]) + le16(&h[32]);
        std::string name(bytes.begin(),bytes.end());
        bool dir = name.back() == '/';
        if (dir) name.pop_back();
        name = safe(name);
        if (dir) continue;
        if (ext(name) == ".exe") ++installers;
        files.push_back({name,le32(&h[24]),le32(&h[20]),le32(&h[42]),le16(&h[10]),le32(&h[16])});
    }
    require(pos == directory + le32(end+12));
    std::string root = prefix(files);
    bool gameData = false;
    for (const auto &f : files)
        if (key(f.name).compare(0,root.size(),root)==0 && dataFile(f.name.substr(root.size()))) gameData = true;
    for (const auto &f : files) {
        bool wrapped = !gameData && ext(f.name) == ".exe";
        if (wrapped) require(installers == 1, "Choose a single installer.");
        if (!wrapped && (key(f.name).compare(0,root.size(),root) || !dataFile(f.name.substr(root.size())))) continue;
        auto h = read(input,f.offset,30);
        require(le32(h.data()) == 0x04034b50 && le16(&h[8]) == f.method && !(h[6]&1));
        uint64_t start = f.offset + 30 + le16(&h[26]) + le16(&h[28]);
        require(start + f.packed <= directory);
        input.seekg(start);
        dest.put(wrapped ? ".installer-data" : f.name.substr(root.size()), f.size, [&](const ByteSink &sink) {
            unsigned sum = 0;
            auto verify = [&](const unsigned char *b, size_t n) {
                sum = unsigned(crc32(sum,b,unsigned(n)));
                sink(b,n);
            };
            if (f.method == 0 && f.packed == f.size) copy(input,f.size,verify);
            else if (f.method == 8) inflateData(input,f.packed,f.size,true,verify);
            else throw std::runtime_error("ZIP compression must be stored or deflate.");
            require(sum == f.checksum,"ZIP checksum mismatch.");
        });
        if (wrapped) {
            auto path = dest.root / ".installer-data";
            installer(path,dest);
            fs::remove(path);
        }
    }
}

std::vector<Entry> listing(const fs::path &root, Progress *progress)
{
    std::vector<Entry> files;
    regular(root);
    for (const auto &entry : fs::recursive_directory_iterator(root)) {
        poll(progress);
        regular(entry.path());
        if (entry.is_directory()) continue;
        require(files.size() < MaxFiles, "Too many files in mod.");
        files.push_back({safe(entry.path().lexically_relative(root).generic_u8string()), entry.file_size()});
    }
    return files;
}

void checkCommandSlots(std::ifstream &file, uint64_t offset, uint64_t size, Mount &result)
{
    require(size <= 16*1024*1024, "Command set too large.");
    auto bytes = read(file,offset,size);
    std::istringstream lines(std::string(bytes.begin(),bytes.end()));
    std::string line;
    int largest = 0;
    while (std::getline(lines,line)) {
        int slot;
        char equals;
        std::istringstream fields(line);
        if (fields >> slot >> equals && equals == '=') largest = std::max(largest,slot);
    }
    if (largest > MAX_COMMANDS_PER_SET)
        result.blocker = "Uses command slot " + std::to_string(largest) + ". This engine supports " +
                         std::to_string(MAX_COMMANDS_PER_SET) + " slots.";
}

bool rebornIni(const std::string &name)
{
    // Limit translation to files that use the Reborn dialect. Preserve other
    // INIs, including the complete CommandSet.ini, exactly as imported.
    static const std::set<std::string> tables = {
        "data/ini/campaign.ini", "data/ini/challengemode.ini", "data/ini/commandbutton.ini",
        "data/ini/gamedata.ini", "data/ini/ingameui.ini", "data/ini/locomotor.ini",
        "data/ini/mouse.ini", "data/ini/objectcreationlist.ini", "data/ini/particlesystem.ini",
        "data/ini/playertemplate.ini", "data/ini/upgrade.ini", "data/ini/weapon.ini"
    };
    return ext(name) == ".ini" && (name.find("data/ini/object/") == 0 ||
           name.find("data/ini/mappedimages/") == 0 || tables.count(name) ||
           matches(name,"data/*/commandmap.ini"));
}

// Read the winning definitions only at launch. Keep the original files and their digest intact.
void collectIni(Mount &result, const std::string &name, std::ifstream &file, uint64_t start,
                uint64_t length, uint64_t &bytes)
{
    require(length <= 16*1024*1024 && (bytes += length) <= 64*1024*1024, "Reborn INI data too large.");
    auto raw = read(file,start,length);
    result.adapted[name].assign(raw.begin(),raw.end());
}

bool modelFile(const std::string &path)
{
    return path.size() > 12 && path.size() <= 27 && path.compare(0,8,"art/w3d/") == 0 &&
           path.compare(path.size()-4,4,".w3d") == 0 && path.find('/',8) == path.npos;
}

// Bound optional artwork inspection, including for a catalog preview. A
// decorative two-triangle surface is normally about 2 KiB.
struct WaterScan {
    bool preview;
    unsigned remaining = 4096;
    static constexpr unsigned maxBytes = 8192;

    void add(Mount &result, const std::string &name, std::ifstream &file, uint64_t offset, uint64_t size)
    {
        const auto model = name.substr(8,name.size()-12);
        if (remaining && size && size <= maxBytes) {
            --remaining;
            result.indexWaterModel(model,read(file,offset,size));
        } else result.waterModels.erase(model);
    }
};

void indexArchive(std::ifstream &file, uint64_t size, Mount &result, uint64_t *iniBytes, WaterScan &water)
{
    auto h = read(file,0,16);
    bool reborn = !std::memcmp(h.data(),"BIGR",4);
    require(reborn || !std::memcmp(h.data(),"BIGF",4), "Unsupported archive signature.");
    require(le32(&h[4]) == size, "Invalid BIG file size.");
    unsigned entries = be32(&h[8]);
    require(entries && entries <= MaxFiles && result.entries + entries <= 500000, "Invalid archive count.");
    result.entries += entries;
    uint64_t first = size;
    std::set<std::string> paths;
    struct Member { std::string name; uint64_t offset, length; };
    std::vector<Member> definitions, models;
    uint64_t commandOffset = 0, commandSize = 0;
    for (unsigned i=0; i<entries; ++i) {
        unsigned char record[8];
        require(bool(file.read(reinterpret_cast<char *>(record),8)));
        uint64_t start = be32(record), length = be32(record+4);
        require(start + length <= size);
        if (length) first = std::min(first,start);
        char path[241];
        require(bool(file.getline(path,sizeof(path),'\0')));
        auto name = key(safe(path));
        if (!water.preview && name == "data/ini/commandset.ini" && !result.members.count(name)) {
            commandOffset = start;
            commandSize = length;
        }
        if (iniBytes && rebornIni(name) && !result.members.count(name) && !result.loose.count(name))
            definitions.push_back({name,start,length});
        if (!protectedAsset(name) && result.members.emplace(name,result.archives.size()).second &&
            modelFile(name) && length <= WaterScan::maxBytes && !result.loose.count(name))
            models.push_back({name,start,length});
        require(paths.insert(name).second, "Duplicate path within a BIG archive.");
    }
    require(uint64_t(file.tellg()) <= first, "Archive directory overlaps data.");
    for (const auto &model : models)
        water.add(result,model.name,file,model.offset,model.length);
    for (const auto &ini : definitions)
        collectIni(result,ini.name,file,ini.offset,ini.length,*iniBytes);
    if (commandSize && !result.loose.count("data/ini/commandset.ini"))
        checkCommandSlots(file,commandOffset,commandSize,result);
}

std::string hash(Sha256 &sha)
{
    unsigned char digest[32];
    char hex[65];
    sha.Final(digest);
    Sha256::Hex(digest,hex);
    return hex;
}
} // namespace

void extract(const fs::path &file, const fs::path &staging, Progress &progress)
{
    Writer dest{staging,progress,{}};
    regular(file);
    if (fs::is_directory(file)) {
        auto files = listing(file,&progress);
        auto root = prefix(files);
        for (const auto &f : files) {
            if (key(f.name).compare(0,root.size(),root)) continue;
            auto relative = f.name.substr(root.size());
            if (!dataFile(relative)) continue;
            dest.put(relative,f.size,[&](const ByteSink &sink) {
                std::ifstream in(file / fs::u8path(f.name),std::ios::binary);
                copy(in,f.size,sink);
            });
        }
    } else {
        std::ifstream stream(file,std::ios::binary);
        auto h = read(stream,0,4);
        if (le32(h.data()) == 0x04034b50) zip(file,dest);
        else if (le16(h.data()) == 0x5a4d) installer(file,dest);
        else if (archive(file.filename().u8string())) {
            auto size = fs::file_size(file);
            stream.seekg(0);
            dest.put(file.filename().u8string(),size,[&](const ByteSink &sink){ copy(stream,size,sink); });
        } else throw std::runtime_error("Choose a ZIP, supported installer, BIG archive or folder.");
    }
}

static Mount inspectFiles(const fs::path &root, Progress *progress, bool forLaunch, bool preview)
{
    Mount result;
    WaterScan water{preview};
    auto files = listing(root,progress);
    std::sort(files.begin(),files.end(),[](const Entry &a, const Entry &b){return key(a.name) < key(b.name);});
    Sha256 digest;
    const bool reborn = forLaunch && std::any_of(files.begin(),files.end(),[](const Entry &entry) {
        return key(entry.name) == "rebornomega_data.pak";
    });
    uint64_t iniBytes = 0, total = 0;
    for (const auto &item : files) {
        std::string name = key(item.name);
        require(dataFile(name) && item.size < 2*GiB && (total += item.size) <= 6*GiB, "Invalid mod content.");
        if (preview && !archive(name) && !modelFile(name)) continue;
        auto path = root / fs::u8path(item.name);
        std::ifstream input(path,std::ios::binary);
        require(bool(input), "Cannot read mod content.");
        if (archive(name)) {
            indexArchive(input,item.size,result,reborn ? &iniBytes : nullptr,water);
            input.seekg(0);
            result.archives.push_back(path.string());
            if (name == "!shw_ini.gib") result.title = "ShockWave 1.201";
            if (name == "!rotr_ini.gib") result.title = "Rise of the Reds 1.85";
            if (name == "rebornomega_data.pak") result.title = "Reborn Omega";
            if (name == "00_ccrardxart.gib" || name == "00_cctdrdxart.tdr") result.reduxArt = true;
        } else {
            require(result.loose.emplace(name,path.string()).second, "Ambiguous loose files.");
            if (modelFile(name)) {
                water.add(result,name,input,0,item.size);
                input.seekg(0);
            }
            if (reborn && rebornIni(name)) {
                collectIni(result,name,input,0,item.size,iniBytes);
                input.seekg(0);
            }
            if (name == "data/ini/commandset.ini") {
                // A loose file supersedes any command set from an archive.
                result.blocker.clear();
                checkCommandSlots(input,0,item.size,result);
                input.seekg(0);
            }
        }
        if (preview) continue;
        Sha256 file;
        copy(input,item.size,[&](const unsigned char *data,size_t count) {
            poll(progress);
            file.Update(data,count);
        });
        digest.Update(name.c_str(),name.size()+1);
        auto hex = hash(file);
        digest.Update(hex.data(),hex.size());
    }
    require(!files.empty(), "No game files found. Choose a mod data folder or supported installer.");
    if (reborn) {
        // Reborn's cash multiplier and power-limit lists are populated by its
        // executable. They overlap the native Advanced button and show "Entry".
        result.members.erase("window/menus/skirmishgameoptionsmenu.wnd");
        adaptReborn(result.adapted);
    }
    if (!preview) result.digest = hash(digest);
    return result;
}

Mount inspect(const fs::path &root, Progress *progress, bool forLaunch)
{
    return inspectFiles(root,progress,forLaunch,false);
}

WaterOverlay inspectWater(const fs::path &root)
{
    // The Mods page needs the winning art files, not a full second content hash.
    return inspectFiles(root,nullptr,false,true).waterSummary();
}
} // namespace Mods
