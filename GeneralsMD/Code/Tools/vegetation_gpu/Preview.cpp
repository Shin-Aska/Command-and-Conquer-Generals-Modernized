// Generals Modernized • separate opt-in vegetation experiment.
// Configure with -DZH_SDL_GPU_ONLY=ON -DZH_SDL_GPU_DRIVER=vulkan, then build
// vegetation_preview_gpu explicitly. No game install is required for the meadow.
#include "Renderer.h"
#include "Interactions.h"
#include "Overlay.h"
#include "SdlGpuFrame.h"
#include <SDL3/SDL.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <numeric>
#include <stdexcept>
#include <string>

namespace veg {
namespace {
using Clock=std::chrono::steady_clock;
double ms(Clock::time_point from,Clock::time_point to) {
    return std::chrono::duration<double,std::milli>(to-from).count();
}
constexpr const char* modes[]={"current","expanded","instanced","split"};
struct Run {
    Options o;
    Camera camera;
    int width=1440,height=810,warmup=60,frames=240,windowFrames=0;
    unsigned workers=0;
    bool test=false,verify=false,bench=false,hud=false,offscreen=false,origin=false,explicitMode=false;
    bool plain=false,grove=false,span=false,verifyEffects=false,at=false,paint=false;
    int seek=0;
    bool explicitFoliage=false,tour=false;
    std::vector<std::string> maps;
    Scenario scenario=Scenario::Trees;
    std::string scene,path,motion="still",capture,expected;
};

void help() {
    std::puts(R"(Generals Modernized | GPU vegetation preview
Usage: vegetation_preview_gpu [options]
  --scene FILE.vgp                  Terrain from prepare_map.py (default synthetic meadow)
  With no arguments a packaged preview starts the strike on Green Pastures.
  F7 cycles available maps next to the selected VGP, including the meadow.
  F8 visits the map, a vegetation close-up, the map edge and the grove.
  --tour                            Loop the guided demonstration on the selected map
                                    Works with --at and --capture for single frames
  --grove                           Start near a group of trees (default in the window)
  --plain                           Original grass-only control, disables interactions
  --paint-fire                      Open the interactive window with the fire brush selected
  --scenario trees|blast|shockwave|impact|firewall|vehicle|building|fire|mixed|stress|tank|timed|quench|nuclear
      nuclear flies in for 2 s, then shows a 30 s field and vehicle crossing.
  --haze-only                       Hide its ground flames, keeping radiation damage
  --no-heat                         Disable nuclear heat refraction
      tank drives through live fire. timed waits until the last segment has expired.
      quench extinguishes the same sweep at 4 s. Scorched vegetation causes no damage.
                                    Script at the initial camera, 30 fixed ticks/s
                                    impact is one hit, firewall uses moving timed patches
                                    fire, mixed and stress test free spread in the sandbox
  --at SECONDS                      Advance before capture or start of timing
                                    A scripted still defaults to a representative moment
                                    Benchmark advances one tick per measured frame
  --foliage base|high|ultra         Previous preview, native density, or lush vegetation
                                    Ultra is the default in the window and nuclear demo
  --mode current|expanded|instanced|split
      current     CPU clumps with the existing 56-80 patch fade
      expanded    CPU clumps with the same coverage as instanced
      instanced   32-byte clumps, shared indices, vertex shader expansion
      split       Current on left and instanced on right. Add --match for expanded left.
  The expanded reference checks its worst-case allocation against 1/16 of
  system RAM or 1 GiB, whichever is smaller. Timed tests fail on oversize views.
  --width W --height H              Output size in pixels (default 1440 x 810)
  --span S --origin X Y --yaw A --pitch A  Ground span and camera (degrees)
  --snow                            Snow cover, tire ruts, melt marks, steam and powder
  --no-contacts --no-light --no-field --wind 0..2 --density 0..1 --split 0.02..0.98
  --capture FILE.png [--hud]        Save a deterministic offscreen frame and exit
  --benchmark [--csv FILE.csv]      Offscreen, warm up then wait for GPU after each frame
  --frames N --warmup N             Benchmark samples (240) and warmup (60)
  --motion still|pan|zoom|jump      One circuit, one zoom sweep or jumps every 30 frames
  --stream                          Use a 3 ms rebuild budget and keep idle patches
                                    (on in the window, otherwise fill every view immediately)
  --workers 1..4                    Instanced patch builders, including the calling thread
                                    (default half of logical CPUs, capped at four)
  --expect-device STRING            Require substring of the actual SDL adapter name
  --self-test                       CPU placement, interaction and recovery checks
  --verify                          Check actual GPU captures, draw counts, uploads and handover
  --verify-effects                  Test interaction uploads, camera cuts and full recovery
  --window-frames N                 Exit after N interactive frames (smoke tests)
Keys: 1 current, 2 expanded, 3 instanced, 4 split, M match left side.
      Q pan, E blast, I fire brush, V drag vehicle route, B place depot, X clear.
      Fire brush: hold left to sustain, drag to paint. Patches cool 4 s after leaving them.
      A replay fire wall, P single flame impact, K pressure wave without ignition.
      F1 base, F2 high, F3 ultra foliage. Current always shows the original control.
      F4 replay missile, F5 clear radiation, F6 toggle ground fires on active radiation.
      F10 toggle nuclear heat distortion, including on a paused frame.
      F9 start/leave tour, Page Up/Down change chapter. Move the camera to take over.
      Y live crossing, N late crossing, U automatic quench, O toggle snow cover.
      J grove, D replay mixed demo, R restore vegetation, Tab stats, period steps one tick.
      Middle drag pans with any tool, right drag orbits, wheel zooms, drag divider to compare.
      Home resets, arrows move, F close, G game view, Z far, +/- density.
      C contacts, L sunlight, T field tufts, W wind, Space pause, H HUD, S capture, Esc quit.
Timings cover terrain, foliage, visual interactions, patch preparation and GPU completion.
No presentation, overlay, asset loading, game simulation or other game passes.)");
}

Run parse(int argc,char** argv) {
    Run a;
    for(int i=1;i<argc;++i) {
        const std::string k=argv[i];
        auto arg=[&]()->std::string {
            if(++i>=argc) throw std::runtime_error("Missing value for "+k);
            return argv[i];
        };
        auto number=[&](float lo,float hi) {
            auto text=arg();size_t n;
            float x=std::stof(text,&n);
            if(n!=text.size() || !std::isfinite(x) || x<lo || x>hi) throw std::runtime_error("Invalid value for "+k);
            return x;
        };
        auto integer=[&](int lo,int hi) {
            auto x=number(float(lo),float(hi));
            if(int(x)!=x) throw std::runtime_error("Integer required for "+k);
            return int(x);
        };
        if(k=="-h" || k=="--help") {help();std::exit(0);}
        else if(k=="--self-test") a.test=true;
        else if(k=="--verify") a.verify=true;
        else if(k=="--verify-effects") a.verifyEffects=true;
        else if(k=="--haze-only") a.o.falloutFires=false;
        else if(k=="--no-heat") a.o.falloutHeat=false;
        else if(k=="--plain") a.plain=true;
        else if(k=="--paint-fire") a.paint=true;
        else if(k=="--tour") a.tour=true;
        else if(k=="--grove") a.grove=true;
        else if(k=="--at") {a.seek=int(roundf(number(0,600)*Hertz));a.at=true;}
        else if(k=="--scenario") {
            const auto name=arg();
            auto entry=std::find(std::begin(Scenarios),std::end(Scenarios),name);
            if(entry==std::end(Scenarios)) throw std::runtime_error("Unknown scenario "+name);
            a.scenario=Scenario(entry-std::begin(Scenarios));
        }
        else if(k=="--benchmark") a.bench=true;
        else if(k=="--offscreen") a.offscreen=true;
        else if(k=="--warmup") a.warmup=integer(0,100000);
        else if(k=="--workers") a.workers=unsigned(integer(1,4));
        else if(k=="--frames") a.frames=integer(1,100000);
        else if(k=="--window-frames") a.windowFrames=integer(1,100000);
        else if(k=="--csv") a.path=arg();
        else if(k=="--scene") a.scene=arg();
        else if(k=="--capture") a.capture=arg();
        else if(k=="--expect-device") a.expected=arg();
        else if(k=="--hud") a.hud=true;
        else if(k=="--motion") a.motion=arg();
        else if(k=="--width") a.width=integer(320,8192);
        else if(k=="--height") a.height=integer(180,4320);
        else if(k=="--span") {a.camera.span=number(30,820);a.span=true;}
        else if(k=="--yaw") a.camera.yaw=number(-360,360);
        else if(k=="--pitch") a.camera.pitch=number(20,85);
        else if(k=="--origin") {a.camera.x=number(-20000,20000);a.camera.y=number(-20000,20000);a.origin=true;}
        else if(k=="--foliage") {
            auto value=arg();
            auto entry=std::find(std::begin(FoliageNames),std::end(FoliageNames),value);
            if(entry==std::end(FoliageNames)) throw std::runtime_error("Unknown foliage "+value);
            a.o.foliage=Foliage(entry-std::begin(FoliageNames));
            a.explicitFoliage=true;
        }
        else if(k=="--mode") {
            std::string value=arg();
            int n=0;while(n<4 && value!=modes[n]) ++n;
            if(n==4) throw std::runtime_error("Unknown mode "+value);
            a.o.mode=Mode(n);a.explicitMode=true;
        } else if(k=="--wind") a.o.wind=number(0,2);
        else if(k=="--density") a.o.density=number(0,1);
        else if(k=="--snow") a.o.snow=true;
        else if(k=="--no-light") a.o.light=false;
        else if(k=="--no-contacts") a.o.contacts=false;
        else if(k=="--no-field") a.o.field=false;
        else if(k=="--stream") a.o.stream=true;
        else if(k=="--match") a.o.match=true;
        else if(k=="--split") a.o.split=number(.02f,.98f);
        else throw std::runtime_error("Unknown option "+k);
    }
    if(a.bench || !a.path.empty()) {
        a.bench=true;
        if(!a.explicitMode) a.o.mode=Mode::Instanced;
        if(a.o.mode==Mode::Split || a.hud) throw std::runtime_error("Benchmark a single mode with the HUD off");
    }
    a.offscreen|=a.bench || a.verify || a.verifyEffects || !a.capture.empty();
    if(a.tour && (a.plain || a.bench || a.test || a.verify || a.verifyEffects || a.paint))
        throw std::runtime_error("The tour runs in the interactive preview or a single capture");
    if(a.paint && (a.plain || a.offscreen || a.test))
        throw std::runtime_error("The fire brush requires the interactive window");
    if(a.plain && (a.seek || a.scenario!=Scenario::Trees))
        throw std::runtime_error("The grass-only control has no scripted interactions");
    if(!a.explicitMode && !a.plain) a.o.mode=Mode::Instanced;
    if((!a.offscreen && !a.plain) || a.scenario!=Scenario::Trees) a.grove=!a.origin || a.grove;
    if(!a.tour && !a.at && !a.bench && !a.capture.empty() && a.scenario!=Scenario::Trees)
        a.seek=a.scenario==Scenario::Nuclear?10*Hertz:a.scenario==Scenario::Impact?1:a.scenario==Scenario::Shockwave?18:a.scenario==Scenario::Blast?12:
               a.scenario==Scenario::Mixed?47:a.scenario==Scenario::Tank?106:
               a.scenario==Scenario::Timed?258:a.scenario==Scenario::Quench?QuenchTick+3:2*Hertz;
    if(!a.explicitFoliage && !a.plain && (!a.offscreen || a.scenario==Scenario::Nuclear))
        a.o.foliage=Foliage::Ultra;
    if(!a.offscreen) a.o.stream=true;
    if(a.motion!="still" && a.motion!="pan" && a.motion!="zoom" && a.motion!="jump")
        throw std::runtime_error("Unknown motion "+a.motion);
    return a;
}

void check(bool ok,const std::string& where) {
    if(!ok) throw std::runtime_error(where+" ("+SDL_GetError()+")");
}
void capture(SdlGpuFrame& frame,const std::string& path,int w,int h) {
    std::vector<uint8_t> bytes;
    check(frame.Read_Back(frame.Back_Buffer(),w,h,bytes),"GPU readback");
    std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)> surface(
        SDL_CreateSurfaceFrom(w,h,SDL_PIXELFORMAT_BGRA32,bytes.data(),w*4),SDL_DestroySurface);
    check(surface && SDL_SavePNG(surface.get(),path.c_str()),"Save "+path);
    std::printf("Saved %s\n",path.c_str());
}

struct SampleTime {
    Stats stats;
    Camera camera;
    double record,submit,elapsed;
};

void writeCsv(const Run& a,const std::string& device,const std::vector<SampleTime>& data) {
    std::ofstream out;
    out.exceptions(std::ios::failbit|std::ios::badbit);
    out.open(a.path);
    out<<"gpu,mode,motion,width,height,frame,x,y,span,yaw,pitch,patches,eligible,coverage,clumps,triangles,"
         "tufts,grass_draws,blade_draws,bakes,waiting,stream,geometry_bytes,contacts_bytes,field_bytes,cpu_cache_bytes,"
         "upload_bytes,detail_upload_bytes,record_ms,submit_ms,frame_ms,"
         "instance_bytes,instance_edits,instance_replacements,scratch_bytes,workers,"
         "scenario,tick,visible_trees,toppled,burning_trees,grass_fires,vehicles,buildings,bursts,sprites,"
         "effect_draws,mask_pages,mask_upload,object_upload,effect_bytes,mask_cache_bytes,hot_zones,fire_target_bytes,"
         "jet,probe_hp,probe_exposed,contact_damage,scorched_trees,snow,fallout_ticks,ground_fires,radiation_damage,haze_bytes,foliage,shrubs,lilacs,scrub,ferns,edge_trees\n"
       <<std::fixed<<std::setprecision(6);
    int n=0;
    for(const auto& row:data) {
        const auto& s=row.stats;
        auto c=row.camera;
        out<<std::quoted(device)<<','<<modes[int(a.o.mode)]<<','<<a.motion<<','<<a.width<<','<<a.height<<','
           <<n<<','<<c.x<<','<<c.y<<','<<c.span<<','<<c.yaw<<','<<c.pitch<<','<<s.visible<<','<<s.eligible<<','
           <<s.coverage<<','<<s.clumps<<','<<s.triangles<<','<<s.tufts<<','<<s.draws<<','<<s.bladeDraws<<','
           <<s.bakes<<','<<s.waiting<<','<<a.o.stream<<','<<s.geometry<<','<<s.contacts<<','<<s.field<<','<<s.plantCache<<','<<s.uploaded<<','
           <<s.bladeUpload<<','<<row.record<<','<<row.submit<<','<<row.elapsed<<','
           <<s.instanceBytes<<','<<s.edits<<','<<s.replacements<<','<<s.scratchBytes<<','<<s.workers<<','
           <<(a.plain?"plain":Scenarios[int(a.scenario)])<<','<<(a.plain?0:a.seek+n+1)<<','
           <<s.visibleTrees<<','<<s.falling<<','<<s.burning<<','<<s.fires<<','<<s.vehicles<<','<<s.buildings<<','
           <<s.bursts<<','<<s.sprites<<','<<s.effectDraws<<','<<s.pages<<','<<s.maskUpload<<','<<s.objectUpload<<','
           <<s.effectBytes<<','<<s.maskCacheBytes<<','<<s.hotZones<<','<<s.fireTargetBytes<<','
           <<s.spraying<<','<<s.probeHp<<','<<s.exposed<<','<<s.contactDamage<<','<<s.scorchedTrees<<','<<a.o.snow<<','
           <<s.falloutLeft<<','<<s.groundFires<<','<<s.radiationDamage<<','<<s.hazeBytes<<','
           <<FoliageNames[int(a.o.mode==Mode::Current?Foliage::Base:a.o.foliage)]<<','
           <<s.shrubs<<','<<s.flowers<<','<<s.scrub<<','<<s.ferns<<','<<s.edgeTrees<<'\n';
        ++n;
    }
    out.close();
}

Camera path(const Run& a,const Scene& scene,int i) {
    auto c=a.camera;
    float t=art::Tau*i/a.frames;
    if(a.motion=="pan") {
        c.x+=120*sinf(t);
        c.y+=55*(1-cosf(t));
        c.yaw+=15*sinf(t);
    }
    if(a.motion=="zoom") c.span=200-145*cosf(t);
    if(a.motion=="jump" && (i/30)%2) {
        c.x+=scene.width*CellSize*(c.x<scene.world(scene.width/2)?.24f:-.24f);
        c.y+=scene.height*CellSize*(c.y<scene.world(scene.height/2)?.17f:-.17f);
    }
    scene.constrain(c);
    return c;
}

void headless(Run a,const Scene& scene,SdlGpuFrame& f,Renderer& r,const std::string& device) {
    const int frames=a.bench?a.frames:1,warmup=a.bench?a.warmup:0;
    std::vector<SampleTime> data;
    data.reserve(frames);
    Tour tour;
    std::unique_ptr<Interactions> world;
    if(!a.plain) {
        world=std::make_unique<Interactions>(scene);
        if(a.tour) {
            tour.winter=a.o.snow;
            tour.show(a.seek,*world,a.camera,a.o);
            a.scenario=world->scenario;a.seek=world->tick;
        } else {
            world->surface.setSnow(a.o.snow,0);
            world->reset(a.scenario,scene.surface(a.camera.x,a.camera.y));
            world->advance(a.seek);
        }
    }
    auto idle=[&]{check(SDL_WaitForGPUIdle(f.Device()),"Wait for GPU");};
    // Static warm-up frames precede all scripted events. Account for
    // shader and noise setup there, as when entering the interactive view.
    if(warmup && world && a.scenario==Scenario::Nuclear) r.prepareFallout();
    if(warmup && world && (a.scenario==Scenario::Nuclear || tankDemo(a.scenario) || a.scenario==Scenario::Impact || a.scenario==Scenario::Firewall ||
       a.scenario==Scenario::Fire || a.scenario==Scenario::Mixed || a.scenario==Scenario::Stress))
        r.prepareFire();
    idle();
    double first=0;
    Overlay hud;
    hud.interactions=bool(world);hud.scenario=a.scenario;
    if(a.tour) hud.tour=&tour;
    for(int i=-warmup;i<frames;++i) {
        const Camera c=path(a,scene,std::max(0,i));
        const auto start=Clock::now();
        if(world && i>=0 && a.bench) world->advance();
        float time=i/60.f+a.seek/float(Hertz);
        Stats s=r.render(c,a.o,a.width,a.height,time,world.get());
        if(a.hud) r.overlay(hud.paint(a.width,a.height,scene.name,device,c,a.o,r.left(),s,0));
        const auto recorded=Clock::now();
        check(f.Flush(),"Submit");
        const auto submit=Clock::now();
        idle();
        const auto end=Clock::now();
        if(i==-warmup) first=ms(start,end);
        if(i>=0) data.push_back({s,c,ms(start,recorded),ms(recorded,submit),ms(start,end)});
    }
    if(!a.capture.empty()) capture(f,a.capture,a.width,a.height);
    if(!a.path.empty()) writeCsv(a,device,data);
    std::vector<double> times;
    for(const auto& value:data) times.push_back(value.elapsed);
    std::sort(times.begin(),times.end());
    auto percentile=[&](int percent){return times[(times.size()*percent-1)/100];};
    const auto& s=data[0].stats;
    std::printf("mode=%s frames=%d warmup=%d motion=%s x=%.2f y=%.2f span=%.3f patches=%u cells=%u "
                "coverage=%.5f clumps=%u triangles=%u tufts=%u grass_draws=%u blade_draws=%u "
                "geometry=%llu contacts=%llu field=%llu first_ms=%.3f median_ms=%.4f p95_ms=%.4f mean_ms=%.4f\n",
        modes[int(a.o.mode)],frames,warmup,a.motion.c_str(),data[0].camera.x,data[0].camera.y,data[0].camera.span,
        s.visible,s.eligible,s.coverage,s.clumps,s.triangles,s.tufts,s.draws,s.bladeDraws,
        (unsigned long long)s.geometry,(unsigned long long)s.contacts,(unsigned long long)s.field,first,
        percentile(50),percentile(95),std::accumulate(times.begin(),times.end(),0.)/frames);
    if(world) {
        const auto& t=world->totals;
        std::printf("scenario=%s tick=%d trees=%zu visible=%u toppled=%u tree_ignitions=%u grass_ignitions=%u "
                    "blasts=%u crushed=%u tracks=%u built=%u removed=%u mask_rejected=%u\n",
                    Scenarios[int(a.scenario)],world->tick,world->trees.size(),data.back().stats.visibleTrees,
                    t.knocked,t.treeIgnitions,t.ignitions,t.blasts,t.crushed,t.tracks,t.placed,t.removed,world->surface.rejected);
        const auto& cover=data.back().stats;
        std::printf("foliage=%s shrubs=%u lilacs=%u scrub=%u ferns=%u edge_trees=%u cover_bytes=%zu\n",
                    FoliageNames[int(a.o.mode==Mode::Current?Foliage::Base:a.o.foliage)],
                    cover.shrubs,cover.flowers,cover.scrub,cover.ferns,cover.edgeTrees,
                    scene.cover.capacity()*sizeof(Sprout)+scene.offsets.capacity()*sizeof(unsigned));
        if(world->scenario==Scenario::Nuclear) {
            const auto& last=data.back().stats;
            std::printf("fallout_left=%d ground_fires=%u radiation_damage=%u probe_hp=%d haze_bytes=%llu\n",
                        last.falloutLeft,last.groundFires,last.radiationDamage,last.probeHp,
                        (unsigned long long)last.hazeBytes);
        }
        if(tankDemo(world->scenario))
            std::printf("probe_hp=%d contact_damage=%u scorched_trees=%u extinguished=%u snow=%d\n",
                        world->tank.probeHp,t.contactDamage,t.scorchedTrees,t.extinguished,a.o.snow);
    }
}

// Read back actual GPU work. Matching triangle counts alone would miss a
// broken storage binding, a colour packing error or a misplaced split.
void verify(const Run& a,const Scene& scene,SdlGpuFrame& f,Renderer& renderer) {
    const int w=a.width,h=a.height;
    const auto pixels=size_t(w)*h;
    Options o;
    o.split=.375f;
    o.foliage=a.o.foliage;
    const bool base=o.grassTier(scene)==Foliage::Base;
    Camera c=a.camera;
    auto draw=[&](Mode mode,std::vector<uint8_t>& bgra) {
        o.mode=mode;
        const Stats result=renderer.render(c,o,w,h,.7f);
        check(f.Read_Back(f.Back_Buffer(),w,h,bgra),"Verification readback");
        if(bgra.size()!=pixels*4) throw std::runtime_error("Invalid readback extent");
        return result;
    };
    for(float span:{84.f,172.f,258.523f,355.f,774.707f}) {
        c.span=span;
        std::vector<uint8_t> stock,ref,gpu,split;
        auto current=draw(Mode::Current,stock);
        auto expanded=draw(Mode::Expanded,ref);
        auto instanced=draw(Mode::Instanced,gpu);
        auto repeat=renderer.render(c,o,w,h,1.4f);
        check(f.Flush(),"Repeated GPU frame");
        if(repeat.uploaded || repeat.bakes) throw std::runtime_error("Unexpected stationary geometry upload");
        draw(Mode::Split,split);
        if(expanded.clumps!=instanced.clumps || expanded.triangles!=instanced.triangles ||
           expanded.tufts!=instanced.tufts || instanced.coverage!=expanded.coverage ||
           (current.visible>=detail::DETAIL_SLOTS && current.clumps>0) ||
           (base && current.visible<=56 && current.clumps!=instanced.clumps) ||
           (span>=(o.foliage==Foliage::Ultra?551:355) && (instanced.clumps || instanced.geometry || (base && gpu!=stock))) ||
           (base && current.coverage==expanded.coverage && stock!=ref))
            throw std::runtime_error("Draw counts or coverage differ");
        size_t error=0,outliers=0,changed=0,seam=0;
        for(size_t i=0;i<pixels;++i) {
            int worst=0;
            bool differs=false;
            const auto& side=int(i%w)<int(w*o.split)?stock:gpu;
            for(size_t k=i*4;k<i*4+3;++k) {
                int d=std::abs(int(gpu[k])-int(ref[k]));
                error+=d;
                worst=std::max(worst,d);
                differs|=stock[k]!=gpu[k];
                seam+=std::abs(int(side[k])-int(split[k]));
            }
            outliers+=worst>20;changed+=differs;
        }
        double mean=double(error)/(pixels*3);
        std::printf("check span=%.3f patches=%u cells=%u current=%u matched=%u triangles=%u tufts=%u "
                    "rgb_mae=%.6f over20_pct=%.6f changed_pct=%.4f split_mae=%.6f\n",span,instanced.visible,
                    instanced.eligible,current.clumps,instanced.clumps,instanced.triangles,instanced.tufts,mean,
                    100.*outliers/pixels,100.*changed/pixels,double(seam)/(pixels*3));
        // The compact representation quantises tint and samples root light at
        // the clump centre. Allow small colour differences and edge rounding.
        if(mean>2 || outliers>pixels/50 || seam>pixels*3/100 ||
           (instanced.clumps>1000 && !current.clumps && !changed))
            throw std::runtime_error("GPU image comparison failed");
    }
    // Exercise shrinking and growing prefixes, holes, multi-dispatch edits,
    // and the partially resident frames of a jump, with actual GPU readbacks.
    o.mode=Mode::Instanced;
    uint64_t checked=0,edits=0;
    unsigned frames=0,largest=0;
    auto inspect=[&] {
        auto s=renderer.render(c,o,w,h,.7f);
        if(s.clumps) renderer.verifyInstances();
        else check(f.Flush(),"Empty verification frame");
        checked+=s.clumps;
        edits+=s.edits;
        largest=std::max(largest,s.edits);
        ++frames;
        return s;
    };
    c=a.camera;
    c.span=258.523f;
    for(float density:{1.f,.99f,.8f,.82f,1.f,.95f,.77f,.72f,.85f,.88f,.97f,1.f}) {
        o.density=density;
        c.x+=3.f;c.yaw+=.5f;
        scene.constrain(c);
        inspect();
    }
    for(auto level:{Foliage::Base,Foliage::Ultra,Foliage::High,Foliage::Ultra,a.o.foliage}) {
        o.foliage=level;
        inspect();
        if(auto hold=inspect();hold.bakes || hold.uploaded) throw std::runtime_error("Unstable foliage switch");
    }
    Run jump=a;
    jump.motion="jump";
    jump.camera.span=258.523f;
    c=path(jump,scene,30);
    o.stream=true;
    for(unsigned step=0;;++step) {
        if(!inspect().waiting) break;
        if(step>scene.curved.size()+scene.field.size())
            throw std::runtime_error("Streaming did not converge");
    }
    if(auto stable=inspect();stable.uploaded || stable.bakes || stable.waiting)
        throw std::runtime_error("Finished stream repeated patch work");
    std::printf("stream_check frames=%u clumps=%llu edits=%llu largest=%u\n",frames,
                (unsigned long long)checked,(unsigned long long)edits,largest);
}

void verifyEffects(const Run& a,const Scene& scene,SdlGpuFrame& f,Renderer& renderer) {
    Camera c=Interactions::grove(scene);
    const Camera saved=c;
    Options options;
    options.mode=Mode::Instanced;options.snow=a.o.snow;
    Interactions world(scene);
    world.surface.setSnow(options.snow,0);
    const Vec origin=scene.surface(c.x,c.y);
    // Winter Wolf has no ground grass. Place the mixed ignition on the
    // nearby conifers, keeping the original clearing for the crossing.
    const bool winterGrove=scene.name=="Winter Wolf";
    const Vec mixedOrigin=winterGrove ? scene.surface(c.x+18,c.y+18) : origin;
    using Image=std::vector<uint8_t>;
    auto draw=[&](Image& image) {
        const auto stats=renderer.render(c,options,a.width,a.height,.7f,&world);
        check(f.Read_Back(f.Back_Buffer(),a.width,a.height,image),"Interaction readback");
        if(image.size()!=size_t(a.width)*a.height*4) throw std::runtime_error("Bad interaction image");
        return stats;
    };
    Image initial,active,stable,away,reset;
    const auto start=draw(initial);
    if(!start.visibleTrees || !start.effectDraws) throw std::runtime_error("No object geometry at grove");
    const auto quiet=draw(stable);
    if(quiet.uploaded || quiet.bakes || stable!=initial) throw std::runtime_error("Idle state changed");
    world.reset(Scenario::Mixed,mixedOrigin);
    world.advance(50);
    const auto after=draw(active);
    auto maskHash=[&] {
        uint64_t hash=0;
        for(const auto& pg:world.surface.pages) for(auto pixel:pg.pixels) hash=hash*31+pixel;
        return hash;
    };
    const auto originalMask=maskHash();
    if(active==initial || !after.pages || !after.maskUpload || !after.sprites || !after.bursts ||
       !after.vehicles || !after.buildings || !after.falling || !after.burning ||
       after.instanceBytes || after.bakes || after.clumps!=start.clumps)
        throw std::runtime_error("Mixed demo failed, or rebuilt grass geometry");
    const auto paused=draw(stable);
    if(paused.uploaded || active!=stable || paused.effectDraws+1!=after.effectDraws)
        throw std::runtime_error("Paused state changed or redeposited its density grid");
    for(auto mode:{Mode::Current,Mode::Expanded,Mode::Split}) {
        options.mode=mode;
        const auto other=draw(stable);
        if(!other.bursts || !other.visibleTrees || other.maskUpload || other.objectUpload)
            throw std::runtime_error("Changing LOD mode lost visual state");
    }
    options.mode=Mode::Instanced;
    c.x+=540;c.y-=700;scene.constrain(c);
    draw(away);
    c=saved;draw(stable);
    if(stable!=active || away==active) throw std::runtime_error("Camera cut lost interaction state");
    world.advance(100);
    const auto spread=draw(stable);
    if(stable==active || !spread.maskUpload || spread.bakes || spread.instanceBytes)
        throw std::runtime_error("Fire spread or track updates rebuilt grass");
    world.advance(85*Hertz);
    const auto recovered=draw(reset);
    if(reset!=initial || recovered.pages || recovered.bursts || recovered.fires || recovered.burning ||
       recovered.buildings || recovered.vehicles || recovered.falling)
        throw std::runtime_error("Recovered scene differs from its starting image");
    world.reset(Scenario::Mixed,mixedOrigin);
    for(int i=0;i<50;++i) {
        world.advance();
        if(i%5==1) draw(stable); // exercise partial texture uploads, including growth
    }
    const auto repeated=draw(stable);
    if(stable!=active) {
        unsigned count=0,peak=0;
        for(unsigned i=0;i<stable.size();++i) if(stable[i]!=active[i]) {
            ++count;peak=std::max(peak,unsigned(std::abs(int(stable[i])-active[i])));
        }
        std::printf("Replay differences: channels=%u max=%u mask_equal=%d atlas=%llu->%llu\n",count,peak,
                    maskHash()==originalMask,(unsigned long long)after.effectBytes,(unsigned long long)repeated.effectBytes);
        throw std::runtime_error("Replayed scene differs from its first capture");
    }
    world.reset();
    draw(reset);
    if(reset!=initial) throw std::runtime_error("Reset left visible marks or objects");
    // Read back the last hot frame, first cold frame and the return to
    // unmarked ground. Check that the light target cannot leak across them.
    if(scene.name=="Green Pastures" || winterGrove) {
        for(int ticks:{1,WallTicks}) {
            world.reset();
            if(!world.contact(origin,ContactRadius,ticks)) throw std::runtime_error("Test contact failed");
            world.advance(ticks-1);
            auto hot=draw(active);
            if(hot.hotZones!=1 || !hot.fireTargetBytes || hot.fires || hot.burning || active==initial)
                throw std::runtime_error("Bad active source");
            if(draw(stable).uploaded || active!=stable) throw std::runtime_error("Paused source changed");
            world.advance();
            auto cold=draw(stable);
            if(cold.hotZones || cold.fires || cold.burning || stable==active || stable==initial)
                throw std::runtime_error("Contact did not leave a cold trail");
            world.advance(30*Hertz);
            if(draw(reset).pages || reset!=initial) throw std::runtime_error("Fire trail did not recover");
        }
        world.reset();
        if(!world.paint(origin)) throw std::runtime_error("Fire brush missed grove");
        world.advance(WallTicks+Hertz);
        if(draw(active).hotZones!=1 || active==initial || draw(stable).uploaded || active!=stable)
            throw std::runtime_error("Stationary fire brush changed or went out");
        if(!world.paint(origin+Vec{40,0,0})) throw std::runtime_error("Fire brush drag");
        world.advance();
        world.stopPainting();
        if(draw(stable).hotZones!=5 || active==stable)
            throw std::runtime_error("Brush stroke did not fill the gap");
        world.advance(WallTicks-1);
        if(draw(active).hotZones!=1) throw std::runtime_error("Wrong painted patch expiry order");
        world.advance();
        if(draw(stable).hotZones || active==stable || stable==initial)
            throw std::runtime_error("Fire brush did not leave cold ground");
        world.advance(30*Hertz);
        if(draw(reset).pages || reset!=initial) throw std::runtime_error("Brush stroke did not recover");
        world.reset(Scenario::Tank,origin);
        world.advance(SweepEnd);
        const auto wall=draw(active);
        if(!wall.spraying || wall.hotZones!=19 || wall.fires || wall.burning)
            throw std::runtime_error("Missing jet or incorrect wall ignition");
        c.yaw=142;c.pitch=77;
        draw(away);
        c=saved;
        const auto returned=draw(stable);
        if(returned.effectDraws+1!=wall.effectDraws || stable==away)
            throw std::runtime_error("Orbit failed to reuse the tank's density field");
        // Keep a pristine post-orbit reference with the same instance slots
        // for the final reset check below.
        world.reset();draw(initial);
        if(stable!=active) {
            // Streaming can give two equal-depth blades a different draw order.
            // Accept a changed channel only if both images reproduce it exactly
            // with no tank, wall, vehicle, marks or smoke at either endpoint.
            unsigned terrain=0;
            for(size_t j=0;j<active.size();++j) if(stable[j]!=active[j]) {
                if(active[j]!=reset[j] || stable[j]!=initial[j])
                    throw std::runtime_error("Camera return changed the tank or its effects");
                ++terrain;
            }
            std::printf("Orbit control reproduced %u changed background channels.\n",terrain);
        }
        // Compare the reused density against a fresh deposit at the same
        // camera and instance layout. This comparison must be byte exact.
        world.reset(Scenario::Tank,origin);
        world.advance(SweepEnd-1);draw(away);
        world.advance();
        if(draw(active).effectDraws!=wall.effectDraws || stable!=active)
            throw std::runtime_error("Reused and rebuilt tank volumes differ");
        world.advance(QuenchTick-SweepEnd);
        const auto crossing=draw(active);
        if(crossing.hotZones!=19 || crossing.fires || crossing.burning || !crossing.exposed ||
           !crossing.contactDamage || crossing.probeHp>=100)
            throw std::runtime_error("Live wall missed passing vehicle");
        world.advance(WallEnd-QuenchTick);
        const auto ashes=draw(active);
        if(ashes.hotZones || ashes.burning || ashes.fires || ashes.exposed || !ashes.scorchedTrees ||
           ashes.probeHp>=crossing.probeHp || active==initial || !world.contacts.empty())
            throw std::runtime_error("Expired wall did not leave a cold scar");
        world.advance(2*Hertz);
        if(draw(stable).probeHp!=ashes.probeHp) throw std::runtime_error("Damage after wall expiry");
        world.reset(Scenario::Quench,origin);
        world.advance(QuenchTick-1);
        draw(away);
        world.advance();
        const auto cold=draw(stable);
        if(cold.hotZones || cold.fires || cold.burning || cold.exposed || stable==active || stable==away ||
           cold.probeHp>=100 || cold.probeHp<=ashes.probeHp || !world.totals.extinguished)
            throw std::runtime_error("Extinguishing left active fire");
        world.advance(3*Hertz);
        if(draw(reset).probeHp!=cold.probeHp) throw std::runtime_error("Cold trail caused damage");
        world.reset(Scenario::Timed,origin);
        world.advance(LateStart+120);
        const auto timed=draw(away);
        if(timed.probeHp!=100 || timed.hotZones || timed.fires || timed.burning || away==active)
            throw std::runtime_error("Timed control ignited vegetation");
        world.reset();draw(reset);
        if(reset!=initial) throw std::runtime_error("Tank reset left a trace");
        std::printf("tank_check sources=%u marked_trees=%u vehicle_hp=%d control_hp=%d quench_hp=%d volume_reuse=exact\n",
                    wall.hotZones,ashes.scorchedTrees,ashes.probeHp,timed.probeHp,cold.probeHp);
    }
    // Check the mask alone. Smoke and object draws must not conceal a
    // missing ground/grass binding, including across the far-field handoff.
    for(float span:{84.f,355.f,774.707f}) {
        c.span=span;
        world.reset();draw(initial);
        world.surface.add({Surface::Blast,origin,{1,0,0},43,0,0});world.refresh();
        auto marked=draw(stable);
        if(!marked.maskUpload || marked.bakes || marked.instanceBytes || initial==stable)
            throw std::runtime_error("Ground mark lost at a detail transition");
        world.advance(35*Hertz);
        auto clean=draw(reset);
        if(reset!=initial || clean.maskCacheBytes || clean.pages || clean.effectBytes>=marked.effectBytes)
            throw std::runtime_error("Ground mark recovery or storage retirement failed");
    }
    // A nearby shrub skirt must not conceal a regression on the painted
    // flats. Check the actual material under both desert camera bookmarks,
    // then exercise the streamed instance revision across both quality cuts.
    if(scene.name=="Tournament Desert") {
        const Camera dune=viewpoint(scene,2),flat=viewpoint(scene,3);
        auto material=[&](Camera camera,Foliage tier) {
            if(!scene.contains(camera.x,camera.y)) throw std::runtime_error("Invalid desert bookmark");
            const Cell& cell=scene.at(scene.cell(camera.x),scene.cell(camera.y));
            return scene.sample(cell,.5f,.5f,.5f,tier).kind;
        };
        for(auto tier:{Foliage::High,Foliage::Ultra})
            if(material(dune,tier)!=fp::NO_BLADES || material(flat,tier)!=fp::DRY_GRASS)
                throw std::runtime_error("Desert soil and grassy flat classifications disagree");
        if(material(flat,Foliage::Base)!=fp::NO_BLADES)
            throw std::runtime_error("Base desert placement changed");
        world.reset();
        c=flat;
        options.foliage=Foliage::High;
        const auto sparse=draw(away);
        options.foliage=Foliage::Ultra;
        const auto full=draw(active);
        options.foliage=Foliage::High;
        if(!sparse.clumps || !full.clumps || active==away || draw(stable).clumps!=sparse.clumps || stable!=away)
            throw std::runtime_error("Grassy flat lost across quality switch");
        std::printf("desert_check flat=covered dune=bare high=%u ultra=%u restored=exact\n",sparse.clumps,full.clumps);
    }
    // Check the foliage and hazard at exactly the same view and simulation tick.
    // Compare actual pixels, including the complete, unclipped split sides.
    world.reset();
    c=saved;c.span=258.523f;
    options.foliage=Foliage::Base;
    const auto base=draw(initial);
    options.foliage=Foliage::High;
    const auto high=draw(away);
    options.foliage=Foliage::Ultra;
    const auto lush=draw(active);
    const auto hold=draw(stable);
    if(scene.name=="Tournament Desert" && (!high.clumps || !lush.clumps || !lush.shrubs || !lush.scrub))
        throw std::runtime_error("Missing desert grasses or shrubs");
    if(base.shrubs || base.ferns || base.edgeTrees || (!scene.hasSteppe && base.clumps!=high.clumps) ||
       high.shrubs>lush.shrubs || high.ferns>lush.ferns || hold.uploaded || hold.bakes || active!=stable ||
       (scene.name=="Green Pastures" && (!high.shrubs || !lush.ferns || lush.clumps<=high.clumps ||
                                        initial==away || active==away)))
        throw std::runtime_error("Foliage selection, coverage or idle uploads");
    options.mode=Mode::Current;
    draw(away);
    options.mode=Mode::Split;
    draw(stable);
    for(int y=0;y<a.height;++y) {
        const size_t first=size_t(y)*a.width*4,mid=first+size_t(a.width/2)*4;
        if(std::memcmp(stable.data()+first,away.data()+first,mid-first) ||
           std::memcmp(stable.data()+mid,active.data()+mid,first+a.width*4-mid))
            throw std::runtime_error("Split leaked objects, blades or shadows across the divider");
    }
    options.mode=Mode::Instanced;
    options.foliage=Foliage::Base;
    draw(reset);
    if(initial!=reset) throw std::runtime_error("Base foliage changed after comparison");

    c.span=305;
    options.foliage=Foliage::Ultra;
    // F10 only changes refraction. Check the pixels, the lifetime of its
    // scene copy and the simulation at the same paused tick, including F6.
    auto checkHeat=[&](bool visible) {
        const auto on=draw(stable);
        options.falloutHeat=false;
        const auto off=draw(initial);
        options.falloutHeat=true;
        const auto restored=draw(reset);
        const uint64_t copy=visible?uint64_t(a.width)*a.height*4:0;
        if((stable!=initial)!=visible || reset!=stable || on.hazeBytes!=off.hazeBytes+copy ||
           on.hazeBytes!=restored.hazeBytes || off.uploaded || restored.uploaded ||
           on.groundFires!=off.groundFires || on.probeHp!=off.probeHp ||
           on.radiationDamage!=off.radiationDamage || on.falloutLeft!=off.falloutLeft)
            throw std::runtime_error("Nuclear refraction changed the simulation or failed to toggle");
    };
    world.reset(Scenario::Nuclear,origin);
    world.advance(Fallout::Impact-1);
    checkHeat(false);
    world.advance(1+WaveTicks/2);
    checkHeat(true);
    world.advance(10*Hertz-world.tick);
    const auto hot=draw(active);
    if(!hot.hazeBytes || !hot.groundFires || hot.falloutLeft!=22*Hertz ||
       !hot.pages || hot.hotZones || hot.burning || hot.fires || draw(stable).uploaded || stable!=active)
        throw std::runtime_error("Missing, unstable or spreading radiation fires");
    options.falloutFires=false;
    const auto haze=draw(away);
    if(away==active || haze.groundFires || haze.hazeBytes!=hot.hazeBytes ||
       haze.radiationDamage!=hot.radiationDamage || haze.probeHp!=hot.probeHp)
        throw std::runtime_error("Haze comparison changed the hazard");
    checkHeat(true);
    options.falloutFires=true;
    draw(stable);
    if(stable!=active || !world.cleanFallout()) throw std::runtime_error("Could not restore or clear fallout");
    const auto cleared=draw(reset);
    if(reset==active || reset==away || !cleared.pages || cleared.groundFires || cleared.falloutLeft ||
       cleared.hazeBytes || cleared.exposed || draw(stable).uploaded || reset!=stable)
        throw std::runtime_error("Field cleanup failed to retire heat and haze");
    checkHeat(false);
    world.reset(Scenario::Nuclear,origin);
    world.advance(10*Hertz);
    if(draw(stable).groundFires!=hot.groundFires || stable!=active)
        throw std::runtime_error("Replayed strike changed after early cleanup");
    world.advance(Fallout::Impact+Fallout::Duration-world.tick-1);
    const auto last=draw(away);
    world.advance();
    const auto expired=draw(stable);
    if(last.falloutLeft!=1 || !last.hazeBytes || expired.hazeBytes || expired.groundFires ||
       expired.exposed || !expired.pages || expired.radiationDamage!=last.radiationDamage)
        throw std::runtime_error("Incorrect radiation boundary frame");
    checkHeat(false);
    std::printf("foliage_check base=%u high=%u ultra=%u shrubs=%u ferns=%u edge=%u split=exact\n",
                base.clumps,high.clumps,lush.clumps,lush.shrubs,lush.ferns,lush.edgeTrees);
    std::printf("fallout_check fires=%u damage=%u haze_bytes=%llu retired_bytes=%llu pause=exact replay=exact refraction=verified\n",
                hot.groundFires,hot.radiationDamage,(unsigned long long)hot.hazeBytes,
                (unsigned long long)expired.hazeBytes);
    std::printf("interaction_check trees=%u toppled=%u burning=%u fire=%u pages=%u sprites=%u "
                "mask_upload=%u object_upload=%u paused=exact returned=exact recovered=exact replay=exact\n",
                after.visibleTrees,after.falling,after.burning,after.fires,after.pages,after.sprites,
                after.maskUpload,after.objectUpload);
}

bool interactive(Run&,const Scene&,SdlGpuFrame&,Renderer&,const std::string&,SDL_Window*);

void availableMaps(Run& a) {
    namespace fs=std::filesystem;
    const char* base=SDL_GetBasePath();
    const auto dir=a.scene.empty()?fs::path(base?base:".")/"run":fs::path(a.scene).parent_path();
    if(!a.scene.empty()) a.maps.push_back(a.scene);
    for(auto filename:{"green-pastures.vgp","winter-wolf.vgp","desert.vgp"}) {
        const auto file=dir/filename;
        if(file.filename()!=fs::path(a.scene).filename() && fs::is_regular_file(file))
            a.maps.push_back(file.string());
    }
    a.maps.emplace_back(); // Synthetic meadow, available without game data.
}

int run(Run a) {
    if(a.test) {
        verifyGrass();
        verifyInteractions();
        std::puts("Grass topology, placement, prefix selection and distance checks passed.");
        return 0;
    }
    if(a.offscreen) SDL_SetHint("ZH_OFFSCREEN_FRAMES","1");
    check(SDL_Init(SDL_INIT_VIDEO),"SDL video");
    std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)> window(nullptr,SDL_DestroyWindow);
    if(!a.offscreen) {
        window.reset(SDL_CreateWindow("Generals Modernized  /  Vegetation preview",a.width,a.height,SDL_WINDOW_RESIZABLE));
        check(bool(window),"Create window");
        SDL_SetWindowMinimumSize(window.get(),880,500);
    }
    std::string error;
    std::unique_ptr<SdlGpuFrame> frame(SdlGpuFrame::Create(window.get(),a.width,a.height,error,false));
    if(!frame) throw std::runtime_error("Create GPU frame: "+error);
    auto gpu=frame->Device();
    std::string device=SDL_GetStringProperty(SDL_GetGPUDeviceProperties(gpu),SDL_PROP_GPU_DEVICE_NAME_STRING,"unknown");
    if(device.find(a.expected)==std::string::npos)
        throw std::runtime_error("Expected adapter containing "+a.expected+", got "+device);
    if(!a.offscreen && !a.plain) availableMaps(a);
    for(;;) {
        Scene scene(a.scene);
        auto start=a.grove?Interactions::grove(scene):scene.start;
        if(!a.origin) {a.camera.x=start.x;a.camera.y=start.y;}
        if(!a.span && a.scenario==Scenario::Nuclear) a.camera.span=305;
        else if(a.grove && !a.span) a.camera.span=tankDemo(a.scenario)?136:start.span;
        scene.constrain(a.camera);
        std::printf("GPU %s | %s | %s | %dx%d\n",device.c_str(),SDL_GetGPUDeviceDriver(gpu),scene.name.c_str(),a.width,a.height);
        Renderer renderer(*frame,scene,a.workers);
        bool next=false;
        if(a.verify || a.verifyEffects) {
            if(a.verify) verify(a,scene,*frame,renderer);
            if(a.verifyEffects) verifyEffects(a,scene,*frame,renderer);
        }
        else if(a.offscreen) headless(a,scene,*frame,renderer,device);
        else next=interactive(a,scene,*frame,renderer,device,window.get());
        check(SDL_WaitForGPUIdle(gpu),"Finish preview scene");
        if(!next) break;
        auto current=std::find(a.maps.begin(),a.maps.end(),a.scene);
        a.scene=current==a.maps.end() || ++current==a.maps.end()?a.maps.front():*current;
        a.o.snow=std::filesystem::path(a.scene).filename()=="winter-wolf.vgp";
        a.camera={};a.grove=true;a.origin=a.span=a.paint=false;a.seek=0;
    }
    return 0;
}

