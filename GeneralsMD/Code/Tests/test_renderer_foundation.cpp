// Capability honesty, capture identity, explicit target formats, and delayed native uniforms.
#include "PosixDevice9.h"
#include "SdlGpuFrame.h"
#include "Vegetation/FireVolume.h"
#include "Platform/HazardCloud.h"
#include "Vegetation/VegetationDraw.h"
#include "Vegetation/VegetationCover.h"
#include "Vegetation/VegetationPlanting.h"
#include "Vegetation/CoverRules.h"
#include "Vegetation/VegetationEvents.h"
#include "Vegetation/VegetationGpu.h"
#include "Platform/VegetationEffectsConfig.h"
#include "Vegetation/InstanceStream.h"
#include "SdlSceneCapture.h"
#include "SdlRenderMatrix.h"
#include "SdlSceneContext.h"
#include "SdlGpuParticlesContext.h"
#include "SdlResourceMirror.h"
#include "SdlLegacyPipeline.h"
#include "../Libraries/Source/WWVegas/WW3D2/sdl3shadercompile.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include <cmath>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static std::vector<uint16_t> read_half(SdlGpuFrame &frame, const SdlTarget &target)
{
    std::vector<uint16_t> result;
    if (!frame.Flush()) { CHECK(false); return result; }
    SDL_GPUTransferBufferCreateInfo info = {};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD; info.size = target.Width * target.Height * 8;
    SDL_GPUTransferBuffer *transfer = SDL_CreateGPUTransferBuffer(frame.Device(), &info);
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(frame.Device());
    CHECK(transfer && commands);
    if (!transfer || !commands) {
        if (transfer) SDL_ReleaseGPUTransferBuffer(frame.Device(), transfer);
        if (commands) SDL_CancelGPUCommandBuffer(commands);
        return result;
    }
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands); CHECK(copy);
    if (!copy) { SDL_CancelGPUCommandBuffer(commands); SDL_ReleaseGPUTransferBuffer(frame.Device(), transfer); return result; }
    SDL_GPUTextureRegion source = {}; source.texture = target.Colour;
    source.w = target.Width; source.h = target.Height; source.d = 1;
    SDL_GPUTextureTransferInfo destination = {}; destination.transfer_buffer = transfer;
    destination.pixels_per_row = target.Width; destination.rows_per_layer = target.Height;
    SDL_DownloadFromGPUTexture(copy, &source, &destination); SDL_EndGPUCopyPass(copy);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands); CHECK(fence);
    if (fence) {
        CHECK(SDL_WaitForGPUFences(frame.Device(), true, &fence, 1));
        const void *mapped = SDL_MapGPUTransferBuffer(frame.Device(), transfer, false); CHECK(mapped);
        if (mapped) {
            result.resize(target.Width * target.Height * 4);
            std::memcpy(result.data(), mapped, info.size); SDL_UnmapGPUTransferBuffer(frame.Device(), transfer);
        }
        SDL_ReleaseGPUFence(frame.Device(), fence);
    }
    SDL_ReleaseGPUTransferBuffer(frame.Device(), transfer);
    return result;
}

static void check_interactive_vegetation()
{
    using namespace veg;
    // Packing a cell slope must preserve the snow flag, RGB, topology,
    // root occlusion and even the highest wind band on both grass LODs.
    for(uint32_t snowBit:{0u,0x80000000u}) {
        const uint32_t flags=(fp::SWAY_TYPES<<25)|(213u<<17)|fp::TURF;
        Plant test{{},1,snowBit|0x123456u,0,0,flags};
        GrassNormal::encode(0,0).pack(test);
        CHECK((test.base&0x80ffffffu)==(snowBit|0x123456u));
        CHECK((test.flags&0x1fffffffu)==flags);
        CHECK((((test.base>>24)&127u)|((test.flags>>29)<<7))==(16u|(16u<<5)));
    }
    Battlefield field(48,48,0,{},5);
    CHECK(field.advance(1,5));
    field.vehicle(3,{60,80,0},6,false);
    CHECK(!field.advance(1,5));
    field.vehicle(3,{67,80,0},6,false);
    CHECK(!field.tracks);
    CHECK(field.advance(2,5));
    field.vehicle(3,{67,80,0},6,false);
    CHECK(field.tracks==2);
    field.advance(3,5); // unit hidden
    field.advance(4,5);
    field.vehicle(3,{74,80,0},6,false);
    field.advance(5,5);
    field.vehicle(3,{350,80,0},6,false); // teleport
    CHECK(field.tracks==2);

    const Vec hit{180,150,0};
    field.blast(hit,40);
    field.blast(hit,40);
    CHECK(field.shocks.size()==1 && field.fires.empty());
    field.scorch(hit,10);
    field.scorch(hit,10);
    CHECK(field.scorches==1 && field.contacts.size()==1 && field.fires.empty());
    field.finish();
    const auto ash=field.surface.sample(hit);
    CHECK((ash>>24)==0 && (ash&0xff0000)!=0); // no heat after the real source stops
    const auto revision=field.surface.revision;
    field.finish();
    CHECK(field.surface.revision==revision);
    field.advance(22,5);
    field.finish();
    CHECK(field.shocks.empty() && field.surface.occupied!=0);
    field.fires.emplace(9,FireSite::identify("FireWallSegmentSystem"));
    field.wallPlumes.push_back({9,7,1,1.f,field.fires.at(9)});
    CHECK(field.advance(22,6)); // switching a paused observer
    CHECK(!field.surface.occupied && !field.tracks && !field.scorches && !field.blasts);
    CHECK(field.fires.empty() && field.wallPlumes.empty() && field.contacts.empty());
    field.scorch(hit,10);
    field.finish();
    CHECK(field.surface.occupied);
    CHECK(field.advance(1,6) && !field.surface.occupied); // backward seek

    // Repeated hits straddling four pages must refresh the same footprint.
    // New damage in a different spot and tracks can still enter this page.
    Surface scars(48,48,3,{});
    const Vec seam{130,130,0};
    CHECK(scars.impact(Surface::Scorch,seam,10,1));
    scars.update(1);
    const auto original=scars.sample(seam);
    const auto ink=scars.cacheBytes;
    CHECK(scars.occupied==4 && original!=Surface::Neutral);
    for(int now=2;now<=900;++now) {
        CHECK(scars.impact(Surface::Scorch,{129,129,0},10,now));
        scars.update(now);
    }
    CHECK(scars.cacheBytes==ink && !scars.rejected);
    scars.update(1500); // partly faded
    CHECK(scars.sample(seam)!=original);
    CHECK(scars.impact(Surface::Scorch,seam,10,1501));
    scars.update(1501);
    CHECK(scars.sample(seam)==original);
    for(const auto& page:scars.pages)
        CHECK(page.stamps.size()==1 && page.stamps[0].birth==1501);
    CHECK(scars.impact(Surface::Scorch,{140,140,0},10,1502));
    CHECK(scars.impact(Surface::Blast,seam,10,1502));
    CHECK(scars.add({Surface::Track,seam,{1,0,0},2,9,1502}));
    scars.update(1502);
    CHECK(!scars.rejected && scars.cacheBytes>ink);
    scars.update(2600);
    CHECK(!scars.occupied && !scars.cacheBytes);

    Battlefield lake(48,48,0,std::vector<uint8_t>(48*48,1),0);
    lake.advance(1,0);
    lake.scorch(hit,10);
    lake.finish();
    CHECK(lake.surface.sample(hit)==Surface::Neutral);
    CHECK(!FireSite::identify("DragonTankFlameProjectile").radius);
    CHECK(!FireSite::identify("NukeBlastWave").radius);
    CHECK(!FireSite::identify("FireTankSmall").wall);
    CHECK(FireSite::identify("FireTankSmall").spriteWeight()==0);
    for(const auto *name : {"FlameThrowerSprayUpgraded", "FlamethrowerTargetUpgraded", "FlameThrowerTrail02Upgraded"})
        CHECK(!FireSite::identify(name).radius);
    auto wall=FireSite::identify("firewallsegmentUPGRADEDsystem");
    CHECK(wall.wall && wall.blue);
    std::vector<Emitter> cloud;
    wall.append(cloud,4,0,0,.5f);
    CHECK(cloud.empty());
    wall.append(cloud,4,1,1,.5f);
    const auto dry=cloud.size();
    CHECK(dry>0 && cloud.front().strength>=Emitter::Blue);
    cloud.clear();
    wall.snow=true;
    wall.append(cloud,4,1,1,.5f);
    CHECK(cloud.size()==dry+1 && cloud.back().strength<0);

    TreeReaction tree;
    tree.direction={1,0,0};
    tree.start=tree.scorched=3;
    tree.rest=1.48f;
    CHECK(tree.step(27) && tree.down);
    CHECK(tree.rotate({0,0,20}).x>19 && tree.shade<.5f);
    CHECK(tree.step(724) && tree.expired(724) && !tree.down);
    CHECK(tree.rotate({0,0,20}).z==20 && tree.shade==1);
    tree.consumed=183;
    tree.step(27);
    CHECK(tree.down && tree.growth==1 && !tree.gone(27));
    tree.step(183);
    CHECK(tree.gone(183) && tree.growth==0);
    tree.step(18000);
    CHECK(!tree.expired(18000) && tree.down && tree.growth==0 && tree.shade<.3f);

    // One cache slot was rebuilt in place under a new building. The count
    // stayed the same, but its new roots and topology must reach the GPU.
    InstanceStream stream;
    Plant plant{};
    auto update=[&](unsigned revision) {
        stream.begin(1);
        stream.select(0,&plant,1,revision);
        stream.finish(true);
    };
    update(1);
    CHECK(stream.count(0)==1 && stream.replace());
    update(1);
    CHECK(!stream.replace() && stream.changes()==0);
    plant.root=hit;
    plant.flags=2;
    update(2);
    CHECK(stream.size()==1 && !stream.count(0) && stream.count(2)==1);
    CHECK(stream.replace() || stream.changes());
    std::vector<Plant> copy(stream.span());
    stream.writeAll(copy.data());
    CHECK(stream.matches(copy.data(),copy.size()*sizeof(Plant)));

    // Opacity changes dirty only the changing prefix tail. Both shapes
    // stay in their original buckets even while a zoom is reversed.
    Plant roots[4]{};
    roots[1].flags=roots[3].flags=fp::TURF;
    roots[1].tip=roots[3].tip=0xff466637;
    GrassFade fade;
    InstanceStream fading;
    auto selectRoots=[&](unsigned count,unsigned ms) {
        fade.advance(count,ms);
        fading.begin(1);
        fading.select(0,roots,fade.count(),1,&fade);
        fading.finish(true);
    };
    selectRoots(4,100);
    copy.resize(fading.span());
    fading.writeAll(copy.data());
    selectRoots(2,50);
    CHECK(fading.size()==4 && fading.changes()==2);
    CHECK(fading.count(0)==2 && fading.count(fp::TURF)==2);
    fading.writeAll(copy.data());
    CHECK(copy[fading.base(0)+1].flags==127);
    CHECK(copy[fading.base(fp::TURF)+1].tip==0x80466637u);
    CHECK(fading.matches(copy.data(),copy.size()*sizeof(Plant)));
    selectRoots(4,25);
    CHECK(fade.age[3]==75 && fading.changes()==2);
    selectRoots(4,0);
    CHECK(!fading.changes() && fade.age[3]==75);
    selectRoots(4,25);
    CHECK(fading.changes()==2 && fade.solid==4);
    selectRoots(4,16);
    CHECK(!fading.changes() && !fading.replace());
    selectRoots(1,40);
    selectRoots(1,60);
    CHECK(fading.size()==1);
    selectRoots(4,20);
    CHECK(fade.age[0]==100 && fade.age[1]==20);
    selectRoots(0,20);
    CHECK(fading.size()==1 && fade.age[0]==80);
    selectRoots(0,80);
    CHECK(!fading.size());
}

static void check_unit_bends()
{
    using namespace veg;
    Battlefield field(128,128,0,{},1);
    auto& bends=field.surface.bends;
    auto sample=[&](float x,float y) {
        const auto& map=bends.latest();
        if(map.pixels.empty()) return Surface::Neutral;
        const int i=int(floorf((x-map.x)/map.step)),j=int(floorf((y-map.y)/map.step));
        if(i<0 || i>=map.width || j<0 || j>=map.height) return Surface::Neutral;
        return map.pixels[j*map.width+i];
    };
    field.advance(0,1);
    bends.move(3,{80,80,0},{0,0,1},0);
    CHECK(!bends.active());
    bends.move(3,{80,80,0},{1,0,0},0);
    bends.move(3,{80,80,0},{-1,0,0},0); // duplicate observation
    bends.move(7,{120,80,0},{0,-1,0},6);
    field.finish();
    const Pixel foot=sample(80,80),wheel=sample(120,80);
    CHECK(bends.active()==2 && !field.surface.occupied && !field.tracks);
    CHECK((foot>>24)==255 && (foot&255)>128 && ((foot>>8)&255)==128);
    CHECK((wheel>>24)==255 && (wheel&255)==128 && ((wheel>>8)&255)<128);
    CHECK(((wheel>>16)&255)==255 && ((foot>>16)&255)==0);
    CHECK(sample(80,86)==Surface::Neutral && sample(126,80)!=Surface::Neutral);
    Motion save;
    field.capture(save);
    CHECK(save.stamps.empty() && save.treads.empty());
    const auto version=bends.latest().version;
    CHECK(!field.advance(0,1));
    field.finish();
    CHECK(bends.latest().version==version && bends.prior().pixels.empty());

    field.advance(1,1);
    CHECK(!bends.samplingUnits() && !bends.accepts(3));
    bends.move(3,{200,200,0},{1,0,0},0);
    field.finish();
    CHECK(bends.latest().version==version && sample(200,200)==Surface::Neutral);
    field.advance(2,1);
    bends.move(3,{80,92,0},{0,1,0},0);
    field.finish();
    CHECK(bends.prior().version==version && bends.latest().version>version);
    CHECK(((sample(80,86)>>8)&255)>128); // sweep the whole turn
    field.advance(4,1); // hidden
    field.advance(6,1);
    bends.move(3,{80,112,0},{0,1,0},0);
    field.advance(8,1);
    bends.move(3,{80,220,0},{0,1,0},0); // teleport
    field.finish();
    CHECK(sample(80,102)==Surface::Neutral && sample(80,170)==Surface::Neutral);
    field.advance(14,1);
    field.finish();
    CHECK((sample(120,80)>>24)==128);
    field.advance(30,1);
    field.finish();
    CHECK(sample(120,80)==Surface::Neutral && bends.active()==1);
    field.advance(34,1);
    field.finish();
    field.advance(36,1);
    field.finish();
    CHECK(bends.active()==1 && bends.latest().pixels.empty() && !bends.prior().pixels.empty());
    field.advance(38,1);
    field.finish();
    CHECK(!bends.active() && bends.latest().pixels.empty() && bends.prior().pixels.empty());

    // One shared pool for both unit types. Ignore overflow, even if the
    // next frame visits those units before the original owners.
    field.advance(40,1);
    for(unsigned i=0;i<1000;++i) {
        CHECK(bends.accepts(i)==(i<30));
        bends.move(i,{i<30?100.f:500.f,100,0},{1,0,0},i%2?6.f:0.f);
    }
    field.finish();
    CHECK(bends.active()==30 && sample(500,100)==Surface::Neutral);
    field.advance(42,1);
    bends.move(700,{500,100,0},{1,0,0},0);
    bends.move(0,{110,100,0},{1,0,0},0);
    field.finish();
    CHECK(sample(500,100)==Surface::Neutral && (sample(110,100)>>24)==255);
    field.advance(68,1);
    CHECK(!bends.accepts(700));
    field.advance(70,1);
    CHECK(bends.active()==1 && bends.accepts(700));
    bends.move(700,{1000,1000,0},{1,0,0},0);
    field.finish();
    CHECK(bends.active()==2 && sample(1000,1000)!=Surface::Neutral && sample(500,100)==Surface::Neutral);
    CHECK(bends.latest().width<=UnitBends::MaxSide && bends.latest().height<=UnitBends::MaxSide);
    field.advance(70,2);
    CHECK(!bends.active() && bends.latest().pixels.empty() && bends.prior().pixels.empty());
    bends.move(1,{20,20,0},{1,0,0},0);
    field.finish();
    field.advance(1,2);
    CHECK(!bends.active() && bends.latest().pixels.empty() && bends.prior().pixels.empty());

    // A faster logic clock must neither repaint the same game frame nor
    // shorten the recovery. Slow ticks can skip intermediate fade steps.
    for(float rate:{15.f,30.f,37.f,60.f,120.f}) {
        Battlefield scene(32,32,0,{},0);
        auto& motion=scene.surface.bends;
        scene.advance(0,0,rate);
        motion.move(1,{80,80,0},{0,1,0},0);
        scene.finish();
        int samples=1;
        for(int tick=1;tick<int(rate);++tick) {
            const auto version=motion.latest().version;
            scene.advance(tick,0,rate);
            scene.finish();
            const bool painted=motion.latest().version!=version;
            CHECK(painted==motion.samplingUnits());
            CHECK(scene.clock.bendMix(tick,0)==(painted?0.f:scene.clock.bendMix(tick-1,1)));
            if(painted) ++samples;
        }
        CHECK(samples==15);
        CHECK(motion.active()==1);
        scene.advance(int(rate),0,rate);
        scene.finish();
        CHECK(!motion.active() && motion.latest().pixels.empty() && motion.prior().pixels.empty());
    }
}

