#include "GameClient/AircraftWaterRipples.h"
#include "GameClient/AircraftWaterImpact.h"
#include "GameClient/AircraftWaterSurface.h"
#include "GameClient/AircraftSurfacePolicy.h"
#include <cmath>
#include <chrono>
#include <cstdio>
#include <limits>

static int failures = 0;
static void expect( bool condition, const char *message )
{
	if( !condition ) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}

// Synthetic continuous wet births for the established footprint/transport
// fixtures. Bare AddSource remains pressure-only in the gate regressions below.
template<class Surface>
static void sprayingSource(Surface &field,unsigned owner,float x,float y,float level,float radius,float strength,unsigned frame,
    AircraftWaterSurface::JetPass jet={})
{
    field.AddSource(owner,x,y,level,radius,strength,frame,jet);
    if(jet.speed==0 && frame>0) {
        const AircraftSurfacePolicy::RotorSpray spray={owner,frame-1,0,1,x,y,level,
            std::clamp(radius,32.0f,112.0f),std::clamp(strength,0.0f,1.0f)};
        field.AddRotorSpray(spray,frame,true);
    }
}
template<class Water>
static void sprayingSource(AircraftWaterSurface::Field &field,unsigned owner,float x,float y,float level,float radius,float strength,
    unsigned frame,const Water *water)
{
    field.AddSource(owner,x,y,level,radius,strength,frame,water);
    if(water && water->m_polygon && !water->m_polygon->isRiver() && frame>0) {
        const AircraftSurfacePolicy::RotorSpray spray={owner,frame-1,0,1,x,y,level,
            std::clamp(radius,32.0f,112.0f),std::clamp(strength,0.0f,1.0f)};
        field.AddRotorSpray(spray,frame,true);
    }
}

static AircraftWaterRipple event( unsigned owner, unsigned kind )
{
	return AircraftWaterRipple{float(owner), 20, 10, 0, 1, 0, 1, 80, kind};
}

static bool contains( const AircraftWaterRipple *ripples, unsigned count, unsigned owner )
{
	for( unsigned i = 0; i < count; ++i ) if( ripples[i].x == float(owner) ) return true;
	return false;
}

static float correlation(const float *a,const float *b,unsigned count)
{
	double sumA=0,sumB=0,sumAA=0,sumBB=0,sumAB=0;
	for(unsigned i=0;i<count;++i) {
		sumA+=a[i];sumB+=b[i];
		sumAA+=double(a[i])*a[i];sumBB+=double(b[i])*b[i];
		sumAB+=double(a[i])*b[i];
	}
	const double variance=(sumAA-sumA*sumA/count)*(sumBB-sumB*sumB/count);
	return variance>0?float((sumAB-sumA*sumB/count)/std::sqrt(variance)):0;
}

static void checkSustainedRotorTrain(float depth,unsigned owner)
{
	using namespace AircraftWaterSurface;
	static Field field;
	field.Reset();
	constexpr unsigned samples=201;
	float signals[3][samples]={};
	float low[3]={MaxDisplacement,MaxDisplacement,MaxDisplacement};
	float high[3]={-MaxDisplacement,-MaxDisplacement,-MaxDisplacement};
	float centerLow=MaxDisplacement,centerHigh=-MaxDisplacement;
	unsigned observed=0,simultaneousCrests=0;
	for(unsigned frame=1;frame<=900;++frame) {
		sprayingSource(field,owner,64,64,10,58,.386f,frame);
		field.Advance(frame,30,[&](float,float,float) {return depth;});
		if(frame<300 || frame%3) continue;
		const Snapshot &surface=field.Published();
		for(unsigned ring=0;ring<3;++ring) {
			const float h=surface.SampleHeight(64+75+20*ring,64,10);
			signals[ring][observed]=h;
			low[ring]=std::min(low[ring],h);high[ring]=std::max(high[ring],h);
		}
		++observed;
		const float center=surface.SampleHeight(64,64,10);
		centerLow=std::min(centerLow,center);centerHigh=std::max(centerHigh,center);

		// The complete pressure footprint ends at 82.94 units. Count
		// separate positive crests entirely outside it in one snapshot.
		float previous=surface.SampleHeight(64+86,64,10);
		float current=surface.SampleHeight(64+90,64,10);
		float lastCrest=-1000;
		unsigned crests=0;
		for(float radius=94;radius<=178;radius+=4) {
			const float next=surface.SampleHeight(64+radius,64,10);
			if(current>previous && current>=next && current>.05f && radius-4-lastCrest>.7f*58) {
				++crests;lastCrest=radius-4;
			}
			previous=current;current=next;
		}
		simultaneousCrests=std::max(simultaneousCrests,crests);
	}
	expect(observed==samples, "wave-train trace covers twenty sustained seconds after startup");
	if(depth<1) {
		expect(high[0]<.025f && low[0]>-.025f
			&& high[1]<.01f && low[1]>-.01f && high[2]<.005f && low[2]>-.005f
			&& centerLow>-.2f && centerHigh<0,
			"a sub-unit canal remains quiet through sustained rotor pressure cycles");
		return;
	}
	expect(high[0]>.15f && low[0]<-.15f && high[0]<.6f && low[0]>-.6f
		&& high[1]>.1f && low[1]<-.1f && high[1]<.5f && low[1]>-.5f
		&& high[2]>.08f && low[2]<-.08f && high[2]<.4f && low[2]>-.4f,
		"stock rotor repeatedly sends visible signed waves through exposed mid-field water");
	expect(centerLow>-.9f && centerHigh<-.05f,
		"the outgoing pressure train preserves a modest central depression");
	expect(simultaneousCrests>=2,
		"at least two successive crests travel outside the compact pressure footprint at once");

	const float travel=20/std::sqrt(std::min(28.0f*28.0f,40*depth));
	const unsigned firstLag=std::max(1u,unsigned(.6f*travel/.1f));
	const unsigned lastLag=unsigned(std::ceil(1.4f*travel/.1f));
	for(unsigned ring=0;ring<2;++ring) {
		float best=-1;unsigned bestLag=firstLag;
		for(unsigned lag=firstLag;lag<=lastLag;++lag) {
			const float forward=correlation(signals[ring],signals[ring+1]+lag,samples-lag);
			if(forward>best) {best=forward;bestLag=lag;}
		}
		const float reversed=correlation(signals[ring+1],signals[ring]+bestLag,samples-bestLag);
		expect(best>.9f && best>reversed+.5f,
			"radially separated waves arrive later outward at the shallow-water propagation speed");
	}
}

static AircraftWaterSurface::Sample referenceSurface(const AircraftWaterSurface::Snapshot &surface,
	float x,float y,float level)
{
	using namespace AircraftWaterSurface;
	if(!surface.count || !std::isfinite(x) || !std::isfinite(y)) return {};
	const int li=surface.Level(level);
	if(li<0) return {};
	const auto &bound=surface.bounds[li];
	if(x<bound.minX || y<bound.minY || x>bound.maxX || y>bound.maxY) return {};
	const float gx=x/CellSpacing-.5f,gy=y/CellSpacing-.5f;
	const int ix=int(std::floor(gx)),iy=int(std::floor(gy));
	const float fx=gx-ix,fy=gy-iy;
	const Sample a=surface.NodeSurface(ix,iy,unsigned(li));
	const Sample b=surface.NodeSurface(ix+1,iy,unsigned(li));
	const Sample c=surface.NodeSurface(ix,iy+1,unsigned(li));
	const Sample d=surface.NodeSurface(ix+1,iy+1,unsigned(li));
	return {(a.height+(b.height-a.height)*fx)*(1-fy)+(c.height+(d.height-c.height)*fx)*fy,
		std::clamp((a.foam+(b.foam-a.foam)*fx)*(1-fy)+(c.foam+(d.foam-c.foam)*fx)*fy,0.0f,1.0f)};
}

