#pragma once
#include "Platform/VegetationEffects.h"

#include <iterator>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <utility>

namespace VegetationEffects {
struct ByName {
    using is_transparent=void;
    bool operator()(std::string_view a,std::string_view b) const {
        return std::lexicographical_compare(a.begin(),a.end(),b.begin(),b.end(),
            [](char x,char y) { return fold(x)<fold(y); });
    }
};

struct Rules {
    std::map<std::string,Rule,ByName> weapons,fields;

    Rule lookup(std::string_view weapon,std::string_view field={}) const {
        if (!field.empty()) {
            auto object=fields.find(field);
            if (object!=fields.end()) return object->second;
        }
        auto it=weapons.find(weapon);
        return it==weapons.end() ? Rule{} : it->second;
    }
};

// Parse separately from gameplay INIs, without interning names or entering
// the simulation checksum. Never leave half an override file active.
inline bool parse(std::string_view text,Rules& result,std::string& error) {
    Rules parsed;
    Rule* current=nullptr;
    unsigned line=0,seen=0;
    bool field=false;
    auto fail=[&](const char* reason) {
        error="line "+std::to_string(line)+" - "+reason;
        return false;
    };
    if (text.substr(0,3)=="\xef\xbb\xbf") text.remove_prefix(3);
    while (!text.empty()) {
        ++line;
        const auto end=text.find('\n');
        auto row=text.substr(0,end);
        text.remove_prefix(end==text.npos ? text.size() : end+1);
        if (row.size()>1024 || row.find('\0')!=row.npos) return fail("invalid line");
        row=row.substr(0,row.find(';'));
        std::istringstream in{std::string(row)};
        in.imbue(std::locale::classic());
        std::string key,value,extra;
        if (!current) {
            if (!(in>>key)) continue;
            field=equal(key,"Field");
            if ((!field && !equal(key,"Weapon")) || !(in>>value) || value.size()>255 || in>>extra)
                return fail("expected Weapon or Field followed by a template name");
            if (parsed.weapons.size()+parsed.fields.size()>=4096) return fail("too many rules");
            auto inserted=(field ? parsed.fields : parsed.weapons).emplace(value,Rule{});
            if (!inserted.second) return fail("duplicate template");
            current=&inserted.first->second;
            seen=0;
            continue;
        }
        std::string words(row);
        const auto equals=words.find('=');
        if (equals!=words.npos) {
            if (words.find_first_not_of(" \t")>=equals || words.find('=',equals+1)!=words.npos)
                return fail("expected key = value");
            words[equals]=' ';
        }
        in.str(words);
        if (!(in>>key)) continue;
        if (equal(key,"End") && equals==words.npos && !(in>>extra)) {
            if (!seen) return fail("empty rule");
            current=nullptr;
            continue;
        }
        if (equals==words.npos || !(in>>value) || in>>extra) return fail("expected key = value or End");
        unsigned flag=0;
        if (equal(key,"Effect")) {
            flag=1;
            static constexpr struct { const char* name; Effect effect; } choices[]={
                {"Auto",Effect::Auto},{"None",Effect::Off},{"Blast",Effect::Blast},
                {"Heavy",Effect::Heavy},{"Flame",Effect::Flame},{"BlueFlame",Effect::BlueFlame},
                {"Poison",Effect::Poison},
                {"Beta",Effect::Beta},{"Gamma",Effect::Gamma},{"Radiation",Effect::Radiation}
            };
            const auto* choice=std::find_if(std::begin(choices),std::end(choices),
                [&](const auto& c) { return equal(c.name,value); });
            if (choice==std::end(choices)) return fail("unknown effect");
            current->effect=choice->effect;
            if (field && (current->effect==Effect::Blast || current->effect==Effect::Heavy))
                return fail("blast effects require a weapon");
        } else {
            std::istringstream number(value);
            number.imbue(std::locale::classic());
            float v;
            if (!(number>>v) || !number.eof() || !std::isfinite(v)) return fail("expected a number");
            if (equal(key,"Radius")) {
                flag=2;
                if (v<4 || v>300) return fail("Radius must be 4 to 300");
                current->radius=v;
            } else if (!field && equal(key,"ScarRadius")) {
                flag=4;
                if (v!=0 && (v<6 || v>96)) return fail("ScarRadius must be 0 or 6 to 96");
                current->scar=v;
            } else if (!field && equal(key,"ShockwaveRadius")) {
                flag=8;
                if (v<0 || v>220) return fail("ShockwaveRadius must be 0 to 220");
                current->wave=v;
            } else return fail("unknown property");
        }
        if (seen&flag) return fail("duplicate property");
        seen|=flag;
    }
    if (current) return fail("missing End");
    result=std::move(parsed);
    error.clear();
    return true;
}
} // namespace VegetationEffects