bool interactive(Run& a,const Scene& scene,SdlGpuFrame& f,Renderer& r,const std::string& gpu,SDL_Window* window) {
    Camera camera=a.camera;
    Options o=a.o;
    int width=a.width,height=a.height,frames=0,interval=0;
    float time=a.seek/float(Hertz),fps=0,since=0;
    double fraction=0;
    Overlay hud;
    hud.interactions=!a.plain;hud.scenario=a.scenario;
    std::unique_ptr<Interactions> world;
    if(!a.plain) {
        world=std::make_unique<Interactions>(scene);
        world->surface.setSnow(a.o.snow,0);
        if(!a.tour) {
            world->reset(a.scenario,scene.surface(camera.x,camera.y));
            world->advance(a.seek);
        }
    }
    bool done=false,save=false,next=false;
    int bookmark=0;
    hud.multiMap=a.maps.size()>1;
    enum Drag { None, Pan, Orbit, Split, Route, Paint } drag=None;
    Vec route{};
    uint64_t until=0;
    auto notice=[&](const std::string& message){
        hud.message=message;until=SDL_GetTicks()+1800;
    };
    auto move=[&](float dx,float dy) {
        float c=cosf(camera.yaw*Degrees),s=sinf(camera.yaw*Degrees);
        camera.x+=dx*c-dy*s;
        camera.y+=dx*s+dy*c;
    };
    auto pick=[&](float x,float y,Vec& p) {
        if(x<0 || y<0 || x>=width || y>=height || hud.blocks(x,y)) return false;
        View view(camera,scene.elevation(camera.x,camera.y),float(width)/height);
        return scene.pick(view,2*x/width-1,1-2*y/height,p);
    };
    auto endDrag=[&]{
        if(drag==Paint) world->stopPainting();
        drag=None;
    };
    auto brush=[&](float x,float y){
        Vec p;
        if(x<0 || y<0 || x>=width || y>=height) endDrag();
        else if(pick(x,y,p)) world->paint(p);
        else world->stopPainting();
    };
    auto tool=[&](Tool mode,const char* hint){
        if(!world) return;
        endDrag();hud.tool=mode;notice(hint);
    };
    auto use=[&](Vec p) {
        switch(hud.tool) {
            case Tool::Pan: break;
            case Tool::Vehicle: drag=Route;route=p;break;
            case Tool::Blast: if(!world->blast(p)) notice("CHOOSE OPEN GROUND");break;
            case Tool::Fire:
                drag=Paint;
                if(!world->paint(p)) notice("CHOOSE OPEN GROUND");
                break;
            case Tool::Build: if(!world->build(p)) notice("CHOOSE A FLAT OPEN SITE");break;
            case Tool::Clear: if(!world->clear(p)) notice("CLICK A DEPOT OR FIRE");break;
        }
    };
    auto restart=[&](Scenario mode){
        if(!world) return;
        endDrag();fraction=time=0;hud.scenario=mode;hud.tool=Tool::Pan;
        if(mode!=Scenario::Trees) {
            if(mode==Scenario::Nuclear) {
                if(!world->exposed(scene.surface(camera.x,camera.y))) camera=Interactions::grove(scene);
                camera.span=305;r.prepareFallout();
            } else {
                camera=Interactions::grove(scene);
                if(tankDemo(mode)) camera.span=136;
            }
            hud.paused=false;
        }
        world->reset(mode,scene.surface(camera.x,camera.y));
        notice(mode==Scenario::Trees?"VEGETATION RESTORED":
               mode==Scenario::Nuclear?"MISSILE INBOUND  /  RADIATION LASTS 30 S":
               mode==Scenario::Tank?"CROSSING LIVE FIRE  /  WATCH VEHICLE HP":
               mode==Scenario::Timed?"LATE CROSSING  /  SCORCH ONLY":
               mode==Scenario::Quench?"EXTINGUISH AT 4 S  /  WATCH VEHICLE HP":
               mode==Scenario::Firewall?"MOVING FIRE WALL  /  4 S PER SEGMENT":
               mode==Scenario::Shockwave?"PRESSURE WAVE  /  NO FIRE":
               mode==Scenario::Impact?"SINGLE HIT  /  NO SPREAD":"MIXED SPREAD TEST  /  SPACE TO PAUSE");
    };
    Tour tour;
    auto show=[&](int frame) {
        tour.show(frame,*world,camera,o);
        bookmark=tour.chapter==Tour::Close?2:tour.chapter==Tour::Edge?3:0;
        time=world->tick/float(Hertz);
        hud.scenario=world->scenario;
    };
    auto startTour=[&](int frame) {
        endDrag();fraction=0;hud.paused=false;hud.message.clear();hud.tool=Tool::Pan;
        hud.tour=&tour;tour.chapter=-1;tour.winter=o.snow;
        world->cursor={};
        r.prepareFallout();
        show(frame);
    };
    auto takeOver=[&] {
        if(!hud.tour) return;
        world->stopPainting();
        hud.tour=nullptr;
        fraction=0;
    };
    auto key=[&](SDL_Keycode code){
        if(code==SDLK_F10 && world) {
            o.falloutHeat=!o.falloutHeat;
            notice(o.falloutHeat?"NUCLEAR HEAT HAZE ON":"NUCLEAR HEAT HAZE OFF");
            return;
        }
        if(code==SDLK_F9 && world) {
            if(hud.tour) takeOver(); else startTour(0);
            return;
        }
        if(hud.tour) {
            if(code==SDLK_PAGEUP || code==SDLK_PAGEDOWN) {
                fraction=0;show(tour.jump(code==SDLK_PAGEUP?-1:1));return;
            }
            if(code==SDLK_PERIOD) {hud.paused=true;show(tour.frame+1);return;}
            if(code!=SDLK_SPACE && code!=SDLK_H && code!=SDLK_S && code!=SDLK_F7 && code!=SDLK_ESCAPE)
                takeOver();
        }
        // Keep the brush at its last position on a camera jump.
        if(drag==Paint && (code==SDLK_J || code==SDLK_HOME || code==SDLK_F || code==SDLK_G || code==SDLK_Z))
            endDrag();
        switch(code) {
            case SDLK_ESCAPE: done=true;break;
            case SDLK_Q: tool(Tool::Pan,"DRAG TO PAN  /  RIGHT DRAG TO ORBIT");break;
            case SDLK_E: tool(Tool::Blast,"CLICK TO BLAST  /  MIDDLE DRAG TO PAN");break;
            case SDLK_I:
                tool(Tool::Fire,tankDemo(hud.scenario) || o.mode==Mode::Split ?
                     "HOLD OR DRAG TO PAINT  /  4 S PER PATCH":"NO SPREAD  /  X TO EXTINGUISH");
                break;
            case SDLK_O:
                o.snow=!o.snow;
                if(world) world->surface.setSnow(o.snow,world->tick);
                notice(o.snow?"SNOW COVER  /  STEAM AND MELT":"SNOW COVER OFF");
                break;
            case SDLK_F1: case SDLK_F2: case SDLK_F3:
                o.foliage=Foliage(code-SDLK_F1);
                if(o.mode==Mode::Current) o.mode=Mode::Instanced;
                break;
            case SDLK_F4: restart(Scenario::Nuclear);break;
            case SDLK_F7:
                if(hud.multiMap) {endDrag();next=done=true;}
                break;
            case SDLK_F8:
                endDrag();
                bookmark=(bookmark+1)%4;
                camera=viewpoint(scene,bookmark);
                scene.constrain(camera);
                notice(bookmark==1?"OPENING VIEW":bookmark==2?"CLOSE VIEW":bookmark==3?
                       (scene.name=="Tournament Desert"?"GRASSY FLATS":"MAP EDGE"):"GROVE");
                break;
            case SDLK_F5:
                if(world && world->cleanFallout()) notice("FIELD CLEARED  /  RESIDUAL SCORCH ONLY");
                break;
            case SDLK_F6:
                o.falloutFires=!o.falloutFires;
                notice(o.falloutFires?"RADIATION WITH GROUND FIRES":"HAZE ONLY  /  DAMAGE UNCHANGED");
                break;
            case SDLK_Y: restart(Scenario::Tank);break;
            case SDLK_N: restart(Scenario::Timed);break;
            case SDLK_U: restart(Scenario::Quench);break;
            case SDLK_A: restart(Scenario::Firewall);break;
            case SDLK_K: restart(Scenario::Shockwave);break;
            case SDLK_P: restart(Scenario::Impact);break;
            case SDLK_V: tool(Tool::Vehicle,"DRAG A ROUTE  /  CLICK FOR A SHORT DRIVE");break;
            case SDLK_B: tool(Tool::Build,"CLICK TO BUILD  /  X TO REMOVE");break;
            case SDLK_X: tool(Tool::Clear,"CLICK A DEPOT TO REMOVE OR A FIRE TO EXTINGUISH");break;
            case SDLK_J: camera=Interactions::grove(scene);break;
            case SDLK_R: restart(Scenario::Trees);break;
            case SDLK_D: restart(Scenario::Mixed);break;
            case SDLK_TAB: hud.details=!hud.details;break;
            case SDLK_PERIOD:
                hud.paused=true;time+=1.f/Hertz;
                if(world) world->advance();
                break;
            case SDLK_1: case SDLK_2: case SDLK_3: case SDLK_4: o.mode=Mode(code-SDLK_1);break;
            case SDLK_M: o.match=!o.match;o.mode=Mode::Split;break;
            case SDLK_HOME: camera=a.camera;o.split=.5f;break;
            case SDLK_F: camera.span=84;break;
            case SDLK_G: camera.span=258.523f;break;
            case SDLK_Z: camera.span=774.707f;break;
            case SDLK_SPACE: hud.paused=!hud.paused;break;
            case SDLK_L: o.light=!o.light;break;
            case SDLK_W: o.wind=o.wind>0?0:a.o.wind>0?a.o.wind:1;break;
            case SDLK_C: o.contacts=!o.contacts;break;
            case SDLK_T: o.field=!o.field;break;
            case SDLK_H: hud.visible=!hud.visible;break;
            case SDLK_S: save=true;break;
            case SDLK_PLUS: case SDLK_EQUALS: case SDLK_KP_PLUS: o.density=std::min(1.f,o.density+.1f);break;
            case SDLK_MINUS: case SDLK_KP_MINUS: o.density=std::max(0.f,o.density-.1f);break;
        }
    };
    if(world) r.prepareFire();
    if(a.scenario==Scenario::Nuclear && !a.tour) r.prepareFallout();
    if(a.tour) startTour(a.seek);
    if(a.paint) key(SDLK_I);
    check(f.Configure_Presentation(true),"Configure presentation");
    auto last=Clock::now();
    while(!done) {
        auto now=Clock::now();
        float elapsed=std::chrono::duration<float>(now-last).count();
        last=now;
        float dt=std::min(elapsed,.1f);
        since+=elapsed;
        if(since>.5f) {fps=interval/since;interval=0;since=0;}
        if(SDL_GetTicks()>=until) hud.message.clear();
        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            switch(e.type) {
                case SDL_EVENT_QUIT: case SDL_EVENT_WINDOW_CLOSE_REQUESTED: done=true;break;
                case SDL_EVENT_WINDOW_FOCUS_LOST:
                case SDL_EVENT_WINDOW_MINIMIZED:
                    endDrag();hud.mx=hud.my=-1;break;
                case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                    if(drag==Paint) endDrag();
                    hud.mx=hud.my=-1;break;
                case SDL_EVENT_MOUSE_BUTTON_UP:
                    if(drag==Route && e.button.button==SDL_BUTTON_LEFT && world) {
                        float scale=SDL_GetWindowPixelDensity(window);
                        Vec dest;
                        if(pick(e.button.x*scale,e.button.y*scale,dest)) {
                            if(distance2(dest,route)<9)
                                dest=route+along(camera.yaw*Degrees)*std::min(camera.span,130.f);
                            if(!world->vehicle(route,dest)) notice("CHOOSE A CLEAR ROUTE");
                        }
                    }
                    if(drag!=Paint || e.button.button==SDL_BUTTON_LEFT) endDrag();
                    break;
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                    if(e.window.data1>0 && e.window.data2>0 &&
                       (width!=e.window.data1 || height!=e.window.data2)) {
                        if(drag==Paint) endDrag();
                        width=e.window.data1;height=e.window.data2;
                        check(f.Resize(width,height),"Resize preview");
                    }
                    break;
                case SDL_EVENT_KEY_DOWN:
                    // Some X11 layouts send a modifier before a function
                    // key. Only the command should end or advance the tour.
                    if(e.key.scancode>=SDL_SCANCODE_LCTRL && e.key.scancode<=SDL_SCANCODE_RGUI) break;
                    if(!e.key.repeat || e.key.key==SDLK_MINUS || e.key.key==SDLK_EQUALS) key(e.key.key);
                    break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                    float scale=SDL_GetWindowPixelDensity(window);
                    float x=e.button.x*scale,y=e.button.y*scale;
                    if(drag==Paint) endDrag();
                    hud.mx=int(x);hud.my=int(y);
                    if(e.button.button!=SDL_BUTTON_LEFT || !hud.blocks(x,y)) takeOver();
                    if(e.button.button==SDL_BUTTON_RIGHT) drag=Orbit;
                    else if(e.button.button==SDL_BUTTON_MIDDLE) drag=Pan;
                    else if(e.button.button==SDL_BUTTON_LEFT) {
                        if(auto code=hud.at(x,y)) key(code);
                        else if(hud.blocks(x,y)) break;
                        else if(o.mode==Mode::Split && fabsf(x-width*o.split)<=12*hud.scale) drag=Split;
                        else if(!world || hud.tool==Tool::Pan) drag=Pan;
                        else {
                            Vec p;
                            if(pick(x,y,p)) use(p);
                        }
                    }
                    break;
                }
                case SDL_EVENT_MOUSE_MOTION: {
                    float scale=SDL_GetWindowPixelDensity(window);
                    hud.mx=int(e.motion.x*scale);hud.my=int(e.motion.y*scale);
                    if(drag==Paint) {
                        if(!(e.motion.state&SDL_BUTTON_LMASK)) endDrag();
                        else if(!hud.paused) brush(e.motion.x*scale,e.motion.y*scale);
                        else world->stopPainting();
                    }
                    float k=camera.span*scale/height;
                    if(drag==Split) o.split=std::clamp(e.motion.x*scale/width,.02f,.98f);
                    if(drag==Orbit) {camera.yaw-=.23f*e.motion.xrel;camera.pitch+=.18f*e.motion.yrel;}
                    if(drag==Pan) move(-e.motion.xrel*k,e.motion.yrel*k/sinf(camera.pitch*Degrees));
                    scene.constrain(camera);
                    break;
                }
                case SDL_EVENT_MOUSE_WHEEL:
                    takeOver();
                    camera.span*=powf(.89f,e.wheel.y*(e.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?-1:1));
                    break;
            }
        }
        if(done) break;
        if(SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED) {SDL_Delay(50);continue;}
        const bool* keys=SDL_GetKeyboardState(nullptr);
        move((keys[SDL_SCANCODE_RIGHT]-keys[SDL_SCANCODE_LEFT])*camera.span*dt,
             (keys[SDL_SCANCODE_UP]-keys[SDL_SCANCODE_DOWN])*camera.span*dt);
        scene.constrain(camera);
        if(!hud.paused) {time+=dt;if(world) fraction+=dt*Hertz;}
        if(hud.tour) {
            int ticks=hud.paused?0:int(fraction);
            if(ticks) {fraction-=ticks;show(tour.frame+ticks);}
            time=world->tick/float(Hertz);
        } else if(world) {
            int ticks=hud.paused?0:int(fraction);
            // Show the hit even if several ticks accumulated during setup.
            if(hud.scenario==Scenario::Impact && world->tick==0 && ticks>1) ticks=1;
            // Camera motion can change the point under a stationary mouse.
            if(drag==Paint && ticks) brush(float(hud.mx),float(hud.my));
            fraction-=ticks;world->advance(ticks);
            auto& cursor=world->cursor;
            cursor.tool=hud.tool;cursor.drag=drag==Route;
            cursor.show=hud.visible && (drag==None || drag==Route || drag==Paint) && hud.tool!=Tool::Pan &&
                        pick(float(hud.mx),float(hud.my),cursor.destination);
            cursor.at=cursor.drag?route:cursor.destination;
            cursor.valid=cursor.show && world->allowed(hud.tool,cursor.at);
        }
        Stats s;
        try {s=r.render(camera,o,width,height,time,world.get());}
        catch(const ReferenceTooLarge&) {
            o.match=false;
            if(o.mode==Mode::Expanded) o.mode=Mode::Instanced;
            hud.visible=true;
            notice(o.mode==Mode::Split?"CPU LIMIT / SHOWING CURRENT":"CPU LIMIT / SHOWING INSTANCED");
            s=r.render(camera,o,width,height,time,world.get());
        }
        if(save && !s.waiting && !r.left().waiting) {
            const auto name="vegetation-"+std::to_string(SDL_GetTicksNS())+".png";
            capture(f,name,width,height);
            save=false;notice("SAVED "+name);
        }
        if(hud.visible) r.overlay(hud.paint(width,height,scene.name,gpu,camera,o,r.left(),s,fps));
        check(f.Present(nullptr),"Present");
        ++interval;
        if(a.windowFrames && ++frames>=a.windowFrames) break;
    }
    if(next) {
        a.tour=hud.tour!=nullptr;
        a.scenario=hud.scenario;a.o=o;a.width=width;a.height=height;
        if(a.windowFrames) a.windowFrames=std::max(1,a.windowFrames-frames);
    }
    return next;
}
} // namespace
} // namespace veg

int main(int argc,char** argv) {
    int result=1;
    try {
        auto options=veg::parse(argc,argv);
        if(argc==1 || (argc==2 && options.tour)) {
            if(const char* root=SDL_GetBasePath()) {
                auto path=std::filesystem::path(root)/"run"/"green-pastures.vgp";
                if(std::filesystem::is_regular_file(path)) {
                    options.scene=path.string();
                    if(!options.tour) options.scenario=veg::Scenario::Nuclear;
                }
            }
        }
        result=veg::run(std::move(options));
    }
    catch(const std::exception& e) {std::fprintf(stderr,"vegetation_preview_gpu: %s\n",e.what());}
    SDL_Quit();
    return result;
}
