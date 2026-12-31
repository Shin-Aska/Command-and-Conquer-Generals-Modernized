#include "Vegetation/VegetationPlanting.h"
#include <locale>
#include <sstream>
#include <string>

namespace veg::planting {
using namespace artwork;
using namespace fp;
namespace {
struct Palette {
    const char* name;
    Model species[3];
    float size[3];
};
// The sizes are in world units. Each species has a sparse and a fuller form.
constexpr Palette palettes[]={
    {"Coast",     {SeaGrape,ScrewPine,BeachMorningGlory}, {8.4f,8.8f,7.6f}},
    {"Winter",    {WinterHeath,TawnySedge,RedTwigDogwood}, {9.8f,7.5f,8.3f}},
    {"Snow",      {WindBentPine,DwarfBirch,Cottongrass}, {8.2f,7.8f,7.1f}},
    {"Desert",    {Yucca,ThornAcacia,PricklyPear}, {7.8f,9.6f,8.5f}},
    {"Grassland", {Hazel,Clover,BlueLupine}, {8.6f,7.5f,6.7f}},
    {"Alpine",    {MugoPine,Houseleek,BlueGentian}, {7.5f,6.7f,6.5f}},
    {"Farmland",  {Blackberry,Thistle,FieldPoppy}, {7.8f,7.7f,7.8f}},
    {"Wetland",   {ElephantEars,RoyalFern,Pickerelweed}, {9.f,7.4f,7.9f}},
    {"Oasis",     {Tamarisk,Papyrus,Oleander}, {8.7f,8.6f,7.4f}},
    {"Autumn",    {LowbushBlueberry,VirginiaCreeper,Mushrooms}, {9.1f,7.2f,5.4f}}
};
static_assert(std::size(palettes)==unsigned(Biome::Autumn)+1);

bool sameName(std::string_view a,std::string_view b) {
    auto lower=[](char c) { return c>='A' && c<='Z'? c+('a'-'A'):int(c); };
    return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin(),
        [&](char x,char y) { return lower(x)==lower(y); });
}

// Sample one stable patch rank per 5x5 cells and a separate rank per root.
// Changing the camera, viewer or building clearings must not reshuffle a stand.
int localSpecies(Biome b,const ShrubSite& site,bool fern,int water2,bool field,int trees) {
    float first=.083f,second=.05f,accent=.019f;
    switch(b) {
    case Biome::Wetland: case Biome::Oasis: case Biome::Coast:
        if(water2>100 && b!=Biome::Coast) return -1;
        first=.15f; second=.12f; accent=.046f;
        if(water2>36 && b!=Biome::Coast) second=0;
        if(water2>36 && b==Biome::Wetland) accent=0;
        if(water2>100) { first=.025f; second=.01f; accent=0; }
        break;
    case Biome::Autumn:
        first=.049f; second=.035f; accent=trees && !field?.015f:0.f;
        break;
    case Biome::Farmland: if(!field) return -1; break;
    case Biome::Winter: case Biome::Snow: first=.10f; second=.07f; accent=.05f; break;
    case Biome::Desert: accent=.005f; break;
    case Biome::Grassland: if(trees>=2) accent=0; break;
    case Biome::Alpine: break;
    }
    const float rates[]={first,second,accent};
    for(int role=2;role>=0;--role) {
        const float probability=rates[role];
        if(!probability) continue;
        const float patch=unit(hash(site.x/5,site.y/5,710+role));
        const float pick=site.pick((fern?52:48)+role);
        // CDF of the weighted sum of two uniform samples, below the first knot.
        const float rank=.69f*patch+.31f*pick;
        if(rank*rank<2.f*.69f*.31f*probability) return role;
    }
    return -1;
}
} // namespace