static void check_vegetation_clock()
{
    using namespace veg;
    CHECK(Clock().bendMix(0,.5f)==.25f && Clock().bendMix(1,.5f)==.75f);
    // Reference dates are in thirtieths of a game second. Check against
    // the integer speed ratio, including e.g. 37 Hz at 150% and long games.
    for(int hz=15;hz<=60;++hz) for(int speed:{50,100,125,150,200}) {
        const veg::Clock clock(hz*100.f/speed);
        for(int tick=0;tick<120;++tick) {
            CHECK(clock.bendFrame(tick)==tick*15*speed/(hz*100));
            const float alpha=clock.bendMix(tick,.5f);
            CHECK(alpha>0 && alpha<1);
            if(clock.bendFrame(tick)!=clock.bendFrame(tick+1)) {
                CHECK(clock.bendMix(tick,1)==1);
                CHECK(clock.bendMix(tick+1,0)==0);
            }
        }
        for(int frame:{1,3,6,9,15,24,42,90,150,180,450,510,600,720,960}) {
            const int tick=(frame*hz*100+30*speed-1)/(30*speed);
            CHECK(clock.ticks(frame)==tick);
            CHECK(clock.frame(tick-1)<frame && clock.frame(tick)>=frame);
        }
        CHECK(clock.frame(1234567)==1234567LL*30*speed/(100*hz));
        const Battlefield::Wave wave{{},100,37};
        CHECK(wave.arrival(50,clock)==37+clock.ticks(8));
        CHECK(wave.arrival(100,clock)==37+clock.ticks(15));
        TreeReaction tree;
        tree.start=tree.scorched=37;
        tree.direction={1,0,0};
        tree.rest=1.48f;
        tree.step(37+clock.ticks(24)-1,clock);
        CHECK(!tree.down);
        tree.step(37+clock.ticks(24),clock);
        CHECK(tree.down && tree.rotate({0,0,20}).x>19.f);
        tree.step(37+clock.ticks(510),clock);
        CHECK(!tree.down && tree.growth<.02f);
        tree.step(37+clock.ticks(600),clock);
        CHECK(tree.growth==1 && !tree.expired(37+clock.ticks(720)-1,clock));
        CHECK(tree.expired(37+clock.ticks(720),clock));
        tree.consumed=37+clock.ticks(180);
        tree.step(tree.consumed-1,clock);
        CHECK(tree.growth>0);
        tree.step(tree.consumed,clock);
        CHECK(tree.gone(tree.consumed) && tree.growth==0);
    }
}

static void check_vegetation_motion()
{
    using namespace veg;
    for(float rate:{7.5f,15.f,37.f/1.5f,30.f,45.f,60.f,120.f}) {
        Battlefield scene(48,48,0,{},2);
        const Vec center{160,160,0},hot{340,340,0};
        scene.advance(0,2,rate);
        scene.vehicle(9,{60,80,0},6,true);
        scene.advance(1,2,rate);
        scene.vehicle(9,{69,80,0},6,true);
        scene.blast(center,40);
        scene.scorch(hot,16);
        scene.finish();
        const auto clock=scene.clock;
        const int save=1+clock.ticks(6);
        scene.advance(save,2,rate);
        scene.vehicle(9,{69,80,0},6,true);
        scene.finish();
        Motion state;
        scene.capture(state);
        CHECK(state.waves.size()==1 && state.waves.front().last==6);
        CHECK(state.stamps.size()==6 && state.treads.size()==1 && state.scorchTimers.size()==1);
        // The first frame drawn after a reload can land beyond the last
        // ring. An outer tree still falls once, an inner one stays down.
        Battlefield late(48,48,0,{},2);
        const int at=1+clock.ticks(15)+2;
        CHECK(late.resume(state,at,rate));
        late.advance(at,2,rate);
        int arrival=0;
        Vec direction{};
        CHECK(late.shocks.empty() && late.treeHit({214,160,3},save,arrival,direction));
        CHECK(arrival==1+clock.ticks(15) && direction.x==1 && direction.z==0);
        CHECK(!late.treeHit(center,save,arrival,direction));
        late.advance(at+1,2,rate);
        CHECK(!late.hasWaves());
        Battlefield restored(48,48,0,{},2),other(48,48,0,{},1);
        CHECK(!other.resume(state,save,rate) && !restored.resume(state,save-1,rate));
        CHECK(restored.resume(state,save,rate));
        CHECK(!restored.resume(state,save,rate) && !restored.advance(save,2,rate));
        const auto match=[&] {
            CHECK(scene.surface.occupied==restored.surface.occupied);
            for(const auto& page:scene.surface.pages) if(page.index>=0) {
                const auto& pages=restored.surface.pages;
                auto it=std::find_if(pages.begin(),pages.end(),
                    [&](const auto& b){return b.index==page.index;});
                CHECK(it!=pages.end() && it->pixels==page.pixels);
            }
        };
        restored.finish();
        match();
        for(auto* b:{&scene,&restored}) {
            b->advance(save+1,2,rate);
            b->vehicle(9,{79,80,0},6,true);
            b->scorch(hot,16);
            b->finish();
        }
        CHECK(restored.tracks==2 && !restored.scorches && !restored.blasts);
        match();
        for(int f:{15,16,60,160,305,420,540,720,960}) {
            const int now=1+clock.ticks(f);
            for(auto* b:{&scene,&restored}) {
                b->advance(now,2,rate);
                b->finish();
            }
            match();
            scene.capture(state);
            const auto count=[&](Surface::Kind kind) {
                return std::count_if(state.stamps.begin(),state.stamps.end(),
                    [=](const auto& mark){return mark.kind==kind;});
            };
            if(f==15) CHECK(count(Surface::Gust)==5);
            if(f==305) CHECK(count(Surface::Track)==4);
            if(f==540) CHECK(count(Surface::Track)==0);
            CHECK(count(Surface::Scorch)==(f<720));
            CHECK(count(Surface::Blast)==(f<960));
        }
        CHECK(!scene.surface.occupied && !restored.surface.occupied);

        // A live field reappearing between pulses must not restart the
        // singe timer. The source was already active at the saved frame.
        const int born=19, reload=born+clock.ticks(215), end=born+clock.ticks(443);
        Battlefield fallout(48,48,0,{},2);
        fallout.advance(reload,2,rate);
        CHECK(fallout.radiation(8,center,120,born,end));
        CHECK(fallout.contacts.size()==1 && fallout.contacts[0].tick==born+clock.ticks(150));
        fallout.contacts.clear();
        fallout.advance(born+clock.ticks(300)-1,2,rate);
        CHECK(fallout.radiation(8,center,120,born,end) && fallout.contacts.empty());
        fallout.advance(born+clock.ticks(300)+2,2,rate);
        CHECK(fallout.radiation(8,center,120,born,end));
        CHECK(fallout.contacts.size()==1 && fallout.contacts[0].tick==born+clock.ticks(300));
        fallout.advance(end-1,2,rate);
        CHECK(fallout.radiation(8,center,120,born,end) && fallout.contacts.back().tick==end-1);
        fallout.advance(end,2,rate);
        fallout.beginRadiation();
        CHECK(fallout.radiationZones.empty() && fallout.shocks.empty());
    }
}

static void check_wall_spacing()
{
    using namespace veg;
    auto head=FireSite::identify("FireWallSegmentUpgradedSystem");
    head.source=7;
    head.center={100,110,4};
    auto tail=head;
    tail.center={132,110,6};
    tail.wallAge=2.f/30;
    CHECK(head.spacingFrom(tail).intervals==1); // the original 30 Hz sweep
    tail.wallAge=2.f/15;
    CHECK(head.spacingFrom(tail).intervals==2);
    CHECK(head.spacingFrom(tail).gain==1.f);
    tail.wallAge=.1f;
    CHECK(head.spacingFrom(tail).intervals==2);
    CHECK(head.spacingFrom(tail).gain==.5f);
    const auto mid=head.between(tail,.5f);
    CHECK(mid.center.x==116 && mid.center.z==5);
    CHECK(mid.wallAge==tail.wallAge*.5f && mid.blue && mid.wall);
    tail.wallAge=4.f/15;
    tail.center.x=170;
    CHECK(head.spacingFrom(tail).intervals==4);
    tail.source=8;
    CHECK(head.spacingFrom(tail).intervals==1);
    tail.source=7;
    tail.blue=false;
    CHECK(head.spacingFrom(tail).intervals==1);
    tail.blue=true;
    tail.wallAge=1.f;
    CHECK(head.spacingFrom(tail).intervals==1); // a later sweep
    tail.wallAge=2.f/15;
    tail.center.z=30;
    CHECK(head.spacingFrom(tail).intervals==1); // cliff
    tail.center.z=6;
    head.source=tail.source=0;
    CHECK(head.spacingFrom(tail).intervals==1); // unknown launchers
    head.source=tail.source=7;
    tail.center.x=300;
    CHECK(head.spacingFrom(tail).intervals==1);
    tail.center.x=101;
    CHECK(head.spacingFrom(tail).intervals==1); // already overlaps
}

static void check_wall_growth()
{
    using namespace veg;
    for(const char *name:{"FireWallSegmentSystem","FireWallSegmentUpgradedSystem"}) {
        auto wall=FireSite::identify(name);
        wall.center={256,340,18};
        std::vector<Emitter> ignition,building,full,paused;
        // Hold animation time and the seed constant to isolate individual
        // segment age from the movement and flicker of the entire wall.
        const float firstLayer=wall.spriteWeight();
        wall.append(ignition,41,67,1,.78f);
        wall.wallAge=.65f;
        const float middleLayer=wall.spriteWeight();
        wall.append(building,41,67,1,.78f);
        wall.wallAge=2.1f;
        CHECK(1.f>firstLayer && firstLayer>middleLayer);
        CHECK(middleLayer>wall.spriteWeight() && wall.spriteWeight()>0.f);
        wall.append(full,41,67,1,.78f);
        wall.append(paused,41,67,1,.78f);
        CHECK(ignition.size()==4 && full.size()==7);
        CHECK(full.size()==paused.size() && std::memcmp(full.data(),paused.data(),full.size()*sizeof(Emitter))==0);
        if(ignition.empty() || building.empty() || full.empty()) continue;
        const Vec first=ignition.front().radius,mid=building.front().radius,last=full.front().radius;
        CHECK(first.x<mid.x && mid.x<last.x && first.y<mid.y && mid.y<last.y);
        CHECK(first.z<mid.z && mid.z<last.z);
        CHECK(last.x>wall.radius && last.y>wall.radius && last.z>2*first.z);
        CHECK(full.front().center.x==wall.center.x && full.front().center.y==wall.center.y);
        CHECK(full.back().strength<0 && full.back().center.z>wall.center.z);
        for(const auto& source:full) if(source.strength>0)
            CHECK((source.strength>=Emitter::Blue)==wall.blue);
        full.clear();
        wall.append(full,41,67,0,.78f);
        CHECK(full.empty());
    }
}

static void check_regional_planting()
{
    using namespace veg;
    using namespace veg::artwork;
    using namespace veg::planting;
    auto biome=[](const char* paint,fp::BladeStyle style,unsigned water=0) {
        Landscape land;
        land.paint(paint,style,100);
        land.water=water;
        return land.classify();
    };
    CHECK(biome("Snow",fp::NO_BLADES,50)==Biome::Snow);
    CHECK(biome("SnowGrass",fp::NO_BLADES)==Biome::Winter);
    CHECK(biome("RedSand",fp::NO_BLADES)==Biome::Desert);
    CHECK(biome("RedSand",fp::NO_BLADES,10)==Biome::Oasis);
    CHECK(biome("RedSand",fp::NO_BLADES,30)==Biome::Coast);
    CHECK(biome("Grass",fp::TURF)==Biome::Grassland);
    CHECK(biome("Grass",fp::TURF,20)==Biome::Wetland);
    CHECK(biome("GrassLeaves",fp::WOODLAND)==Biome::Autumn);
    CHECK(biome("Wheat",fp::TALL_FIELD)==Biome::Farmland);
    Landscape pasture;
    pasture.paint("Grass",fp::TURF,88);
    pasture.paint("GrassMediumType21",fp::TALL_FIELD,12);
    CHECK(pasture.classify()==Biome::Grassland);
    Landscape coast;
    coast.paint("BeachSand",fp::NO_BLADES,40);
    coast.paint("Grass",fp::TURF,60);
    coast.water=15;
    CHECK(coast.classify()==Biome::Coast);
    Landscape alpine;
    alpine.paint("Snow",fp::NO_BLADES,10);
    alpine.paint("Grass",fp::WOODLAND,90);
    CHECK(alpine.classify()==Biome::Alpine);

    // Two independent slots can share a cell. A different map or changed
    // border must fall back to the automatic palette, without stale entries.
    Plan plan;
    const char data[]="; tests\r\n[Example Map.map]\r\nGrassland 64 65 8\r\n"
                      "4 17 S 0 8.25\r\n4 17 F 5 6.5\r\n[Other.map]\r\nDesert 10 10 1\r\n";
    CHECK(plan.read(data,"maps\\Example Map\\EXAMPLE MAP.MAP",64,65,8));
    unsigned char cell[fp::CELL_BYTES]={};
    cell[fp::BYTE_GRASS]=255;
    const fp::ShrubSite site(4,17,cell);
    const auto shrub=plan.choose(site,cell,fp::TURF,false,site.tuft,101,false);
    const auto fern=plan.choose(site,cell,fp::TURF,true,site.tuft,101,false);
    CHECK(shrub.model==Hazel && !shrub.alternate && shrub.size==8.25f);
    CHECK(fern.model==BlueLupine && fern.alternate && fern.size==6.5f);
    CHECK(!plan.read(data,"Example Map.map",64,65,9) && !plan.authored());
    CHECK(!plan.read(data,"maps/missing.map",64,65,8));
    CHECK(!plan.read("[Test.map]\nSnow 11 11 1\n4 3 S 6 9\n","Test.map",11,11,1));
    CHECK(!plan.read("[Test.map]\nSnow 11 11 1\n9 3 F 0 9\n","Test.map",11,11,1));
    CHECK(!plan.read("[Test.map]\nSnow 11 11 1\n1 1 S 0 9\n1 1 S 2 8\n","Test.map",11,11,1));
    CHECK(!plan.read("[Test.map]\nSnow 11 11 1\n1 1 S 0 9oops\n","Test.map",11,11,1));
    CHECK(!plan.authored());
    CHECK(frost(Biome::Snow,WindBentPine,false,40));
    CHECK(!frost(Biome::Snow,Cottongrass,true,255));
    CHECK(!frost(Biome::Winter,Winterberry,true,255));
    CHECK(!frost(Biome::Alpine,Heather,true,100));

    // Existing planting files address palette slots by number, including the alternate forms.
    Plan seasonal;
    CHECK(seasonal.read("[Ice.map]\nWinter 64 65 8\n4 17 S 1 9.8\n","Ice.map",64,65,8));
    const auto heath=seasonal.choose(site,cell,fp::WOODLAND,false,site.tuft,101,false);
    CHECK(heath.model==WinterHeath && heath.alternate && heath.size==9.8f);
    CHECK(seasonal.read("[Fall.map]\nAutumn 64 65 8\n4 17 S 0 9.1\n","Fall.map",64,65,8));
    const auto blueberry=seasonal.choose(site,cell,fp::WOODLAND,false,site.tuft,101,false);
    CHECK(blueberry.model==LowbushBlueberry && !blueberry.alternate && blueberry.size==9.1f);

    // Every biome can select all three local species without an authored map.
    // Wetland and oasis plants stay on the bank, and grain companions in fields.
    bool seen[Models]={};
    cell[fp::BYTE_CANOPY]=1;
    cell[fp::BYTE_FLAGS]=fp::CF_EDGE;
    for(int i=0;i<=int(Biome::Autumn);++i) {
        plan.biome=Biome(i);
        for(int y=0;y<160;++y) for(int x=0;x<160;++x) {
            const fp::ShrubSite root(x,y,cell);
            if(!fp::piecePresent(x,y,fp::PIECE_SHRUB,cell)) continue;
            auto choose=[&](int water2,bool field) {
                return plan.choose(root,cell,fp::TURF,false,root.tuft,water2,field);
            };
            const bool grain=plan.biome==Biome::Farmland;
            const auto a=choose(9,grain),b=choose(9,grain);
            CHECK(a.model==b.model && a.alternate==b.alternate && a.size==b.size);
            CHECK(a.size>0 && a.size<13 && a.model>=Bush && a.model<=Fern);
            seen[a.model]=true;
            if(plan.biome==Biome::Wetland || plan.biome==Biome::Oasis || plan.biome==Biome::Farmland) {
                const auto inland=choose(101,false);
                CHECK(inland.model<SeaGrape || inland.model==Fern);
            }
        }
    }
    for(int m=SeaGrape;m<Fern;++m) CHECK(seen[m]);
    CHECK(seen[GoldenBracken]);
}