static void checkSurfaceSampling()
{
	using namespace AircraftWaterSurface;
	static Snapshot surface;
	surface.Clear();
	surface.levelCount=2;
	for(unsigned level=0;level<2;++level) {
		surface.bounds[level]={10+10*float(level),-256,-256,256,256};
		for(int ty=-2;ty<=1;++ty) for(int tx=-2;tx<=1;++tx) {
			// Missing opposite corners exercise all combinations of sparse seams.
			if((tx==-1 && ty==0) || (tx==0 && ty==-1)) continue;
			Tile &tile=surface.tiles[surface.count];
			tile.tileX=tx;tile.tileY=ty;
			tile.level=surface.bounds[level].level;tile.levelIndex=level;
			for(unsigned cell=0;cell<TileSamples;++cell) {
				const int gx=tx*int(TileCells)+int(cell%TileCells);
				const int gy=ty*int(TileCells)+int(cell/TileCells);
				tile.heights[cell]=cell%17?.0025f*(5*gx-3*gy)+.07f*level:-0.0f;
				tile.foam[cell]=std::clamp(.35f+.004f*(gx+2*gy)+.1f*level,0.0f,1.0f);
			}
			unsigned hash=Hash(tx,ty,level);
			while(surface.lookup[hash]) hash=(hash+1)&(HashSize-1);
			surface.lookup[hash]=++surface.count;
		}
	}
	const float coordinates[]={-260,-256,-252.001f,-252,-248,-132.01f,-132,-128.01f,-128,-127.99f,
		-124,-4.01f,-4,-.01f,0,.01f,3.99f,4,4.01f,12.5f,68.25f,123.99f,124,124.01f,
		127.99f,128,128.01f,131.99f,132,252,256,260};
	for(float level:{10.0f,20.0f,30.0f}) for(float y:coordinates) for(float x:coordinates) {
		const Sample expected=referenceSurface(surface,x,y,level);
		const Sample actual=surface.SampleSurface(x,y,level);
		expect(actual.height==expected.height && std::signbit(actual.height)==std::signbit(expected.height)
			&& actual.foam==expected.foam && std::signbit(actual.foam)==std::signbit(expected.foam),
			"single-tile sampling exactly preserves seams, missing tiles, negative coordinates and signed results");
		const Sample resolved=surface.SampleSurfaceAtLevel(x,y,surface.Level(level));
		expect(resolved.height==actual.height && std::signbit(resolved.height)==std::signbit(actual.height)
			&& resolved.foam==actual.foam && std::signbit(resolved.foam)==std::signbit(actual.foam),
			"resolved-level sampling preserves valid and missing-level interpolation exactly");
	}
	for(int levelIndex:{-1,2,10000}) {
		const Sample invalid=surface.SampleSurfaceAtLevel(64,64,levelIndex);
		expect(invalid.height==0 && invalid.foam==0, "invalid resolved water levels sample an empty surface");
	}
	for(float invalid:{std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
		const Sample invalidX=surface.SampleSurfaceAtLevel(invalid,64,0);
		const Sample invalidY=surface.SampleSurfaceAtLevel(64,invalid,0);
		const Sample invalidLevel=surface.SampleSurface(64,64,invalid);
		expect(invalidX.height==0 && invalidX.foam==0 && invalidY.height==0 && invalidY.foam==0
			&& invalidLevel.height==0 && invalidLevel.foam==0,
			"resolved sampling rejects nonfinite coordinates and the level wrapper preserves invalid-level behavior");
	}
}

static void foamRange(const AircraftWaterSurface::Snapshot &surface,float x,float y,float radius,
	float &minimum,float &maximum)
{
	minimum=1;maximum=0;
	for(unsigned angle=0;angle<48;++angle) {
		const float phase=6.283185307f*angle/48;
		const float coverage=surface.SampleSurface(x+radius*std::cos(phase),y+radius*std::sin(phase),10).foam;
		minimum=std::min(minimum,coverage);maximum=std::max(maximum,coverage);
	}
}

static void checkRotorFoam()
{
	using namespace AircraftWaterSurface;
	static Field field;
	field.Reset();
	auto carrierWater=[](float,float,float) {return 7.0f;};
	expect(field.Published().SampleSurface(64,64,10).foam==0,
		"untouched physical water has no rotor aeration");
	sprayingSource(field,11,64,64,10,58,.386f,1);
	expect(field.Published().SampleSurface(64,64,10).foam==0,
		"fresh rotor foam remains unpublished until client sync");
	field.Advance(1,30,carrierWater);
	float low=0,high=0;
	foamRange(field.Published(),64,64,30,low,high);
	expect(high<.01f, "fresh rotor aeration settles in instead of instantly painting a bright patch");
	for(unsigned frame=2;frame<=240;++frame) {
		sprayingSource(field,11,64,64,10,58,.386f,frame);
		field.Advance(frame,30,carrierWater);
	}
	foamRange(field.Published(),64,64,30,low,high);
	const float settledPeak=high;
	expect(high>.4f && high-low>.25f && field.Published().SampleSurface(64,64,10).foam<.3f,
		"settled rotor aeration has broken strong outer patches and a reduced centre");
	foamRange(field.Published(),64,64,40,low,high);
	expect(high>.2f, "direct downwash foam extends beyond dense airborne spray");
	foamRange(field.Published(),64,64,58,low,high);
	expect(high<.005f, "rotor foam feathers away at the original wash footprint");
	for(float radius:{75.0f,95.0f,120.0f}) {
		foamRange(field.Published(),64,64,radius,low,high);
		expect(high==0, "outer travelling crests remain wholly free of rotor foam");
	}
	expect(field.Published().SampleSurface(94,64,20).foam==0
		&& field.Published().SampleSurface(1000,1000,10).foam==0,
		"rotor foam cannot enter another elevation or untouched water");
	for(unsigned i=0;i<field.Published().count;++i) {
		const Tile &tile=field.Published().tiles[i];
		for(float coverage:tile.foam) {
			expect(std::isfinite(coverage) && coverage>=0 && coverage<=1,
				"published rotor foam remains bounded coverage");
		}
	}
	for(unsigned frame=241;frame<=330;++frame) {
		sprayingSource(field,11,400,64,10,58,.386f,frame);
		field.Advance(frame,30,carrierWater);
		if(frame==270) {
			foamRange(field.Published(),64,64,30,low,high);
			expect(high>settledPeak*.1f && high<settledPeak*.35f,
				"departing downwash leaves a short settling foam patch at its old world position");
		}
	}
	foamRange(field.Published(),64,64,30,low,high);
	expect(high<settledPeak*.02f,
		"old rotor aeration clears within a few seconds without travelling with the waves");
	foamRange(field.Published(),400,64,30,low,high);
	expect(high>.3f, "a translated rotor builds a separate aerated patch beneath its new position");

	field.Reset();
	for(unsigned frame=1;frame<=240;++frame) {
		sprayingSource(field,11,64,64,10,58,.386f,frame);
		field.Advance(frame,30,[](float,float,float) {return .75f;});
	}
	float shallowPeak=0;
	for(unsigned i=0;i<field.Published().count;++i)
		for(float coverage:field.Published().tiles[i].foam) shallowPeak=std::max(shallowPeak,coverage);
	expect(shallowPeak<.03f, "sub-unit canals suppress direct rotor aeration as well as surface agitation");

	field.Reset();
	float crossingWave=0;
	for(unsigned frame=1;frame<=240;++frame) {
		sprayingSource(field,11,0,64,10,32,.386f,frame);
		sprayingSource(field,12,128,64,10,32,.386f,frame);
		field.Advance(frame,30,carrierWater);
		const Sample crossing=field.Published().SampleSurface(64,64,10);
		crossingWave=std::max(crossingWave,std::fabs(crossing.height));
		expect(crossing.foam==0, "crossing signed waves never create aeration outside direct downwash");
		expect(crossing.height==field.Published().SampleHeight(64,64,10),
			"combined surface sampling preserves the signed height-only contract");
	}
	expect(crossingWave>.01f, "the foam-free crossing control contains real rotor waves");

	field.Reset();
	for(unsigned frame=1;frame<=120;++frame) {
		sprayingSource(field,11,-24,64,10,58,.386f,frame);
		field.Advance(frame,30,[](float x,float,float) {return x<0?7.0f:0.0f;});
	}
	expect(field.Published().SampleSurface(4,64,10).foam==0
		&& field.Published().SampleSurface(20,64,10).foam==0,
		"a dry bank cannot receive rotor foam even inside the downwash radius");
	field.Reset();
	expect(field.Published().SampleSurface(-24,64,10).foam==0,
		"map reset clears published aeration and its retained cells");
}

static void checkAllAircraftFoam()
{
    using namespace AircraftWaterSurface;
    static Field full,control;
    full.Reset();control.Reset();
    auto wet=[](float,float,float) {return 7.0f;};
    unsigned frameQueries=0;
    auto measuredWet=[&](float,float,float) {++frameQueries;return 7.0f;};
    // At this alignment a maximal footprint crosses nine independent tiles.
    // None of the last 84 rotors is near an admitted physical wave tile.
    for(unsigned frame=1;frame<=180;++frame) {
        for(unsigned owner=1;owner<=100;++owner) {
            const float x=owner*1024.0f+64;
            sprayingSource(full,owner,x,64,10,112,.55f,frame);
            if(owner<=MaxSources) sprayingSource(control,owner,x,64,10,112,.55f,frame);
        }
        frameQueries=0;
        full.Advance(frame,30,measuredWet);control.Advance(frame,30,wet);
        expect(frameQueries<=16*TileSamples,"100 independent foam owners retain bounded per-sync terrain work");
        const auto &actual=full.Published(),&original=control.Published();
        expect(actual.count==original.count && actual.drivingCount==original.drivingCount,
            "overflow foam neither occupies nor changes physical source/tile selection");
        for(unsigned i=0;i<original.count;++i) {
            const Tile &a=actual.tiles[i],&b=original.tiles[i];
            expect(a.tileX==b.tileX && a.tileY==b.tileY && a.level==b.level,
                "overflow foam preserves the existing physics publication order");
            for(unsigned j=0;j<TileSamples;++j)
                expect(a.heights[j]==b.heights[j] && a.foam[j]==b.foam[j],
                    "all original sixteen signed-wave and foam samples remain exactly unchanged");
        }
    }
    const auto &published=full.Published();
    expect(published.drivingCount==16 && published.foamDepositCount==100,
        "all one hundred owners make real wet foam deposits while displacement stays at sixteen");
    bool owners[101]={};
    for(unsigned i=0;i<published.foamDepositCount;++i) {
        const unsigned owner=published.foamDepositOwners[i];
        expect(owner>=1 && owner<=100 && !owners[owner],"foam deposit ownership is real, unique and complete");
        if(owner>=1 && owner<=100) owners[owner]=true;
    }
    for(unsigned owner=1;owner<=100;++owner) {
        expect(owners[owner],"no spatially independent helicopter is starved of foam coverage");
        if(owner>16) {
            expect(!published.IsDriving(owner),"overflow aeration never recruits a displacement driver");
            expect(published.foamSurface.Sample(owner*1024.0f+100,64,10)>.03f,
                "each overflow owner has visible accumulated foam outside physical wave tiles");
        }
    }
    expect(published.foamSurface.Tiles().size()==84*9 && published.foamSurface.Tiles().size()<=FoamField::MaxTiles,
        "the independent pool retains complete maximal footprints for every overflow rotor");
    struct Mapping {double originX,originY,widthWorld,heightWorld;unsigned widthPixels,heightPixels;};
    const Mapping map={100*1024.0-64,-64,256,256,64,64};
    // Direction RGB must survive the carrier-lane reuse. Alpha starts nonzero
    // to expose accidental phantom rotor foam from existing vessel opacity.
    std::vector<std::uint32_t> pixels(64*64,0xa1234567u);
    const unsigned covered=published.foamSurface.MergeAtlas(map,10,pixels);
    expect(covered>0 && covered<pixels.size(),"a remote overflow footprint reaches the actual upload atlas with empty water around it");
    for(auto pixel:pixels) expect((pixel&0xffffff)==0x234567,"aircraft atlas transport preserves deposited vessel direction moments");
    expect((pixels.front()>>24)==0,"vessel opacity in the carrier lane cannot invent rotor foam outside real deposits");
    std::fill(pixels.begin(),pixels.end(),0xa1234567u);
    expect(published.foamSurface.MergeAtlas(map,20,pixels)==0,"overflow foam is isolated by actual water elevation");
    for(auto pixel:pixels) expect((pixel>>24)==0,"another elevation receives no aeration bytes");

    // Exercise a full overflow registry plus newly admitted physical owners
    // absent from that registry: publishing the union must stay bounded.
    static Field saturated;saturated.Reset();
    const JetPass pass={1,0,180,0,1};
    for(unsigned owner=1;owner<=16;++owner) sprayingSource(saturated,owner,64,64,10,12,.5f,1,pass);
    for(unsigned owner=1000;owner<1128;++owner) sprayingSource(saturated,owner,64,64,10,58,.5f,1);
    saturated.Advance(1,30,wet);
    for(unsigned owner=1;owner<=16;++owner) saturated.StopSource(owner);
    for(unsigned frame=2;frame<=45;++frame) {
        AircraftSurfacePolicy::RotorSpray incoming[144];unsigned count=0;
        for(unsigned owner=2000;owner<2016;++owner) incoming[count++]={owner,frame-1,0,1,64,64,10,58,.5f};
        for(unsigned owner=1000;owner<1128;++owner) incoming[count++]={owner,frame-1,0,1,64,64,10,58,.5f};
        saturated.BeginRotorSprays(incoming,count,frame);
        for(unsigned owner=2000;owner<2016;++owner) sprayingSource(saturated,owner,64,64,10,58,.5f,frame);
        for(unsigned owner=1000;owner<1128;++owner) sprayingSource(saturated,owner,64,64,10,58,.5f,frame);
        saturated.Advance(frame,30,wet);
        expect(saturated.Published().foamDepositCount<=MaxFoamSources+MaxSources,
            "registry saturation and source churn cannot overrun published deposit ownership");
    }
    expect(saturated.Published().foamDepositCount==MaxFoamSources+MaxSources,
        "a full overflow registry safely publishes its union with newly admitted physical owners");
    static FoamField levels;levels.Reset();
    for(unsigned frame=1;frame<=60;++frame) {
        for(unsigned owner=1;owner<=100;++owner) sprayingSource(levels,owner,64,64,owner%2?10:20,58,.5f,frame);
        levels.Advance(frame,30,wet,[](unsigned) {return false;});
    }
    expect(levels.depositCount==100 && levels.Sample(96,64,10)>.1f && levels.Sample(96,64,20)>.1f
        && levels.Sample(96,64,30)==0,"one hundred overlapping owners preserve independent planar water levels");

    // Direct fixture permits testing shore/depth and lifecycle independently of
    // physics ownership: the accumulator itself must never create dry samples.
    static FoamField foam;foam.Reset();
    auto bank=[](float x,float,float level) {return level==10 && x<0?7.0f:0.0f;};
    for(unsigned frame=1;frame<=90;++frame) {
        sprayingSource(foam,100,-24,64,10,58,.55f,frame);
        foam.Advance(frame,30,bank,[](unsigned) {return false;});
    }
    expect(foam.depositCount==1 && foam.Sample(-48,64,10)>.03f,
        "a wet overflowing rotor deposits real persistent shore-adjacent foam");
    expect(foam.Sample(4,64,10)==0 && foam.Sample(20,64,10)==0 && foam.Sample(-48,64,20)==0,
        "dry banks and different water levels stay clear of overflow foam");
    foam.StopSource(100);
    const float before=foam.Sample(-48,64,10);
    for(unsigned frame=91;frame<=120;++frame) foam.Advance(frame,30,bank,[](unsigned) {return false;});
    expect(foam.depositCount==0 && foam.Sample(-48,64,10)>0 && foam.Sample(-48,64,10)<before*.4f,
        "stopping an overflow rotor leaves a decaying fixed world-space patch");
    for(unsigned frame=121;frame<=300;++frame) foam.Advance(frame,30,bank,[](unsigned) {return false;});
    expect(!foam.HasFoam() && foam.Tiles().empty(),"expired overflow tails release their bounded sparse storage");
    for(unsigned frame=301;frame<=330;++frame) {
        sprayingSource(foam,100,-400,64,10,58,.55f,frame);
        foam.Advance(frame,30,bank,[](unsigned) {return false;});
    }
    expect(foam.Sample(-48,64,10)==0 && foam.Sample(-424,64,10)>.03f,
        "a moving overflow rotor builds a separate ground-locked deposit instead of dragging its old patch");
    for(unsigned frame=331;frame<=480;++frame) {
        sprayingSource(foam,100,-400,64,10,58,.55f,frame);
        foam.Advance(frame,30,[](float,float,float) {return 0.0f;},[](unsigned) {return false;});
    }
    expect(foam.depositCount==0 && !foam.HasFoam(),"drained water invalidates overflow deposition and retained coverage");
    foam.Reset();
    expect(!foam.HasFoam() && foam.Tiles().empty() && foam.depositCount==0,"reset/load removes all overflow state");
    sprayingSource(full,200,64,64,10,58,.5f,1);full.Advance(1,30,wet);
    expect(full.Published().foamSurface.Tiles().empty() && full.Published().foamDepositCount<2,
        "logic-frame rewind clears prior hundred-aircraft ownership and persistent foam");
}

static void checkOverflowJetFoam()
{
    using namespace AircraftWaterSurface;
    auto wet=[](float,float,float) {return 7.0f;};
    static FoamField foam;foam.Reset();
    const float speed[3]={192,183,460};
    float x[3]={64,64,64},y[3]={64,1024,2048};
    for(unsigned frame=1;frame<=75;++frame) {
        for(unsigned i=0;i<3;++i) {
            x[i]+=speed[i]/30;
            foam.AddSource(500+i,x[i],y[i],10,14,.7f,frame,{1,0,speed[i],i==2?1.0f:0.0f,speed[i]/30});
        }
        foam.Advance(frame,30,wet,[](unsigned) {return false;});
        expect(foam.jetTerrainQueries<=FoamField::MaxJetTerrainQueries && foam.jetAdmissionAttempts<=FoamField::MaxJetAdmissionAttempts,
            "jet terrain and failed-admission work have independent fixed limits");
    }
    expect(foam.jetDepositCount==3 && foam.HasJetFoam(),"Aurora, Raptor and MiG speed passes make real independent wet foam deposits");
    for(unsigned i=0;i<3;++i) {
        // Exact cell centres avoid introducing a second interpolation reference.
        const float px=std::floor((x[i]-40)/8)*8+4,py=y[i]+4;
        float expected=0;
        foam.ForEachJetWave([&](const JetWave &wave) {
            if(wave.owner==500+i) expected+=wave.At(px-wave.x,py-wave.y,float(75.0/30-wave.end)).foam;
        });
        expect(expected>.05f && std::fabs(foam.Sample(px,py,10,true)-std::min(1.0f,expected))<.00001f,
            "overflow jets reuse the exact directed JetWave travel, passage age and longitudinal kernels");
        expect(foam.Sample(px,py,20,true)==0,"jet foam cannot jump between planar water elevations");
    }
    const auto receiver=foam.MakeJetReceiver(0,0,2000,3000);
    expect(!receiver.levels.empty() && foam.SampleJetReceiver(receiver,x[0]-40,y[0]+4,10.1f)>.03f,
        "a raised fixed-grid vertex resolves its real nearby water elevation independent of object origin");
    expect(foam.SampleJetReceiver(receiver,x[0]-40,y[0],0)==0 && foam.SampleJetReceiver(receiver,x[0]-40,y[0],20)==0,
        "fixed-grid transport leaves vertices at other actual elevations clear");
    struct Mapping {double originX,originY,widthWorld,heightWorld;unsigned widthPixels,heightPixels;};
    const Mapping map={x[0]-128,y[0]-64,256,128,64,32};
    std::vector<std::uint32_t> pixels(64*32,0x00345678);
    expect(foam.MergeAtlas(map,10,pixels,true)>0,"a planar river receives the actual isolated jet-only atlas without physical support");
    for(auto pixel:pixels) expect((pixel&0xffffff)==0x345678,"river jet transport cannot overwrite vessel/shore/direction bytes");
    for(unsigned frame=76;frame<=90;++frame) {
        for(unsigned i=0;i<3;++i) {
            y[i]+=speed[i]/30;
            foam.AddSource(500+i,x[i],y[i],10,14,.7f,frame,{0,1,speed[i],i==2?1.0f:0.0f,speed[i]/30});
        }
        foam.Advance(frame,30,wet,[](unsigned) {return false;});
    }
    bool east=false,north=false;
    foam.ForEachJetWave([&](const JetWave &wave) {east|=wave.pass.forwardX>.99f;north|=wave.pass.forwardY>.99f;});
    expect(east && north,"a turn retains the old directed world-space path and records a distinct new segment");
    for(unsigned i=0;i<3;++i) foam.StopSource(500+i);
    foam.Advance(91,30,wet,[](unsigned) {return false;});
    expect(foam.jetDepositCount==0 && foam.HasJetFoam() && foam.jetFoamPieceCount>0,
        "released jet wakes persist while active-deposit telemetry immediately retires their owners");
    for(unsigned frame=92;frame<=300;++frame) foam.Advance(frame,30,wet,[](unsigned) {return false;});
    expect(!foam.HasJetFoam() && foam.JetWakeCount()==0 && foam.JetTileCount()==0,
        "expired jet tails release sparse depth/foam tiles after the final visible wake has gone");

    // Exactly six frames is a valid producer catch-up interval, including the
    // .8-.6 double-rounding case. Longer gaps must never invent a bridge.
    foam.Reset();
    foam.AddSource(1,64,64,10,14,.7f,18,{1,0,180,0,6});foam.Advance(18,30,wet,[](unsigned) {return false;});
    foam.AddSource(1,100,64,10,14,.7f,24,{1,0,180,0,36});foam.Advance(24,30,wet,[](unsigned) {return false;});
    bool exactCatchup=false;
    foam.ForEachJetWave([&](const JetWave &wave) {exactCatchup|=wave.end==24.0/30;});
    expect(exactCatchup,"a producer-valid .20 second catch-up cannot be lost to double subtraction rounding");
    const unsigned pieces=foam.JetWakeCount();
    foam.AddSource(1,4000,64,10,14,.7f,40,{1,0,180,0,6});foam.Advance(40,30,wet,[](unsigned) {return false;});
    expect(foam.JetWakeCount()<=pieces && foam.Sample(2000,64,10,true)==0,"a long unseen gap creates no fictitious connecting flight path");
    foam.Reset();
    for(unsigned frame=1;frame<=90;++frame) {
        foam.AddSource(1,-24,64+frame*6,10,14,.7f,frame,{0,1,180,1,6});
        foam.Advance(frame,30,[](float x,float,float) {return x<0 || x>24?7.0f:0.0f;},[](unsigned) {return false;});
    }
    expect(foam.Sample(4,500,10,true)==0 && foam.Sample(44,500,10,true)==0,
        "jet shoulders cannot cross dry receiver cells or a bank between wet source and receiver");
    foam.Reset();
    for(JetPass invalid: {JetPass{1e30f,0,180,0,6},JetPass{1,0,180,2,6},JetPass{1,0,1e-20f,0,128},JetPass{1,0,180,0,129}})
        foam.AddSource(99,64,64,10,14,.7f,1,invalid);
    foam.Advance(1,30,wet,[](unsigned) {return false;});
    expect(!foam.HasJetFoam() && foam.JetWakeCount()==0 && foam.JetTileCount()==0,
        "malformed finite jet extents cannot allocate, iterate extreme rectangles or create rotor discs");

    // The longitudinal kernel at a physical/overflow handoff consists of
    // two equal half pieces. The atlas must add them before the GPU max.
    foam.Reset();
    const JetWave physical={100,68,10,14,.7f,{1,0,180,0,20},1.0,9};
    const JetWave whole={120,68,10,14,.7f,{1,0,180,0,40},200.0/180,9};
    foam.AddSource(9,120,68,10,14,.7f,200,{1,0,180,0,20});
    foam.Advance(200,180,wet,[](unsigned) {return false;});
    const Mapping join={96,64,8,8,1,1};
    std::vector<std::uint32_t> separate(1,0),combined(1,0);
    foam.MergeAtlas(join,10,separate,true);
    foam.MergeAtlas(join,10,combined,[&](float qx,float qy) {
        return physical.At(qx-physical.x,qy-physical.y,float(200.0/180-physical.end)).foam;
    },true,false);
    const float expectedJoin=whole.At(-20,0,0).foam;
    expect(expectedJoin>.1f && std::fabs(float(combined[0]>>24)/255-expectedJoin)<=1.0f/255
        && (combined[0]>>24)>(separate[0]>>24)*1.8f,
        "physical/overflow half kernels telescope continuously rather than leaving a half-coverage notch");

    static Field full,control;full.Reset();control.Reset();
    float px[100],py[100];bool ever[101]={};
    for(unsigned i=0;i<100;++i) {px[i]=(i+1)*1024.0f;py[i]=64;}
    double fullMs=0,controlMs=0,peakMs=0;unsigned minOwners=100,maxTiles=0,maxPieces=0;
    for(unsigned frame=1;frame<=120;++frame) {
        for(unsigned i=0;i<100;++i) {
            const float velocity=i%3==0?460.0f:i%3==1?192.0f:169.0f;
            const float angle=frame*.07f+i*.13f,dx=std::cos(angle),dy=std::sin(angle);
            px[i]+=dx*velocity/30;py[i]+=dy*velocity/30;
            const JetPass pass={dx,dy,velocity,i%3==0?1.0f:0.0f,velocity/30};
            full.AddSource(i+1,px[i],py[i],10,14,.7f,frame,pass);
            if(i<16) control.AddSource(i+1,px[i],py[i],10,14,.7f,frame,pass);
        }
        const auto begin=std::chrono::steady_clock::now();full.Advance(frame,30,wet);
        const auto split=std::chrono::steady_clock::now();control.Advance(frame,30,wet);
        const auto end=std::chrono::steady_clock::now();
        const double current=std::chrono::duration<double,std::milli>(split-begin).count();
        fullMs+=current;controlMs+=std::chrono::duration<double,std::milli>(end-split).count();peakMs=std::max(peakMs,current);
        const auto &a=full.Published(),&b=control.Published();
        expect(a.physicalSourceCount==16 && a.count==b.count,"100 turning wings retain exactly the original sixteen logical physics owners and tile budget");
        for(unsigned t=0;t<b.count;++t) {
            expect(a.tiles[t].tileX==b.tiles[t].tileX && a.tiles[t].tileY==b.tiles[t].tileY,"overflow wings preserve physical tile selection/order");
            for(unsigned cell=0;cell<TileSamples;++cell)
                expect(a.tiles[t].heights[cell]==b.tiles[t].heights[cell] && a.tiles[t].foam[cell]==b.tiles[t].foam[cell],
                    "all admitted fixed-wing signed heights and original foam remain bit-exact under overload");
        }
        expect(a.foamSurface.jetTerrainQueries<=FoamField::MaxJetTerrainQueries
            && a.foamSurface.jetAdmissionAttempts<=FoamField::MaxJetAdmissionAttempts
            && a.foamSurface.JetTileCount()<=FoamField::MaxJetTiles && a.foamSurface.JetWakeCount()<=FoamField::MaxJetWakes,
            "100 separated continuously turning jets retain bounded query, admission, tile and path-piece work");
        bool currentOwners[101]={};
        for(unsigned j=0;j<a.foamDepositCount;++j) {
            const unsigned owner=a.foamDepositOwners[j];
            expect(owner>0 && owner<=100 && !currentOwners[owner],"current jet deposit IDs are distinct actual owners rather than duplicate physical/overflow submissions");
            if(owner>0 && owner<=100) ever[owner]=currentOwners[owner]=true;
        }
        if(frame>30) minOwners=std::min(minOwners,a.foamDepositCount);
        maxTiles=std::max(maxTiles,a.foamSurface.JetTileCount());maxPieces=std::max(maxPieces,a.foamSurface.JetWakeCount());
    }
    for(unsigned owner=1;owner<=100;++owner) expect(ever[owner],"every separated moving fixed wing actually reaches wet foam coverage");
    expect(minOwners==100,"all100 separated turning aircraft retain real per-owner wet foam throughout the mature stress window");
    std::printf("jet foam stress:100 separated turning wings, min owners=%u, max tiles=%u pieces=%u, full avg=%.3fms control16 avg=%.3fms peak=%.3fms\n",
        minOwners,maxTiles,maxPieces,fullMs/120,controlMs/120,peakMs);

    // Use a synthetic1000-unit/s pass to force128 fresh32-unit head tiles
    // every sync and reach the real pool limit before old trails expire.
    // Once full, failed support admissions must consume a bounded attempt
    // allowance, while measured/current heads keep their fair protected turn.
    static FoamField saturated;saturated.Reset();
    unsigned saturatedTiles=0,peakAttempts=0;
    for(unsigned frame=1;frame<=210;++frame) {
        for(unsigned owner=1;owner<=128;++owner)
            saturated.AddSource(owner,owner*6144.0f+frame*(1000.0f/30),64,10,25,.8f,frame,{1,0,1000,1,1000.0f/30});
        saturated.Advance(frame,30,wet,[](unsigned) {return false;});
        saturatedTiles=std::max(saturatedTiles,saturated.JetTileCount());peakAttempts=std::max(peakAttempts,saturated.jetAdmissionAttempts);
        expect(saturated.JetTileCount()<=FoamField::MaxJetTiles && saturated.jetAdmissionAttempts<=FoamField::MaxJetAdmissionAttempts
            && saturated.jetTerrainQueries<=FoamField::MaxJetTerrainQueries,"a saturated sparse cache bounds successful and failed admission work");
        if(frame>180) expect(saturated.jetDepositCount==128,"cache saturation cannot starve current distinct wet jet heads");
    }
    expect(saturatedTiles==FoamField::MaxJetTiles,"the saturation regression actually reaches the full sparse jet pool");
    std::printf("jet foam saturation: tiles=%u, bounded peak admission attempts=%u\n",saturatedTiles,peakAttempts);
}

static void checkJetPass(float speed,bool fast)
{
	using namespace AircraftWaterSurface;
	static Field field;
	field.Reset();
	auto sea=[](float,float y,float) {return y>=-44 && y<=-28 ? 0.0f : 40.0f;};
	constexpr float fps=30;
	const float step=speed/fps;
	float firstCrest=0;
	for(unsigned frame=1;frame<=135;++frame) {
		// Cross (0,4) at frame 30, then turn north and leave the receiver behind.
		if(frame<=45) field.AddSource(7,(float(frame)-30)*step,4,10,13,.9f,frame,
			JetPass{1,0,speed,fast?1.0f:0.0f,step});
		else if(frame<=55) field.AddSource(7,15*step,4+(frame-45)*step,10,13,.9f,frame,
			JetPass{0,1,speed,fast?1.0f:0.0f,step});
		field.Advance(frame,fps,sea);
		const Snapshot &water=field.Published();
		if(frame==45 || frame==60) {
			float crest=0,trough=0,foam=0;
			float positiveHeight=0,firstMoment=0;
			for(int y=4;y<125;++y) {
				const Sample s=water.SampleSurface(0,float(y),10);
				if(s.height>crest) {crest=s.height;foam=s.foam;}
				const float positive=std::max(0.0f,s.height);
				positiveHeight+=positive;
				firstMoment+=(y-4)*positive;
				trough=std::min(trough,s.height);
			}
			const float outer=firstMoment/std::max(.0001f,positiveHeight);
			expect(crest>.32f && trough<-.15f && foam>.18f,"the flight path retains a signed water wave with a foaming crest");
			if(frame==45) {
				firstCrest=outer;
				expect(fast?outer>=44:outer<=24,"the fast pass opens a wider pair of shoulders than cruise");
				expect(water.SampleHeight(22*step,4,10)==0,"unvisited water ahead of the aircraft stays quiet");
			} else {
				expect(outer>firstCrest+3,"a crest keeps travelling sideways after the aircraft turns away");
				expect(water.SampleHeight(0,-65,10)==0 && water.SampleSurface(0,-65,10).foam==0,
					"a dry sandbar blocks the wave from appearing in water behind it");
			}
			expect(water.SampleHeight(0,4,20)==0,"flight wakes belong to the crossed water level");
		}
	}
	expect(field.Published().count==0,"the last flight segment and its allocated water tiles expire after departure");
}

static double rotorFoamSum(const AircraftWaterSurface::Snapshot &surface)
{
    double total=0;
    for(unsigned i=0;i<surface.count;++i) for(float foam:surface.tiles[i].foam) total+=foam;
    for(const auto &tile:surface.foamSurface.Tiles()) for(float foam:tile.foam) total+=foam;
    return total;
}

static void sameHeights(const AircraftWaterSurface::Snapshot &a,const AircraftWaterSurface::Snapshot &b,const char *message)
{
    expect(a.count==b.count,message);
    for(unsigned i=0;i<std::min(a.count,b.count);++i) {
        expect(a.tiles[i].tileX==b.tiles[i].tileX && a.tiles[i].tileY==b.tiles[i].tileY && a.tiles[i].level==b.tiles[i].level,message);
        for(unsigned j=0;j<AircraftWaterSurface::TileSamples;++j) expect(a.tiles[i].heights[j]==b.tiles[i].heights[j],message);
    }
}
static void checkRotorSprayGate()
{
    using namespace AircraftWaterSurface;
    using AircraftSurfacePolicy::RotorSpray;
    static Field field,control;
    field.Reset();control.Reset();
    auto wet=[](float,float,float) {return 7.0f;};
    for(unsigned frame=1;frame<=180;++frame) {
        RotorSpray batch[100];unsigned count=0;
        if(frame>90) for(unsigned owner=1;owner<=100;++owner) if(owner%3==frame%3)
            batch[count++]={owner,frame-1,1,1,64,64,10,58,.55f};
        field.BeginRotorSprays(batch,count,frame);
        control.BeginRotorSprays(batch,std::min(count,16u),frame);
        for(unsigned owner=1;owner<=100;++owner) field.AddSource(owner,64,64,10,58,.55f,frame);
        for(unsigned i=0;i<count;++i) {
            field.AddRotorSpray(batch[i],frame,true);
            if(i<16) control.AddRotorSpray(batch[i],frame,true);
        }
        field.Advance(frame,30,wet);control.Advance(frame,30,wet);
        const auto &a=field.Published(),&b=control.Published();
        sameHeights(a,b,"overflow foam does not change the admitted sixteen receipt-driven pressure fields");
        if(!count) expect(a.drivingCount==0 && a.physicalSourceCount==0 && a.count==0 && rotorFoamSum(a)==0
            && a.foamSurface.Tiles().empty(),"one hundred cruise/no-spray submissions remain flat and claim zero pressure or foam slots");
        if(frame>120) {
            expect(a.drivingCount==16 && a.physicalSourceCount==16,"the actual spraying group shares at most sixteen pressure slots");
            bool deposited[101]={};
            for(unsigned i=0;i<a.foamDepositCount;++i) {
                const unsigned owner=a.foamDepositOwners[i];
                expect(owner>=1 && owner<=100 && owner%3==frame%3 && !deposited[owner],"only unique spraying owners can deposit foam");
                if(owner>=1 && owner<=100) deposited[owner]=true;
            }
            for(unsigned owner=1;owner<=100;++owner) expect(deposited[owner]==(owner%3==frame%3),
                "all current spraying owners form foam even beyond the pressure cap, without cross-talk or ramp restarts");
            for(unsigned i=0;i<a.drivingCount;++i) expect(a.drivingOwners[i]%3==frame%3,
                "skipped previous owners release pressure slots before the next spraying group competes");
        }
    }
    const double fresh=rotorFoamSum(field.Published());double previous=fresh;
    for(unsigned frame=181;frame<=240;++frame) {
        field.BeginRotorSprays(nullptr,0,frame);control.BeginRotorSprays(nullptr,0,frame);
        field.Advance(frame,30,wet);control.Advance(frame,30,wet);
        sameHeights(field.Published(),control.Published(),"quiet updates contain only the natural prior-wave evolution");
        const double total=rotorFoamSum(field.Published());
        expect(field.Published().drivingCount==0 && field.Published().physicalSourceCount==0
            && field.Published().foamDepositCount==0 && total<=previous+1e-6,"quiet emitters own zero slots while old foam decays");
        previous=total;
    }
    expect(fresh>0 && previous>0 && previous<fresh*.1,"old foam settles over seconds rather than disappearing on a missed puff");
    static Field newborn;newborn.Reset();newborn.Advance(240,30,wet);
    const RotorSpray mature={1,240,1,1,64,64,10,58,.55f},freshPulse={1,240,240,1,64,64,10,58,.55f};
    field.BeginRotorSprays(&mature,1,241);field.AddRotorSpray(mature,241,true);field.Advance(241,30,wet);
    control.BeginRotorSprays(nullptr,0,241);control.Advance(241,30,wet);
    newborn.BeginRotorSprays(&freshPulse,1,241);newborn.AddRotorSpray(freshPulse,241,true);newborn.Advance(241,30,wet);
    const float impulse=std::fabs(field.Published().SampleHeight(64,64,10)-control.Published().SampleHeight(64,64,10));
    const float firstImpulse=std::fabs(newborn.Published().SampleHeight(64,64,10));
    expect(impulse>.0001f && firstImpulse>0 && impulse>10*firstImpulse,
        "one isolated returning burst retains its mature pressure ramp instead of restarting after random gaps");
    newborn.Reset();
    const RotorSpray shallow={7,0,1,1,64,64,10,58,.55f};
    // Positive center water can still be below the physical tile threshold.
    RotorSpray shallowPulse=shallow;shallowPulse.firstFrame=0;
    newborn.BeginRotorSprays(&shallowPulse,1,1);newborn.AddRotorSpray(shallowPulse,1,true);
    newborn.Advance(1,30,[](float,float,float) {return .1f;});
    newborn.BeginRotorSprays(nullptr,0,2);newborn.Advance(2,30,wet);
    expect(newborn.Published().count==0 && newborn.Published().physicalSourceCount==0 && newborn.Published().drivingCount==0,
        "the empty-snapshot path clears stale counters after an unadmitted owner goes quiet");
    // Under-cap alternating groups must all push, and an isolated mature puff
    // must be visible instead of restarting the .65-second pressure ramp.
    field.Reset();field.Advance(1,30,wet);
    RotorSpray batch[20];unsigned old[16]={};
    for(unsigned frame=2;frame<=120;++frame) {
        unsigned count=0;
        for(unsigned owner=1;owner<=20;++owner) if(owner%2==frame%2) batch[count++]={owner,frame-1,1,1,64,64,10,58,.55f};
        field.BeginRotorSprays(batch,count,frame);
        for(unsigned i=0;i<count;++i) field.AddRotorSpray(batch[i],frame,true);
        field.Advance(frame,30,wet);
        expect(field.Published().drivingCount==10 && (frame<15 || field.Published().foamDepositCount==10),
            "every one of the ten intermittent sprayers pushes immediately, without stale-slot loss");
    }
    std::copy(field.Published().drivingOwners,field.Published().drivingOwners+10,old);
    expect(std::fabs(field.Published().SampleHeight(64,64,10))>.01f,"intermittent real spray produces measurable signed water displacement");
    for(unsigned i=0;i<20;++i) batch[i]={i+1,120,1,1,64,64,10,58,.55f};
    field.BeginRotorSprays(batch,20,121);
    for(const auto &spray:batch) field.AddRotorSpray(spray,121,true);
    field.Advance(121,30,wet);
    expect(field.Published().drivingCount==16 && field.Published().foamDepositCount==20,"twenty real sprays yield twenty foam owners and sixteen pressure owners");
    for(unsigned i=0;i<10;++i) expect(field.Published().IsDriving(old[i]),"continuing spraying owners retain their established reservations");
    field.BeginRotorSprays(nullptr,0,122);
    field.AddSource(500,70,64,10,14,.7f,122,{1,0,180,0,6});field.Advance(122,30,wet);
    expect(field.Published().physicalSourceCount==1 && field.Published().physicalSourceOwners[0]==500 && !field.Published().drivingCount,
        "a newly eligible jet takes a freed rotor slot on the same quiet update");
    for(unsigned i=0;i<20;++i) batch[i]={i+1,122,1,1,64,64,10,58,.55f};
    field.BeginRotorSprays(batch,20,123);
    for(const auto &spray:batch) field.AddRotorSpray(spray,123,true);
    field.AddSource(500,76,64,10,14,.7f,123,{1,0,180,0,6});field.Advance(123,30,wet);
    expect(field.Published().physicalSourceCount==16 && field.Published().drivingCount==15,"a continuing jet keeps its slot beside fifteen spraying rotors");
    for(unsigned i=0;i<20;++i) batch[i]={i+1,123,1,1,64,64,10,58,.55f};
    field.BeginRotorSprays(batch,20,124);
    for(const auto &spray:batch) field.AddRotorSpray(spray,124,true);
    field.Advance(124,30,wet);
    expect(field.Published().drivingCount==16,"an ended jet reservation is filled by an already-reported rotor without an empty-slot delay");
}

static void checkRotorSprayPoseAndTime()
{
    using namespace AircraftWaterSurface;
    using AircraftSurfacePolicy::RotorSpray;
    auto wet=[](float,float,float) {return 7.0f;};
    static Field field,control;
    for(unsigned scenario=0;scenario<4;++scenario) {
        field.Reset();control.Reset();
        for(unsigned frame=1;frame<=90;++frame) for(Field *f:{&field,&control}) {
            sprayingSource(*f,1,64,64,10,58,.55f,frame);f->Advance(frame,30,wet);
        }
        const RotorSpray spray={1,90,0,1,64,64,10,58,.55f};
        field.BeginRotorSprays(&spray,1,91);
        field.AddSource(1,scenario==1?64:4000,64,scenario==1?20:10,58,.55f,91);
        if(scenario==2) field.StopSource(1);
        field.AddRotorSpray(spray,91);
        if(scenario==3) {
            control.BeginRotorSprays(nullptr,0,91);
            auto dried=[](float x,float,float) {return x>1000?7.0f:0.0f;};
            field.Advance(91,30,dried);control.Advance(91,30,dried);
            expect(field.Published().drivingCount==0 && field.Published().foamDepositCount==0,"a dried original patch cannot create pressure or foam from cached water");
        } else {
            control.BeginRotorSprays(&spray,1,91);control.AddRotorSpray(spray,91);control.Advance(91,30,wet);field.Advance(91,30,wet);
            expect(field.Published().drivingCount==1 && field.Published().foamDepositCount==1,
                "the same spray event drives pressure and foam despite its owner's later pose or deletion");
            expect(field.Published().SampleHeight(4000,64,10)==0 && field.Published().SampleHeight(64,64,20)==0,
                "a receipt never relocates forcing to the later aircraft position or level");
        }
        sameHeights(field.Published(),control.Published(),"a spray forces only its actual emitted patch, or matches the unforced control if that patch dried");
    }
    // A fresh encounter resets both retained and reassigned slot clocks.
    field.Reset();control.Reset();
    for(unsigned frame=2;frame<=60;++frame) for(Field *f:{&field,&control}) {
        const RotorSpray old={1,frame-1,1,1,64,64,10,58,.55f};
        f->BeginRotorSprays(&old,1,frame);f->AddRotorSpray(old,frame,true);f->Advance(frame,30,wet);
    }
    const RotorSpray encounter={1,60,60,1,64,64,10,58,.55f};
    control.StopSource(1);
    for(Field *f:{&field,&control}) {
        f->BeginRotorSprays(&encounter,1,61);f->AddRotorSpray(encounter,61,true);f->Advance(61,30,wet);
    }
    sameHeights(field.Published(),control.Published(),"a genuine encounter change resets ramp and phase identically in retained and restored slots");
    field.Reset();control.Reset();
    field.Advance(1,30,wet);control.Advance(1,30,wet);
    const RotorSpray pulse={1,1,1,1,64,64,10,58,.55f};
    field.BeginRotorSprays(&pulse,1,6);field.AddRotorSpray(pulse,6,true);field.Advance(6,30,wet);
    for(unsigned frame=2;frame<=6;++frame) {
        control.BeginRotorSprays(frame==2?&pulse:nullptr,frame==2?1:0,frame);
        if(frame==2) control.AddRotorSpray(pulse,frame,true);
        control.Advance(frame,30,wet);
    }
    sameHeights(field.Published(),control.Published(),"one burst pushes only its true interval through catch-up, not every processed subtick");
    expect(std::fabs(field.Published().SampleHeight(64,64,10))>0,"an isolated admitted burst creates real displacement");
    field.BeginRotorSprays(nullptr,0,7);control.BeginRotorSprays(nullptr,0,7);
    field.Advance(7,30,wet);control.Advance(7,30,wet);
    sameHeights(field.Published(),control.Published(),"the next quiet update contains no ghost source forcing");
    expect(field.Published().drivingCount==0 && field.Published().foamDepositCount==0,"a consumed event owns no slot on the next quiet update");
    field.Reset();control.Reset();
    const RotorSpray half={1,0,0,1,64,64,10,58,.55f};
    for(Field *f:{&field,&control}) {f->BeginRotorSprays(&half,1,1);f->AddRotorSpray(half,1,true);f->Advance(1,120,wet);}
    field.BeginRotorSprays(nullptr,0,2);field.Advance(2,120,wet);
    const RotorSpray second={1,1,0,1,64,64,10,58,.55f};
    control.BeginRotorSprays(&second,1,2);control.AddRotorSpray(second,2,true);control.Advance(2,120,wet);
    const float partial=field.Published().SampleHeight(64,64,10),full=control.Published().SampleHeight(64,64,10);
    expect(field.Published().physicalSourceCount==0 && field.Published().drivingCount==0 && partial!=0
        && std::fabs(partial-.5f*full)<1e-6,"a past subtick interval settles after its owner releases the current slot, without extra pressure");
}

static void checkContinuousRotorFoamOracle()
{
    using namespace AircraftWaterSurface;
    static Field field;static FoamField overflow;
    field.Reset();overflow.Reset();
    auto wet=[](float,float,float) {return 7.0f;};
    float physical=0,sparse=0;
    // Original pre-gate coverage/integration at one wet sample. Keep this
    // independent of the production shared coverage function.
    auto originalCoverage=[](float time) {
        const float dx=28,dy=4,sigma=.55f*58,q=(dx*dx+dy*dy)/(sigma*sigma),r2=q*.55f*.55f;
        const float uneven=1+.30f*std::sin(.055f*dx+.039f*dy+.37f*time+float(11%997)*.371f);
        return 1.35f*.386f*Smooth(time/.35f)*(.25f+.75f*Smooth((r2-.01f)/.15f))
            *(1-Smooth((r2-.25f)/.56f))*(.10f+.90f*Smooth((uneven-.85f)/.35f));
    };
    for(unsigned frame=1;frame<=180;++frame) {
        const AircraftSurfacePolicy::RotorSpray spray={11,frame-1,0,1,64,64,10,58,.386f};
        field.AddSource(11,64,64,10,58,.386f,frame);field.AddRotorSpray(spray,frame);field.Advance(frame,30,wet);
        overflow.AddRotorSpray(spray,frame);overflow.Advance(frame,30,wet,[](unsigned) {return false;});
        for(unsigned tick=2*frame-1;tick<=2*frame;++tick) {
            const float drive=originalCoverage(float(double(tick)*Tick));
            physical+=(drive-physical)*float(Tick)/((drive>physical?.25f:.65f)+float(Tick));
        }
        const float dt=float(double(frame)/30-double(frame-1)/30),drive=originalCoverage(float(double(frame)/30));
        sparse+=(drive-sparse)*dt/((drive>sparse?.25f:.65f)+dt);
        expect(std::fabs(field.Published().SampleSurface(92,68,10).foam-physical)<2e-5
            && std::fabs(overflow.Sample(92,68,10)-sparse)<2e-5,
            "continuous spray retains the original physical and overflow shape, ramp and accumulation denominators");
    }
}

static void checkPhysicalWaterAdmission()
{
	using namespace AircraftWaterSurface;
	// The production overload reads the actual WaterHandle/PolygonTrigger
	// interface. These fixtures keep its admission path standalone.
	struct Polygon { bool river; bool isRiver() const { return river; } };
	struct Water { const Polygon *m_polygon; };
	const Polygon lakePolygon={false},riverPolygon={true};
	const Water lake={&lakePolygon},river={&riverPolygon},grid={nullptr};
	static Field field;
	field.Reset();
	unsigned depthQueries=0;
	float farthestProbe=0;
	auto depth=[&](float x,float,float) {
		++depthQueries;farthestProbe=std::max(farthestProbe,std::fabs(x));return 30.0f;
	};
	for(unsigned owner=1;owner<=MaxSources;++owner)
		sprayingSource(field,owner,64,64,10,58,.6f,1,&river);
	sprayingSource(field,100,64,64,10,58,.6f,1,&grid);
	sprayingSource(field,101,64,64,10,58,.6f,1,static_cast<const Water *>(nullptr));
	field.Advance(1,30,depth);
	expect(field.Published().count==0 && field.Published().drivingCount==0 && depthQueries==0,
		"river, grid and missing water cannot allocate physical sources or begin terrain work");
	for(unsigned frame=2;frame<=120;++frame) {
		sprayingSource(field,200,64,64,10,58,.6f,frame,&lake);
		field.Advance(frame,30,depth);
		if(frame==2) expect(field.Published().IsDriving(200),
			"river owners cannot consume the physical slots needed by the next lake rotor");
	}
	expect(field.Published().IsDriving(200) && field.Published().SampleHeight(64,64,10)<-.05f,
		"ineligible river owners leave capacity available for a planar lake rotor");
	farthestProbe=0;
	sprayingSource(field,200,3000,64,10,58,.6f,121,&river);
	field.Advance(121,30,depth);
	expect(!field.Published().IsDriving(200) && field.Published().count>0
		&& std::fabs(field.Published().SampleHeight(64,64,10))>.02f && farthestProbe<500,
		"crossing onto a river stops forcing without allocating river tiles or erasing the released lake wake");
	sprayingSource(field,200,3000,64,10,58,.6f,122,&grid);
	field.Advance(122,30,depth);
	expect(!field.Published().IsDriving(200) && field.Published().count>0,
		"grid water also preserves the independently settling old lake wake");
	sprayingSource(field,200,3000,64,10,58,.6f,320,&river);
	field.Advance(320,30,depth);
	expect(field.Published().count==0 && !field.Published().IsDriving(200),
		"released lake wakes expire while the rotor remains over the river");
}

static void checkSurfacePushes()
{
    using namespace AircraftWaterSurface;
    static Field field;
    const auto lake=[](float,float,float){return 11.f;};
    // Center the sweep on a tile boundary to exercise both sides of a wet face.
    SurfacePush push{64,128,12,0,1,22,12,30};
    auto sweep=[&](unsigned tick,auto depth) {
        TurnBatch batch;
        batch.Add(17,push);
        field.QueueTurns(tick,batch);
        field.Advance(tick+1,60,depth);
    };
    for(int direction:{1,-1}) {
        field.Reset();
        push.speed=direction*30.f;
        for(unsigned i=0;i<12;++i) sweep(i,lake);
        const auto &water=field.Published();
        const float high=water.SampleHeight(64,140,12),low=water.SampleHeight(64,116,12);
        expect(direction*high>.02f && std::fabs(high+low)<.0001f,
            "a signed lateral push transfers water across a seam and reverses with the hull");
        const auto centre=water.SampleSurface(64,128,12);
        expect(std::fabs(centre.height)<.0001f && std::fabs(centre.driftX)<.0001f
            && direction*centre.driftY>.05f && !centre.foam,
            "a crest and trough can cancel in height while the current still advects FFT waves");
        field.Advance(12,60,lake);
        expect(water.SampleHeight(64,140,12)==high && water.SampleHeight(64,140,24)==0
            && water.SampleSurface(64,128,12).driftY==centre.driftY && !water.SampleSurface(64,128,24).driftY,
            "repeat renders cannot add a second push or disturb another water level");
        for(unsigned i=12;i<=120;++i) field.Advance(i+1,60,lake);
        expect(direction*water.SampleHeight(64,164,12)>.05f && std::fabs(water.SampleHeight(64,140,12))<.05f,
            "the wave travels away from the hull after the turn stops");
        expect(direction*water.SampleSurface(64,164,12).driftY>.1f,
            "FFT advection follows the free wave after its source stops");
        field.Advance(401,60,lake);
        expect(!water.count && !water.SampleSurface(64,128,12).driftY,"an idle turn field releases its tiles");
    }

    field.Reset();
    const auto bank=[](float,float y,float){return y>=100 && y<=115 ? 0.f : 11.f;};
    push.y=64;
    for(unsigned i=0;i<12;++i) sweep(i,bank);
    for(unsigned i=12;i<=120;++i) field.Advance(i+1,60,bank);
    expect(field.Published().SampleHeight(64,124,12)==0 && field.Published().SampleHeight(64,108,12)==0,
        "a dry bank blocks the traveling wave and remains dry");
    expect(!field.Published().SampleSurface(64,124,12).driftY && !field.Published().SampleSurface(64,108,12).driftY,
        "turn currents do not travel through a bank");
    field.Advance(0,60,lake);
    expect(!field.Published().count,"a time rewind clears the surface");
}

static void checkSharedWaterSlots()
{
    using namespace AircraftWaterSurface;
    static Field field;
    const auto &water=field.Published();
    unsigned reads=0;
    const auto lake=[&](float,float,float){++reads;return 14.f;};
    TurnBatch fleet;
    for(unsigned id=1;id<=100;++id) {
        const float x=64.f+(id-1)*512;
        const SurfacePush bow{x,64,12,0,1,22,12,35},stern{x+112,64,12,0,1,22,12,-35};
        expect(fleet.Add(id,bow)==(id<=MaxSources) && fleet.Add(id,stern)==(id<=MaxSources),
            "each admitted hull gets both ends, including the last free slot");
        expect(!fleet.Add(id,bow),"duplicate endpoints cannot use more pressure slots");
    }
    expect(fleet.count==MaxSources,"overflow turns are discarded before simulation");
    auto advance=[&](unsigned frame) {
        reads=0;
        field.Advance(frame,30,lake);
        expect(reads<=TerrainTilesPerFrame*TileSamples && water.count<=MaxTiles,
            "aircraft and boats share the terrain read and tile limits");
    };
    const auto jet=[&](unsigned id,unsigned frame) {
        field.AddSource(id,64,900,12,14,.7f,frame,{1,0,180,0,6});
    };
    for(unsigned frame=1;frame<=6;++frame) {
        field.QueueTurns(frame-1,fleet);
        for(unsigned id=1;id<MaxSources;++id) jet(id,frame);
        advance(frame);
        expect(water.physicalSourceCount==MaxSources && water.turnSourceCount==1,
            "fifteen aircraft leave one slot for a turning boat even with overlapping ID ranges");
    }
    expect(water.turnTileMask && water.SampleSurface(64,64,12).driftY>0
        && water.SampleSurface(176,64,12).driftY<0 && !water.SampleSurface(576,64,12).driftY,
        "one slot drives opposing bow and stern currents without driving the overflow boat");
    field.StopSource(1);
    field.QueueTurns(6,fleet);
    for(unsigned id=2;id<MaxSources;++id) jet(id,7);
    advance(7);
    expect(water.physicalSourceCount==MaxSources && water.turnSourceCount==2,
        "a boat claims an aircraft vacancy on the same sync");
    for(unsigned frame=8;frame<=19;++frame) {
        field.QueueTurns(frame-1,fleet);
        advance(frame);
    }
    expect(water.turnSourceCount==MaxSources && water.admittedPhysicalSourceCount==MaxSources,
        "sixteen boats can use all the slots when no aircraft are present");
    field.QueueTurns(19,fleet);
    jet(1,20);
    advance(20);
    expect(water.turnSourceCount==MaxSources && water.physicalSourceCount==MaxSources,
        "arriving aircraft cannot displace a continuing hull with the same ID");
    for(unsigned id=1;id<=MaxSources;++id) jet(id,21);
    advance(21);
    expect(water.physicalSourceCount==MaxSources && !water.turnSourceCount && water.turnTileMask,
        "stopped boats release all slots for aircraft while their wakes settle");
    field.Reset();
    for(unsigned frame=1;frame<=6;++frame) {
        field.QueueTurns(frame-1,fleet);
        for(unsigned id=1;id<=6;++id) sprayingSource(field,id,64,900,12,58,.6f,frame);
        for(unsigned id=7;id<=12;++id) jet(id,frame);
        advance(frame);
    }
    expect(water.physicalSourceCount==MaxSources && water.turnSourceCount==4
        && water.drivingCount==6 && water.IsDriving(1) && water.SampleSurface(64,64,12).driftY>0,
        "six rotors, six jets and four boats share the pool without confusing drawable and object IDs");
    field.Reset();
    field.QueueTurns(21,fleet);
    advance(30);
    expect(!water.physicalSourceCount && !water.count && !field.HasTurnWork(),
        "a stale render cannot restart a turn after a gap");
}

int main()
{
    using namespace AircraftSurfacePolicy;
    checkSurfacePushes();
    checkSharedWaterSlots();
    expect(!ViableRotorSprayParticle(0,4,1) && !ViableRotorSprayParticle(1,4,1)
        && !ViableRotorSprayParticle(28,0,0) && ViableRotorSprayParticle(28,4,1),
        "only admitted particles that can survive and have visible scaled size authorize wet foam");
    checkRotorSprayGate();
    checkRotorSprayPoseAndTime();
    checkContinuousRotorFoamOracle();
    expect(RotorStrengthHeight==140 && JetSurfaceHeight==140 && FastJetSurfaceHeight==220,
        "original rotor strength scale and jet surface envelopes stay unchanged");
    for(float height:{20.0f,40.0f,55.0f,60.0f,100.0f}) {
        unsigned calls=0,puffs=0;
        for(unsigned sample=0;sample<100;++sample)
            puffs+=EmitGroundEffect(height,[&]() {++calls;return (sample+.5f)/100;});
        const unsigned expected=height==20?100:height==40?50:height==55?12:0;
        expect(puffs==expected,"airborne cadence is full at 20, half at 40, still thinned at 55 and absent from 60");
        expect(calls==(height>20 && height<60?100u:0u),"full/absent airborne effects consume no random samples");
    }
    expect(GroundEffectShare(-3)==0 && GroundEffectShare(60)==0 && GroundEffectShare(100)==0,
        "rotor wash and jet spray cannot appear at cruise height or below the valid surface range");

	// Crash spray follows the measured path, including lateral flight, with no eastward bias
	// for a vertical impact. The velocity passed to the runtime is units per game second.
	const float headings[][2] = {{175, 0}, {0, 175}, {-175, 0}, {0, -175}, {120, -160}};
	for (const auto &heading : headings)
	{
		const AircraftWaterTravel travel = aircraftWaterTravel(heading[0], heading[1]);
		expect(std::fabs(travel.x*travel.x + travel.y*travel.y - 1.0f) < 0.00001f, "travel heading is normalized");
		expect(travel.x*heading[0] + travel.y*heading[1] > 0, "spray fans along actual travel in every heading");
		const AircraftWaterFlight returned = aircraftWaterFlight(0.75f, travel.x*travel.inheritedSpeed/30,
			travel.y*travel.inheritedSpeed/30, 3.7f, -0.12f, 0.99f, 72);
		expect(returned.frames > 30 && returned.frames < 72, "authored spray visibly rises and returns before expiry");
		expect(returned.x*heading[0] + returned.y*heading[1] > 0, "return foam follows the directional plume");
	}
	const AircraftWaterTravel vertical = aircraftWaterTravel(0, 0);
	expect(vertical.inheritedSpeed == 0, "vertical entry adds no arbitrary directional carry");
	expect(aircraftWaterTravel(10000, -10000).inheritedSpeed == 90, "fast crashes cannot throw an unbounded plume");
	const AircraftWaterFlight exact = aircraftWaterFlight(0, 1, -2, 4, -1, 1, 20);
	expect(exact.frames == 7 && exact.x == 7 && exact.y == -14, "return uses gravity then damping then movement, matching Particle::update");
	const AircraftWaterFlight retail = aircraftWaterFlight(0.75f, 2, 1, 3.7f, -0.12f, 0.99f, 72);
	const AircraftWaterFlight doubled = aircraftWaterFlight(0.75f, 1, 0.5f, 1.85f, -0.03f, std::sqrt(0.99f), 144);
	expect(std::fabs(float(retail.frames)/30 - float(doubled.frames)/60) < 0.05f,
		"return delay tracks game time at either logic rate");
	expect(std::fabs(retail.x-doubled.x) < 2 && std::fabs(retail.y-doubled.y) < 1,
		"converted gravity and damping preserve the contact footprint at either logic rate");
	expect(aircraftWaterFlight(1, 1, 0, 2, 0, 1, 72).frames == 0,
		"a malformed nonfalling template cannot schedule false return foam");
	auto sea = [](float x, float y) { return x > 0 && y > -50 && y < 50; };
	expect(aircraftWaterFoamFootprint(20, 0, 8, sea), "a compact patch entirely in water is admitted");
	expect(!aircraftWaterFoamFootprint(5, 0, 8, sea), "return foam overlapping a bank is rejected");
	expect(!aircraftWaterFoamFootprint(-20, 0, 8, sea), "return foam on dry land is rejected");
	expect(!aircraftWaterFoamFootprint(5, 5, 8, [](float x, float y) { return x+y > 0; }),
		"diagonal banks cannot fall between the foam rim checks");
	expect(!aircraftWaterFoamFootprint(20, 0, aircraftWaterFoamRadius(0.49f, 1), sea),
		"small return sprites retain their unscaled emission footprint at a bank");
	expect(!aircraftWaterFoamFootprint(40, 0, aircraftWaterFoamRadius(1, 2), sea),
		"enlarged global particle sprites require a wider wet footprint");
	expect(aircraftWaterFoamFootprint(35, 0, aircraftWaterFoamRadius(0.49f, 1), sea),
		"small return patches retain their open-water admission");

	AircraftWaterFlight contacts[AircraftWaterReturnCount] = {};
	unsigned earliest = 72, latest = 0;
	float smallest = 1, largest = 0;
	for (unsigned i = 0; i < AircraftWaterReturnCount; ++i)
	{
		const AircraftWaterReturnSample sample = aircraftWaterReturnSample(i);
		expect(sample.along != sample.lateral && sample.along != sample.vertical && sample.lateral != sample.vertical,
			"return velocities use independent local component samples");
		// ReforgedAircraftWaterPlume's retail launch range for a moving Raptor.
		contacts[i] = aircraftWaterFlight(0.75f, -1.10f + 2.20f * sample.along + 70.0f / 30,
			-1.50f + 3.00f * sample.lateral, 1.55f + 2.65f * sample.vertical, -0.12f, 0.99f, 72);
		expect(contacts[i].frames && contacts[i].x > 50 && contacts[i].x < 130 && std::fabs(contacts[i].y) < 35,
			"four return patches stay in a compact forward footprint");
		if (contacts[i].frames < earliest) earliest = contacts[i].frames;
		if (contacts[i].frames > latest) latest = contacts[i].frames;
		if (sample.size < smallest) smallest = sample.size;
		if (sample.size > largest) largest = sample.size;
	}
	const float area = (contacts[1].x-contacts[0].x)*(contacts[2].y-contacts[0].y)
		- (contacts[1].y-contacts[0].y)*(contacts[2].x-contacts[0].x);
	expect(std::fabs(area) > 100, "return foam does not form ruler-straight stamps");
	expect(latest > earliest + 3 && latest-earliest < 20, "return foam arrives in staggered bursts");
	expect(largest-smallest > 0.1f && smallest >= 0.75f && largest <= 0.95f,
		"return foam size varies modestly without unbounded coverage");

	// EXRainDrop is vertical in texture space. Verify the screen-Y sign against the actual
	// PointGroup/GPU +Y quad axis, rather than treating its angle as a world-space heading.
	AircraftWaterStreak east = {}, west = {}, straight = {};
	expect(aircraftWaterStreak(2, -3, 1, 2, 60, 0, &east)
		&& aircraftWaterStreak(-2, -3, -1, 2, 60, 0, &west), "opposite projected travel has a valid rain-streak tangent");
	const float firstAngle = east.angle + east.rate;
	const float lastAngle = east.angle + east.rate * 59;
	expect(std::fabs((-std::sin(firstAngle)*2 - std::cos(firstAngle)*-3)/std::sqrt(13.0f) - 1) < 0.00001f,
		"first CPU/GPU update aligns texture +Y with the projected rising velocity");
	expect(std::fabs((-std::sin(lastAngle)*1 - std::cos(lastAngle)*2)/std::sqrt(5.0f) - 1) < 0.00001f,
		"last visible update aligns the streak with its projected falling velocity");
	expect(east.rate < 0 && west.rate > 0 && std::fabs(east.rate+west.rate) < 0.00001f,
		"opposite travel turns rain streaks in opposite screen directions");
	expect(aircraftWaterStreak(0, -2, 0, 3, 60, 0.05f, &straight) && straight.rate == 0
		&& std::fabs(straight.angle-0.05f) < 0.00001f, "vertical return keeps a vertical streak with small INI jitter");
	expect(!aircraftWaterStreak(0, 0, 0, 0, 60, 0, &straight), "zero projected motion preserves the authored fallback");
	expect(aircraftWaterStreak(0, 0, 1, 2, 60, 0, &straight) && straight.rate == 0,
		"an initially degenerate projection uses its valid descending tangent without spinning");
	float terminalX = 2, terminalY = -1, terminalZ = 3.7f;
	aircraftWaterTerminalVelocity(&terminalX, &terminalY, &terminalZ, -0.12f, 0.99f, 56);
	float referenceX = 2, referenceY = -1, referenceZ = 3.7f;
	for (unsigned frame = 0; frame < 56; ++frame)
	{ referenceX *= 0.99f; referenceY *= 0.99f; referenceZ = (referenceZ-0.12f)*0.99f; }
	expect(std::fabs(terminalX-referenceX) < 0.00001f && std::fabs(terminalY-referenceY) < 0.00001f
		&& std::fabs(terminalZ-referenceZ) < 0.0001f, "birth-only terminal tangent matches bounded ballistic integration");

	AircraftWaterRippleBuffer buffer;
	AircraftWaterRipple out[AircraftWaterRippleBuffer::Capacity + 1] = {};
	expect(buffer.copy(out, 16) == 0, "new ring buffer is empty");
	for( unsigned frame = 30; frame <= 120; ++frame )
	{
		expect(!buffer.add(event(1, AircraftWaterRotor), frame), "hovering rotors do not emit ring overlays");
		expect(!buffer.add(event(2, AircraftWaterJet), frame), "flyovers do not emit ring overlays");
		buffer.publish(frame, 30);
		expect(buffer.copy(out, 16) == 0, "sustained flight leaves the ring packet empty");
	}
	expect(buffer.add(event(3, AircraftWaterImpact), 120), "a crash emits an impact ring");
	expect(buffer.copy(out, 16) == 0, "a new impact waits for client sync");
	buffer.publish(120, 30);
	expect(buffer.copy(out, 16) == 1 && out[0].kind == AircraftWaterImpact && out[0].age == 0,
		"the crash ring starts at impact");
	buffer.add(event(1, AircraftWaterRotor), 125);
	buffer.publish(125, 30);
	expect(buffer.copy(out, 16) == 1 && out[0].x == 3 && out[0].strength == 1
		&& std::fabs(out[0].age - 1.0f/6.0f) < .00001f,
		"nearby downwash preserves the independent crash ring and its age in logic seconds");
	buffer.publish(239, 30);
	expect(buffer.copy(out, 16) == 1, "impact lasts until four logic seconds");
	buffer.publish(240, 30);
	expect(buffer.copy(out, 16) == 0, "impact expires at four logic seconds");

	buffer.reset();
	for( unsigned i = 1; i <= 16; ++i ) buffer.add(event(i, AircraftWaterImpact), 30 + i);
	buffer.add(event(17, AircraftWaterRotor), 47);
	buffer.add(event(18, AircraftWaterImpact), 47);
	buffer.publish(47, 30);
	const unsigned count = buffer.copy(out, 16);
	expect(count == 16 && !contains(out, count, 1) && !contains(out, count, 17) && contains(out, count, 18),
		"only the oldest impact is replaced when the ring buffer fills");
	out[3].x = -123;
	expect(buffer.copy(out, 3) == 3 && out[3].x == -123 && buffer.copy(nullptr, 16) == 0 && buffer.copy(out, 0) == 0,
		"copy honors null, zero and smaller destination capacities");
	buffer.publish(0, 30);
	expect(buffer.copy(out, 16) == 0, "frame rewind clears the previous match snapshot and sources");
	buffer.add(event(20, AircraftWaterImpact), 1);
	buffer.publish(1, 30);
	buffer.add(event(21, AircraftWaterImpact), 0);
	expect(buffer.copy(out, 16) == 0, "a deferred producer arriving after rewind clears stale publication");
	buffer.publish(0, 30);
	expect(buffer.copy(out, 16) == 1 && out[0].x == 21, "the first new-match impact survives publication");
	buffer.reset();
	expect(buffer.copy(out, 16) == 0, "reset immediately removes the render snapshot");
	buffer.publish(1, 30);
	expect(buffer.copy(out, 16) == 0, "reset also removes producer slots");

	// Physical rotor waves live on fixed wet world cells, independently of the
	// short-lived optical source packets and aircraft presentation ownership.
	using namespace AircraftWaterSurface;
	static Field physical;
	unsigned depthQueries=0;
	auto deepWater=[&](float,float,float) {++depthQueries;return 30.0f;};
	physical.Advance(1,30,deepWater);
	expect(physical.Published().count==0 && depthQueries==0, "idle physical water allocates and samples no terrain");
	for(unsigned frame=2;frame<=92;++frame) {
		sprayingSource(physical,7,64,64,10,70,.7f,frame);
		physical.Advance(frame,30,deepWater);
	}
	const Snapshot &wet=physical.Published();
	float minX=0,minY=0,maxX=0,maxY=0;
	expect(wet.IsDriving(7) && wet.HasBounds(10,minX,minY,maxX,maxY) && minX<64 && maxX>64,
		"published admission and world bounds identify the physical emitting rotor");
	expect(wet.SampleHeight(64,64,10)<-.05f, "a hovering rotor produces a broad signed surface depression");
	expect(wet.SampleHeight(64,64,20)==0 && !wet.HasBounds(20,minX,minY,maxX,maxY),
		"another water elevation cannot receive this field");
	const unsigned warmQueries=depthQueries;
	sprayingSource(physical,7,64,64,10,70,.7f,93);physical.Advance(93,30,deepWater);
	expect(depthQueries==warmQueries, "established pressure cells reuse cached terrain depths");
	sprayingSource(physical,7,400,64,10,70,.7f,94);physical.Advance(94,30,deepWater);
	expect(std::fabs(physical.Published().SampleHeight(64,64,10))>.03f,
		"a translating rotor leaves signed water motion at its previous world position");
	physical.StopSource(7);physical.Advance(95,30,deepWater);
	expect(!physical.Published().IsDriving(7) && physical.Published().count>0
		&& std::fabs(physical.Published().SampleHeight(64,64,10))>.02f,
		"stopping source forcing preserves its released surface wake");
	physical.Advance(300,30,deepWater);
	expect(physical.Published().count==0, "released wakes have a finite bounded lifetime even after a long frame gap");
	sprayingSource(physical,8,-64,-64,10,70,.7f,301);physical.Advance(301,30,deepWater);
	physical.Advance(0,30,deepWater);
	expect(physical.Published().count==0, "frame rewind removes old physical waves and source ownership");

	physical.Reset();
	auto dividedWater=[](float x,float,float) {return x<0 || x>32?30.0f:0.0f;};
	for(unsigned frame=1;frame<=120;++frame) {
		sprayingSource(physical,2,-48,64,10,58,.6f,frame);
		physical.Advance(frame,30,dividedWater);
	}
	expect(physical.Published().SampleHeight(16,64,10)==0
		&& physical.Published().SampleHeight(64,64,10)==0,
		"a dry bank blocks wave flux instead of painting disturbance into another water body");
	physical.Reset();depthQueries=0;
	bool shoreOpened=false;
	auto shoreline=[&](float x,float,float) {++depthQueries;return shoreOpened || x<128?30.0f:0.0f;};
	for(unsigned frame=1;frame<=4;++frame) {
		sprayingSource(physical,2,64,64,10,58,.6f,frame);
		physical.Advance(frame,30,shoreline);
	}
	const unsigned settledShoreQueries=depthQueries;
	const unsigned settledShoreTiles=physical.Published().count;
	for(unsigned frame=5;frame<=30;++frame) {
		sprayingSource(physical,2,64,64,10,58,.6f,frame);
		physical.Advance(frame,30,shoreline);
	}
	expect(depthQueries==settledShoreQueries,
		"a stationary shoreline rotor caches fully dry neighbours instead of rescanning them every tick");
	shoreOpened=true;
	sprayingSource(physical,2,64,64,10,58,.6f,64);
	physical.Advance(64,30,shoreline);
	expect(depthQueries>settledShoreQueries && depthQueries-settledShoreQueries<=8*TileSamples
		&& physical.Published().count>settledShoreTiles,
		"negative shoreline admissions recheck changed terrain on a bounded interval");
	physical.Reset();depthQueries=0;
	sprayingSource(physical,2,192,64,10,58,.6f,1);physical.Advance(1,30,shoreline);
	expect(depthQueries>0 && physical.Published().IsDriving(2),
		"map reset invalidates negative shoreline terrain admissions");

	physical.Reset();
	auto returnWater=[](float,float,float) {return 30.0f;};
	for(unsigned frame=1;frame<=30;++frame) {
		sprayingSource(physical,2,64,64,10,70,.8f,frame);
		physical.Advance(frame,30,returnWater);
	}
	for(unsigned frame=31;frame<=180;++frame) physical.Advance(frame,30,returnWater);
	static Field returningRotor;
	returningRotor=physical;
	physical.Advance(181,30,returnWater);
    // This is a fresh encounter after leaving the spray envelope. A low
    // owner resuming after suppressed puffs keeps its mature ramp above.
    const AircraftSurfacePolicy::RotorSpray reentry={2,180,180,1,64,64,10,70,.8f};
    returningRotor.BeginRotorSprays(&reentry,1,181);
    returningRotor.AddRotorSpray(reentry,181,true);
	returningRotor.Advance(181,30,returnWater);
	float reentryDifference=0;
	for(unsigned i=0;i<physical.Published().count;++i) {
		const Tile &tile=physical.Published().tiles[i];
		for(unsigned j=0;j<TileSamples;++j) {
			const float x=tile.tileX*TileWidth+(j%TileCells+.5f)*CellSpacing;
			const float y=tile.tileY*TileWidth+(j/TileCells+.5f)*CellSpacing;
			reentryDifference=std::max(reentryDifference,
				std::fabs(tile.heights[j]-returningRotor.Published().SampleHeight(x,y,tile.level)));
		}
		expect(tile.peakCell<TileSamples && tile.peakMagnitude==std::fabs(tile.heights[tile.peakCell]),
			"published tiles expose the absolute peak magnitude and its cell without rescanning vertices");
	}
	expect(reentryDifference<.001f,
		"a rotor returning to a five-second-old wake cannot resurrect its hidden unfaded state");

	// Linear signed superposition is the physical interference contract. Compare
	// the shared two-source solve against independently evolved source fields.
	static Field firstRotor, secondRotor, crossingRotors;
	auto openWater=[](float,float,float) {return 30.0f;};
	for(unsigned frame=1;frame<=90;++frame) {
		sprayingSource(firstRotor,11,48,64,10,70,.08f,frame);
		sprayingSource(secondRotor,12,80,64,10,70,.08f,frame);
		sprayingSource(crossingRotors,11,48,64,10,70,.08f,frame);
		sprayingSource(crossingRotors,12,80,64,10,70,.08f,frame);
		firstRotor.Advance(frame,30,openWater);secondRotor.Advance(frame,30,openWater);
		crossingRotors.Advance(frame,30,openWater);
	}
	for(float x:{32.0f,64.0f,96.0f}) {
		const float separate=firstRotor.Published().SampleHeight(x,64,10)+secondRotor.Published().SampleHeight(x,64,10);
		expect(std::fabs(crossingRotors.Published().SampleHeight(x,64,10)-separate)<.001f,
			"crossing rotor responses preserve signed constructive and destructive interference");
	}
	// Different depths and source phases exercise the same travelling-wave
	// contract; no assertion depends on a single chosen animation instant.
	checkSustainedRotorTrain(30,11);
	checkSustainedRotorTrain(10,2);
	checkSustainedRotorTrain(7,217);
	checkSustainedRotorTrain(5,11);
	checkSustainedRotorTrain(.75f,11);
	checkRotorFoam();
	checkAllAircraftFoam();
	checkOverflowJetFoam();
	checkJetPass(180,false);
	checkJetPass(460,true);
	checkSurfaceSampling();
	checkPhysicalWaterAdmission();

	physical.Reset();depthQueries=0;
	for(unsigned owner=1;owner<=MaxSources;++owner)
		sprayingSource(physical,owner,owner*1000.0f,0,10,70,.5f,1);
	physical.Advance(1,30,deepWater);
	expect(physical.Published().count<=MaxTiles && depthQueries<=8*TileSamples,
		"source overload has a fixed per-frame terrain admission budget");

	for(unsigned frame=2;frame<=12;++frame) {
		const unsigned previousQueries=depthQueries;
		for(unsigned owner=1;owner<=MaxSources;++owner)
			sprayingSource(physical,owner,owner*1000.0f,0,10,70,.5f,frame);
		physical.Advance(frame,30,deepWater);
		expect(depthQueries-previousQueries<=TerrainTilesPerFrame*TileSamples,
			"separated rotor admission preserves its shared terrain sampling budget");
	}
	expect(physical.Published().count==MaxTiles && physical.Published().drivingCount==MaxSources,
		"sixteen distant sustained rotors all receive physical support within the 64-tile budget");
	for(unsigned owner=1;owner<=MaxSources;++owner)
		expect(physical.Published().IsDriving(owner), "earlier rotors cannot permanently starve later owners");
	for(unsigned owner=1;owner<=MaxSources;++owner)
		sprayingSource(physical,owner,owner==1?20000.0f:owner*1000.0f,0,10,70,.5f,13);
	physical.Advance(13,30,deepWater);
	expect(physical.Published().count==MaxTiles && physical.Published().drivingCount==MaxSources
		&& physical.Published().Find(int(std::floor(20000/TileWidth)),0,0)>=0,
		"a rotor moving into new water reclaims peripheral support without losing any active source centre");

	unsigned periodicQueries=0;
	for(unsigned frame=14;frame<=150;++frame) {
		const unsigned previousQueries=depthQueries;
		for(unsigned owner=1;owner<=MaxSources;++owner)
			sprayingSource(physical,owner,owner==1?20000.0f:owner*1000.0f,0,10,70,.5f,frame);
		physical.Advance(frame,30,deepWater);
		periodicQueries+=depthQueries-previousQueries;
		expect(depthQueries-previousQueries<=TileSamples,
			"a mature full field spreads wet terrain refresh across frames without periodic scan bursts");
	}
	expect(periodicQueries>=MaxTiles*TileSamples,
		"the bounded refresh cursor revisits every wet tile in a mature field");

	physical.Reset();depthQueries=0;
	bool drained=false,bankMoved=false;
	auto changingWater=[&](float x,float,float) {
		++depthQueries;
		return drained || (bankMoved && x>=64)?0.0f:30.0f;
	};
	for(unsigned frame=1;frame<=280;++frame) {
		if(frame==121) bankMoved=true;
		if(frame==201) drained=true;
		const unsigned previousQueries=depthQueries;
		sprayingSource(physical,2,64,64,10,58,.6f,frame);
		physical.Advance(frame,30,changingWater);
		expect(depthQueries-previousQueries<=TerrainTilesPerFrame*TileSamples,
			"wet depth refresh and new admissions share one bounded terrain sampling budget");
		if(frame==120)
			expect(physical.Published().SampleSurface(100,64,10).foam>.05f,
				"the changing shoreline control starts with visibly aerated wet water");
		if(frame==200) {
			const Sample dry=physical.Published().SampleSurface(100,64,10);
			expect(physical.Published().count>0 && dry.height==0 && dry.foam==0
				&& !physical.Published().IsDriving(2),
				"cached wet tiles clear height and aeration when a bank moves through their cells");
		}
	}
	expect(physical.Published().count==0 && !physical.Published().IsDriving(2),
		"draining cached water removes its physical tiles and published source ownership");

	physical.Reset();
	auto shallowWater=[](float,float,float) {return .5f;};
	for(unsigned frame=1;frame<=120;++frame) {
		sprayingSource(physical,2,64,64,10,58,1,frame);physical.Advance(frame,30,shallowWater);
	}
	for(unsigned i=0;i<physical.Published().count;++i) for(float h:physical.Published().tiles[i].heights)
		expect(std::isfinite(h) && h>=-.22501f && h<=MaxDisplacement,
			"authored shallow wet floors retain a finite safe displacement envelope");
	physical.Reset();
	expect(physical.Published().count==0 && !physical.Published().IsDriving(2), "map reset clears the physical render snapshot");

	if( !failures ) std::puts("aircraft water ripples: all checks passed");
	return failures ? 1 : 0;
}