void Landscape::paint(const char* name,BladeStyle style,unsigned cells) {
    area+=cells;
    if(nameHas(name,"snow") || nameHas(name,"icefield")) {
        snow+=cells;
        if(nameHasGrass(name) || nameHas(name,"forest")) woods+=cells;
    } else if(nameHas(name,"sand") || nameHas(name,"desert") || nameHas(name,"dune")) {
        sand+=cells;
    } else if(nameHasGrass(name)) green+=cells;
    if(nameHas(name,"swamp") || nameHas(name,"marsh") || nameHas(name,"wetland")) marsh+=cells;
    if(nameHas(name,"leaves") || nameHas(name,"autumn")) autumn+=cells;
    if(style==TALL_FIELD || nameHas(name,"crops") || nameHas(name,"wheat")) grain+=cells;
}

Biome Landscape::classify() const {
    if(!area) return Biome::Grassland;
    if(snow>area*.5f) return woods>area*.005f?Biome::Winter:Biome::Snow;
    if(snow>area*.015f) return Biome::Alpine;
    if(sand>area*.16f) {
        // Sandy islands can have almost no green paint. A small pool on
        // otherwise dry terrain still calls for oasis plants around its edge.
        if(water>area*.20f || (green>area*.15f && water>area*.03f)) return Biome::Coast;
        return water>area*.01f?Biome::Oasis:Biome::Desert;
    }
    if(autumn>area*.055f) return Biome::Autumn;
    if(marsh>area*.025f || water>area*.14f) return Biome::Wetland;
    // A few strips of straw-coloured grass also occur on ordinary pastures.
    if(grain>area*.16f) return Biome::Farmland;
    return Biome::Grassland;
}

const char* Plan::name() const {
    return palettes[unsigned(biome)].name;
}

bool Plan::read(std::string_view text,std::string_view map,int w,int h,int border) {
    entries.clear();
    biome=Biome::Grassland;
    map.remove_prefix(map.find_last_of("/\\")+1);
    if(map.empty() || border<0 || w<=0 || h<=0 || w>32767 || h>32767 || border>=std::min(w,h)/2)
        return false;
    bool active=false;
    int palette=-1;
    std::vector<Entry> parsed;
    std::istringstream row;
    row.imbue(std::locale::classic());
    while(!text.empty()) {
        const auto end=text.find('\n');
        auto line=text.substr(0,end);
        text.remove_prefix(end==text.npos?text.size():end+1);
        if(!line.empty() && line.back()=='\r') line.remove_suffix(1);
        if(line.empty() || line.front()==';') continue;
        if(line.front()=='[' && line.back()==']') {
            if(active) break;
            active=sameName(map,line.substr(1,line.size()-2));
            continue;
        }
        if(!active) continue;
        row.clear();
        row.str(std::string(line));
        if(palette<0) {
            std::string name;
            int x,y,b;
            if(!(row>>name>>x>>y>>b) || x!=w || y!=h || b!=border || !(row>>std::ws).eof()) return false;
            for(unsigned i=0;i<std::size(palettes);++i)
                if(name==palettes[i].name) palette=int(i);
            if(palette<0) return false;
            continue;
        }
        int x,y,form;
        char slot;
        float size;
        if(!(row>>x>>y>>slot>>form>>size) || x<0 || x>=w-1-2*border || y<0 || y>=h-1-2*border ||
           (slot!='S' && slot!='F') || form<0 || form>=6 || !(size>=1.f && size<=12.f) ||
           !(row>>std::ws).eof()) return false;
        const unsigned key=(unsigned(y)*w+x)*2u+unsigned(slot=='F');
        if(!parsed.empty() && key<=parsed.back().key) return false;
        parsed.push_back({key,{palettes[palette].species[form/2],size,bool(form&1)}});
    }
    if(parsed.empty()) return false;
    width=w;
    entries=std::move(parsed);
    biome=Biome(palette);
    return true;
}