static void check_grass_mix()
{
    using namespace veg;
    using namespace veg::planting;
    using detail::Site;

    // Compare both ranked grids. Extra roots must be stable across rebuilds,
    // interleaved throughout each prefix and limited to the two lush biomes.
    for(bool dense:{false,true}) {
        int added=0;
        for(int y=0;y<64;++y) for(int x=0;x<64;++x) for(int pass=0;pass<8;++pass) {
            const Site site(x,y,pass,dense);
            const bool fill=fineCompanion(Biome::Grassland,site);
            CHECK(fill==fineCompanion(Biome::Alpine,site));
            CHECK(!fineCompanion(Biome::Farmland,site) && !fineCompanion(Biome::Wetland,site));
            if(!fill) continue;
            const auto a=companion(site), b=companion(Site(x,y,pass,dense));
            CHECK(a.u==b.u && a.v==b.v && a.u>=0 && a.u<1 && a.v>=0 && a.v<1);
            CHECK(a.x!=site.x && a.y!=site.y);
            ++added;
        }
        CHECK(added>64*64*8*.17 && added<64*64*8*.19);
    }

    unsigned char cell[fp::CELL_BYTES]={};
    cell[fp::BYTE_LIGHT]=170;
    cell[fp::BYTE_CANOPY]=1;
    int stands=0;
    for(int y=0;y<48;++y) for(int x=0;x<48;++x) {
        cell[fp::BYTE_KIND]=fp::BARE_SNOW;
        if(!dormantCell(Biome::Snow,x,y,cell,false)) continue;
        ++stands;
        CHECK(dormantCell(Biome::Winter,x,y,cell,false));
        CHECK(!dormantCell(Biome::Alpine,x,y,cell,false));
        CHECK(!dormantCell(Biome::Snow,x,y,cell,true));
        cell[fp::BYTE_KIND]|=fp::KIND_BLADES;
        CHECK(!dormantCell(Biome::Snow,x,y,cell,false));
        cell[fp::BYTE_KIND]=fp::BARE_DESERT;
        CHECK(dormantCell(Biome::Desert,x,y,cell,false));
        cell[fp::BYTE_FLAGS]=fp::CF_STEEP;
        CHECK(!dormantCell(Biome::Desert,x,y,cell,false));
        cell[fp::BYTE_FLAGS]=0;
        cell[fp::BYTE_KIND]=fp::BARE_PAVED;
        CHECK(!dormantCell(Biome::Desert,x,y,cell,false));
    }
    CHECK(stands>10 && stands<48*48/2);

    // The same root keeps its form, wind band and seeds across both LODs.
    {
        const Site site(9,4,0);
        Grass crop{fp::ROW_CROP,2,{.1f,.2f,.1f},{.5f,.6f,.3f},0,1,GrassForm::Crop};
        const unsigned shape=crop.bladeFlags(site,true)&511u;
        CHECK(shape==fp::ROW_CROP && !artwork::isCover(shape));
        int variant=3;
        CHECK(crop.tuftRow(site,variant)==0 && variant==3);
        art::Mesh mesh;
        art::growClump(mesh,crop.style,site.x,site.y,{},crop.height,crop.root,crop.tip,true,0);
        const auto indices=templateIndices(shape);
        CHECK(mesh.vertices.size()<=55 && indices.size()==art::Crop::indexCount);
        CHECK(std::equal(indices.begin(),indices.end(),mesh.indices.begin(),mesh.indices.end()));
        for(auto n:indices) CHECK(n<mesh.vertices.size());
    }

    unsigned seen=0;
    for(int i=0;i<4096;++i) {
        const Site s(i%64,i/64,i%16);
        GrassSite site{(i%64+s.u)*10,(i/64+s.v)*10,.87f,.50f,.6f,1,1,0,false,false};
        auto sample=[&](Biome biome,fp::BladeStyle style) {
            Grass g{style,2,{.1f,.2f,.1f},{.5f,.6f,.3f},0,0};
            g.vary(biome,s,site,{.35f,.4f,.23f});
            return g;
        };
        const Grass a=sample(Biome::Grassland,fp::TURF);
        site.field=true;
        const Grass b=sample(Biome::Grassland,fp::TURF);
        CHECK(a.form==b.form && a.sway==b.sway && a.stretch==b.stretch);
        CHECK(a.height>0 && b.height>0 && a.sway>=1 && a.sway<fp::SWAY_TYPES+1);
        const unsigned flags=a.bladeFlags(s,true);
        CHECK((flags&7u)==unsigned(a.style) && ((flags>>9)&7u)==unsigned(a.form));
        CHECK((flags>>25)==unsigned(a.sway) && !(flags&(255u<<17)));
        CHECK(!artwork::isCover(flags&511u));
        int variant=i%art::Tufts::variants;
        const int row=b.tuftRow(s,variant);
        CHECK(row>0 && row<8 && variant>=0 && variant<8);
        if(b.form==GrassForm::Seed) CHECK(row==art::Tufts::Meadow && variant>=4);
        if(b.form==GrassForm::Meadow) CHECK(row==art::Tufts::Meadow && variant<4);
        if(b.form==GrassForm::Fine) CHECK(row==art::Tufts::Fine);
        seen|=1u<<unsigned(a.form);
        CHECK(sample(Biome::Autumn,fp::WOODLAND).form!=GrassForm::Bloom);
        CHECK(sample(Biome::Farmland,fp::TALL_FIELD).form==GrassForm::Crop);
        site.extra=true;
        CHECK(sample(Biome::Alpine,fp::WOODLAND).form==GrassForm::Fine);
    }
    CHECK(seen==0x1fu); // original, meadow, fine, seed and flowers
}

static void check_cover_and_radiation()
{
    using namespace veg;
    CHECK(!fp::nameHasGrass("SandType6") && steppePaint("SandType6"));
    CHECK(steppePaint("SANDTYPE6") && !steppePaint("SandType60"));
    CHECK(!steppePaint("SandType5") && !steppePaint("WetSandType6") && !steppePaint(nullptr));
    CHECK(!artwork::isCover(0));
    std::array<bool,artwork::ShrubColumns*2> sampled{};
    for(int m=artwork::Bush;m<=artwork::Fern;++m) for(bool alternate:{false,true}) {
        if(alternate && (m<artwork::SeaGrape || m==artwork::Fern)) continue;
        const auto model=artwork::Model(m);
        const auto shape=artwork::coverShape(model,alternate);
        CHECK(shape<Shapes && artwork::isCover(shape) && artwork::coverModel(shape)==model);
        CHECK(artwork::alternateForm(shape)==alternate);
        unsigned body=0;
        const Mesh mesh=model==artwork::Fern ? artwork::fern() : artwork::shrub(model,body,alternate);
        CHECK(!mesh.vertices.empty() && !mesh.indices.empty());
        CHECK(mesh.vertices.size()<=65535 && mesh.indices.size()%3==0);
        if(model==artwork::WinterHeath || model==artwork::LowbushBlueberry ||
           model==artwork::GoldenBracken || model==artwork::ThornAcacia) {
            // A low, spreading silhouette with leaves near the ground, even in the smaller form.
            float top=0,left=0,right=0,front=0,back=0;
            unsigned leaves=0,low=0;
            for(const auto& v:mesh.vertices) {
                top=(std::max)(top,v.position.z);
                left=(std::min)(left,v.position.x);
                right=(std::max)(right,v.position.x);
                front=(std::min)(front,v.position.y);
                back=(std::max)(back,v.position.y);
                if(v.tint>>24) { // leaf cutout
                    ++leaves;
                    if(v.position.z<.3f) ++low;
                }
            }
            CHECK(top<1.f && (std::min)(right-left,back-front)>1.5f*top);
            CHECK(low*8>leaves);
        }
        for(const auto& v:mesh.vertices) {
            CHECK(std::isfinite(v.position.x+v.position.y+v.position.z));
            CHECK(v.position.z<artwork::CrownHeight && v.position.z>-1.f);
            CHECK(std::hypot(v.position.x,v.position.y)+.133f*v.position.z*v.position.z<artwork::CrownRadius);
            CHECK(std::isfinite(v.attrib.x+v.attrib.y+v.attrib.z+v.u+v.v));
            const bool validUV=v.u>0 && v.u<1 && v.v>0 && v.v<1;
            CHECK(validUV);
            if(!validUV) continue;
            const unsigned tile=unsigned(v.u*artwork::ShrubColumns)+artwork::ShrubColumns*unsigned(v.v*2);
            sampled[tile]=true;
            // The shader uses tint alpha for cutout, snow and fire behaviour.
            const bool masked=tile<artwork::FirstPattern || cutout(artwork::Pattern(tile-artwork::FirstPattern));
            CHECK((v.tint>>24)==(masked?255u:0u));
            if(tile>=artwork::FirstPattern) {
                float x=std::fmod(v.u*artwork::ShrubWidth,float(artwork::ShrubCell));
                float y=std::fmod(v.v*artwork::ShrubHeight,float(artwork::ShrubCell));
                CHECK(x>=artwork::ShrubGuard && x<=artwork::ShrubCell-artwork::ShrubGuard);
                CHECK(y>=artwork::ShrubGuard && y<=artwork::ShrubCell-artwork::ShrubGuard);
            }
        }
        for(const auto index:mesh.indices) CHECK(index<mesh.vertices.size());
        if(model!=artwork::Fern) {
            CHECK(body!=0 && body<=mesh.indices.size());
            CHECK(artwork::shrubIndices(body,mesh.indices.size(),100)==mesh.indices.size());
            CHECK(artwork::shrubIndices(body,mesh.indices.size(),400)==body);
        }
        if(model>=artwork::SeaOats) {
            artwork::CoverDetail detail;
            const Mesh lod=model==artwork::Fern ? artwork::fern(&detail) : artwork::shrub(model,body,alternate,&detail);
            CHECK(lod.vertices.size()==mesh.vertices.size());
            if(model==artwork::Fern) body=unsigned(mesh.indices.size());
            CHECK(body==mesh.indices.size());
            for(auto index:lod.indices) CHECK(index<lod.vertices.size());
            CHECK(detail.select(250).first==0 && detail.select(250).count==body);
            unsigned first=0,previous=body;
            for(const auto range:detail.ranges) {
                CHECK(range.first>=first && range.first%3==0);
                CHECK(range.count && range.count<=previous && range.count%3==0);
                CHECK(range.first+range.count<=lod.indices.size());
                first=range.first;
                previous=range.count;
            }
            CHECK(detail.select(800).count==previous && first+previous==lod.indices.size());
            if(model==artwork::Hazel || model==artwork::BlueLupine || model==artwork::Fern ||
               model==artwork::CopperFern) CHECK(previous<body/2);
        }
    }
    for(bool used:sampled) CHECK(used);
    for(int i=fp::WOODLAND;i<=fp::DRY_GRASS;++i)
        CHECK(!artwork::isCover(topology(i,13,27,true,1)));
    float density=1, taper=1;
    auto noise=[](float,float,int){ return .1f; };
    CHECK(!adjustCover(fp::DRY_GRASS,false,false,true,0,0,.2f,noise,density,taper));
    CHECK(density==1 && taper==1);
    CHECK(adjustCover(fp::DRY_GRASS,false,true,false,0,0,.2f,noise,density,taper));
    CHECK(density<.5f && taper<.7f);

    std::vector<uint8_t> water(64*64);
    water[32*64+35]=1;
    Battlefield ground(64,64,0,std::move(water),1);
    const Vec center{320,320,0};
    ground.advance(12,1);
    ground.beginRadiation();
    CHECK(!ground.radiation(7,center,50,12,912)); // a small puddle
    CHECK(!ground.radiation(7,center,200,0,12));  // expired
    CHECK(ground.radiationZones.empty());
    ground.blast(center,130);
    auto* zone=ground.radiation(7,center,200,12,912);
    CHECK(zone && zone->active && !zone->sites.empty());
    CHECK(ground.shocks.size()==1 && ground.shocks[0].radius>=181);
    CHECK(ground.radiation(7,center,200,12,912)==zone && ground.scorches==1);
    std::vector<Emitter> high,ultra;
    for(const auto& site:zone->sites) {
        Vec delta=site.root-center;
        CHECK(sqrtf(dot(delta,delta))+site.radius<=200.01f);
        CHECK(!site.append(high,center,200,1,0,1,1));
        CHECK(!site.append(high,center,200,31,30,0,1));
        CHECK(site.append(high,center,200,2,2,1,1,false));
        CHECK(site.append(ultra,center,200,2,2,1,1,true));
    }
    CHECK(high.size()==zone->sites.size() && ultra.size()>=4*high.size());
    ground.finish();
    CHECK((ground.surface.sample(center)&0xff0000)!=0);
    CHECK(ground.surface.sample({355,325,0})==Surface::Neutral); // water stays clear
    CHECK(ground.surface.burnAt(center)==1 && ground.surface.burnAt({355,325,0})==0);
    CHECK(ground.surface.burnAt({525,320,0})==0);
    const auto ash=ground.surface.ashVersion;
    const auto bytes=ground.surface.cacheBytes;
    ground.advance(162,1);
    ground.beginRadiation();
    CHECK(!zone->active && ground.shocks.empty()); // removed source leaves a cold scar
    CHECK(ground.radiation(7,center,200,12,912)==zone);
    CHECK(ground.shocks.empty() && ground.scorches==2);
    ground.finish();
    CHECK(!ground.surface.rejected && ground.surface.cacheBytes<=bytes);
    ground.advance(912,1);
    ground.beginRadiation();
    CHECK(ground.radiationZones.empty() && !ground.radiation(7,center,200,12,912));
    ground.advance(100000,1);
    ground.finish();
    CHECK(!ground.surface.occupied && ground.surface.sample(center)==Surface::Neutral);
    CHECK(ground.surface.burnAt(center)==1 && ground.surface.ashVersion==ash);
    // Temporary activity on a permanently blackened page must remain independent.
    CHECK(ground.surface.impact(Surface::Blast,center,15,100000));
    ground.surface.update(100000);
    CHECK(ground.surface.sample(center)!=Surface::Neutral);
    ground.surface.update(101000);
    CHECK(ground.surface.sample(center)==Surface::Neutral && ground.surface.burnAt(center)==1);
    CHECK(!ground.surface.fallout(center,200));
    CHECK(ground.surface.ashVersion==ash);
    ground.advance(101000,2);
    CHECK(ground.surface.ash.empty());
    ground.advance(912,2);
    CHECK(ground.radiationZones.empty() && !ground.surface.occupied);
    // A missile can leave its radiation field well after the pressure wave.
    ground.blast(center,130);
    ground.advance(990,2);
    ground.beginRadiation();
    CHECK(ground.radiation(12,center,200,990,1890));
    CHECK(ground.shocks.empty() && ground.scorches==1);
    auto* restored=ground.radiation(12,center,200,960,1890);
    CHECK(restored && restored->born==960);
    CHECK(ground.radiation(12,center,200,990,1890)->born==960); // later pulse
    CHECK(ground.shocks.empty() && ground.scorches==1);
    ground.advance(1,2);
    CHECK(ground.surface.burnAt(center)==0 && ground.surface.ash.empty());

    // Cold scars neither displace the eight live fires nor exhaust the brush atlas.
    Battlefield many(360,360,4,{},0);
    many.advance(15,0);
    for(int i=0;i<16;++i) {
        auto* live=many.radiation(100+i,{320.f+720*(i%4),320.f+720*(i/4),0},240,15,900);
        CHECK(bool(live)==(i<int(MaxRadiationZones)));
    }
    many.finish();
    CHECK(many.surface.ash.size()>Surface::MaxPages && many.surface.occupied==0);
    // A field waiting on a live slot can become visible without a new impact.
    const auto baked=many.surface.ashVersion;
    CHECK(!many.radiation(116,{320,320,0},240,15,1200));
    many.advance(900,0);
    many.beginRadiation();
    CHECK(many.radiation(116,{320,320,0},240,15,1200));
    CHECK(many.surface.ashVersion==baked && many.shocks.empty());
    many.advance(360000,0);
    many.beginRadiation();
    CHECK(many.radiationZones.empty() && !many.surface.rejected);
    Surface rebuilt(360,360,4,{});
    for(int i=0;i<16;++i)
        CHECK(rebuilt.fallout({320.f+720*(i%4),320.f+720*(i/4),0},240));
    CHECK(rebuilt.directory==many.surface.directory);
    CHECK(rebuilt.burnAt({320,320,0})==1 && rebuilt.burnAt({2480,2480,0})==1);
    for(size_t i=0;i<rebuilt.ash.size();++i) CHECK(rebuilt.ash[i].pixels==many.surface.ash[i].pixels);
    rebuilt.setVisibility(std::vector<uint8_t>(360*360,0));
    CHECK(!rebuilt.fallout({320,320,0},240) && rebuilt.ash.empty());
}

