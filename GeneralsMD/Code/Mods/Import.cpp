// SPDX-License-Identifier: GPL-3.0-or-later
#include "Package.h"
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
#else
#include <iconv.h>
#endif

namespace Mods {
using namespace Package;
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

// CWC places these open fortifications directly on campaign maps. Their
// firing stations come from the model, which is bound after map placement.
bool Mount::deferGarrisonStations(const char *objectTemplate) const
{
    if (family != ModFamily::ColdWarCrisis || priority != FilePriority::Mod || !objectTemplate) return false;
    const auto name = key(objectTemplate);
    return name == "cwcusfortm2" || name == "cwcusfortmortar" || name == "cwcusforttow";
}

// Drop only the separator in the four overlong damaged wheel names. A
// shorter name is used only if the exported W3D can be renamed consistently.
static const char *reduxWheel(std::string_view name)
{
    if (name == "sovradarjmr_w01d") return "sovradarjmrw01d";
    if (name == "sovradarjmr_w02d") return "sovradarjmrw02d";
    if (name == "tvmicrwavtnk_w1d") return "tvmicrwavtnkw1d";
    if (name == "tvmicrwavtnk_w2d") return "tvmicrwavtnkw2d";
    return nullptr;
}

std::string Mount::modelAlias(const char *lowerName) const
{
    if (!lowerName) return {};
    const std::string_view name(lowerName);
    const auto dot = name.find('.');
    const auto model = name.substr(0,dot);
    if (reduxArt && dot == name.npos) {
        if (const auto *alias = reduxWheel(model))
            if (adapted.count(std::string("art/w3d/")+alias+".w3d")) return alias;
    }
    if (dot != name.npos && name.substr(dot+1) != model) return {};

    // CivilianHighrise01 and 02 name snow variants that retail never shipped.
    // Keep the rest of the state, including garrison animations and collapse.
    const auto base = model.substr(0,8);
    if (base == "cbhigh01" || base == "cbhigh02") {
        static constexpr struct { std::string_view snow, normal; } states[] = {
            {"_s",""}, {"_ds","_d"}, {"_es","_e"}, {"_rs","_r"}, {"_sg","_g"}, {"_dsg","_dg"},
            {"_sn","_n"}, {"_dsn","_dn"}, {"_esn","_en"}, {"_rsn","_rn"}, {"_sng","_ng"}, {"_dsng","_dng"}
        };
        for (const auto &state : states) {
            if (model.substr(base.size()) != state.snow) continue;
            if (contains("art/w3d/"+std::string(model)+".w3d")) return {};
            const auto target = std::string(base)+std::string(state.normal);
            return dot == name.npos ? target : target+"."+target;
        }
    }
    if (family != ModFamily::Contra && family != ModFamily::OperationFirestorm) return {};
    // A model and its embedded animation must agree. Firestorm's laser dozer
    // uses the retail construction animation. Its absent multicopter has the
    // same footprint as its Hellhound, which also has a damaged animation.
    // Some targets come from retail. The renderer also checks the complete
    // mounted file system before applying any substitution.
    enum class Source { Mod, Retail, StaticModel };
    static const struct { ModFamily family; const char *from, *to; Source source = Source::Mod; } aliases[] = {
        {ModFamily::Contra, "abppatriot_ds", "abppatriot_sd"},
        {ModFamily::Contra, "ubsalvf_sn", "ubsalvf_ns"},
        {ModFamily::Contra, "ubsalvf_snd", "ubsalvf_nsd"},
        {ModFamily::Contra, "ubsalvf_sne", "ubsalvf_nse"},
        {ModFamily::OperationFirestorm, "bwtest", "avconstdoz_a", Source::Retail},
        {ModFamily::OperationFirestorm, "nvmig31", "nvmig", Source::Retail},
        {ModFamily::OperationFirestorm, "nvmig31_d", "nvmig_d", Source::Retail},
        {ModFamily::OperationFirestorm, "nvbunkerplane", "nvcargopln"},
        {ModFamily::OperationFirestorm, "nvbunkerplane_d", "nvcargopln_d"},
        {ModFamily::OperationFirestorm, "nvbunkerpln_d1", "nvcargopln_d1"},
        {ModFamily::OperationFirestorm, "12cbrng", "nvbtmstr"},
        {ModFamily::OperationFirestorm, "12cbrngd", "nvbtmstr_d"},
        {ModFamily::OperationFirestorm, "12cbrnge", "nvbtmstr_d"},
        {ModFamily::OperationFirestorm, "uvsu24_a", "uvsu24", Source::StaticModel},
        {ModFamily::OperationFirestorm, "uvs24d_a", "uvsu24_d", Source::StaticModel},
        {ModFamily::OperationFirestorm, "uvs24d", "uvsu24_d", Source::StaticModel},
        {ModFamily::OperationFirestorm, "nvmulticopter", "nvhellhound"},
        {ModFamily::OperationFirestorm, "nvmulticopter_d", "nvhellhound_d"}
    };
    // The supplied Su-24 already includes its wings. The absent extra wing
    // draw and the animations for the separate, moving-wing set are optional.
    if (family == ModFamily::OperationFirestorm && name == "uvsu24w" &&
        !contains("art/w3d/uvsu24w.w3d") && contains("art/w3d/uvsu24.w3d")) return "none";
    for (const auto &alias : aliases) {
        if (family != alias.family || model != alias.from) continue;
        if (contains(std::string("art/w3d/")+alias.from+".w3d") ||
            (alias.source != Source::Retail && !contains(std::string("art/w3d/")+alias.to+".w3d"))) return {};
        if (dot == name.npos) return alias.to;
        if (alias.source == Source::StaticModel) return "none";
        return std::string(alias.to)+"."+alias.to;
    }
    return {};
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

const char *bigMemberPath(const char *archive, const char *path)
{
    // Zero Hour Escalated uses a single backslash to denote the virtual
    // Data root. Keep the exception local to those BIGs and retain all
    // normal path, duplicate and protected-asset checks on the result.
    if (path[0] != '\\' || key(path+1).compare(0,5,"data/") || path[5] != '\\') return path;
    auto name = key(archive);
    name.erase(0,name.rfind('/')+1);
    if (name == "!!!soundeffects.big" ||
        (name.compare(0,6,"!!!zhe") == 0 && name.compare(name.size()-4,4,".big") == 0)) return path+1;
    return path;
}

std::string Package::safe(std::string path)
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

namespace {
uint32_t be32(const unsigned char *p)
{
    return (uint32_t(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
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

} // namespace

void Package::copy(std::istream &in, uint64_t bytes, const ByteSink &sink)
{
    std::array<unsigned char, 32768> buffer;
    while (bytes) {
        auto count = size_t(std::min<uint64_t>(bytes, buffer.size()));
        require(bool(in.read(reinterpret_cast<char *>(buffer.data()), count)));
        sink(buffer.data(), count);
        bytes -= count;
    }
}

namespace {
// Never let the compressed input choose the size of an allocation.
void inflateData(std::istream &in, size_t packed, size_t expected, bool raw, const ByteSink &write)
{
    std::array<unsigned char, 32768+1> input;
    std::array<unsigned char, 32768> output;
    z_stream stream{};
    require(inflateInit2(&stream, raw ? -15 : 15) == Z_OK);
    struct Cleanup { z_stream *s; ~Cleanup() { inflateEnd(s); } } cleanup{&stream};
    for (;;) {
        if (stream.avail_in == 0 && packed) {
            size_t n = std::min(input.size()-1, packed);
            require(bool(in.read(reinterpret_cast<char *>(input.data()), n)));
            packed -= n;
            // The bundled inflater can look one byte beyond the final Huffman
            // code of a raw ZIP stream. It must return that byte unused.
            if (raw && !packed) input[n++]=0;
            stream.next_in = input.data();
            stream.avail_in = unsigned(n);
        }
        stream.next_out = output.data();
        stream.avail_out = unsigned(output.size());
        int result = inflate(&stream, Z_NO_FLUSH);
        size_t got = output.size() - stream.avail_out;
        require(got <= expected, "Invalid decompressed file size.");
        if (got) write(output.data(), got);
        expected -= got;
        if (result == Z_STREAM_END) {
            require(!expected && !packed && stream.avail_in==unsigned(raw), "Incomplete deflate stream.");
            return;
        }
        require(result == Z_OK && (got || (packed && !stream.avail_in)), "Damaged deflate stream.");
    }
}

} // namespace

void Package::Writer::put(const std::string &name, uint64_t size, const std::function<void(const ByteSink &)> &produce)
{
    poll(progress);
    require(seen.size() < MaxFiles, "Too many files in mod.");
    total = checkedPackageSize(total,size);
    require(seen.insert(key(name)).second, "Duplicate filename or ambiguous case in mod.");
    auto path = root / fs::u8path(safe(name));
    fs::create_directories(path.parent_path());
    require(!fs::exists(path), "Two game paths resolve to the same file.");
    require(fs::space(root).available >= size, "Not enough free space for this mod.");
    std::ofstream out(path, std::ios::binary);
    require(bool(out), "Cannot create the staged file.");
    produce([&](const unsigned char *bytes, size_t n) {
        poll(progress);
        require(n <= size);
        require(bool(out.write(reinterpret_cast<const char *>(bytes), n)), "Cannot write mod files.");
        size -= n;
        advance(progress,n);
    });
    out.close();
    require(!size && bool(out), "Incomplete mod file.");
}

namespace {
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
                require(!found || result == dir,
                        "Multiple mod roots. Select one version folder. For GenLauncher, choose GLM/<mod>/<version>, or Patches/<patch>/<version> when applying a patch.");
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

// GenLauncher keeps installed base versions beside Patches, Addons and
// Executables. Selecting a mod's parent means its base, never the union of
// those independently selectable components. GetFolderName() in the public
// GenLauncher source defines this layout (and the historical directory name).
void selectGenLauncherData(std::vector<Entry> &files, const fs::path &folder)
{
    std::vector<std::string> path;
    for (const auto &part : folder.lexically_normal())
        if (!part.empty()) path.push_back(key(part.u8string()));
    auto anchor = path.size();
    for (size_t i=0; i<path.size(); ++i)
        if (path[i]=="glm" || path[i]=="genlaunchermodifications") anchor=i;
    if (anchor==path.size()) return;
    require(anchor+1<path.size(), "Select a mod folder inside GenLauncher's GLM directory.");
    for (size_t i=anchor+1; i<path.size(); ++i)
        require(ext(path[i])!=".gltc", "Incomplete GenLauncher download. Select an installed version folder.");
    if (anchor+2!=path.size()) return; // An explicitly selected component or version.
    files.erase(std::remove_if(files.begin(),files.end(),[](const Entry &file) {
        const auto name=key(file.name);
        const auto branch=name.substr(0,name.find('/'));
        return branch=="patches" || branch=="addons" || branch=="executables" || ext(branch)==".gltc";
    }),files.end());
    // prefix() also finds loose data inside a version and rejects multiple
    // installed base versions without guessing newest.
    require(!prefix(files).empty(), "No GenLauncher base version found. Select an installed base version first; use Apply Patch for a patch.");
}

} // namespace

// Both supported Inno layouts store metadata in CRC-protected pages, but
// the 5.x block header has a 32-bit length and the 6.7 header has 64 bits.
Bytes Package::innoTable(std::istream &input, uint64_t &at, bool wideSize)
{
    auto h = read(input,at,wideSize ? 13 : 9);
    uint64_t length = wideSize ? le64(h.data()+4) : le32(h.data()+4);
    require(le32(h.data())==crc32(0,h.data()+4,unsigned(h.size()-4)) &&
            h.back() <= 1 && length <= 16*1024*1024);
    auto packed = read(input,at+h.size(),size_t(length));
    at += h.size() + length;
    Bytes raw;
    for (size_t pos=0; pos<packed.size(); pos+=4100) {
        size_t n = std::min<size_t>(4100,packed.size()-pos);
        require(n > 4 && le32(&packed[pos])==crc32(0,&packed[pos+4],unsigned(n-4)),
                "Inno metadata checksum mismatch.");
        raw.insert(raw.end(),packed.begin()+pos+4,packed.begin()+pos+n);
    }
    if (h.back()) return unpackHeader(raw.data(),raw.size());
    return raw;
}

namespace {
// Inno 6.7 Unicode, single data slice, default compression.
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
    auto info = innoTable(input,metadata,true);
    auto locations = innoTable(input,metadata,true);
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
        const auto end = checkedPackageSize(offset,size);
        stream.until(offset,[&](const unsigned char *,size_t){poll(dest.progress);});
        dest.put(name,size,[&](const ByteSink &sink) {
            Sha256 sha;
            stream.until(end,[&](const unsigned char *data, size_t n) {
                sha.Update(data,n);
                sink(data,n);
            });
            unsigned char digest[32];
            sha.Final(digest);
            require(!std::memcmp(digest,location+40,sizeof(digest)), "Inno content checksum mismatch.");
        });
    }
}

bool zip(std::istream &input, uint64_t size, Writer &dest, bool selfExtracting);

void installer(const fs::path &file, Writer &dest)
{
    std::ifstream input(file, std::ios::binary);
    const auto size = fs::file_size(file);
    auto header = read(input, 0, size_t(std::min<uint64_t>(size, 4*1024*1024)));
    std::string_view view(reinterpret_cast<char *>(header.data()), header.size());
    require(executableHeader(header), "Invalid installer signature.");
    if (view.substr(0,2) != "MZ") {
        require(readArchive(input,size,header,dest), "Unsupported Linux self-extracting archive.");
        return;
    }
    // A stored file inside an SFX can itself mention another installer.
    // Prefer the ZIP directory at EOF to a substring in the first 4 MiB.
    if (zip(input,size,dest,true)) return;
    if (readArchive(input,size,header,dest)) return;
    if (view.find("Smart Install Maker v. 5.04") != view.npos)
        return smartInstall(input,size,dest);
    if (view.size() >= 60 && view.substr(0x30,4) == "Inno")
        return legacyInno(input,header,size,dest);
    if (view.find("Inno Setup Setup Data") != view.npos || view.find("Inno Setup") != view.npos)
        return inno(input,view,dest);
    auto offset = view.find("wwgT");
    require(offset != view.npos && view.find("www.clickteam.com") != view.npos,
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


void useBigExtension(Entry &file)
{
    if (file.sourceName.empty()) file.sourceName = file.name;
    file.name.replace(file.name.rfind('.'),std::string::npos,".big");
}

// Zero Hour Enhanced 1.0.0 ships several versions of the same assets in Build.
// Use the standard textures, Full HD UI, HD portraits, full-size infantry icons
// and high water reflections. Install_Final.zhe is a bitmap, not a BIG.
void selectZeroHourEnhanced(std::vector<Entry> &files)
{
    static const auto enabled = [] {
        std::set<std::string> names = {
            "!zhe8audio_98", "!zhe8audio_99", "!zhe8cameohd_99", "!zhe8ini_99", "!zhe8iui_99",
            "!zhe8language_99", "!zhe8maps_99", "!zhe8music_99", "!zhe8terrain_99", "!zhe8uifhd_99",
            "!zhe8vm_99", "!zhe8windows_99", "!zhe8wtr_97"
        };
        for (int i=88; i<=99; ++i) names.insert("!zhe8w3d_"+std::to_string(i));
        for (int i=89; i<=99; ++i) names.insert("!zhe9textures_"+std::to_string(i));
        return names;
    }();
    std::set<std::string> found;
    bool enhanced = false, scripts = false;
    for (auto &file : files) {
        auto name = key(file.name);
        auto leaf = name.substr(name.rfind('/')+1);
        if (leaf == "scriptszh.big") scripts = true;
        auto extension = ext(leaf);
        if (extension != ".zhe" && extension != ".big") continue;
        auto stem = leaf.substr(0,leaf.size()-4);
        if (!enabled.count(stem)) continue;
        found.insert(stem);
        if (extension == ".zhe") {
            enhanced = true;
            useBigExtension(file);
        }
    }
    if (enhanced)
        require(scripts && found.size() == enabled.size(),
                "Incomplete Zero Hour Enhanced data. Choose the full Build folder.");
}

// The launcher normally chooses one set of mutually exclusive options and
// renames these BIGs. Do that in staging only. Never allow .ctr generally:
// generals.ctr, in particular, contains a Windows executable.
bool selectContraX(std::vector<Entry> &files)
{
    static const std::set<std::string> enabled = {
        "!!contraxbeta2_controlbarstandard.ctr", "!contraxbeta2_ai.ctr", "!contraxbeta2_audio.ctr",
        "!contraxbeta2_gamedata.ctr", "!contraxbeta2_hotkeysoriginal_english.ctr",
        "!contraxbeta2_ini.ctr", "!contraxbeta2_maps.ctr", "!contraxbeta2_musicenhanced.ctr",
        "!contraxbeta2_terrain.ctr", "!contraxbeta2_textures.ctr", "!contraxbeta2_unitvoicesenglish.ctr",
        "!contraxbeta2_w3d.ctr", "!contraxbeta2_window.ctr"
    };
    std::set<std::string> found;
    for (auto &file : files) {
        auto name = key(file.name);
        auto leaf = name.substr(name.rfind('/')+1);
        const bool activated=ext(leaf)==".big";
        if (activated) leaf.replace(leaf.size()-4,4,".ctr");
        if (!enabled.count(leaf)) continue;
        require(found.insert(leaf).second,"Duplicate Contra X archive.");
        if (!activated) useBigExtension(file);
    }
    if (found.empty()) return false;
    require(found.size() == enabled.size(),"Incomplete Contra X Beta 2 data.");
    return true;
}

bool contraAddon(const std::string &name)
{
    static const std::set<std::string> supported={
        "!!contraxbeta2_disablefogeffects.ctr", "!!contraxbeta2_disablewatereffects.ctr",
        "!!contraxbeta2_disableextrabuildingprops.ctr", "!!contraxbeta2_funnygeneralportraits.ctr",
        "!!contraxbeta2_cameoshd.ctr"
    };
    return supported.count(key(fs::u8path(name).filename().u8string())) != 0;
}

void selectContraData(std::vector<Entry> &files)
{
    const bool core=selectContraX(files) || std::any_of(files.begin(),files.end(),[](const Entry &file) {
        return key(fs::u8path(file.name).filename().u8string())=="!contraxbeta2_ini.big";
    });
    // A full download contains disabled options. Only a separately selected
    // add-on package enables them; its dependency order is chosen by the player.
    if (core) return;
    for (auto &file:files) if (contraAddon(file.name)) useBigExtension(file);
}

bool hasFile(const std::vector<Entry> &files, const std::string &path)
{
    return std::any_of(files.begin(),files.end(),[&](const Entry &file) {
        return key(file.name) == path;
    });
}

// Project Raptor 9.1.28 bundles a sibling Generals installation. Drop only
// that sibling. The normal root check still rejects unrelated packages.
void selectProjectRaptor(std::vector<Entry> &files)
{
    const std::string zh = "command and conquer generals zero hour/";
    const std::string marker = zh + "data/scripts/skirmishscripts ai renewal 9.1.28.scb";
    for (const auto &file : files) {
        const auto name = key(file.name);
        const auto pos = name.rfind(marker);
        if (pos == name.npos || pos+marker.size() != name.size() || (pos && name[pos-1] != '/')) continue;
        const auto parent = name.substr(0,pos);
        const auto base = parent + "command and conquer generals/";
        if (!hasFile(files,base+"ini.big") || !hasFile(files,parent+zh+"inizh.big")) return;
        files.erase(std::remove_if(files.begin(),files.end(),[&](const Entry &item) {
            return key(item.name).compare(0,base.size(),base) == 0;
        }),files.end());
        return;
    }
}

bool crashOfWarBackup(const std::string &name)
{
    // These copies are under active game directories in Crash of War 0.73.
    return name.find(u8"data/scripts/\u5907\u4efd/") == 0 ||
           name.find(u8"maps/\u5907\u4efd/") == 0 ||
           name == u8"window/menus/multiplayerloadscreen_\u5907\u4efd.wnd";
}

} // namespace

void Package::selectDataFiles(std::vector<Entry> &files)
{
    selectProjectRaptor(files);
    // The Blitzkrieg II launcher activates the common archives and one
    // language pack. Map only these game archives, in staging, like Contra.
    static const std::set<std::string> blitz = {
        "blitzart.blitz", "blitzaudio.blitz", "blitzenglish.blitz", "blitzini.blitz",
        "blitzmaps.blitz", "blitzmissions.blitz", "blitzterrain.blitz", "blitzwindow.blitz"
    };
    for (auto &file : files) {
        if (blitz.count(key(file.name.substr(file.name.rfind('/')+1)))) useBigExtension(file);
    }
    selectContraData(files);
    selectZeroHourEnhanced(files);
    const std::string root = prefix(files);
    const bool crashOfWar = hasFile(files,root+"!cowgameui.big");
    files.erase(std::remove_if(files.begin(),files.end(),[&](const Entry &file) {
        const auto name = key(file.name);
        if (name.compare(0,root.size(),root)) return true;
        const auto relative = name.substr(root.size());
        return !dataFile(relative) || (crashOfWar && crashOfWarBackup(relative));
    }),files.end());
    // Reject oversized downloads before copying any of the selected files.
    uint64_t total = 0;
    for (auto &file : files) {
        total = checkedPackageSize(total,file.size);
        if (!root.empty()) {
            if (file.sourceName.empty()) file.sourceName = file.name;
            file.name.erase(0,root.size());
        }
    }
}

void Package::selectSmartInstallData(std::vector<Entry> &files)
{
    // Contra 009 Final Patch 3 activates only these archives for English
    // with legacy hotkeys. Other .ctr files include an executable and VPN
    // configuration. Never fall back to a partial set or enable .ctr globally.
    static const std::set<std::string> enabled = {
        "!contra009final.ctr", "!contra009final_en.ctr", "!contra009final_engvo.ctr",
        "!contra009final_newmusic.ctr", "!!contra009final_patch1.ctr",
        "!!contra009final_patch1_en.ctr", "!!contra009final_patch1_engvo.ctr",
        "!!!contra009final_patch2.ctr", "!!!contra009final_patch2_en.ctr",
        "!!!contra009final_patch2_engvo.ctr", "!!!contra009final_patch2_gamedata.ctr",
        "!!!!contra009final_patch3.ctr", "!!!!contra009final_patch3_en_legacy.ctr",
        "!!!!contra009final_patch3_engvo.ctr", "!!!!contra009final_patch3_gamedata.ctr"
    };
    std::set<std::string> found;
    std::vector<Entry> contra;
    for (auto &file : files) {
        auto name = key(file.name);
        if (!enabled.count(name)) continue;
        require(found.insert(name).second, "Duplicate Contra 009 archive.");
        useBigExtension(file);
        contra.push_back(std::move(file));
    }
    if (contra.empty()) return selectDataFiles(files);
    require(found.size() == enabled.size(), "Incomplete Contra 009 installation data.");
    files = std::move(contra);
}

// A download may wrap a single installer. Never recurse through an SFX
// or treat a launcher alongside game data as a second package.
bool Package::selectDownload(std::vector<Entry> &files, bool selfExtracting)
{
    Entry installerFile;
    size_t installers = 0;
    if (!selfExtracting) {
        for (const auto &file : files) {
            const auto extension = ext(file.name);
            if (extension != ".exe" && extension != ".sfx" && extension != ".run") continue;
            ++installers;
            installerFile = file;
        }
    }
    selectDataFiles(files);
    if (files.empty() && installers) {
        require(installers == 1, "Choose a single installer.");
        files.push_back(std::move(installerFile));
        return true;
    }
    require(!files.empty(), "No game data in archive.");
    return false;
}

void Package::unpackInstaller(Writer &dest)
{
    auto path = dest.root / ".installer-data";
    installer(path,dest);
    fs::remove(path);
}

namespace {
// The original Beta 2 directory contains consecutive Defcon6 MD.tga and
// Defcon6 MD.TGA entries. Keep the later preview, as ArchiveFile::addFile
// does. Only edit this exact directory, retaining all payload offsets and
// the L225 trailer. Other archives still undergo normal duplicate rejection.
void fixContraXMaps(const fs::path &path, Progress &progress)
{
    std::fstream file(path, std::ios::binary|std::ios::in|std::ios::out);
    unsigned sum = 0;
    copy(file,fs::file_size(path),[&](const unsigned char *bytes,size_t n) {
        poll(progress);
        sum = unsigned(crc32(sum,bytes,unsigned(n)));
    });
    if (sum != 0x371f276f) return;
    auto directory = read(file, 0, 39746);
    require(crc32(0, directory.data(), unsigned(directory.size())) == 0x8ca09d3e &&
            be32(&directory[8]) == 922,"Unrecognized Contra X map directory.");
    constexpr char first[] = "Maps\\Defcon6 MD\\Defcon6 MD.tga";
    constexpr char last[] = "Maps\\Defcon6 MD\\Defcon6 MD.TGA";
    constexpr size_t record = 8+sizeof(first);
    std::string_view table(reinterpret_cast<const char *>(directory.data()), directory.size()-7);
    size_t at = table.find(first, 0, sizeof(first));
    require(at != table.npos && at >= 24 && at+record+sizeof(last) <= table.size() &&
            table.substr(at+record, sizeof(last)) == std::string_view(last, sizeof(last)));
    auto end = directory.data()+table.size();
    auto entry = directory.data()+at-8;
    auto gap = std::move(entry+record, end, entry);
    std::fill(gap, end, 0);
    --directory[11]; // 922 -> 921, big endian
    file.seekp(0);
    file.write(reinterpret_cast<const char *>(directory.data()), std::streamsize(directory.size()));
    file.close();
    require(bool(file),"Cannot update the staged Contra X map directory.");
}

std::string hash(Sha256 &sha);

void fixShockWaveMaps(const fs::path &path, Progress &progress)
{
    // The published 1.25 Beta 8 maps archive appends 67 duplicate directory
    // records. The later MapCache is newer; other repeated payloads agree.
    // Match this exact original archive before changing only its staged index.
    if (fs::file_size(path)!=32827928) return;
    std::ifstream source(path,std::ios::binary);
    Sha256 digest;
    copy(source,32827928,[&](const unsigned char *bytes,size_t n) {
        poll(progress);
        digest.Update(bytes,n);
    });
    source.close();
    if (hash(digest)!="d0d495e912ac3a1cde5dc664dab3baa6eb045830e672c1f5c31776153b9f6e87") return;
    std::fstream file(path,std::ios::binary|std::ios::in|std::ios::out);
    auto directory=read(file,0,14254);
    require(crc32(0,directory.data(),unsigned(directory.size()))==0xcbcb1ddc &&
            be32(&directory[8])==260,"Unrecognized ShockWave Beta 8 map directory.");
    struct Record { size_t start, end; std::string name; };
    std::vector<Record> records;
    std::map<std::string,size_t> last;
    size_t at=16;
    for (unsigned i=0;i<260;++i) {
        const auto start=at;
        require(at<=14246-9);
        at+=8;
        auto end=std::find(directory.begin()+at,directory.begin()+14246,0);
        require(end!=directory.begin()+14246);
        std::string name(directory.begin()+at,end);
        at=size_t(end-directory.begin())+1;
        records.push_back({start,at,key(safe(name))});
        last[records.back().name]=i;
    }
    require(at==14246 && last.size()==193,"Unexpected ShockWave Beta 8 map records.");
    auto normalized=directory;
    std::fill(normalized.begin()+16,normalized.begin()+14246,0);
    size_t dest=16;
    for (size_t i=0;i<records.size();++i) if (last.at(records[i].name)==i) {
        const auto &record=records[i];
        std::copy(directory.begin()+record.start,directory.begin()+record.end,normalized.begin()+dest);
        dest+=record.end-record.start;
    }
    for (unsigned i=0;i<4;++i) normalized[8+i]=static_cast<unsigned char>(193u>>(24-8*i));
    file.seekp(0);
    file.write(reinterpret_cast<const char *>(normalized.data()),std::streamsize(normalized.size()));
    file.close();
    require(bool(file),"Cannot update the staged ShockWave map directory.");
}

// Crash of War uses untagged Windows code page 936 names. Prefer valid UTF-8
// even without bit 11. Decode before looking for separators: a GBK trail
// byte can itself be a backslash. Never consult the machine's locale.
std::string zipFilename(const std::string &raw, bool utf8)
{
    if (std::none_of(raw.begin(),raw.end(),[](unsigned char c){ return c >= 128; })) return raw;
#ifdef _WIN32
    std::wstring wide(raw.size(),L'\0');
    auto decode = [&](UINT page) {
        return MultiByteToWideChar(page,MB_ERR_INVALID_CHARS,raw.data(),int(raw.size()),wide.data(),int(wide.size()));
    };
    if (decode(CP_UTF8)) return raw;
    if (!utf8) {
        const int length = decode(936);
        if (length) {
            wide.resize(length);
            return fs::path(wide).u8string();
        }
    }
#else
    auto convert = [&](const char *from, const char *to) {
        std::string input = raw, output(3*raw.size(),'\0');
        auto converter = iconv_open(to,from);
        require(converter != (iconv_t)-1,"ZIP filename encoding unavailable.");
        char *in = input.data(), *out = output.data();
        size_t left = input.size(), room = output.size();
        const auto result = iconv(converter,&in,&left,&out,&room);
        iconv_close(converter);
        if (result == size_t(-1) || left) return std::string{};
        output.resize(output.size()-room);
        return output;
    };
    // A UTF-8 to UTF-8 conversion on glibc can pass through values greater
    // than U+10FFFF. Validate against the same Unicode range as Windows.
    if (!convert("UTF-8","UTF-16LE").empty()) return raw;
    if (!utf8) {
        auto name = convert("GBK","UTF-8");
        if (!name.empty()) return name;
    }
#endif
    throw std::runtime_error("Invalid ZIP filename encoding.");
}

bool zip(std::istream &input, uint64_t size, Writer &dest, bool selfExtracting)
{
    if (size < 22) return false;
    auto tail = read(input, size > 65557 ? size-65557 : 0, size_t(std::min<uint64_t>(size,65557)));
    size_t at = tail.size()-22;
    while (le32(&tail[at]) != 0x06054b50 || at+22+le16(&tail[at+20]) != tail.size()) {
        if (!at) return false;
        --at;
    }
    const auto *end = &tail[at];
    // SFX writers either rebase every offset to the beginning of the EXE or
    // prepend a stub to an unchanged ZIP. Derive one bias from the directory,
    // never by searching the executable for the first local file signature.
    const uint64_t endOffset = size-tail.size()+at;
    require(!le32(end+4) && le16(end+8) == le16(end+10) && le16(end+10) < 65535 &&
            le32(end+12) <= endOffset, "Unsupported or damaged ZIP.");
    const uint64_t directory = endOffset-le32(end+12);
    require(le32(end+16) <= directory && (selfExtracting || le32(end+16) == directory));
    const uint64_t base = directory-le32(end+16);
    uint64_t pos = directory;
    constexpr unsigned encryptionFlags = 0x2041; // encrypted, strong encryption, masked header
    std::vector<Entry> files;
    for (unsigned i = 0; i < le16(end+10); ++i) {
        poll(dest.progress);
        require(pos+46 <= endOffset);
        auto h = read(input, pos, 46);
        require(le32(h.data()) == 0x02014b50 && !le16(&h[34]));
        require(!(le16(&h[8])&encryptionFlags) && (h[41]&0xf0) != 0xa0,
                "Encrypted ZIPs and links cannot be imported.");
        unsigned n = le16(&h[28]);
        require(n && n <= 240 && pos+46+n <= endOffset);
        auto bytes = read(input, pos+46,n);
        pos += 46 + n + le16(&h[30]) + le16(&h[32]);
        std::string raw(bytes.begin(),bytes.end());
        auto name = zipFilename(raw,(le16(&h[8]) & 0x800) != 0);
        const bool dir = name.back() == '/' || name.back() == '\\';
        if (dir) name.pop_back();
        name = safe(std::move(name));
        if (dir) continue;
        // Local-header lengths and consistency checks use the original bytes.
        files.push_back({name,le32(&h[24]),le32(&h[20]),base+le32(&h[42]),le16(&h[10]),le32(&h[16]),std::move(raw)});
    }
    require(pos == endOffset);
    const bool wrapped = selectDownload(files,selfExtracting);
    for (const auto &f : files) {
        require(f.offset+30 <= directory);
        auto h = read(input,f.offset,30);
        require(le32(h.data()) == 0x04034b50 && le16(&h[8]) == f.method && !(le16(&h[6])&encryptionFlags));
        const auto &source = f.sourceName;
        uint64_t start = f.offset + 30 + source.size() + le16(&h[28]);
        require(le16(&h[26]) == source.size() && start + f.packed <= directory);
        auto local = read(input,f.offset+30,source.size());
        require(std::memcmp(local.data(),source.data(),source.size()) == 0, "Mismatched ZIP filenames.");
        require(bool(input.seekg(std::streamoff(start))));
        const auto target = wrapped ? ".installer-data" : f.name;
        dest.put(target, f.size, [&](const ByteSink &sink) {
            unsigned sum = 0;
            auto verify = [&](const unsigned char *b, size_t n) {
                sum = unsigned(crc32(sum,b,unsigned(n)));
                sink(b,n);
            };
            if (f.method == 0 && f.packed == f.size) copy(input,f.size,verify);
            else if (f.method == 8) inflateData(input,f.packed,f.size,true,verify);
            else if (f.method == 9) deflate64(input,f.packed,f.size,verify,dest.progress);
            else throw std::runtime_error("ZIP compression must be stored, Deflate or Deflate64.");
            require(sum == f.checksum,"ZIP checksum mismatch.");
        });
    }
    if (wrapped) unpackInstaller(dest);
    return true;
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

void copyEntry(Writer &dest, const fs::path &source, const Entry &file, const std::string &name)
{
    dest.put(name,file.size,[&](const ByteSink &sink) {
        std::ifstream in(source / fs::u8path(file.sourceName.empty() ? file.name : file.sourceName),std::ios::binary);
        require(bool(in), "Cannot read mod content.");
        copy(in,file.size,sink);
    });
}

// Both releases use the same archive names. Read the mod's own version
// label from the winning Generals.str ("Version 1.85" or "V1.86").
void rotrTitle(std::ifstream &file, uint64_t offset, uint64_t size, Mount &result)
{
    result.title = "Rise of the Reds";
    if (size > 4*1024*1024) return;
    auto bytes = read(file,offset,size);
    auto text = key(std::string(bytes.begin(),bytes.end()));
    constexpr std::string_view field = "version:format2";
    const auto at = text.find(field);
    if (at == text.npos) return;
    auto start = text.find_first_not_of(" \t\r\n",at + field.size());
    if (start == text.npos) return;
    std::string_view value(text.data()+start,text.size()-start);
    if (value.find("\"rotr 1.87 pb 2.0,")==0) {
        result.title += " 1.87 PB 2.0";
        return;
    }
    if (value.find("\"zh v%d.%02d, rotr 1.87 pb 2.0, hanpatch v33.1\"")==0) {
        result.title += " 1.87 PB 2.0 + Hanpatch 33.1";
        return;
    }
    for (std::string_view prefix : {"\"rise of the reds version ", "\"rise of the reds v"}) {
        if (value.substr(0,prefix.size()) != prefix) continue;
        value.remove_prefix(prefix.size());
        const auto version = value.substr(0,value.find_first_of(" ,\""));
        if (version.size() >= 3 && version.size() <= 16 && version.find('.') != version.npos &&
            version.front() != '.' && version.back() != '.' && version.find("..") == version.npos &&
            version.find_first_not_of("0123456789.") == version.npos)
            result.title += " " + std::string(version);
        break;
    }
}

void shockWaveTitle(std::ifstream &file, uint64_t offset, uint64_t size, Mount &result)
{
    if (size>4*1024*1024) return;
    const auto bytes=read(file,offset,size);
    const std::string text(bytes.begin(),bytes.end()), lower=key(text);
    constexpr std::string_view field="version:format2", prefix="\"shockwave v";
    const auto at=lower.find(field);
    if (at==lower.npos) return;
    auto start=lower.find_first_not_of(" \t\r\n",at+field.size());
    if (start==lower.npos || lower.compare(start,prefix.size(),prefix)!=0) return;
    start+=prefix.size();
    const auto end=lower.find_first_of(",\"\r\n",start);
    if (end==lower.npos || end-start>48 || end==start) return;
    const auto version=text.substr(start,end-start);
    if (version.front()<'0' || version.front()>'9' || version.find('.')==version.npos) return;
    if (!std::all_of(version.begin(),version.end(),[](unsigned char c) {
        return (c>='0' && c<='9') || (c>='A' && c<='Z') || (c>='a' && c<='z') || c=='.' || c==' ' || c=='-';
    })) return;
    result.title="ShockWave "+version;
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
struct ArtScan {
    bool preview, redux;
    unsigned remaining = 4096;
    static constexpr unsigned maxBytes = 8192;

    const char *wheel(const std::string &path) const {
        if (!redux || path.size() != 28 || path.compare(0,8,"art/w3d/") || path.compare(24,4,".w3d"))
            return nullptr;
        return reduxWheel(std::string_view(path).substr(8,16));
    }

    void add(Mount &result, const std::string &name, std::ifstream &file, uint64_t offset, uint64_t size)
    {
        const auto model = name.substr(8,name.size()-12);
        if (const auto *alias = wheel(name)) {
            const auto path = std::string("art/w3d/")+alias+".w3d";
            result.adapted.erase(path); // a loose override may have replaced the archive model
            if (size && size <= 64*1024) {
                auto bytes = read(file,offset,size);
                std::string data(bytes.begin(),bytes.end());
                if (renameReduxWheel(data,model.substr(0,15),alias))
                    result.adapted.emplace(path,std::move(data));
            }
            return;
        }
        if (remaining && size && size <= maxBytes) {
            --remaining;
            result.indexWaterModel(model,read(file,offset,size));
        } else result.waterModels.erase(model);
    }
};

void indexArchive(std::ifstream &file, uint64_t size, Mount &result, uint64_t *iniBytes, ArtScan &art, const std::string &origin)
{
    auto h = read(file,0,16);
    bool reborn = !std::memcmp(h.data(),"BIGR",4);
    require(reborn || !std::memcmp(h.data(),"BIGF",4), "Unsupported archive signature.");
    require(le32(&h[4]) == size, "Invalid BIG file size.");
    unsigned entries = be32(&h[8]);
    require(entries <= MaxFiles && result.entries + entries <= 500000, "Invalid archive count.");
    if (!entries) {
        // FinalBIG writes a count-zero archive as a 16-byte header followed
        // by its L225 trailer, with the directory boundary at byte 23.
        // These placeholders ship in real patches. Accept only complete
        // empty encodings, rather than skipping validation for count zero.
        const auto boundary=be32(&h[12]);
        const auto trailer=size==24 ? read(file,16,8) : Bytes{};
        static constexpr unsigned char finalBig[]={ 'L','2','2','5',0,0,0,0 };
        require((size==16 && boundary==16) ||
                (size==24 && boundary==23 && std::equal(trailer.begin(),trailer.end(),finalBig)),
                "Invalid empty BIG archive.");
        return;
    }
    result.entries += entries;
    uint64_t first = size;
    std::set<std::string> paths;
    struct Member { std::string name; uint64_t offset, length; };
    std::vector<Member> definitions, models;
    uint64_t commandOffset = 0, commandSize = 0, stringsOffset = 0, stringsSize = 0;
    for (unsigned i=0; i<entries; ++i) {
        unsigned char record[8];
        require(bool(file.read(reinterpret_cast<char *>(record),8)));
        uint64_t start = be32(record), length = be32(record+4);
        require(start + length <= size);
        if (length) first = std::min(first,start);
        char path[241];
        require(bool(file.getline(path,sizeof(path),'\0')));
        // Project Raptor's PatchZH.big begins with an empty directory
        // marker. Never register a wildcard as a file or skip a payload.
        if (!reborn && i == 0 && entries > 1 && !start && !length && !std::strcmp(path,"Data\\*") &&
            key(fs::path(origin).filename().u8string()) == "patchzh.big") {
            --result.entries;
            continue;
        }
        auto name = key(safe(bigMemberPath(origin.c_str(),path)));
        if (!art.preview && name == "data/ini/commandset.ini" && !result.members.count(name)) {
            commandOffset = start;
            commandSize = length;
        }
        if (!art.preview && (result.family == ModFamily::RiseOfTheReds || result.family == ModFamily::ShockWave) && name == "data/generals.str" &&
            !result.members.count(name)) {
            stringsOffset = start;
            stringsSize = length;
        }
        if (iniBytes && rebornIni(name) && !result.members.count(name) && !result.loose.count(name))
            definitions.push_back({name,start,length});
        if (!protectedAsset(name)) result.fileOrigins[name].push_back(origin);
        if (!protectedAsset(name) && result.members.emplace(name,result.archives.size()).second &&
            !result.loose.count(name) && ((modelFile(name) && length <= ArtScan::maxBytes) || art.wheel(name)))
            models.push_back({name,start,length});
        require(paths.insert(name).second, "Duplicate path within a BIG archive.");
    }
    require(uint64_t(file.tellg()) <= first, "Archive directory overlaps data.");
    for (const auto &model : models)
        art.add(result,model.name,file,model.offset,model.length);
    for (const auto &ini : definitions)
        collectIni(result,ini.name,file,ini.offset,ini.length,*iniBytes);
    if (commandSize && !result.loose.count("data/ini/commandset.ini"))
        checkCommandSlots(file,commandOffset,commandSize,result);
    if (stringsSize && !result.loose.count("data/generals.str")) {
        if (result.family==ModFamily::ShockWave) shockWaveTitle(file,stringsOffset,stringsSize,result);
        else rotrTitle(file,stringsOffset,stringsSize,result);
    }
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
        selectGenLauncherData(files,file);
        selectDataFiles(files);
        for (const auto &f : files) copyEntry(dest,file,f,f.name);
    } else {
        std::ifstream stream(file,std::ios::binary);
        auto h = read(stream,0,4);
        if (contraAddon(file.filename().u8string())) {
            require(!std::memcmp(h.data(),"BIGF",4) || !std::memcmp(h.data(),"BIGR",4), "A Contra add-on must contain BIG game data.");
            auto target=file.filename(); target.replace_extension(".big");
            stream.seekg(0);
            dest.put(target.u8string(),fs::file_size(file),[&](const ByteSink &sink){copy(stream,fs::file_size(file),sink);});
        } else if (le32(h.data()) == 0x04034b50) require(zip(stream,fs::file_size(file),dest,false), "Unsupported or damaged ZIP.");
        else if (executableHeader(h)) installer(file,dest);
        else if (!readArchive(stream,fs::file_size(file),h,dest)) {
            require(archive(file.filename().u8string()), "Choose a ZIP, RAR, 7z, supported installer, BIG archive or folder.");
            auto size = fs::file_size(file);
            stream.seekg(0);
            dest.put(file.filename().u8string(),size,[&](const ByteSink &sink){ copy(stream,size,sink); });
        }
    }
    // Normalize known map directories in staging for every input format.
    for (const auto &entry:fs::directory_iterator(staging)) {
        const auto name=key(entry.path().filename().u8string());
        if (name=="!contraxbeta2_maps.big") fixContraXMaps(entry.path(),progress);
        if (name=="!!!shw_intrnl_maps.gib" || name=="!!!shw_intrnl_maps.big")
            fixShockWaveMaps(entry.path(),progress);
    }
}

void Package::advance(Progress &progress, uint64_t bytes)
{
    progress.bytes.fetch_add(bytes,std::memory_order_relaxed);
}

Mount Package::fingerprint(const fs::path &root, Progress *progress)
{
    Mount result;
    auto files=listing(root,progress);
    std::sort(files.begin(),files.end(),[](const Entry &a,const Entry &b){return key(a.name)<key(b.name);});
    require(!files.empty(), "No package files found.");
    Sha256 digest;
    uint64_t total=0;
    for (const auto &entry:files) {
        poll(progress);
        const auto name=key(entry.name);
        require(dataFile(name), "Invalid package content.");
        total = checkedPackageSize(total,entry.size);
        std::ifstream input(root/fs::u8path(entry.name),std::ios::binary);
        require(bool(input), "Cannot read package content.");
        Sha256 file;
        copy(input,entry.size,[&](const unsigned char *bytes,size_t n){poll(progress);file.Update(bytes,n);});
        const auto value=hash(file);
        require(result.fileDigests.emplace(name,value).second, "Ambiguous package paths.");
        digest.Update(name.c_str(),name.size()+1);
        digest.Update(value.data(),value.size());
    }
    result.digest=hash(digest);
    return result;
}

void Package::retainBaseFiles(const fs::path &base, const fs::path &staging, Progress &progress,
                             const std::set<std::string> &omitted)
{
    // The patch was extracted into an empty directory with normal package
    // checks. Fill in missing files using the same case folding on both OSes.
    Writer dest{staging,progress,{}};
    for (const auto &file : listing(staging,&progress)) {
        dest.seen.insert(key(file.name));
        dest.total = checkedPackageSize(dest.total,file.size);
    }
    for (const auto &file : listing(base,&progress)) {
        if (omitted.count(key(file.name)) || dest.seen.count(key(file.name))) continue;
        poll(progress);
        require(dest.seen.size() < MaxFiles, "Too many files in mod.");
        const auto total = checkedPackageSize(dest.total,file.size);
        const auto target = staging/fs::u8path(file.name);
        fs::create_directories(target.parent_path());
        std::error_code error;
        fs::create_hard_link(base/fs::u8path(file.name),target,error);
        if (error) copyEntry(dest,base,file,file.name);
        else {
            dest.seen.insert(key(file.name));
            dest.total = total;
            advance(progress,file.size);
        }
    }
}

static Mount inspectFiles(const fs::path &root, Progress *progress, bool forLaunch, bool preview, const std::vector<std::string> &exclusions = {}, bool fingerprint = true)
{
    Mount result;
    auto files = listing(root,progress);
    std::sort(files.begin(),files.end(),[](const Entry &a, const Entry &b){return key(a.name) < key(b.name);});
    files.erase(std::remove_if(files.begin(),files.end(),[&](const Entry &entry) {
        return std::any_of(exclusions.begin(),exclusions.end(),[&](const std::string &path) {
            return key(entry.name) == key(path);
        });
    }),files.end());
    Sha256 digest;
    static const struct { const char *file; ModFamily family; const char *title; } known[] = {
        {"!!!shw_intrnl_main.gib", ModFamily::ShockWave, "ShockWave"},
        {"!shw_ini.gib", ModFamily::ShockWave, "ShockWave 1.201"},
        {"!!!!!!!!!!rotrjapan3bpack3.big", ModFamily::RiseOfTheReds, "Rise of the Reds + EPA"},
        {"!!rotr_intrnl_main.gib", ModFamily::RiseOfTheReds, "Rise of the Reds"},
        {"!!!!!!!!!hanpatch_v331_core.big", ModFamily::RiseOfTheReds, "Hanpatch 33.1"},
        {"!rotr_ini.gib", ModFamily::RiseOfTheReds, "Rise of the Reds"},
        {"rebornomega_data.pak", ModFamily::Reborn, "Reborn Omega"},
        {"data/ini/object/revolutionhulk.ini", ModFamily::Revolution, "Generals Revolution Project"},
        {"!contraxbeta2_ini.big", ModFamily::Contra, "Contra X Beta 2"},
        {"!!!!contra009final_patch3.big", ModFamily::Contra, "Contra 009 Final Patch 3"},
        {"!00_ra3_datafile_z0.big", ModFamily::RA3, "RA3 v1.0 Full"},
        {"!zhe8ini_99.big", ModFamily::ZeroHourEnhanced, "Zero Hour Enhanced 1.0.0"},
        {"00_ccrardxart.gib", ModFamily::RedAlertRedux, ""},
        {"00_cctdrdxart.tdr", ModFamily::TiberianDawnRedux, ""},
        {"!ofs_alpha_ini.big", ModFamily::OperationFirestorm, ""},
        {"_469_cwc.big", ModFamily::ColdWarCrisis, ""}
    };
    for (const auto &entry : files) {
        const auto name = key(entry.name);
        for (const auto &mod : known) {
            if (name != mod.file) continue;
            result.title = mod.title;
            result.family = mod.family;
        }
    }
    const bool reborn = forLaunch && result.family == ModFamily::Reborn;
    const bool redux = result.family == ModFamily::RedAlertRedux || result.family == ModFamily::TiberianDawnRedux;
    result.reduxArt = redux;
    ArtScan art{preview,forLaunch && redux};
    uint64_t iniBytes = 0, total = 0;
    for (const auto &item : files) {
        std::string name = key(item.name);
        require(dataFile(name), "Invalid mod content.");
        total = checkedPackageSize(total,item.size);
        if (preview && !archive(name) && !modelFile(name)) continue;
        auto path = root / fs::u8path(item.name);
        std::ifstream input(path,std::ios::binary);
        require(bool(input), "Cannot read mod content.");
        if (archive(name)) {
            indexArchive(input,item.size,result,reborn ? &iniBytes : nullptr,art,path.string());
            input.seekg(0);
            result.archives.push_back(path.string());
        } else {
            require(result.loose.emplace(name,path.string()).second, "Ambiguous loose files.");
            result.fileOrigins[name].insert(result.fileOrigins[name].begin(),path.string());
            if (modelFile(name) || art.wheel(name)) {
                art.add(result,name,input,0,item.size);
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
            if ((result.family == ModFamily::RiseOfTheReds || result.family == ModFamily::ShockWave) && name == "data/generals.str") {
                if (result.family==ModFamily::ShockWave) shockWaveTitle(input,0,item.size,result);
                else rotrTitle(input,0,item.size,result);
                input.seekg(0);
            }
        }
        if (preview || !fingerprint) continue;
        Sha256 file;
        copy(input,item.size,[&](const unsigned char *data,size_t count) {
            poll(progress);
            file.Update(data,count);
        });
        digest.Update(name.c_str(),name.size()+1);
        auto hex = hash(file);
        result.fileDigests.emplace(name,hex);
        digest.Update(hex.data(),hex.size());
    }
    require(!files.empty() || !exclusions.empty(), "No game files found. Choose a mod data folder or supported installer.");
    require(result.entries || !result.loose.empty() || !exclusions.empty(),
            "No game files found. Empty BIG placeholders need a complete mod or patch.");
    // EPA 1.0 ships the unchanged PB2 version line. Its package names
    // distinguish the variants when the player has not assigned a label.
    if (result.title == "Rise of the Reds 1.87 PB 2.0" &&
        std::any_of(files.begin(),files.end(),[](const Entry &e){ return key(e.name)=="!!!!!!!!!!rotrjapan3bpack3.big"; }))
        result.title += " + EPA";
    if (reborn) {
        // Reborn's cash multiplier and power-limit lists are populated by its
        // executable. They overlap the native Advanced button and show "Entry".
        result.members.erase("window/menus/skirmishgameoptionsmenu.wnd");
        adaptReborn(result.adapted);
    }
    if (forLaunch && result.family == ModFamily::Revolution)
        adaptRevolution(result);
    if (forLaunch && redux && result.contains("data/ini/campaign.ini"))
        result.campaignMenu = &reduxCampaignMenu;
    if (art.redux) {
        // A supplied model with the shorter name always wins.
        for (auto it = result.adapted.begin(); it != result.adapted.end();) {
            if (result.contains(it->first)) it = result.adapted.erase(it);
            else ++it;
        }
    }
    if (!preview && fingerprint) result.digest = hash(digest);
    return result;
}

Mount inspect(const fs::path &root, Progress *progress, bool forLaunch, const std::vector<std::string> &exclusions, bool fingerprint)
{
    return inspectFiles(root,progress,forLaunch,false,exclusions,fingerprint);
}

WaterOverlay inspectWater(const fs::path &root)
{
    // The Mods page needs the winning art files, not a full second content hash.
    return inspectFiles(root,nullptr,false,true).waterSummary();
}
} // namespace Mods