Planting Plan::choose(const ShrubSite& site,const unsigned char* cell,BladeStyle style,
                      bool fern,const Tuft& tuft,int water2,bool field) const {
    const int x=site.x,y=site.y,trees=cell[BYTE_CANOPY];
    if(authored() && x>=0 && y>=0) {
        const Entry key{(unsigned(y)*width+x)*2u+unsigned(fern),{}};
        const auto at=std::lower_bound(entries.begin(),entries.end(),key);
        if(at!=entries.end() && at->key==key.key) return at->plant;
    }
    const auto tint=tuft.rank>>24;
    const bool arid=scrubGround(cell) || dryGround(cell) || style==DRY_GRASS;
    const bool woody=!fern && site.dry(arid);
    constexpr Model leafy[]={Bush,BushBroad,BushLow};
    Model model=fern?Fern:woody?Brush:tint<32?BushBerry:leafy[tint%3];
    if(model==BushBerry && (warm(biome) || biome==Biome::Autumn)) model=Bush;
    float size=fern?7.f*tuft.scale:site.radius();
    const float pick=site.pick(32);
    const float patch=shrubNoise(x/5.6f,y/5.6f,291);
    const bool ice=cellBare(cell)==BARE_SNOW;
    switch(biome) {
    case Biome::Winter: case Biome::Snow:
        model=biome==Biome::Snow?FrostedJuniper:pick>.58f?Winterberry:LowJuniper;
        size*=1.01f+pick*.26f;
        break;
    case Biome::Desert:
        if(!woody) {
            model=pick+.76f*patch>.83f?Bunchgrass:Sagebrush;
            size*=model==Sagebrush?1.04f:1.01f;
        } else if(pick>.63f) model=Sagebrush;
        else size*=.88f;
        break;
    case Biome::Oasis:
        if(water2<=25) {
            model=trees>=2 && pick>.62f?DatePalm:pick>.16f?Reeds:Fern;
            size*=.99f;
        } else if(arid || cellBare(cell)==BARE_DESERT) {
            model=pick<.47f?Bunchgrass:woody?Brush:Sagebrush;
        } else if(fern && pick>.54f) {
            model=DatePalm;
            size*=1.1f;
        }
        break;
    case Biome::Coast:
        if(ice || cellBare(cell)==BARE_DESERT || water2<=49) {
            model=ice || pick>.31f?SeaOats:FanPalm;
            size*=model==FanPalm?1.08f:1.22f;
        } else if(woody || (!fern && trees && pick>.88f)) model=FanPalm;
        break;
    case Biome::Wetland:
        if(water2<=25) {
            model=pick<.78f?Cattails:Fern;
            size*=model==Cattails?1.24f:1.04f;
        } else if(ice || woody || (!fern && pick>.87f)) {
            model=ice && pick>.54f?Fern:FanPalm;
            size*=1.12f;
        }
        break;
    case Biome::Alpine:
        if(!ice && !fern && pick>.81f && patch>.30f) model=Heather;
        else if(ice || woody || (!fern && (pick<.36f || !trees))) {
            model=AlpineJuniper;
            size*=1.19f;
        } else if(!fern && patch>.55f && pick>.81f) model=Heather;
        break;
    case Biome::Grassland:
        if(!fern) {
            if((pick+patch*.68f>1.255f && trees<=2) || (!trees && pick>.8f)) {
                model=WildRose;
                size*=1.13f;
            } else if(woody || !trees || (pick<.35f && trees<2)) {
                model=SpreadingShrub;
                size*=1.05f;
            } else size*=1.08f;
        }
        break;
    case Biome::Farmland:
        if(style==TALL_FIELD && (fern || pick<.49f)) {
            model=Wheat;
            size*=1.15f;
        } else if(woody || (!fern && pick<.20f)) {
            model=Hawthorn;
            size*=1.24f;
        } else if(!fern) model=BushLow;
        break;
    case Biome::Autumn:
        if(fern && (patch*.86f+pick>1.19f || (trees==1 && pick>.74f))) {
            model=CopperFern;
            size*=1.11f;
        } else if(woody || (!fern && trees<=2 && pick<.068f)) {
            model=GoldenBracken;
            size*=1.2f;
        } else if(!fern && pick>.79f && trees<2) model=CopperFern;
        break;
    }
    if(!authored()) {
        const int role=localSpecies(biome,site,fern,water2,field,trees);
        if(role>=0) {
            const auto& palette=palettes[unsigned(biome)];
            const float scale=.82f+.16f*std::clamp(size/7.f,.68f,1.3f);
            return {palette.species[role],palette.size[role]*scale+1.2f*site.pick(56)-.6f,site.pick(57)>.5f};
        }
    }
    return {model,size};
}