static void check_vegetation_effects()
{
    using namespace VegetationEffects;
    Rules rules;
    std::string error;
    CHECK(parse("\xef\xbb\xbf; optional\r\nWeapon My_Charge\r\n Effect=Heavy ; comment\r\n"
        " Radius = 80\n ScarRadius=29.5\n ShockwaveRadius=0\n End\n"
        "Field PersistentGas\n Effect = Gamma\n Radius=155\nEnd\n"
        "Weapon Helper\n Effect = None\nEnd\n",rules,error));
    CHECK(rules.weapons.size()==2 && rules.fields.size()==1);
    CHECK(rules.lookup("MY_charge").effect==Effect::Heavy);
    CHECK(rules.lookup("my_charge","persistentGAS").effect==Effect::Gamma);
    CHECK(rules.lookup("different").effect==Effect::Auto);
    CHECK(rules.lookup("helper").effect==Effect::Off);
    const Area shell{Effect::Blast,100,24};
    const auto custom=resolve(shell,"My_Charge",rules.lookup("MY_charge"));
    CHECK(custom.effect==Effect::Heavy && custom.radius==80 && custom.scar==29.5f && custom.wave==0);
    for(const char* bad:{"Unknown name\nEnd", "Weapon foo\nRadius=301\nEnd",
            "Weapon foo\nScarRadius=-1\nEnd", "Weapon foo\nShockwaveRadius=inf\nEnd",
            "Weapon foo\nRadius=NaN\nEnd", "Weapon foo\nRadius=8px\nEnd",
            "Field gas\nEffect=Blast\nEnd", "Field gas\nEffect=Fake\nEnd",
            "Weapon foo\nEffect=Auto\nEffect=Heavy\nEnd", "Weapon foo\nEnd",
            "Weapon foo\nEffect=Blast\nEnd\nWeapon FOO\nEffect=Heavy\nEnd",
            "Weapon foo\n=Radius 9\nEnd", "Field foo\nEffect==Poison\nEnd",
            "Weapon foo\nEffect=Flame"}) {
        CHECK(!parse(bad,rules,error) && !error.empty());
        CHECK(rules.weapons.size()==2 && rules.lookup("helper").effect==Effect::Off);
    }
    CHECK(!parse(std::string(1025,';'),rules,error));
    CHECK(parse("Field CustomFire\nEffect = BlueFlame\nEnd",rules,error));
    auto bluePatch=resolve(shell,"custom",rules.lookup("custom","CustomFire"));
    CHECK(bluePatch.effect==Effect::BlueFlame && bluePatch.kind==WeaponMark::Heat &&
          bluePatch.wave==0 && bluePatch.scar==24 && !bluePatch.project(25));
    CHECK(parse("; no overrides\n",rules,error) && rules.weapons.empty() && rules.fields.empty());
    CHECK(resolve({Effect::Blast,0,300},"helper").radius==0);
    CHECK(resolve({Effect::Blast,100,0,40,26},"secondary").radius==26);
    CHECK(resolve({Effect::Blast,2000,3,5,250},"wide").scar==0);
    CHECK(resolve({Effect::Blast,100,22,0,275},"zero").radius==22);
    const auto compact=resolve({Effect::Blast,275,20,125,100},"compact");
    CHECK(compact.scar>0 && compact.scar<20 && compact.wave>20);
    CHECK(resolve({Effect::Blast,1000,20,5,100},"splash").scar==0);
    CHECK(resolve({Effect::Blast,200,100},"AnthraxGammaBombWeapon").effect==Effect::Off);
    CHECK(resolve({Effect::Blast,900,100},"renamed").scar>0);
    CHECK(resolve({Effect::Blast,300,50},"unrelated").scar>0);
    CHECK(resolve({Effect::Blast,600,50,150,100,80,90},"changed").wave>60);
    CHECK(resolve({Effect::Blast,600,50,150,100,80,90},"changed").wave<
          resolve({Effect::Blast,600,50,150,100,160,90},"changed").wave);
    CHECK(resolve({Effect::Blast,10000,10000,0,0,500,10000},"giant").wave==220);
    CHECK(resolve({Effect::Blast,10000,10000},"giant").scar==96);
    CHECK(resolve(shell,"ordinary").scar==0);
    auto air=resolve({Effect::Blast,2000,100},"air");
    CHECK(!air.project(150) && air.project(60) && std::fabs(air.radius-80)<.001f);
    CHECK(air.scar<80 && air.scar>60 && air.wave>air.radius);
    auto flame=resolve({Effect::Flame,10,15},"flame");
    CHECK(!flame.project(30) && flame.project(4) && flame.wave==0 && flame.scar==15);
    CHECK(resolve({Effect::Flame,10,3},"spark").scar==0);
    CHECK(resolve({Effect::Flame,10,200},"large").scar==96);
    CHECK(resolve({Effect::Flame,10,20},"custom",{Effect::Auto,0,8}).scar==8);

    using namespace veg;
    Battlefield field(160,160,0,{},0);
    const Vec center{320,320,0};
    // Both the damaging pulse and its live field reach the renderer. Only
    // the cold footprint survives long after the fire or a save and reload.
    for (auto fire : {flame,bluePatch}) {
        Battlefield live(160,160,0,{},0), loaded(160,160,0,{},0);
        std::vector<WeaponMark> burns;
        live.advance(25,0);
        CHECK(live.strike(center,fire,burns));
        for(int tick=26;tick<90;++tick) {
            live.advance(tick,0);
            CHECK(!live.strike(center,fire,burns));
            live.finish();
            CHECK(live.flameAt(center)==fire.effect);
        }
        CHECK(burns.size()==1 && burns[0].kind==WeaponMark::Heat && burns[0].radius==fire.radius);
        CHECK(live.shocks.empty() && live.blasts==0 && live.scorches==1);
        if (burns.empty()) continue;
        loaded.restore(burns.front(),0,89);
        CHECK(loaded.flameAt(center)==Effect::Off && loaded.contacts.empty());
        for (auto* scene : {&live,&loaded}) {
            scene->advance(2000,0);
            scene->finish();
            CHECK(scene->flameAt(center)==Effect::Off);
            CHECK(scene->surface.consumesTree(center));
            CHECK(!scene->surface.consumesTree({360,320,0}));
        }
    }
    // Heat must not swallow a later blast at the same point. Its smaller
    // core still has a distinct crater and pressure wave.
    {
        Battlefield mixed(160,160,0,{},0);
        std::vector<WeaponMark> marks;
        mixed.advance(30,0);
        CHECK(mixed.strike(center,bluePatch,marks));
        CHECK(mixed.strike(center,{Effect::Heavy,20,12,30},marks));
        mixed.finish();
        CHECK(marks.size()==2 && marks.back().kind==WeaponMark::Heavy);
        CHECK(mixed.flameAt(center)==Effect::BlueFlame && mixed.shocks.size()==1);
    }
    std::vector<WeaponMark> saved;
    field.advance(8,0);
    // One impact can present FX both before and after the weapon, then
    // another damage stage. Nearby carpet bombs still deserve distinct cuts.
    field.fallbackBlast(center,40);
    CHECK(field.strike(center,air,saved));
    CHECK(saved.size()==1 && saved.front().kind==WeaponMark::Heavy);
    // A save taken partway through a multi-stage charge. The later stage
    // drifts slightly. Its pressure must not replay or duplicate a scar.
    for (int rate : {15,30,45,60}) {
        Battlefield mid(160,160,0,{},0);
        auto data=saved;
        const int start=data.front().tick;
        mid.restore(data.front(),0,start+1,float(rate));
        mid.advance(start+2,0,float(rate));
        const Vec shifted{center.x+.002f,center.y-.001f,0};
        mid.fallbackBlast(shifted,125);
        CHECK(!mid.strike(shifted,air,data));
        mid.finish();
        CHECK(data.size()==1 && mid.shocks.empty() && mid.blasts==0);
        CHECK(mid.strike(shifted,resolve({Effect::Blast,2000,120},"next"),data));
        CHECK(data.size()==1 && data.front().radius==96 && data.front().x==center.x);
        mid.advance(start+rate,0,float(rate));
        mid.strike(shifted,air,data);
        mid.finish();
        CHECK(mid.blasts==1 && mid.shocks.size()==1);
    }
    field.fallbackBlast(center,60);
    field.finish();
    CHECK(field.blasts==1 && field.shocks.size()==1);
    field.advance(11,0);
    field.strike(center,resolve(shell,"extra"),saved);
    field.fallbackBlast(center,77);
    field.finish();
    CHECK(field.blasts==1 && field.shocks.size()==1 && saved.size()==1);
    CHECK(field.strike({373,320,0},air,saved));
    field.finish();
    CHECK(saved.size()==2 && field.blasts==2);
    CHECK(field.strike(center,resolve({Effect::Blast,2000,120},"larger"),saved));
    CHECK(saved.size()==2 && saved.front().radius==96 && saved.back().radius==air.scar);
    field.fallbackBlast({640,300,0},30);
    field.strike({640,300,0},{Effect::Off,40},saved);
    field.finish();
    CHECK(field.blasts==2);
    field.fallbackBlast({740,300,0},30);
    field.finish();
    CHECK(field.blasts==3);
    const auto temporary=resolve({Effect::Flame,10,15},"recovering",{Effect::Auto,0,0});
    field.strike({822,330,0},temporary,saved);
    CHECK(field.scorches==1 && saved.size()==2);
    field.radiationContact(55,{500,520,0},15,267,saved);
    CHECK(field.scorches==2 && saved.size()==2 && field.radiationZones.empty());
    field.surface.setExposure({{320,320,12,WeaponMark::Scud,255}});
    const auto dose=*std::max_element(field.surface.wilt.begin(),field.surface.wilt.end());
    CHECK(dose>0 && dose<100);
    field.surface.setExposure({});
    field.radiationContact(56,{820,520,0},60,267,saved);
    field.radiationContact(56,{820,520,0},60,267,saved);
    CHECK(saved.size()==3 && saved.back().kind==WeaponMark::Heat && field.radiationZones.empty());
    field.advance(2000,0);
    field.beginRadiation();
    field.finish();
    CHECK(field.surface.burnAt(center)==1 && field.surface.burnAt({820,520,0})==1);
    CHECK(field.surface.burnAt({740,300,0})==0 && field.shocks.empty());
    Battlefield restored(160,160,0,{},0);
    for(size_t i=0;i<saved.size();++i) restored.restore(saved[i],i);
    CHECK(restored.shocks.empty() && restored.blasts==0 && restored.radiationZones.empty());
    CHECK(restored.surface.ash.size()==field.surface.ash.size());
    // Both baked ground cover and drawable trees use the permanent burn mask.
    // A shock alone or a temporary scorch must not remove a living root.
    for (const auto* scene:{&field,&restored}) {
        CHECK(scene->surface.consumesTree(center));
        CHECK(!scene->surface.consumesTree({740,300,0}));
        CHECK(!scene->surface.consumesTree({822,330,0}));
    }
    // A larger later band can allocate tiles in a different order from
    // replaying its final footprint. Compare every texel by world tile.
    for(const auto& tile:restored.surface.ash) {
        const auto slot=field.surface.directory[tile.index]>>16;
        CHECK(slot && slot<=field.surface.ash.size() && tile.pixels==field.surface.ash[slot-1].pixels);
    }
    restored.advance(2001,1);
    CHECK(!restored.surface.consumesTree(center));
}

