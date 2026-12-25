// SPDX-License-Identifier: GPL-3.0-or-later
// Reborn Omega 1.08 ships a custom game executable. Translate its data dialect in
// memory before the normal INI parser runs. No commands from the installer are run.
#include "Common/ModManager.h"
#include <algorithm>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace Mods {
namespace {
using Text = std::string;
using Files = std::map<Text,Text>;

Text word(const Text &line, int index = 0)
{
    size_t pos = 0;
    while (true) {
        pos = line.find_first_not_of(" \r\t=",pos);
        if (pos == Text::npos) return {};
        auto end = line.find_first_of(" \r\t=",pos);
        if (!index--) return line.substr(pos,end-pos);
        if (end == Text::npos) return {};
        pos = end;
    }
}

// Unsupported extension metadata has no counterpart in the retail engine. Only
// these specific fields are omitted. The normal parser still rejects typos.
Text adaptLine(Text line)
{
    const auto comment = line.find(';');
    if (comment != Text::npos) line.erase(comment);
    const Text field = key(word(line));
    static const std::set<Text> optional = {
        "alternativeshellmapname", "rebornskirmishcolor", "alternativescorescreenimage",
        "controlbarprosuperweaponcountdownposition", "controlbarpronamedtimercountdownposition",
        "tooltipbordercolorgen", "upgradecameo6", "upgradecameo7", "multiselectevacuate",
        "volparticledepth", "deliverydecalwaitforprojectiledeath", "allownonzerohoverminspeed",
        "projectiledetonationfxoverride", "projectiledetonationfxoverriderequiresupgrade",
        "projectiledetonationfxoverrideconflictswith", "targetanglelimit",
        "specialspawnforwardoffset", "specialspawnlateraloffset", "specialobjectspawnsrotated",
        "specialobjectusescustomrallypoint", "isrebornextention", "upgradetoremoveonsell",
        "rebornfakebaseobject", "groundalignedexitstart", "movingcarrier",
        "hashelicopterrepairpoint", "overwaterzoffset", "setsmodelconditionoverwater",
        "blockswaterpathfinding", "rubblewaterpassagewidth", "initialweaponsetflags",
        "maxweaponsalvagelevel", "newcommandbuttonimage", "helicopterrepairpointoffset",
        "visionretentionduration", "releasepowerondeath", "weaponmuzzleflashdisabledslots",
        "nonsuicidedeathfx", "workerrespawndelay", "portablestructureturretbone",
        "passengersgetgarrisonedbonus", "passengersusefirepoints", "allowautoacquiretoggle",
        "useforautoaiupgrade"
    };
    if (field.empty() || optional.count(field)) return {};
    if (field == "isgroundaligned" && key(word(line,1)) == "conforming") return "IsGroundAligned = Yes";
    if (field == "spawntemplatenameoverride") return "SpawnTemplateName = " + word(line,1);
    if (field == "command") {
        const Text command = key(word(line,1));
        if (command == "info" || command == "toggle_auto_acquire" || command == "reset_rally_point") return "Command = NONE";
    }
    // These flags depend on disabled or Reborn-specific subsystems.
    if (field == "kindof" && line.find('=') != Text::npos) {
        std::istringstream flags(line.substr(line.find('=')+1));
        Text name, result;
        while (flags >> name) {
            const Text flag = key(name);
            if (flag != "collects_prison_bounty" && flag != "prison" && flag != "taunt" &&
                flag != "+power_dependent_weaponset") result += " " + name;
        }
        return result.empty() ? Text() : "KindOf =" + result;
    }
    if (field == "options") {
        auto pos = line.find("EXTENSION_QUEUE_EXCLUSIVE");
        if (pos != Text::npos) line.erase(pos,sizeof("EXTENSION_QUEUE_EXCLUSIVE")-1);
    }
    return line;
}

// Bind the shipped chapter buttons to real campaigns. MenuSlot only chooses a
// native menu entry. Scripts, saves and progression keep Reborn's own IDs.
void adaptCampaign(Text &line, const Text &field, bool &inMission)
{
    if (field == "campaign") {
        struct Binding { Text button, slot; };
        static const std::map<Text,Binding> buttons = {
            {"usa",{"ButtonUSA",{}}}, {"gla",{"ButtonGLA",{}}}, {"china",{"ButtonChina",{}}},
            {"usa_gen",{"ButtonUSAGen","GEN_USA"}}, {"gla_gen",{"ButtonGLAGen","GEN_GLA"}},
            {"china_gen",{"ButtonChinaGen","GEN_CHINA"}}, {"training",{"ButtonTRAINING","TRAINING"}}
        };
        auto it = buttons.find(key(word(line,1)));
        if (it != buttons.end()) {
            line += "\n  ChapterButton = " + it->second.button;
            if (!it->second.slot.empty()) line += "\n  MenuSlot = " + it->second.slot;
        }
    }
    if (field == "mission") inMission = true;
    if (field == "end") inMission = false;
    if (!inMission) return;

    // PlayerFaction on the campaign itself is a separate, standard field.
    static const std::map<Text,Text> fields = {
        {"displayname","ChapterName"}, {"locationnamelabelcm","ChapterLocation"},
        {"playerfaction","ChapterPlayer"}, {"allyfaction1","ChapterAlly"},
        {"enemyfaction1","ChapterEnemy"}, {"enemyfaction2","ChapterEnemy2"}
    };
    if (auto it = fields.find(field); it != fields.end())
        line = it->second + " = " + word(line,1);
    if (field == "worldmapmarkerx" || field == "worldmapmarkery") {
        // Approximate the marker grid as 400 x 256, then scale with the layout.
        const bool x = field == "worldmapmarkerx";
        const int extent = x ? 400 : 256;
        std::istringstream input(word(line,1));
        int value;
        line.clear();
        if (input >> value && value >= 0 && value <= extent)
            line = Text(x ? "ChapterMarkerX" : "ChapterMarkerY") + " = " +
                   std::to_string((value*100 + extent/2)/extent) + "%";
    }
}

// Keep block order and repeated keys (notably animations, weapon sets and sounds).
// These are the nested blocks in the Reborn object and mapped-image grammars.
struct Node {
    Text header, field;
    bool block = false;
    std::vector<Node> children;
    explicit Node(Text line) : header(std::move(line)), field(key(word(header))) {}
    Text tag() const { return key(word(header,2)); }
    bool module() const {
        return field == "draw" || field == "behavior" || field == "body" || field == "clientupdate";
    }
    bool opens() const {
        static const std::set<Text> names = {
            "objectinherit","objectreskin","weaponset","armorset","prerequisites",
            "unitspecificsounds","unitspecificfx","conditionstate","defaultconditionstate",
            "transitionstate","geometryblock","shape","replacemodule","overridemodule",
            "addmodule","griddecaltemplate","deliverydecal","attackareadecal","targetingreticledecal",
            "mappedimage","mappedimageinherit","mappedimageoverlay"
        };
        return module() || names.count(field) || ((field == "object" || field == "turret" ||
            field == "altturret") && header.find('=') == Text::npos);
    }
};

using List = std::vector<Node>;
void readBlock(std::istream &in, List &out, unsigned depth, size_t &budget)
{
    if (depth > 24) throw std::runtime_error("Reborn INI nesting too deep.");
    Text raw;
    while (std::getline(in,raw)) {
        Node node(adaptLine(raw));
        if (node.field.empty()) continue;
        if (node.field == "end" && depth) return;
        if (!budget) throw std::runtime_error("Too many Reborn definitions.");
        --budget;
        node.block = node.opens();
        if (node.block) readBlock(in,node.children,depth+1,budget);
        if ((node.field == "conditionstate" || node.field == "aliasconditionstate") &&
            node.header.find("STEALTHED") != Text::npos) continue;
        if (node.field == "mappedimageoverlay" || node.field == "overlay1") continue;
        if (node.field == "geometryblock") {
            // Retail has one collision shape. Use the main hull.
            auto shape = std::find_if(node.children.begin(),node.children.end(),
                [](const Node &n){ return n.field == "shape"; });
            if (shape != node.children.end()) {
                for (const auto &part : shape->children) {
                    if (part.field == "type") out.emplace_back("Geometry = " + word(part.header,1));
                    if (part.field == "majorradius" || part.field == "minorradius" || part.field == "height")
                        out.emplace_back("Geometry" + word(part.header) + " = " + word(part.header,1));
                }
            }
            continue;
        }
        if (node.field == "weaponset" && std::any_of(node.children.begin(),node.children.end(),
            [](const Node &n){ return n.field == "conditions" && key(word(n.header,1)) == "powered"; }))
            continue; // The base set remains active without Reborn's power-mode switch.
        if (node.field == "behavior") {
            const Text type = key(word(node.header,1));
            if (type == "propagandatowerbehavior")
                node.children.erase(std::remove_if(node.children.begin(),node.children.end(),
                    [](const Node &n){ return n.field == "offset"; }),node.children.end());
            if (type == "fxlistdie" || type == "createobjectdie" || type == "slowdeathbehavior") {
                // Keep the unmodified effect in builds without upgrade-specific death art.
                if (std::any_of(node.children.begin(),node.children.end(),
                    [](const Node &n){ return n.field == "triggeredby"; })) continue;
            }
            if (type == "damoutflowupdate" || type == "imageupgradereborn") continue;
            if (type == "comanchetransportaiupdate") {
                node.header = "Behavior = ChinookAIUpdate " + word(node.header,2);
                node.children.erase(std::remove_if(node.children.begin(),node.children.end(),[](const Node &n) {
                    return n.field == "minheight" || n.field == "needsrunway" ||
                           n.field == "keepsparkingspacewhenairborne";
                }),node.children.end());
            }
            if (type == "weaponconditionupgrade") {
                node.header = "Behavior = WeaponSetUpgrade " + word(node.header,2);
                for (auto &part : node.children)
                    if (part.field == "addconditionflags") part = Node("WeaponSetFlag = " + word(part.header,1));
                node.children.erase(std::remove_if(node.children.begin(),node.children.end(),
                    [](const Node &n){ return n.field == "removeconditionflags"; }),node.children.end());
            }
        }
        out.push_back(std::move(node));
    }
    if (depth) throw std::runtime_error("Unterminated Reborn definition.");
}

// A child can precede its parent in a different file. Resolve the full parent
// chain before applying edits. Never mutate a shared parent or a sibling.
void merge(List &base, const List &changes)
{
    std::set<Text> replaced;
    for (const Node &item : changes) {
        const auto &field = item.field;
        if (field == "removemodule" || field == "replacemodule" || field == "overridemodule") {
            const Text tag = key(word(item.header,1));
            if (field == "replacemodule" && (tag == "prerequisites" || tag == "weaponset")) {
                base.erase(std::remove_if(base.begin(),base.end(),
                    [&](const Node &old){ return old.field == tag; }),base.end());
                Node replacement(word(item.header,1));
                replacement.block = true;
                replacement.children = item.children;
                base.push_back(std::move(replacement));
                continue;
            }
            auto target = std::find_if(base.begin(),base.end(),
                [&](const Node &n){ return n.module() && n.tag() == tag; });
            if (field == "overridemodule") {
                if (target != base.end()) merge(target->children,item.children);
            } else {
                if (target != base.end()) target = base.erase(target);
                if (field == "replacemodule") base.insert(target,item.children.begin(),item.children.end());
            }
            continue;
        }
        if (field == "addmodule") {
            base.insert(base.end(),item.children.begin(),item.children.end());
            continue;
        }
        const auto value = word(item.header,1);
        const bool delta = field == "kindof" && !value.empty() && (value[0] == '+' || value[0] == '-');
        if (!delta && !item.module() && replaced.insert(field).second) {
            base.erase(std::remove_if(base.begin(),base.end(),
                [&](const Node &old){ return old.field == field; }),base.end());
        }
        base.push_back(item);
    }
}

// Charge nested data before copying it. A large base with many tiny children
// must not multiply into an unbounded tree before the output cap is checked.
void chargeCopy(const List &source, size_t &remaining)
{
    for (const auto &node : source) {
        const size_t cost = sizeof(Node) + node.header.size() + node.field.size();
        if (cost > remaining) throw std::runtime_error("Reborn inheritance limit exceeded.");
        remaining -= cost;
        chargeCopy(node.children,remaining);
    }
}

using Index = std::map<Text,Node *>;
void resolve(Node &node, const Index &index, size_t &remaining, unsigned depth = 0)
{
    const bool image = node.field == "mappedimageinherit";
    if (!image && node.field != "objectinherit") return;
    if (depth >= 16) throw std::runtime_error("Cyclic or excessive Reborn inheritance.");
    auto parent = index.find(node.tag());
    if (parent == index.end()) throw std::runtime_error("Missing Reborn parent " + node.tag());
    resolve(*parent->second,index,remaining,depth+1);
    const List &source = parent->second->children;
    chargeCopy(source,remaining);
    List result = source;
    merge(result,node.children);
    node.children.swap(result);
    node.header = Text(image ? "MappedImage " : "Object ") + word(node.header,1);
    node.field = image ? "mappedimage" : "object";
}

void emit(Text &text, const List &nodes, size_t &bytes, const Text &module = {})
{
    for (auto &node : nodes) {
        if (module == "defaultproductionexitupdate" && node.field == "specialobject") continue;
        if ((module == "createobjectdie" || module == "fxlistdie" || module == "slowdeathbehavior")
            && node.field == "conflictswith") continue;
        if ((bytes += node.header.size()+5) > 64*1024*1024)
            throw std::runtime_error("Expanded Reborn data too large.");
        text += node.header + "\n";
        if (node.block) {
            emit(text,node.children,bytes,node.field == "behavior" ? key(word(node.header,1)) : Text());
            text += "End\n";
        }
    }
}
} // namespace