bool frost(Biome biome,Model model,bool snow,unsigned light) {
    if(model>=SeaGrape && model<Fern) return model==WindBentPine || model==DwarfBirch;
    if(biome==Biome::Snow) return true;
    if((biome==Biome::Alpine && light<=160) || model==Winterberry) return false;
    return snow;
}

bool dormantCell(Biome biome,int x,int y,const unsigned char* cell,bool wet) {
    if(wet || !cell[BYTE_LIGHT] || (cell[BYTE_KIND]&(KIND_BLADES|KIND_BORDER)) ||
       (cell[BYTE_FLAGS]&(CF_CLIFF|CF_STEEP))) return false;
    const bool desert=biome==Biome::Desert;
    const auto surface=cellBare(cell);
    if(desert) {
        if(surface!=BARE_DESERT && surface!=BARE_DIRT && surface!=BARE_ROCKY) return false;
    } else if(!winter(biome) || surface!=BARE_SNOW) return false;

    // Stands follow sheltered ground. Stagger the two grids so the seed
    // clusters do not trace a regular pattern across open snow or sand.
    const float grove=art::randomAt(x/5,y/4,704)*.40f+art::randomAt((x+2)/3,(y+2)/3,478)*.60f;
    float odds=desert?.039f:biome==Biome::Winter?.076f:.025f;
    if(cell[BYTE_CANOPY]) odds+=.145f;
    odds*=.26f+1.60f*art::smooth((grove-.33f)*3.1f);
    if(cell[BYTE_FLAGS]&CF_CLIFF_FOOT) odds+=.16f;
    return art::randomAt(x,y,474)<odds;
}

DormantPatch DormantPatch::at(Biome biome,int x,int y) {
    return {.66f*art::randomAt(x,y,190), .6f*art::randomAt(x,y,191),
            (biome==Biome::Desert?.215f:.16f)+.137f*art::randomAt(x,y,192),
            .66f+.66f*art::randomAt(x,y,472)};
}

float DormantPatch::density(float x,float y,bool field) const {
    const float dx=x-.17f-u, dy=y-.2f-v;
    const float taper=art::smooth(1.55f-1.32f*sqrtf(dx*dx+dy*dy)/radius);
    return taper*(field?1.34f:.83f);
}