static void check_weapon_marks()
{
    using namespace veg;
    Battlefield field(160,160,0,{},0);
    field.advance(17,0);
    std::vector<WeaponMark> history;
    field.impact({100,100,45,WeaponMark::Scud},1,false,history);
    CHECK(history.empty() && field.surface.ash.empty());
    for (int k=0;k<4;++k) {
        const auto kind=WeaponMark::Kind(k);
        const float x=100+200*k;
        const char* names[]={"ScudStormDamageWeapon","ScudStormDamageWeaponUpgraded",
            "Chem_ScudStormDamageWeaponGamma","Demo_ScudStormDamageWeapon"};
        const auto hit=VegetationEffects::resolve({VegetationEffects::Effect::Blast,500,
            kind==WeaponMark::Demolition?75.f:50.f,150,200},names[k]);
        CHECK(hit.kind==kind && hit.scar==(kind==WeaponMark::Demolition?67.5f:45.f));
        CHECK(field.strike({x,100,0},hit,history));
        CHECK(field.surface.burnAt({x,100,0})==1);
        CHECK(field.toxinStart({x,100,0},kind,k+1,history)==(kind==WeaponMark::Demolition?-1:17));
        CHECK(field.toxinStart({x,120,0},kind,k+1,history)<0);
    }
    CHECK(field.toxinStart({100,100,0},WeaponMark::Gamma,1,history)<0);
    CHECK(field.toxinStart({100,100,0},WeaponMark::Scud,7,history)<0);
    CHECK(field.surface.burnAt({147,100,0})==0 && field.surface.burnAt({747,100,0})>.5f);
    field.finish();
    CHECK(field.shocks.size()==4 && field.shocks[2].radius<field.shocks[3].radius);

    const Surface::Exposure base{100,100,140,WeaponMark::Scud,255};
    const Surface::Exposure gamma{100,100,140,WeaponMark::Gamma,183};
    const int cell=2*field.surface.width+2;
    field.surface.setExposure({base,gamma});
    CHECK(field.surface.wilt[cell]==(255u|(183u<<16)));
    const auto version=field.surface.wiltVersion;
    field.surface.setExposure({base,gamma});
    CHECK(field.surface.wiltVersion==version);
    field.surface.setExposure({base});
    CHECK(field.surface.wilt[cell]==255);
    field.surface.setExposure({});
    CHECK(field.surface.wilt.empty() && field.surface.burnAt({100,100,0})==1);

    // The two sources cross the same area without joining their cuts.
    field.impact({100,410,12,WeaponMark::Beam,91},11,true,history);
    field.impact({100,470,12,WeaponMark::Beam,92},12,true,history);
    auto snapshot=history;
    Battlefield resumed(160,160,0,{},0);
    for(size_t i=0;i<snapshot.size();++i) resumed.restore(snapshot[i],i);
    resumed.advance(25,0);
    resumed.impact({157,410,12,WeaponMark::Beam,93},11,true,snapshot);
    field.advance(25,0);
    field.impact({157,410,12,WeaponMark::Beam,93},11,true,history);
    CHECK(history.size()==snapshot.size() && resumed.surface.burnAt({130,410,0})>.7f);
    for (int x=100;x<=157;++x) CHECK(field.surface.burnAt({float(x),410,0})>.7f);
    CHECK(field.surface.burnAt({100,440,0})==0);
    field.impact({179,410,12,WeaponMark::Beam,94},11,false,history);
    field.impact({201,410,12,WeaponMark::Beam,95},11,true,history);
    CHECK(field.surface.burnAt({179,410,0})==0);
    CHECK(field.beamPulses.size()==4);
    field.advance(100,0);
    field.impact({245,410,12,WeaponMark::Beam},11,true,history);
    CHECK(field.surface.burnAt({222,410,0})==0);
    field.advance(30000,0);
    field.finish();
    Battlefield loaded(160,160,0,{},0);
    for(size_t i=0;i<history.size();++i) loaded.restore(history[i],i);
    CHECK(loaded.shocks.empty() && loaded.contacts.empty() && loaded.surface.wilt.empty());
    CHECK(loaded.toxinStart({500,100,0},WeaponMark::Gamma,3,history)==17);
    CHECK(loaded.toxinStart({500,100,0},WeaponMark::Gamma,4,history)<0);
    CHECK(loaded.surface.ash.size()==field.surface.ash.size());
    for(size_t i=0;i<loaded.surface.ash.size();++i)
        CHECK(loaded.surface.ash[i].pixels==field.surface.ash[i].pixels);
    loaded.advance(900,2);
    CHECK(loaded.surface.ash.empty() && loaded.beamPulses.empty() &&
        loaded.toxinStart({500,100,0},WeaponMark::Gamma,3,history)<0);

    // The same half-second continuity window applies at both slider extremes.
    for(float rate:{7.5f,120.f}) {
        Battlefield sweep(50,50,0,{},0);
        std::vector<WeaponMark> marks;
        sweep.advance(0,0,rate);
        sweep.impact({100,100,12,WeaponMark::Beam,1},9,true,marks);
        sweep.advance(int(ceilf(.3f*rate)),0,rate);
        sweep.impact({155,100,12,WeaponMark::Beam,2},9,true,marks);
        CHECK(sweep.surface.burnAt({127,100,0})>.7f);
        sweep.advance(int(ceilf(1.2f*rate)),0,rate);
        sweep.impact({210,100,12,WeaponMark::Beam,3},9,true,marks);
        CHECK(sweep.surface.burnAt({182,100,0})==0);
    }
}