void adaptReborn(Files &files)
{
    std::map<Text,List> parsed;
    Index objects, images;
    size_t budget = 800000;
    for (auto &[path,data] : files) {
        const bool object = path.find("data/ini/object/") == 0;
        const bool image = path.find("data/ini/mappedimages/") == 0;
        std::istringstream in(data);
        if (object || image) {
            auto &nodes = parsed[path];
            readBlock(in,nodes,0,budget);
            auto &index = object ? objects : images;
            for (auto &node : nodes) index[key(word(node.header,1))] = &node;
        } else {
            Text raw, result;
            bool skip = false, inMission = false;
            while (std::getline(in,raw)) {
                Text line = adaptLine(raw);
                if (path == "data/ini/objectcreationlist.ini" && key(word(line)) == "hidesubobject")
                    line.clear();
                const Text block = key(word(line));
                if (path == "data/ini/campaign.ini") adaptCampaign(line,block,inMission);
                static const std::set<Text> commands = {
                    "begin_power_mode", "end_power_mode", "increase_observer_stats_font",
                    "decrease_observer_stats_font", "increase_observer_notification_font",
                    "decrease_observer_notification_font"
                };
                if ((block == "commandmap" && commands.count(key(word(line,1)))) ||
                    (block == "mousecursor" &&
                    (key(word(line,1)) == "cantpower" || key(word(line,1)) == "powermode"))) skip = true;
                if (!skip) result += line;
                if (block == "end") skip = false;
                result += '\n';
            }
            data = result.empty() ? "\n" : std::move(result);
        }
    }
    size_t bytes = 0, copyBudget = 128*1024*1024;
    for (auto &[path,nodes] : parsed) {
        auto &out = files.at(path);
        out.clear();
        for (auto &node : nodes)
            resolve(node,node.field == "mappedimageinherit" ? images : objects,copyBudget);
        emit(out,nodes,bytes);
        if (out.empty()) out = "\n";
    }
}
} // namespace Mods