namespace {
struct GrassPalette {
    Vec leaf;
    float height,meadowShare,seedShare,bloomThreshold,bloomShare;
};
// Shares are probabilities inside a suitable patch. The threshold controls
// how often an entire pocket of flowers appears, independently of its fullness.
constexpr GrassPalette grasses[]={
    {{.610f,.725f,.318f}, 3.16f,.66f,.68f,.780f,.50f}, // Coast
    {{.510f,.725f,.290f}, 2.93f,.58f,.61f,.840f,.50f}, // Winter
    {{.510f,.725f,.290f}, 2.93f,.58f,.61f,.840f,.50f}, // Snow
    {{.880f,.682f,.366f}, 2.93f,.58f,.61f,1.f,  0.f }, // Desert
    {{.510f,.725f,.290f}, 3.08f,.76f,.63f,.693f,.96f}, // Grassland
    {{.456f,.693f,.320f}, 3.10f,.69f,.57f,.718f,.78f}, // Alpine
    {{.675f,.739f,.323f}, 2.93f,.58f,.61f,.733f,.77f}, // Farmland
    {{.363f,.657f,.310f}, 3.83f,.78f,.41f,.781f,.50f}, // Wetland
    {{.640f,.727f,.302f}, 2.93f,.58f,.61f,.793f,.50f}, // Oasis
    {{.740f,.596f,.275f}, 2.75f,.50f,.83f,1.f,  0.f }, // Autumn
};
static_assert(std::size(grasses)==std::size(palettes));

float grassHeight(Biome biome,BladeStyle style,bool field,float swath) {
    float scale=style==TURF?1.f+.32f*swath:
                style==TALL_FIELD?(biome==Biome::Farmland?.96f:.65f)+swath*.12f:
                style==WOODLAND?.68f+.36f*swath:.61f+.38f*swath;
    if(biome==Biome::Autumn) scale*=.80f;
    if(field && (biome==Biome::Grassland || biome==Biome::Alpine)) scale*=.81f+.24f*swath;
    return scale;
}

void grassColour(Biome biome,BladeStyle style,bool field,float swath,
                 Vec local,Vec& root,Vec& tip,float& flowers) {
    const float group=.83f+.34f*swath;
    float soil=0;
    switch(biome) {
    case Biome::Grassland: case Biome::Alpine:
        tip=tip*(.80f*group)+Vec{.55f,.79f,.34f}*(.25f*group);
        root=root*.86f+Vec{.044f,.078f,.025f};
        flowers*=art::smooth((swath-.42f)*4.6f)*.74f;
        soil=.68f;
        break;
    case Biome::Autumn:
        tip=tip*(.74f*group)+Vec{.76f,.59f,.21f}*.28f;
        flowers*=.15f;
        soil=.34f;
        break;
    case Biome::Farmland:
        if(style==TALL_FIELD) {
            tip=tip*.47f+Vec{.96f,.756f,.23f}*(.64f*group);
            root=root*.65f+Vec{.197f,.12f,.027f};
        } else tip=tip*(.88f*group);
        flowers*=.3f;
        soil=style==TALL_FIELD?.44f:.68f;
        break;
    case Biome::Wetland: case Biome::Coast: case Biome::Oasis:
        tip=tip*(.72f*group)+Vec{.37f,.73f,.28f}*.30f;
        root=root*.92f+Vec{.03f,.065f,.029f};
        flowers*=.18f;
        break;
    default: break;
    }
    if(field && soil>0) tip=tip*(1.f-soil)+local*(.92f+.29f*swath)*soil;
}
} // namespace