static void check_cpu()
{
    check_interactive_vegetation();
    check_unit_bends();
    check_vegetation_clock();
    check_vegetation_motion();
    check_wall_spacing();
    check_wall_growth();
    check_regional_planting();
    check_grass_mix();
    check_cover_and_radiation();
    check_vegetation_effects();
    check_weapon_marks();
    float identity[16] = {}, worldFromTexture[16], projectionScale[2];
    for (unsigned i = 0; i < 4; ++i) identity[i*5] = 1;
    const float viewport[] = {4, 2, 8, 4, 0.2f, 0.8f};
    CHECK(render_full_texture_to_world(identity, identity, 16, 8, viewport, worldFromTexture, projectionScale));
    const float fullCorners[2][4] = {{-0.5f, 0.5f, 0.2f, 1}, {0.5f, -0.5f, 0.8f, 1}};
    const float cameraCorners[2][4] = {{-1, 1, 0, 1}, {1, -1, 1, 1}};
    for (unsigned i = 0; i < 2; ++i) for (unsigned c = 0; c < 4; ++c) {
        float value = 0;
        for (unsigned j = 0; j < 4; ++j) value += fullCorners[i][j] * worldFromTexture[j*4+c];
        CHECK(std::abs(value - cameraCorners[i][c]) < 0.00001f);
    }
    CHECK(projectionScale[0] == 0.5f && projectionScale[1] == 0.5f);
    IDirect3D9 *api = Direct3DCreate9(D3D_SDK_VERSION);
    CHECK(api);
    if (!api) return;
    D3DPRESENT_PARAMETERS parameters = {};
    parameters.BackBufferWidth = parameters.BackBufferHeight = 16;
    parameters.BackBufferFormat = D3DFMT_X8R8G8B8;
    parameters.Windowed = 1;
    IDirect3DDevice9 *device = nullptr;
    CHECK(api->CreateDevice(0, D3DDEVTYPE_HAL, nullptr, 0, &parameters, &device) == D3D_OK);
    for (unsigned i = 0; i <= unsigned(RendererFeature::Count); ++i) {
        CHECK(!PosixRenderer_Supports_Feature(nullptr, RendererFeature(i)));
        CHECK(!PosixRenderer_Supports_Feature(device, RendererFeature(i)));
    }
    SdlGpuParticlesContext headlessParticles;
    CHECK(!PosixGpuParticles_Context(device, headlessParticles));
    CHECK(!headlessParticles.Frame && !headlessParticles.MirrorTexture && !headlessParticles.DeviceGeneration);
    CHECK(!PosixGpuParticles_Context(nullptr, headlessParticles));
    if (device) device->Release();
    api->Release();

    SdlSceneCaptureRequest base;
    base.Source = {reinterpret_cast<SDL_GPUTexture *>(1), reinterpret_cast<SDL_GPUTexture *>(2), 16, 8};
    base.Frame = 27; base.Generation = 3;
    SdlSceneCaptureRequest other = base;
    CHECK(base.Same_Identity(other));
    other.Colour = !base.Colour; // Different consumers can request channels of the same capture.
    CHECK(base.Same_Identity(other));
    other.Frame++; CHECK(!base.Same_Identity(other)); other = base;
    other.Generation++; CHECK(!base.Same_Identity(other)); other = base;
    other.ViewKey++; CHECK(!base.Same_Identity(other)); other = base;
    other.Phase = SdlSceneCapturePhase::BeforePost; CHECK(!base.Same_Identity(other)); other = base;
    other.Source.Width++; CHECK(!base.Same_Identity(other)); other = base;
    other.Source.Height++; CHECK(!base.Same_Identity(other)); other = base;
    other.Source.Depth = nullptr; CHECK(!base.Same_Identity(other)); other = base;
    other.Source.ColourFormat = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    CHECK(!base.Same_Identity(other));
    CHECK(SdlGpuFrame::Target_Colour_Format(base.Source) == SdlGpuFrame::Target_Format());
    CHECK(SdlGpuFrame::Target_Colour_Format(other.Source) == SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    other.Source.Colour = nullptr;
    CHECK(SdlGpuFrame::Target_Colour_Format(other.Source) == 0);
}

// Move a compact wall between opposite corners. The ray window must
// follow the source, without moving it on screen or reusing the old flame.
static void check_wall_window(SdlGpuFrame &frame)
{
    using namespace veg;
    constexpr unsigned width=256, height=144;
    SDL_GPUTextureCreateInfo desc{};
    desc.type=SDL_GPU_TEXTURETYPE_2D;
    desc.format=SDL_GPUTextureFormat(frame.Target_Format());
    desc.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
    desc.width=width; desc.height=height;
    desc.layer_count_or_depth=desc.num_levels=1;
    auto colour=gpu::take(frame,SDL_CreateGPUTexture(frame.Device(),&desc));
    SdlTarget scene{colour.get(),frame.Depth_For(width,height),width,height};
    gpu::FireVolume volume(frame);
    const gpu::FireView view{{0,0,320},{0,0,-1},{1,0,0},{0,1,0},1,1,
                             0,0,width,height,1,1,2,.5f,false,true};
    for(int side:{-1,1}) {
        auto wall=FireSite::identify("FireWallSegmentUpgradedSystem");
        wall.center={side*224.f,-side*224.f,0};
        wall.wallAge=1.5f;
        std::vector<Emitter> sources;
        wall.append(sources,4,view.seconds,1,view.wind);
        frame.Set_Target(scene);
        frame.Clear_Back_Buffer(true,true,false,0xff000000,1,0);
        CHECK(volume.draw(scene,frame.Scene_Depth(scene),view,sources)>0);
        std::vector<uint8_t> pixels;
        CHECK(frame.Read_Back(scene.Colour,width,height,pixels));
        unsigned inside=0, outside=0;
        for(size_t i=0;i+3<pixels.size();i+=4) {
            if(pixels[i]+pixels[i+1]+pixels[i+2]<80) continue;
            const bool right=(i/4)%width>=width/2, bottom=(i/4)/width>=height/2;
            if(right==(side>0) && bottom==(side>0)) ++inside;
            else ++outside;
        }
        CHECK(inside>2 && !outside);
    }
    frame.Set_Target(frame.Back_Buffer_Target());
}

static void check_vegetation_gpu(PosixDevice9 *device, SdlGpuFrame &frame)
{
    using namespace veg;
    frame.Set_Target(frame.Back_Buffer_Target());
    frame.Clear_Back_Buffer(true, true, false, 0xff202020, 1, 0);
    Battlefield field(12,12,0,{},0);
    field.advance(1,0);
    field.scorch({20,20,0},10);
    field.finish();
    Marks marks;
    marks.vertices={{{0,0,0},0},{{40,0,0},0},{{40,40,0},1},{{0,40,0},1}};
    marks.indices={0,1,2,2,3,0};
    marks.revision=1;
    SceneGrass grass;
    grass.surface=&field.surface;
    grass.marks=&marks;
    grass.slots=3;
    grass.zones[0][2]=1.f/200;
    grass.zones[0][3]=1.2f;
    grass.clip[0]=grass.clip[5]=.05f;
    grass.clip[3]=grass.clip[7]=-1;
    grass.clip[10]=-.01f;
    grass.clip[11]=.75f;
    grass.clip[15]=1;
    Plant blades{{20,20,0},3,0xff354123,0xff69af84,8,fp::TURF};
    Plant tuft{{23,20,0},3,0xff334155,2048,0,fp::TURF<<12};
    const auto slope=GrassNormal::encode(0,.5f);
    slope.pack(blades);
    slope.pack(tuft);
    Plant cover{{25,25,0},4,0xffffffffu,0,13,artwork::coverShape(artwork::Bush)};
    grass.batches={{&blades,0,1,1},{&tuft,1,1,1},{&cover,2,1,1}};
    CHECK(drawGrass(device,grass));
    CHECK(frame.Flush());
    // Reuse the same slot and frame, changing only its revision.
    blades.root.x+=4;
    ++grass.batches.front().revision;
    CHECK(drawGrass(device,grass));
    CHECK(frame.Flush());

    // The cold ash and empty center must draw with no active zones or
    // transient brushes. Neither a new breeze nor a new tick moves them.
    CHECK(field.surface.fallout({20,20,0},200));
    field.advance(9000,0);
    field.finish();
    CHECK(!field.surface.occupied);
    grass.zones[0][2]=grass.zones[0][3]=0;
    auto capture=[&]() {
        std::vector<uint8_t> pixels;
        frame.Clear_Back_Buffer(true,true,false,0xffffffff,1,0);
        CHECK(drawGrass(device,grass));
        CHECK(frame.Flush());
        CHECK(frame.Read_Back(frame.Back_Buffer(),16,8,pixels));
        return pixels;
    };
    const auto cold=capture();
    CHECK(!cold.empty() && cold[0]<125);
    for(auto& wind:grass.wind) wind[0]=wind[1]=wind[3]=1;
    grass.tick=18000;
    CHECK(capture()==cold);
    // A living plant wilts only while its cloud is present. Reusing the
    // texture for a different palette or clearing it must leave no trace.
    Battlefield garden(12,12,0,{},0);
    grass.surface=&garden.surface;
    const auto green=capture();
    garden.surface.setExposure({{20,20,140,WeaponMark::Scud,255}});
    // A save can open on a live poison field before any terrain stamps.
    // Both regions need data even though the directory revision is zero.
    {
        gpu::SurfaceCache mask;
        gpu::Float4 layout{};
        const auto bytes=mask.prepare(frame,garden.surface,layout,true);
        CHECK(bytes==2*garden.surface.directory.size()*sizeof(Pixel));
        CHECK(mask.directory==garden.surface.directory);
        CHECK(mask.prepare(frame,garden.surface,layout,true)==0);
    }
    const auto dry=capture();
    CHECK(dry!=green);
    garden.surface.setExposure({{20,20,140,WeaponMark::Gamma,255}});
    CHECK(capture()!=dry);
    garden.surface.setExposure({});
    CHECK(capture()==green);
    grass.surface=&field.surface;
    grass.batches.clear();
    CHECK(capture()==cold);

    // Both motion snapshots fit between the directory and the exposure
    // mask. Updating one must not upload its resizing neighbour again.
    {
        Battlefield meadow(80,80,0,{},0);
        auto& motion=meadow.surface.bends;
        gpu::SurfaceCache mask;
        gpu::Float4 layout{};
        meadow.surface.setExposure({{20,20,140,WeaponMark::Scud,255}});
        CHECK(mask.prepare(frame,meadow.surface,layout,true)>0);
        for(int tick=0;tick<8;++tick) {
            meadow.advance(tick,0);
            motion.move(1,{80.f-tick*3,80.f-tick*4,0},{-3,-4,0},4);
            meadow.finish();
            const auto bytes=mask.prepare(frame,meadow.surface,layout,true);
            CHECK(bytes==(tick%2?0:motion.latest().pixels.size()*sizeof(Pixel)));
            CHECK(mask.bendRows[0]+motion.maps[0].height<=mask.bendRows[1]);
            CHECK(mask.bendRows[1]+motion.maps[1].height<=mask.wiltRow);
        }
    }

    // From directly overhead an upright tuft projects to a line. Only its
    // ground tint has area. These two roots exercise both sampling branches.
    grass.marks=nullptr;
    {
        grass.surface=&garden.surface;
        for(auto& wind:grass.wind) wind[0]=wind[1]=wind[3]=0;
        Plant upright=tuft;
        upright.root={21,20,0};
        grass.batches={{&upright,0,1,1}};
        grass.span=270;
        const auto clear=capture();
        grass.span=800;
        const auto tinted=capture();
        CHECK(tinted!=clear);
        grass.span=270;
        CHECK(capture()==clear);
        upright.root.x=20;
        ++grass.batches.front().revision;
        grass.span=800;
        CHECK(capture()==clear);
    }

    // Side view with no ground decals. Both grass LODs and foliage should
    // blend from the wind to the unit and back at the same world root.
    grass.clip[0]=.18f; grass.clip[3]=-3.6f;
    grass.clip[5]=0; grass.clip[6]=.36f; grass.clip[7]=-.85f;
    // Both forms share a species but use distinct cached meshes. Switching
    // the range in either direction must leave the resident slot unchanged.
    {
        Battlefield patch(12,12,0,{},0);
        grass.surface=&patch.surface;
        Plant hazel{{20,20,0},4,0xffffffffu,0,13,artwork::coverShape(artwork::Hazel)};
        grass.batches={{&hazel,0,1,1}};
        grass.span=265;
        const auto small=capture();
        hazel.flags=artwork::coverShape(artwork::Hazel,true);
        ++grass.batches.front().revision;
        const auto full=capture();
        CHECK(full!=small);
        grass.span=800;
        const auto farCapture=capture();
        grass.span=265;
        CHECK(capture()==full);
        grass.span=800;
        CHECK(capture()==farCapture);
        grass.span=265;
    }
    Plant fern{{20,20,0},5,0xffffffffu,0,13,artwork::coverShape(artwork::Fern)};
    Plant crop=blades;
    crop.flags=fp::ROW_CROP | (unsigned(planting::GrassForm::Crop)<<9);
    slope.pack(crop);
    Plant large=cover;
    large.height=8;
    IDirect3DTexture9 *bladeAtlas=nullptr;
    CHECK(device->CreateTexture(art::atlasSide,art::atlasSide,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,
                                &bladeAtlas,nullptr)==D3D_OK);
    if(bladeAtlas) {
        const auto pixels=art::bladeAtlas();
        D3DLOCKED_RECT lock{};
        CHECK(bladeAtlas->LockRect(0,&lock,nullptr,0)==D3D_OK);
        if(lock.pBits) {
            for(int y=0;y<art::atlasSide;++y)
                std::memcpy(static_cast<uint8_t*>(lock.pBits)+y*lock.Pitch,
                            pixels.data()+y*art::atlasSide,art::atlasSide*sizeof(Pixel));
            CHECK(bladeAtlas->UnlockRect(0)==D3D_OK);
        }
    }
    grass.bladeAtlas=bladeAtlas;
    IDirect3DTexture9 *flood=nullptr;
    CHECK(device->CreateTexture(2,2,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&flood,nullptr)==D3D_OK);
    if(flood) {
        D3DLOCKED_RECT lock{};
        CHECK(flood->LockRect(0,&lock,nullptr,0)==D3D_OK);
        if(lock.pBits) {
            // Eastbound current. Left column has ten units of water over
            // the roots, right column is two units below them.
            const unsigned row[]={0x80ff8082u,0x80ff807fu};
            for(int y=0;y<2;++y) std::memcpy(static_cast<uint8_t*>(lock.pBits)+y*lock.Pitch,row,sizeof(row));
            CHECK(flood->UnlockRect(0)==D3D_OK);
        }
    }
    grass.floodRows[0][0]=grass.floodRows[1][1]=.025f;
    grass.floodRows[0][3]=grass.floodRows[1][3]=.5f;
    for(auto *plant:{&blades,&crop,&tuft,&fern,&cover,&large}) {
        Battlefield meadow(12,12,0,{},0);
        grass.surface=&meadow.surface;
        plant->root={20,20,0};
        grass.batches={{plant,0,1,1}};
        for(auto& w:grass.wind) {w[0]=-.6f;w[1]=w[3]=0;}
        const auto west=capture();
        // Move the flood under a resident batch without rebuilding it.
        grass.flood=flood;
        grass.floodRows[0][2]=-.5f;
        CHECK(capture()!=west);
        grass.floodRows[0][2]=.5f;
        CHECK(capture()==west);
        grass.floodRows[0][2]=-1.f;
        CHECK(capture()==west);
        grass.flood=nullptr;
        CHECK(capture()==west);
        if(plant==&tuft) {
            const float nearSpan=grass.span;
            grass.span=800;
            grass.farField=1;
            const auto distant=capture();
            grass.floodRows[0][2]=-.5f;
            grass.flood=flood;
            CHECK(capture()!=distant);
            grass.flood=nullptr;
            CHECK(capture()==distant);
            grass.span=nearSpan;
            grass.farField=0;
        }
        // Changing only the atlas must affect both blade topologies, while
        // distant tufts and Ground Foliage keep their own materials.
        grass.bladeAtlas=nullptr;
        CHECK((capture()!=west)==(plant==&blades || plant==&crop));
        grass.bladeAtlas=bladeAtlas;
        if(plant==&tuft || plant==&blades || plant==&crop) {
            GrassFade opacity;
            grass.batches.front().fade=&opacity;
            opacity.advance(1,50);
            const auto half=capture();
            CHECK(half!=west);
            opacity.advance(1,50);
            CHECK(capture()==west);
            opacity.advance(0,50);
            CHECK(capture()==half);
            opacity.advance(1,50);
            CHECK(capture()==west);
            grass.batches.front().fade=nullptr;
        }
        if(plant==&tuft) {
            // No slot revision or upload on zoom. Both directions must agree,
            // including the depth-writing cutout left during the crossover.
            grass.span=525.5f;
            const auto halfway=capture();
            grass.span=800;
            const auto farCapture=capture();
            CHECK(halfway!=west && farCapture!=west && halfway!=farCapture);
            // The far treatment is a draw uniform. Reuse this same tuft
            // through changes of preset, sunlight, wind and camera span.
            grass.farField=detail::DenseLevel(grass.span).farField;
            const auto medium=capture();
            grass.farField=detail::DenseLevel(grass.span,detail::DenseLevel::High).farField;
            const auto high=capture();
            CHECK(medium!=farCapture && high!=medium);
            grass.breeze[0]=1;
            grass.breeze[3]=.07f;
            grass.sunlight=1;
            grass.lightDir[0]={1,0,0};
            const auto lit=capture();
            grass.lightDir[0]={-1,0,0};
            CHECK(capture()!=lit);
            grass.lightDir[0]={1,0,0};
            grass.breeze[2]=2.f;
            CHECK(capture()!=lit);
            grass.breeze[2]=0;
            CHECK(capture()==lit);
            grass.breeze[0]=grass.breeze[3]=grass.sunlight=0;
            grass.lightDir[0]={};
            const auto saved=tuft;
            // Fine companions remain visible through the handover, then
            // disappear completely at maximum zoom on the same cached site.
            tuft.flags=(tuft.flags & ~(7u<<12)) | (art::Tufts::Fine<<12) | (1u<<15);
            ++grass.batches.front().revision;
            const auto noFine=capture();
            grass.span=609;
            const auto fine=capture();
            CHECK(fine!=noFine);
            grass.farField=0;
            CHECK(capture()!=fine);
            grass.farField=1;
            CHECK(capture()==fine);
            grass.span=800;
            CHECK(capture()==noFine);
            // A snow-covered tuft and dormant winter stems never receive
            // the extra colour, coverage or blooms.
            for(bool snow:{true,false}) {
                tuft=saved;
                if(snow) tuft.base&=0x7fffffffu;
                else tuft.flags|=1u<<24;
                ++grass.batches.front().revision;
                grass.farField=0;
                const auto winter=capture();
                grass.farField=1;
                CHECK(capture()==winter);
            }
            tuft=saved;
            ++grass.batches.front().revision;
            grass.farField=0;
            CHECK(capture()==farCapture);
            grass.span=525.5f;
            CHECK(capture()==halfway);
            grass.span=270;
            CHECK(capture()==west);
        }
        if(plant==&blades || plant==&crop || plant==&tuft) {
            // A resident slot keeps the same revision through sunset. Both
            // ambient and directional changes must show on the very next draw.
            grass.ambient={.1f,.1f,.2f};
            const auto dusk=capture();
            CHECK(dusk!=west);
            grass.diffuse[2]={1,.7f,.4f};
            grass.lightDir[2]={0,1,0};
            CHECK(capture()!=dusk);
            grass.lightDir[2]={0,-1,0};
            CHECK(capture()==dusk);
            grass.diffuse[2]={};
            grass.ambient={1,1,1};
            CHECK(capture()==west);
        }
        meadow.advance(0,0);
        meadow.surface.bends.move(1,plant->root,{1,0,0},plant==&tuft?6.f:0.f);
        meadow.finish();
        grass.bendMix=0;
        CHECK(capture()==west);
        grass.bendMix=.5f;
        const auto mid=capture();
        grass.bendMix=1;
        const auto bent=capture();
        CHECK(bent!=west);
        CHECK(mid!=west && mid!=bent);
        for(auto& w:grass.wind) w[0]=.6f;
        CHECK(capture()==bent);
        for(auto& w:grass.wind) w[0]=-.6f;
        meadow.advance(2,0);
        meadow.surface.bends.move(2,{4,4,0},{1,0,0},4); // change both map origins
        meadow.finish();
        grass.bendMix=0;
        CHECK(capture()==bent);
        grass.bendMix=1;
        meadow.advance(14,0);
        meadow.finish();
        const auto settling=capture();
        CHECK(settling!=bent && settling!=west);
        meadow.advance(32,0);
        meadow.finish();
        CHECK(capture()==west);
        if(artwork::isCover(plant->shape())) {
            meadow.advance(34,0);
            meadow.surface.bends.move(3,plant->root,{1,0,0},6);
            meadow.finish();
            CHECK(capture()!=bent); // vehicles press foliage harder than feet
        }
    }

    grass.bladeAtlas=nullptr;
    if(bladeAtlas) bladeAtlas->Release();
    if(flood) flood->Release();

    HazardCloud::Camera camera{};
    camera.view[0]=camera.view[5]=camera.view[10]=camera.view[15]=1;
    camera.view[12]=camera.view[13]=-20;
    camera.view[14]=-80;
    camera.projection[0]=camera.projection[5]=1;
    camera.projection[10]=-1.01f;
    camera.projection[11]=camera.projection[14]=-1;
    std::vector<Emitter> cloud;
    for(auto name:{"FireWallSegmentSystem","FireWallSegmentUpgradedSystem"}) {
        auto source=FireSite::identify(name);
        source.center={20,20,0};
        source.wallAge=1.8f;
        source.append(cloud,7,1,1,.5f);
        CHECK(drawFire(device,camera,cloud,1,.5f,source.blue,true));
        CHECK(frame.Flush());
    }
    releaseScene(device);
    CHECK(!device->Vegetation);
    check_wall_window(frame);
}

static int check_gpu()
{
    if (!SDL_Init(SDL_INIT_VIDEO)) { std::printf("SKIP SDL: %s\n", SDL_GetError()); return 77; }
    std::string error;
    IDirect3D9 *api = Direct3DCreate9(D3D_SDK_VERSION);
    D3DPRESENT_PARAMETERS parameters = {};
    parameters.BackBufferWidth = 16; parameters.BackBufferHeight = 8;
    parameters.BackBufferFormat = D3DFMT_X8R8G8B8; parameters.Windowed = 1;
    IDirect3DDevice9 *created = nullptr;
    CHECK(api && api->CreateDevice(0, D3DDEVTYPE_HAL, nullptr, 0, &parameters, &created) == D3D_OK);
    if (!created) { if (api) api->Release(); SDL_Quit(); return 1; }
    PosixDevice9 *device = static_cast<PosixDevice9 *>(created);
    if (device->Create_Gpu_Frame(true) != D3D_OK) {
        std::printf("SKIP GPU: %s\n", SDL_GetError()); device->Release(); api->Release(); SDL_Quit(); return 77;
    }
    SdlGpuFrame *frame = device->Get_Gpu();
    SdlGpuParticlesContext particles;
    CHECK(PosixGpuParticles_Context(device, particles));
    CHECK(particles.Frame == frame && particles.DeviceGeneration && particles.MirrorTexture);
    CHECK(particles.Pass == SdlGpuParticlesPass::Other && !particles.SoftAllowed && particles.AdditiveGain == 1);
    IDirect3DTexture9 *art = nullptr;
    CHECK(device->CreateTexture(2, 2, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &art, nullptr) == D3D_OK);
    if (art) {
        D3DLOCKED_RECT lock = {};
        CHECK(art->LockRect(0, &lock, nullptr, 0) == D3D_OK);
        std::memset(lock.pBits, 255, lock.Pitch * 2); CHECK(art->UnlockRect(0) == D3D_OK);
        SdlGpuParticleTextureView first, same, changed;
        CHECK(particles.MirrorTexture(art, first, error)); CHECK(first.Identity && first.Generation && first.Width == 2 && first.Height == 2 && first.MipLevels == 1);
        CHECK(particles.MirrorTexture(art, same, error)); CHECK(first.Identity == same.Identity && first.Generation == same.Generation && first.Texture == same.Texture);
        CHECK(art->LockRect(0, &lock, nullptr, 0) == D3D_OK);
        std::memset(lock.pBits, 128, lock.Pitch * 2); CHECK(art->UnlockRect(0) == D3D_OK);
        CHECK(particles.MirrorTexture(art, changed, error)); CHECK(changed.Identity == first.Identity && changed.Generation != first.Generation);
        art->Release();
    }

    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::BattleMarks));
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::PerPixelLights));
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::HemisphericAmbient));
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::ClassicWaterSplashes));
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::BuildingCollapse));
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::PostProcessing));
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::InternalHDR) == bool(SDL_GPUTextureSupportsFormat(frame->Device(),
        SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)));
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::AmbientOcclusion) ==
        (frame->Supports_Scene_Depth() && SDL_GPUTextureSupportsFormat(frame->Device(), SDL_GPU_TEXTUREFORMAT_R32_FLOAT,
            SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER) &&
        SDL_GPUTextureSupportsFormat(frame->Device(), SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT,
            SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)));
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::AtmosphereHaze) == frame->Supports_Scene_Depth());
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::HeatBlastDistortion) ==
        (frame->Supports_Scene_Depth() && PosixRenderer_Supports_Feature(device, RendererFeature::InternalHDR)));
    CHECK(!PosixRenderer_Supports_Feature(device, RendererFeature::Count));
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::SoftParticles) == frame->Supports_Scene_Depth());
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::ProceduralFire));
    if (PosixRenderer_Supports_Feature(device, RendererFeature::InteractiveVegetation))
        check_vegetation_gpu(device, *frame);
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::InteractiveVegetation) ==
        bool(frame->Supports_Scene_Depth() && SDL_GPUTextureSupportsFormat(frame->Device(),
            SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_2D,
            SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)));
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::WaterFoam) == frame->Supports_Scene_Depth());
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::ModelEffects));
    CHECK(PosixRenderer_Supports_Feature(device, RendererFeature::TeamGlow) == PosixRenderer_Supports_Feature(device, RendererFeature::InternalHDR));
    for (RendererFeature feature : {RendererFeature::GpuParticles, RendererFeature::Weather, RendererFeature::DistanceFieldReachOverlay})
        CHECK(!PosixRenderer_Supports_Feature(device, feature));
    const char *vs = "float4 main(uint id:SV_VertexID):SV_Position { return float4(id==1?3:-1,id==2?3:-1,0,1); }";
    const char *ps = "cbuffer Value:register(b0,space3){float4 colour;};float4 main():SV_Target0{return colour;}";
    std::vector<unsigned char> spirv;
    CHECK(SDL3_Compile_HLSL_To_SPIRV(vs, true, spirv, error));
    SDL_GPUShader *vertex = SDL3_Create_Shader(frame->Device(), spirv, true, error);
    CHECK(SDL3_Compile_HLSL_To_SPIRV(ps, false, spirv, error));
    SDL_GPUShader *pixel = SDL3_Create_Shader(frame->Device(), spirv, false, error);
    SDL_GPUTextureCreateInfo texture = {};
    texture.type = SDL_GPU_TEXTURETYPE_2D;
    texture.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
    texture.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture.width = 16; texture.height = 8; texture.layer_count_or_depth = texture.num_levels = 1;
    SDL_GPUTexture *floating = SDL_CreateGPUTexture(frame->Device(), &texture);
    CHECK(vertex && pixel && floating);
    SdlTarget target = {floating, nullptr, 16, 8, 0, SDL_GPU_TEXTUREFORMAT_R32_FLOAT};
    RenderUInt32 states[256] = {};
    states[D3DRS_FILLMODE] = D3DFILL_SOLID; states[D3DRS_CULLMODE] = D3DCULL_NONE;
    states[D3DRS_COLORWRITEENABLE] = 15;
    SdlPipelineKey key;
    CHECK(Sdl_Pipeline_Key(states, D3DPT_TRIANGLELIST, vertex, pixel, D3DFVF_XYZ,
        frame->Target_Colour_Format(target), 0, key, error));
    {
        SdlPipelineCache cache(frame->Device());
        SDL_GPUGraphicsPipeline *pipeline = cache.Pipeline(key);
        CHECK(pipeline);
        SdlRecordedDraw draw = {};
        draw.Pipeline = pipeline; draw.Count = 3;
        std::memset(frame->Stage(36, draw.VertexOffset), 0, 36);
        draw.Viewport[2] = draw.Scissor[2] = 16;
        draw.Viewport[3] = draw.Scissor[3] = 8; draw.Viewport[5] = 1;
        frame->Set_Target(target);
        frame->Clear_Back_Buffer(true, false, false, 0, 1, 0);
        // Same uniform storage is reused before submission: both earlier values must survive.
        float values[4] = {2.5f, 0, 0, 1};
        SdlNativeUniformBlock block = {1, 0, values, sizeof(values)};
        draw.Scissor[2] = 8;
        SdlNativeDrawPacket refused[2] = {{target, draw, &block, 1}, {target, draw, &block, 1}};
        refused[1].Draw.Pipeline = nullptr;
        CHECK(!frame->Record_Native_Draw_Batch(refused, 2));
        std::vector<uint8_t> untouched;
        CHECK(frame->Read_Back(floating, 16, 8, untouched));
        float beforeCommit = -1;
        if (untouched.size() == 16 * 8 * sizeof(float)) std::memcpy(&beforeCommit, untouched.data(), sizeof(float));
        CHECK(beforeCommit == 0); // refusal in packet two must not append packet one
        CHECK(frame->Record_Native_Draw(target, draw, &block, 1));
        values[0] = 4.5f; draw.Scissor[0] = 8;
        CHECK(frame->Record_Native_Draw(target, draw, &block, 1));
        values[0] = 99;
        // Invalid input must leave both the target and the valid batch intact.
        block.Slot = 4;
        CHECK(!frame->Record_Native_Draw(target, draw, &block, 1));
        std::vector<uint8_t> bytes;
        CHECK(frame->Read_Back(floating, 16, 8, bytes));
        if (bytes.size() == 16 * 8 * sizeof(float)) {
            float left = 0, right = 0;
            std::memcpy(&left, bytes.data() + (4 * 16 + 4) * sizeof(float), sizeof(float));
            std::memcpy(&right, bytes.data() + (4 * 16 + 12) * sizeof(float), sizeof(float));
            CHECK(left == 2.5f); CHECK(right == 4.5f);
        } else CHECK(false);
        // Rect clears use this float target's format and have no depth attachment.
        frame->Clear_Rect(0, 0, 8, 8, true, false, false, 0xFF800000, 1, 0);
        CHECK(frame->Read_Back(floating, 16, 8, bytes));
        float cleared = 0, retained = 0;
        if (bytes.size() == 16 * 8 * sizeof(float)) {
            std::memcpy(&cleared, bytes.data() + (4 * 16 + 4) * sizeof(float), sizeof(float));
            std::memcpy(&retained, bytes.data() + (4 * 16 + 12) * sizeof(float), sizeof(float));
            CHECK(cleared > 0.50f && cleared < 0.51f); CHECK(retained == 4.5f);
        }
        // Legacy BGRA clear pipeline remains a distinct cache entry.
        frame->Set_Target(frame->Back_Buffer_Target());
        frame->Clear_Back_Buffer(true, true, true, 0, 1, 0);
        frame->Clear_Rect(0, 0, 16, 8, true, false, false, 0xFFFF0000, 1, 0);
        CHECK(frame->Read_Back(frame->Back_Buffer(), 16, 8, bytes));
        CHECK(bytes.size() == 16 * 8 * 4 && bytes[2] == 255 && bytes[0] == 0);
        states[D3DRS_ALPHABLENDENABLE] = true;
        states[D3DRS_SRCBLEND] = D3DBLEND_BLENDFACTOR; states[D3DRS_DESTBLEND] = D3DBLEND_ONE;
        states[D3DRS_BLENDOP] = D3DBLENDOP_ADD;
        CHECK(Sdl_Pipeline_Key(states, D3DPT_TRIANGLELIST, vertex, pixel, D3DFVF_XYZ,
            frame->Target_Colour_Format(target), 0, key, error));
        draw.Pipeline = cache.Pipeline(key); CHECK(draw.Pipeline);
        draw.FloatBlendFactor = true; draw.BlendConstants[0] = 2; draw.BlendConstants[1] = 2;
        draw.BlendConstants[2] = 2; draw.BlendConstants[3] = 1;
        draw.Scissor[0] = 0; draw.Scissor[2] = 8;
        frame->Set_Target(target); frame->Clear_Back_Buffer(true, false, false, 0, 1, 0);
        values[0] = 2.5f; block.Slot = 0;
        SdlNativeDrawPacket gainPackets[2] = {{target, draw, &block, 1}, {target, draw, &block, 1}};
        draw.BlendConstants[0] = 3; draw.Scissor[0] = 8;
        gainPackets[1].Draw = draw;
        CHECK(frame->Record_Native_Draw_Batch(gainPackets, 2));
        CHECK(frame->Read_Back(floating, 16, 8, bytes));
        float twice = 0, thrice = 0;
        if (bytes.size() == 16 * 8 * sizeof(float)) {
            std::memcpy(&twice, bytes.data() + (4 * 16 + 4) * sizeof(float), sizeof(float));
            std::memcpy(&thrice, bytes.data() + (4 * 16 + 12) * sizeof(float), sizeof(float));
        }
        CHECK(twice == 5.0f); CHECK(thrice == 7.5f);
        frame->Set_Target(frame->Back_Buffer_Target());
        CHECK(!frame->Has_Pending_Work());
        // Final-owner discard drops CPU work without submitting it or changing prior GPU pixels.
        frame->Clear_Back_Buffer(true, false, false, 0xFF0000FF, 1, 0);
        CHECK(frame->Has_Pending_Work());
        frame->Discard_Pending_Work_For_Teardown();
        CHECK(!frame->Has_Pending_Work());
        CHECK(frame->Read_Back(frame->Back_Buffer(), 16, 8, bytes));
        CHECK(bytes.size() == 16 * 8 * 4 && bytes[2] == 255 && bytes[0] == 0);
    }
    SdlTarget sun = {};
    CHECK(frame->Sun_Shadow_Target(16, sun, error));
    CHECK(frame->Target_Depth_Format(sun) == SDL_GPU_TEXTUREFORMAT_D32_FLOAT);
    frame->Set_Target(sun);
    frame->Clear_Back_Buffer(false, true, true, 0, 1, 0);
    frame->Clear_Rect(0, 0, 8, 16, false, true, true, 0, 0.25f, 1);
    std::vector<float> depth;
    CHECK(frame->Read_Depth(sun.Depth, 16, 16, depth));
    if (depth.size() == 256) { CHECK(depth[4 * 16 + 4] == 0.25f); CHECK(depth[4 * 16 + 12] == 1.0f); }
    else CHECK(false);
    frame->Set_Target(frame->Back_Buffer_Target());
    {
        SdlSceneCaptureCache captures(*frame);
        SdlSceneCaptureRequest request;
        request.Source = frame->Back_Buffer_Target(); request.Frame = frame->Scene_Frame();
        request.Generation = frame->Scene_Generation(); request.ViewKey = 11; request.Depth = true;
        SdlSceneDepthCapture opaque, transparent, post, repeated;
        frame->Clear_Back_Buffer(false, true, false, 0, 0.25f, 0);
        SDL_GPUTexture *water = frame->Scene_Depth(request.Source);
        CHECK(captures.Capture(request, opaque)); CHECK(opaque.Texture != water);
        CHECK(captures.Capture(request, repeated)); CHECK(repeated.Texture == opaque.Texture);
        request.Phase = SdlSceneCapturePhase::BeforeTransparent;
        frame->Clear_Back_Buffer(false, true, false, 0, 0.5f, 0);
        CHECK(captures.Capture(request, transparent)); CHECK(transparent.Texture != opaque.Texture);
        request.Phase = SdlSceneCapturePhase::BeforePost;
        frame->Clear_Back_Buffer(false, true, false, 0, 0.75f, 0);
        CHECK(captures.Capture(request, post)); CHECK(post.Texture != transparent.Texture && post.Texture != opaque.Texture);
        const auto sample = [&](const SdlSceneDepthCapture &capture) {
            std::vector<uint8_t> bytes;
            CHECK(frame->Read_Back(capture.Texture, 16, 8, bytes));
            float value = -1;
            if (bytes.size() == 16 * 8 * sizeof(float)) std::memcpy(&value, bytes.data(), sizeof(value));
            return value;
        };
        CHECK(std::abs(sample(opaque) - 0.25f) < 0.00001f);
        CHECK(std::abs(sample(transparent) - 0.5f) < 0.00001f);
        CHECK(std::abs(sample(post) - 0.75f) < 0.00001f);
        request.Phase = SdlSceneCapturePhase::OpaqueScene; ++request.ViewKey;
        CHECK(captures.Capture(request, repeated));
        CHECK(repeated.Identity.ViewKey != opaque.Identity.ViewKey);
        CHECK(std::abs(sample(repeated) - 0.75f) < 0.00001f);
        --request.Generation; CHECK(!captures.Capture(request, repeated)); CHECK(!repeated.Texture);
        ++request.Generation; request.ViewKey = 0;
        CHECK(!captures.Capture(request, repeated)); CHECK(!repeated.Texture);
    }
    {
        RenderPost::Settings settings;
        settings.Chain = "bloom"; settings.BloomIntensity = 0.75f; settings.AdditiveGain = 1.6f;
        IDirect3DSurface9 *back = nullptr;
        CHECK(device->GetRenderTarget(0, &back) == D3D_OK);
        device->Begin_Post(settings);
        SdlTarget hdr = {};
        CHECK(device->Post_Target(back, hdr));
        CHECK(frame->Target_Colour_Format(hdr) == SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
        CHECK(device->Post_Replaces_Bloom()); CHECK(device->Post_Additive_Gain(hdr) == 1);
        const unsigned previous = device->Begin_Post_View(true, 1, 100);
        CHECK(device->Post_Additive_Gain(hdr) == 1.6f);
        CHECK(device->Post_Additive_Gain(frame->Back_Buffer_Target()) == 1);
        RenderUInt32 blendStates[256] = {};
        blendStates[D3DRS_FILLMODE] = D3DFILL_SOLID; blendStates[D3DRS_CULLMODE] = D3DCULL_NONE;
        blendStates[D3DRS_COLORWRITEENABLE] = 15; blendStates[D3DRS_ALPHABLENDENABLE] = true;
        blendStates[D3DRS_SRCBLEND] = D3DBLEND_BLENDFACTOR; blendStates[D3DRS_DESTBLEND] = D3DBLEND_ONE;
        blendStates[D3DRS_BLENDOP] = D3DBLENDOP_ADD;
        SdlPipelineKey hdrKey;
        CHECK(Sdl_Pipeline_Key(blendStates, D3DPT_TRIANGLELIST, vertex, pixel, D3DFVF_XYZ,
            frame->Target_Colour_Format(hdr), frame->Target_Depth_Format(hdr), hdrKey, error));
        SdlPipelineCache hdrCache(frame->Device());
        SdlRecordedDraw draw = {}; draw.Pipeline = hdrCache.Pipeline(hdrKey); draw.Count = 3; CHECK(draw.Pipeline);
        draw.Viewport[2] = draw.Scissor[2] = hdr.Width; draw.Viewport[3] = draw.Scissor[3] = hdr.Height; draw.Viewport[5] = 1;
        draw.FloatBlendFactor = true;
        draw.BlendConstants[0] = draw.BlendConstants[1] = draw.BlendConstants[2] = device->Post_Additive_Gain(hdr);
        draw.BlendConstants[3] = 1;
        float rgba[4] = {2.5f, 0.25f, 0.125f, 0.5f};
        SdlNativeUniformBlock block = {1, 0, rgba, sizeof(rgba)};
        frame->Set_Target(hdr); frame->Clear_Back_Buffer(true, true, true, 0, 1, 0);
        CHECK(frame->Record_Native_Draw(hdr, draw, &block, 1));
        const auto halfPixels = read_half(*frame, hdr);
        CHECK(halfPixels.size() == hdr.Width * hdr.Height * 4);
        if (halfPixels.size() >= 4) { CHECK(halfPixels[0] == 0x4400); CHECK(halfPixels[3] == 0x3800); } // RGB4.0, alpha0.5
        device->End_Post_View(previous); CHECK(device->Post_Additive_Gain(hdr) == 1);
        D3DVIEWPORT9 partial = {4, 2, 8, 4, 0, 1};
        CHECK(device->SetViewport(&partial) == D3D_OK);
        const unsigned partialPrevious = device->Begin_Post_View(true, 1, 100);
        CHECK(device->Post_Additive_Gain(hdr) == 1.6f);
        device->End_Post_View(partialPrevious);
        D3DVIEWPORT9 full = {0, 0, 16, 8, 0, 1}; CHECK(device->SetViewport(&full) == D3D_OK);
        device->Finish_Post(false); CHECK(!device->Post_Active());
        std::vector<uint8_t> presented;
        CHECK(frame->Read_Back(frame->Back_Buffer(), 16, 8, presented));
        CHECK(presented.size() == 16 * 8 * 4 && presented[2] == 255);
        // A refused post record gets one ungraded original-scene fallback, without repeating grade/bloom.
        settings.Chain = "bloom,fxaa"; settings.Grade = 1; settings.InternalHDR = true;
        device->Begin_Post(settings); CHECK(device->Post_Target(back, hdr));
        const unsigned recoveryPrevious = device->Begin_Post_View(true, 1, 100);
        frame->Set_Target(hdr); frame->Clear_Back_Buffer(true, true, true, 0xFF4080C0, 1, 0);
        frame->Fail_Next_Native_Record_For_Test();
        device->Finish_Post(false); device->End_Post_View(recoveryPrevious);
        CHECK(!device->Post_Active());
        CHECK(frame->Read_Back(frame->Back_Buffer(), 16, 8, presented));
        CHECK(presented.size() == 16 * 8 * 4 && presented[2] == 0x40 && presented[1] == 0x80 && presented[0] == 0xC0);
        // If normal output and its finite fallback both refuse, retain the prior presentation for HUD.
        frame->Set_Target(frame->Back_Buffer_Target()); frame->Clear_Back_Buffer(true, false, false, 0xFFFFFF00, 1, 0);
        CHECK(frame->Flush());
        device->Begin_Post(settings); CHECK(device->Post_Target(back, hdr));
        const unsigned refusedPrevious = device->Begin_Post_View(true, 1, 100);
        frame->Set_Target(hdr); frame->Clear_Back_Buffer(true, true, true, 0xFF0000FF, 1, 0);
        frame->Fail_Next_Native_Record_For_Test(2);
        device->Finish_Post(false); device->End_Post_View(refusedPrevious);
        CHECK(!device->Post_Active());
        CHECK(frame->Read_Back(frame->Back_Buffer(), 16, 8, presented));
        CHECK(presented.size() == 16 * 8 * 4 && presented[2] == 255 && presented[1] == 255 && presented[0] == 0);
        settings.Chain = "off"; settings.WorldAO = true; settings.InternalHDR = true; settings.Grade = 1;
        device->Begin_Post(settings);
        SdlTarget neutral = {}; CHECK(device->Post_Target(back, neutral));
        CHECK(frame->Target_Colour_Format(neutral) == frame->Target_Format());
        CHECK(!device->Post_Replaces_Bloom()); CHECK(device->Post_Additive_Gain(neutral) == 1);
        frame->Set_Target(neutral); frame->Clear_Back_Buffer(true, false, false, 0xFF4080C0, 1, 0);
        device->Finish_Post(true);
        CHECK(frame->Read_Back(frame->Back_Buffer(), 16, 8, presented));
        CHECK(presented.size() == 16 * 8 * 4 && presented[2] == 0x40 && presented[1] == 0x80 && presented[0] == 0xC0);
        // A copied, same-frame environment owns an ungraded eight-bit scene even
        // with the user chain off. Haze runs before particles and preserves alpha.
        LegacyPostEnvironment environment;
        environment.MapIdentity = 1; environment.MapGeneration = 1;
        environment.Haze.Strength = 1; environment.Haze.Top = environment.Haze.Thickness = 1;
        environment.Haze.Reach = 1000;
        environment.Haze.Colour[0] = environment.Haze.Colour[1] = environment.Haze.Colour[2] = 1;
        IDirect3DTexture9 *shroud = nullptr;
        CHECK(device->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &shroud, nullptr) == D3D_OK);
        if (shroud) {
            D3DLOCKED_RECT lock = {}; CHECK(shroud->LockRect(0, &lock, nullptr, 0) == D3D_OK);
            std::memset(lock.pBits, 255, 4); CHECK(shroud->UnlockRect(0) == D3D_OK);
            environment.Shroud = shroud;
        }
        device->Set_Post_Environment(environment);
        if (shroud) shroud->Release(); // the copied packet is now the only COM owner
        settings.WorldAO = false; settings.InternalHDR = false; settings.Chain = "off";
        device->Begin_Post(settings); CHECK(device->Post_Active());
        SdlTarget hazed; CHECK(device->Post_Target(back, hazed));
        CHECK(frame->Target_Colour_Format(hazed) == frame->Target_Format());
        CHECK(device->Post_Additive_Gain(hazed) == 1);
        const unsigned hazeScope = device->Begin_Post_View(true, 1, 100);
        frame->Set_Target(hazed); frame->Clear_Back_Buffer(true, true, false, 0x40000000, 0.25f, 0);
        device->Post_Sky(); // haze-only preparation emits no sky
        device->Post_Before_Transparent();
        CHECK(frame->Read_Back(hazed.Colour, 16, 8, presented));
        CHECK(presented.size() == 16 * 8 * 4 && presented[0] > 16 && presented[3] == 0x40);
        const auto onceHaze = presented;
        device->Post_Before_Transparent();
        CHECK(frame->Read_Back(hazed.Colour, 16, 8, presented)); CHECK(presented == onceHaze);
        device->End_Post_View(hazeScope);
        const unsigned hazeReentry = device->Begin_Post_View(true, 1, 100);
        frame->Set_Target(hazed); frame->Clear_Back_Buffer(true, true, false, 0x40000000, 0.25f, 0);
        device->Post_Before_Transparent(); // original sky hook is absent for haze-only settings
        CHECK(frame->Read_Back(hazed.Colour, 16, 8, presented));
        CHECK(presented == onceHaze); // new main key gets the same single application
        device->Finish_Post(false); device->End_Post_View(hazeReentry);
        ++environment.MapGeneration;
        device->Set_Post_Environment(environment);
        device->Begin_Post(settings); CHECK(device->Post_Target(back, hazed));
        const unsigned resetHazeScope = device->Begin_Post_View(true, 1, 100);
        frame->Set_Target(hazed); frame->Clear_Back_Buffer(true, true, false, 0x40000000, 0.25f, 0);
        device->Post_Sky(); device->Post_Before_Transparent(); // real queued shroud reader, intentionally not flushed
        // An authoritative same-frame map reset invalidates prepared borrowed
        // haze before its old references retire; no old fade may run afterward.
        frame->Set_Target(hazed); frame->Clear_Back_Buffer(true, true, false, 0x40402010, 0.25f, 0);
        device->Set_Post_Environment(LegacyPostEnvironment{});
        device->Post_Before_Transparent();
        CHECK(frame->Read_Back(hazed.Colour, 16, 8, presented));
        CHECK(presented.size() == 16 * 8 * 4 && presented[0] == 0x10 && presented[1] == 0x20 && presented[2] == 0x40 && presented[3] == 0x40);
        device->Finish_Post(false); device->End_Post_View(resetHazeScope);
        // Freshness is consumed by one display pass; stale settings cannot carry
        // a map's haze into the next scene, including an identical pointer epoch.
        device->Begin_Post(settings); CHECK(!device->Post_Active());
        // Real producer dispatch: user-off ownership cannot enable distortion;
        // successful normal COPY may bend it, and failed normal Finish may not.
        std::vector<uint8_t> pattern(16 * 8 * 4);
        for (unsigned y = 0; y < 8; ++y) for (unsigned x = 0; x < 16; ++x) {
            const unsigned at = (y * 16 + x) * 4;
            pattern[at] = x * 15; pattern[at+1] = y * 30; pattern[at+2] = x * 12; pattern[at+3] = 0x40;
        }
        const RenderPost::Warp warp = {0.5f, 0.5f, 0.4f, 0.2f, 0.2f, 0.1f, 0.05f, 1};
        const float heat[16] = {0, 0, 0.8f, 0.8f, 0.2f, 0.05f, 1, 0, 1, 100, 0, 20, 0, 0, 0, 0};
        auto distorted = [&](const char *chain, bool neutralOwner, bool refuseNormal) {
            RenderPost::Settings effectSettings;
            effectSettings.Chain = chain; effectSettings.WorldAO = neutralOwner;
            device->Begin_Post(effectSettings);
            SdlTarget scene; CHECK(device->Post_Target(back, scene));
            const unsigned scope = device->Begin_Post_View(true, 1, 100);
            frame->Set_Target(scene); frame->Clear_Back_Buffer(false, true, false, 0, 0.75f, 0);
            CHECK(frame->Flush());
            uint32_t offset = 0; auto *bytes = frame->Upload_Space(uint32_t(pattern.size()), offset);
            CHECK(bytes); if (bytes) std::memcpy(bytes, pattern.data(), pattern.size());
            frame->Queue_Texture_Upload(scene.Colour, 0, 16, 8, offset); CHECK(frame->Flush());
            std::vector<float> depthBefore, depthAfter; CHECK(frame->Read_Depth(scene.Depth, 16, 8, depthBefore));
            if (!refuseNormal) device->Set_Post_Heat(heat, 1);
            device->End_Post_View(scope); // blast producer runs at the existing pre-HUD hook
            device->Set_Post_Warps(&warp, 1);
            if (refuseNormal) frame->Fail_Next_Native_Record_For_Test();
            device->Finish_Post(false);
            std::vector<uint8_t> result; CHECK(frame->Read_Back(frame->Back_Buffer(), 16, 8, result));
            CHECK(frame->Read_Depth(scene.Depth, 16, 8, depthAfter)); CHECK(depthBefore == depthAfter);
            for (size_t at = 3; at < result.size(); at += 4) CHECK(result[at] == 0x40);
            return result;
        };
        CHECK(distorted("off", true, false) == pattern);
        const auto bent = distorted("copy", false, false); CHECK(bent.size() == pattern.size() && bent != pattern);
        CHECK(distorted("copy", false, true) == pattern); // finite fallback never earns normal-Finish proof
        // Stock SMUDGE particles belong to Heat Effects even on the direct Classic view.
        // Only the tagged records may survive with the optional heat haze chain off.
        auto smudged = [&](bool classic, bool neutralOwner, bool reflection, bool sendFlame) {
            RenderPost::Settings effectSettings;
            effectSettings.Classic = classic; effectSettings.WorldAO = neutralOwner;
            device->Begin_Post(effectSettings);
            CHECK(device->Post_Active() == neutralOwner);
            SdlTarget scene = frame->Back_Buffer_Target();
            if (neutralOwner) CHECK(device->Post_Target(back, scene));
            const unsigned scope = device->Begin_Post_View(true, 1, 100, reflection);
            frame->Set_Target(scene); frame->Clear_Back_Buffer(false, true, false, 0, 0.75f, 0);
            uint32_t offset = 0; auto *bytes = frame->Upload_Space(uint32_t(pattern.size()), offset);
            CHECK(bytes); if (bytes) std::memcpy(bytes, pattern.data(), pattern.size());
            frame->Queue_Texture_Upload(scene.Colour, 0, 16, 8, offset); CHECK(frame->Flush());
            float records[32] = {};
            std::memcpy(records, heat, sizeof(heat));
            const float smudge[16] = {0, 0, .8f, .8f, .25f, -.1f, .1f, 1};
            std::memcpy(records + 16, smudge, sizeof(smudge));
            device->Set_Post_Heat(records + (sendFlame ? 0 : 16), sendFlame ? 2 : 1);
            device->End_Post_View(scope);
            device->Finish_Post(false);
            std::vector<uint8_t> result; CHECK(frame->Read_Back(frame->Back_Buffer(), 16, 8, result));
            return result;
        };
        const auto stock = smudged(true, false, false, false);
        CHECK(stock.size() == pattern.size() && stock != pattern);
        CHECK(smudged(false, false, false, true) == stock);
        CHECK(smudged(false, true, false, true) == stock);
        CHECK(smudged(true, false, true, false) == pattern);
        settings.Classic = true; settings.Chain = "bloom";
        device->Begin_Post(settings); CHECK(!device->Post_Active());
        // Main ownership is independent of post activation, including Classic's direct scene.
        SdlMainViewSnapshot mainView;
        CHECK(!PosixRenderer_Main_View(device, mainView)); CHECK(!mainView.Frame);
        const unsigned directScope = device->Begin_Post_View(true, 1, 100);
        CHECK(PosixRenderer_Main_View(device, mainView)); CHECK(mainView.Target.Colour == frame->Back_Buffer());
        CHECK(mainView.ViewKey && !mainView.SampledDepth && mainView.DeviceGeneration);
        const auto mainKey = mainView.ViewKey, deviceEpoch = mainView.DeviceGeneration;
        CHECK(PosixGpuParticles_Context(device, particles));
        CHECK(particles.Pass == SdlGpuParticlesPass::MainScene && particles.MainViewKey == mainKey && !particles.SoftAllowed && particles.AdditiveGain == 1);
        SdlMainViewSnapshot terrain;
        // A defence range must not resolve the MSAA terrain before the shroud draws.
        frame->Set_Scene_Samples(8);
        if (frame->Scene_Samples()) {
            frame->Set_Target(mainView.Target);
            frame->Clear_Back_Buffer(false, true, false, 0, 0.5f, 0);
            CHECK(frame->Has_Pending_Work());
            CHECK(!PosixRenderer_Capture_Main_View(device, SdlSceneCapturePhase::TerrainOverlay, terrain));
            CHECK(!terrain.SampledDepth && frame->Has_Pending_Work());
            CHECK(PosixRenderer_Capture_Main_View(device, SdlSceneCapturePhase::OpaqueScene, terrain));
            CHECK(terrain.SampledDepth);
        }
        frame->Set_Scene_Samples(0);
        CHECK(PosixRenderer_Capture_Main_View(device, SdlSceneCapturePhase::TerrainOverlay, terrain));
        CHECK(terrain.SampledDepth && terrain.Capture.Phase == SdlSceneCapturePhase::TerrainOverlay);
        CHECK(terrain.DepthFormat == SDL_GPU_TEXTUREFORMAT_R32_FLOAT && terrain.Capture.ViewKey == mainKey);
        // Temporary camera-space setters and explicit nested mirrors cannot replace the primary camera.
        D3DMATRIX temporary = {}; temporary._11 = temporary._22 = temporary._33 = temporary._44 = 1; temporary._41 = 3;
        CHECK(device->SetTransform(D3DTS_VIEW, &temporary) == D3D_OK);
        SdlMainViewSnapshot unchanged;
        CHECK(PosixRenderer_Main_View(device, unchanged));
        CHECK(unchanged.ViewKey == mainKey && !std::memcmp(unchanged.WorldFromClip, mainView.WorldFromClip, sizeof(mainView.WorldFromClip)));
        const unsigned mirrorScope = device->Begin_Post_View(true, 1, 100, true);
        CHECK(!PosixRenderer_Main_View(device, unchanged)); CHECK(!unchanged.Frame);
        CHECK(PosixGpuParticles_Context(device, particles));
        CHECK(particles.Pass == SdlGpuParticlesPass::Reflection && !particles.SoftAllowed && particles.AdditiveGain == 1);
        device->End_Post_View(mirrorScope);
        CHECK(PosixRenderer_Main_View(device, unchanged)); CHECK(unchanged.ViewKey == mainKey);
        device->End_Post_View(directScope); CHECK(!PosixRenderer_Main_View(device, unchanged));
        const unsigned reentry = device->Begin_Post_View(true, 1, 100);
        CHECK(PosixRenderer_Main_View(device, unchanged)); CHECK(unchanged.ViewKey != mainKey);
        CHECK(unchanged.DeviceGeneration == deviceEpoch && unchanged.FrameSerial == mainView.FrameSerial);
        device->End_Post_View(reentry); temporary._41 = 0; CHECK(device->SetTransform(D3DTS_VIEW, &temporary) == D3D_OK);
        settings.Classic = false; settings.WorldAO = false; settings.Chain = "off";
        device->Begin_Post(settings); CHECK(!device->Post_Active());
        const unsigned softScope = device->Begin_Post_View(true, 1, 100);
        frame->Set_Target(frame->Back_Buffer_Target()); frame->Clear_Back_Buffer(true, true, false, 0, 0.5f, 0);
        device->Post_Before_Transparent();
        CHECK(PosixGpuParticles_Context(device, particles)); CHECK(!particles.SoftAllowed); // no active particle owner asks for depth
        SdlMainViewSnapshot particleDepth;
        CHECK(PosixRenderer_Capture_Main_View(device, SdlSceneCapturePhase::BeforeTransparent, particleDepth));
        CHECK(PosixGpuParticles_Context(device, particles));
        CHECK(particles.Pass == SdlGpuParticlesPass::MainScene && particles.SoftAllowed && particles.SoftDepth);
        CHECK(particles.SoftCapture.Phase == SdlSceneCapturePhase::BeforeTransparent && particles.SoftCapture.ViewKey == particles.MainViewKey);
        CHECK(particles.SoftDepth != particles.Target.Depth && particles.SoftDepth != particles.Target.Colour);
        device->End_Post_View(softScope);
        CHECK(PosixGpuParticles_Context(device, particles)); CHECK(!particles.SoftAllowed && particles.Pass == SdlGpuParticlesPass::Other);
        const unsigned staleSoftScope = device->Begin_Post_View(true, 1, 100);
        CHECK(PosixGpuParticles_Context(device, particles)); CHECK(!particles.SoftAllowed);
        device->End_Post_View(staleSoftScope);
        settings.WorldAO = true;
        device->Begin_Post(settings); CHECK(device->Post_Active());
        SdlTarget beforeReset = {}; CHECK(device->Post_Target(back, beforeReset));
        D3DPRESENT_PARAMETERS replacement = device->Get_Present_Parameters();
        replacement.BackBufferWidth = 32; replacement.BackBufferHeight = 8;
        frame->Fail_Next_Resize_For_Test();
        CHECK(device->Reset(&replacement) == D3DERR_OUTOFVIDEOMEMORY);
        SdlTarget retained = {}; CHECK(device->Post_Target(back, retained));
        CHECK(device->Post_Active() && retained.Colour == beforeReset.Colour && retained.Depth == beforeReset.Depth);
        CHECK(frame->Width() == 16);
        CHECK(device->Reset(&replacement) == D3D_OK);
        CHECK(!device->Post_Active()); CHECK(frame->Width() == 32);
        device->Begin_Post(settings); CHECK(device->Post_Active());
        if (back) back->Release(); back = nullptr;
        CHECK(device->GetRenderTarget(0, &back) == D3D_OK);
        SdlTarget afterReset = {}; CHECK(device->Post_Target(back, afterReset)); CHECK(afterReset.Width == 32);
        const unsigned resizedScope = device->Begin_Post_View(true, 1, 100);
        CHECK(PosixRenderer_Main_View(device, unchanged));
        CHECK(unchanged.DeviceGeneration == deviceEpoch && unchanged.Capture.Generation != terrain.Capture.Generation);
        device->End_Post_View(resizedScope);
        frame->Set_Target(afterReset); frame->Clear_Back_Buffer(true, true, true, 0xFF204060, 1, 0);
        device->Finish_Post(true); CHECK(!device->Post_Active());
        if (back) back->Release();
    }
    const auto generation = frame->Scene_Generation(), serial = frame->Scene_Frame();
    CHECK(frame->Present(nullptr)); CHECK(frame->Scene_Frame() == serial + 1);
    CHECK(frame->Resize(32, 8)); CHECK(frame->Scene_Generation() == generation + 1);
    SDL_ReleaseGPUTexture(frame->Device(), floating);
    SDL_ReleaseGPUShader(frame->Device(), vertex); SDL_ReleaseGPUShader(frame->Device(), pixel);
    device->Release(); api->Release();
    SDL_Quit();
    return failures ? 1 : 0;
}

int main(int argc, char **argv)
{
    check_cpu();
    if (failures) return 1;
    if (argc > 1 && !std::strcmp(argv[1], "--gpu")) return check_gpu();
    std::puts("renderer foundation: headless capabilities and capture identities hold");
    return 0;
}