void Grass::vary(Biome biome,const detail::Site& seed,const GrassSite& site,Vec ground) {
    const auto& palette=grasses[unsigned(biome)];
    const auto random=[&](int salt){return art::randomAt(seed.x,seed.y,salt);};
    const float x=site.x, y=site.y;
    const float swath=art::patch(x/62.f,y/62.f,226);
    // Both levels of detail sample the same wind-aligned bands in world space.
    const float along=x*site.windX+y*site.windY, across=x*site.windY-y*site.windX;
    const float flow=art::patch((along+across*.35f)/51.f,across/16.f,375);
    const float ribbon=art::patch((along+4.f*site.patch)/23.f,across/9.f,391);
    stretch=art::smooth((flow*.68f+.32f*ribbon-.31f)*2.65f);
    const float length=(.81f+.32f*site.patch+.26f*random(443))*site.edge;
    const float drift=art::patch(x/25.f,y/21.f,419);
    if(site.dormantScale>0) {
        form=GrassForm::Dormant;
    } else if(site.extra) {
        form=GrassForm::Fine;
    } else if(biome==Biome::Farmland && style==TALL_FIELD) {
        form=GrassForm::Crop;
    } else {
        float bloom=0;
        if(palette.bloomShare && site.canopy>.45f) {
            const float island=art::patch((x+5.f*site.patch)/13.f,(y+3.f*ribbon)/11.f,416);
            bloom=art::smooth((island*.73f+.27f*drift-palette.bloomThreshold)*20.f);
        }
        const float meadow=art::smooth((stretch*.67f+.33f*swath-.24f)*2.15f);
        if(random(441)<bloom*palette.bloomShare) {
            form=GrassForm::Bloom;
            flowers=.64f+.36f*bloom;
        } else if(random(438)<palette.meadowShare*(.21f+.79f*meadow)) {
            const float ripeness=art::patch(x/17.f,y/16.f,424);
            const float ripe=art::smooth((ripeness*.83f+.17f*site.patch-.52f)*4.2f);
            form=random(440)<ripe*palette.seedShare ? GrassForm::Seed : GrassForm::Meadow;
        } else if(style!=FLOWERS && random(442)<.20f+.45f*(1-stretch)) {
            form=GrassForm::Fine;
        }
    }

    if(form==GrassForm::Original || form==GrassForm::Crop) {
        height*=grassHeight(biome,style,site.field,swath);
        grassColour(biome,style,site.field,swath,ground,root,tip,flowers);
        if(form==GrassForm::Crop) {
            const float wave=art::smooth((flow*.69f+.31f*drift-.22f)*1.81f);
            height*=.94f+.24f*wave;
            tip=tip*(.932f+.103f*wave)+Vec{.058f,.034f,.006f}*wave;
        }
    } else if(form==GrassForm::Dormant) {
        const bool dry=biome==Biome::Desert;
        style=DRY_GRASS;
        height=length*(dry?2.43f:2.02f)*(.82f+.36f*random(459))*site.dormantScale;
        tip=(dry?Vec{.90f,.704f,.375f}:Vec{.70f,.603f,.436f})*(.83f+.28f*swath);
        root=dry?Vec{.345f,.218f,.088f}:Vec{.32f,.248f,.178f};
        if(!dry) tip=tip*.65f+Vec{.883f,.858f,.764f}*.35f;
    } else {
        const Vec leaf=style==DRY_GRASS ? grasses[unsigned(Biome::Desert)].leaf : palette.leaf;
        tip=(ground*.43f+leaf*.57f)*(.915f+.115f*swath+.06f*ribbon+.067f*stretch);
        root=ground*.26f+tip*.27f;
        if(form==GrassForm::Bloom) {
            style=FLOWERS;
            height=length*(1.97f+.62f*stretch);
        } else if(form==GrassForm::Fine) {
            style=TURF;
            height=length*(1.04f+.42f*flow)*(biome==Biome::Alpine?1.35f:1.f);
            tip=ground*.57f+tip*.43f;
        } else {
            style=form==GrassForm::Seed?DRY_GRASS:WOODLAND;
            height=palette.height*length*(.70f+.54f*stretch);
            if(site.field) height*=.965f;
            if(form==GrassForm::Seed) {
                tip=tip*.64f+Vec{.85f,.742f,.38f}*.36f;
                height*=1.055f;
            }
        }
    }
    sway=float(swayType(x+12.f*(ribbon-.5f),y+9.f*(drift-.5f),site.windX,site.windY,159.f));
    sway+=form==GrassForm::Fine?.117f:form==GrassForm::Dormant?.061f:form==GrassForm::Meadow?.013f:0.f;
}

unsigned Grass::bladeFlags(const detail::Site& seed,bool heads) const {
    auto shape=topology(style,seed.x,seed.y,heads,flowers);
    if(heads) {
        if((form==GrassForm::Seed || form==GrassForm::Dormant) &&
           art::randomAt(seed.x,seed.y,482)<(form==GrassForm::Seed?.61f:.27f)) shape|=256u;
        if(form==GrassForm::Bloom && art::randomAt(seed.x,seed.y,106)<.65f*flowers) shape|=256u;
    }
    // Bits 0..8 select an index list. The form and stretch sit below the
    // 8-bit root occlusion at 17 and the wind band at 25.
    return shape | (unsigned(form)<<9) | (unsigned(stretch*15.f+.5f)<<12) | (unsigned(sway)<<25);
}

int Grass::tuftRow(const detail::Site& seed,int& variant) const {
    constexpr int half=art::Tufts::variants/2;
    switch(form) {
    case GrassForm::Fine:
        return art::Tufts::Fine;
    case GrassForm::Meadow:
    case GrassForm::Seed:
    case GrassForm::Dormant:
        variant%=half;
        if(form==GrassForm::Seed || (form==GrassForm::Dormant && art::randomAt(seed.x,seed.y,483)<.44f))
            variant+=half;
        return art::Tufts::Meadow;
    default:
        return art::Tufts::rowFor(style);
    }
}
} // namespace veg::planting
