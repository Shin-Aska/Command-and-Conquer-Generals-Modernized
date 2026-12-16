#ifndef __AIRCRAFTWATERSURFACE_H_
#define __AIRCRAFTWATERSURFACE_H_

#include "GameClient/AircraftJetWake.h"
#include "GameClient/AircraftWaterFoam.h"
#include "GameClient/AircraftSurfacePolicy.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// One client-side pool for wet rotor spray, jet passes and turning vessels.
// The same sixteen owners compete for pressure, terrain reads and wet tiles.
namespace AircraftWaterSurface {
constexpr unsigned TileCells = 16, TileSamples = TileCells * TileCells;
constexpr unsigned MaxTiles = 64, MaxSources = 16, HashSize = 256;
constexpr unsigned MaxDryTiles = 256;
constexpr double TerrainRecheckSeconds = 2.0;
constexpr unsigned TerrainTilesPerFrame = 8;
constexpr float CellSpacing = 8.0f, TileWidth = TileCells * CellSpacing;
constexpr float MaxDisplacement = 2.0f, Lifetime = 6.0f;
constexpr double Tick = 1.0 / 60.0;

inline unsigned Hash(int x, int y, unsigned level)
{
    return (uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ level * 83492791u) & (HashSize - 1);
}
inline float TailFade(double now, double driven)
{
    return 1-Smooth(float((now-driven-4.0)/2.0));
}

struct Sample {
    float height=0,foam=0;
    float driftX=0,driftY=0;
};

struct Drift { float x=0,y=0; };

// A moving waterline transfers momentum along its normal. The two radii are
// measured parallel and perpendicular to the hull, in world units.
struct SurfacePush {
    float x,y,level,nx,ny,along,across,speed;
    bool Valid() const {
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(level)
            && std::fabs(x)<=1000000 && std::fabs(y)<=1000000
            && along>=CellSpacing && along<=64 && across>=CellSpacing && across<=64
            && std::fabs(nx*nx+ny*ny-1)<.001f && std::fabs(speed)>.5f && std::fabs(speed)<=250;
    }
};

// A pair of opposite pushes is one turning hull, even when it straddles tiles.
// Object IDs and aircraft drawable IDs occupy different namespaces.
struct VesselTurn {
    unsigned owner=0,count=0;
    SurfacePush ends[2]={};
};
struct TurnBatch {
    VesselTurn hulls[MaxSources];
    unsigned count=0;
    bool Add(unsigned owner,const SurfacePush &p) {
        if(!p.Valid()) return false;
        unsigned i=0;
        while(i<count && hulls[i].owner!=owner) ++i;
        if(i==count) {
            if(count==MaxSources) return false;
            hulls[count++]={owner,0,{}};
        }
        auto &h=hulls[i];
        if(h.count==2 || (h.count && h.ends[0].level!=p.level)) return false;
        h.ends[h.count++]=p;
        return true;
    }
};

struct Tile {
    int tileX = 0, tileY = 0;
    float level = 0;
    unsigned levelIndex = 0;
    // Peak of the faded published samples, with a deterministic row-major tie.
    float peakMagnitude = 0;
    unsigned peakCell = 0;
    bool jetWake = false;
    float featureWidth = .55f*32.0f; // Narrowest retained driving Gaussian sigma.
    // Cell centres: (tileX*TileWidth + (x+.5)*CellSpacing, likewise y).
    float heights[TileSamples] = {};
    float foam[TileSamples] = {};
    float jetFoam[TileSamples] = {}; // analytic jet component, separate from rotor aeration
};

struct Snapshot {
    struct Bounds { float level = 0, minX = 0, minY = 0, maxX = 0, maxY = 0; };
    unsigned count = 0, levelCount = 0, drivingCount = 0;
    unsigned drivingOwners[MaxSources] = {};
    unsigned physicalSourceCount=0,physicalSourceOwners[MaxSources]={},admittedPhysicalSourceCount=0;
    unsigned physicalJetDepositCount=0,physicalJetDepositOwners[MaxSources]={};
    // Actual positive wet-cell aeration writes this client sync, including the
    // independently accumulated overflow. This is not an eligibility counter.
    unsigned foamDepositCount=0,foamDepositOwners[MaxFoamSources+MaxSources]={};
    FoamField foamSurface;
    Tile tiles[MaxTiles];
    unsigned turnSourceCount=0;
    static_assert(MaxTiles<=64,"turnTileMask must cover the published tile pool");
    std::uint64_t turnTileMask=0;
    // Only tiles reached by turning hulls carry horizontal drift.
    std::vector<Drift> drift;
    Bounds bounds[MaxTiles];
    // Entries are tile index+1; zero terminates a probe. Published once per
    // client sync, then read without object, terrain or simulation access.
    unsigned lookup[HashSize] = {};

    bool IsDriving(unsigned owner) const {
        for(unsigned i=0;i<drivingCount;++i) if(drivingOwners[i]==owner) return true;
        return false;
    }
    int Level(float level) const {
        for (unsigned i=0; i<levelCount; ++i) if (std::fabs(bounds[i].level-level)<0.25f) return int(i);
        return -1;
    }
    bool HasBounds(float level, float &minX, float &minY, float &maxX, float &maxY) const {
        if (!count) return false;
        const int i=Level(level);
        if (i<0) return false;
        minX=bounds[i].minX;
        minY=bounds[i].minY;
        maxX=bounds[i].maxX;
        maxY=bounds[i].maxY;
        return true;
    }
    bool Intersects(float level,float minX,float minY,float maxX,float maxY) const {
        float fieldMinX=0,fieldMinY=0,fieldMaxX=0,fieldMaxY=0;
        if(!HasBounds(level,fieldMinX,fieldMinY,fieldMaxX,fieldMaxY)
            || minX>fieldMaxX || maxX<fieldMinX || minY>fieldMaxY || maxY<fieldMinY)
            return false;
        // Bilinear interpolation reaches half a cell beyond each tile edge.
        // SampleHeight's level-wide bounds still clip the outermost halo.
        constexpr float halo=.5f*CellSpacing;
        for(unsigned i=0;i<count;++i) {
            const Tile &tile=tiles[i];
            if(std::fabs(tile.level-level)>=.25f) continue;
            if(minX<=(tile.tileX+1)*TileWidth+halo && maxX>=tile.tileX*TileWidth-halo
                && minY<=(tile.tileY+1)*TileWidth+halo && maxY>=tile.tileY*TileWidth-halo)
                return true;
        }
        return false;
    }
    int Find(int x, int y, unsigned levelIndex) const {
        unsigned h=Hash(x,y,levelIndex);
        for (unsigned probe=0; probe<HashSize; ++probe, h=(h+1)&(HashSize-1)) {
            if (!lookup[h]) return -1;
            const unsigned i=lookup[h]-1;
            if (tiles[i].tileX==x && tiles[i].tileY==y && tiles[i].levelIndex==levelIndex) return int(i);
        }
        return -1;
    }
    Sample Cell(unsigned i,unsigned j) const {
        const Drift d=(turnTileMask&(std::uint64_t(1)<<i)) ? drift[i*TileSamples+j] : Drift{};
        return {tiles[i].heights[j],tiles[i].foam[j],d.x,d.y};
    }
    Sample NodeSurface(int x, int y, unsigned levelIndex) const {
        const int tx=int(std::floor(float(x)/TileCells)), ty=int(std::floor(float(y)/TileCells));
        const int i=Find(tx,ty,levelIndex);
        if(i<0) return {};
        const unsigned cell=unsigned(y-ty*int(TileCells))*TileCells+unsigned(x-tx*int(TileCells));
        return Cell(i,cell);
    }
    Sample SampleSurface(float x, float y, float level) const {
        return SampleSurfaceAtLevel(x,y,Level(level));
    }
    // Resolve a planar mesh's level once, then use the same interpolation path.
    Sample SampleSurfaceAtLevel(float x, float y, int li) const {
        if(!count || !std::isfinite(x) || !std::isfinite(y) || li<0 || unsigned(li)>=levelCount) return {};
        const Bounds &bound=bounds[li];
        if(x<bound.minX || y<bound.minY || x>bound.maxX || y>bound.maxY) return {};
        const float gx=x/CellSpacing-.5f, gy=y/CellSpacing-.5f;
        const int ix=int(std::floor(gx)), iy=int(std::floor(gy));
        const float fx=gx-ix, fy=gy-iy;
        // Most bilinear cells stay inside one tile. Resolve that tile once;
        // only seams need the general four-node lookup across sparse blocks.
        const int tx=int(std::floor(float(ix)/TileCells));
        const int ty=int(std::floor(float(iy)/TileCells));
        const unsigned localX=unsigned(ix-tx*int(TileCells));
        const unsigned localY=unsigned(iy-ty*int(TileCells));
        Sample a,b,c,d;
        if(localX+1<TileCells && localY+1<TileCells) {
            const int tileIndex=Find(tx,ty,unsigned(li));
            if(tileIndex<0) return {};
            const unsigned cell=localY*TileCells+localX;
            a=Cell(tileIndex,cell);
            b=Cell(tileIndex,cell+1);
            c=Cell(tileIndex,cell+TileCells);
            d=Cell(tileIndex,cell+TileCells+1);
        } else {
            a=NodeSurface(ix,iy,unsigned(li));
            b=NodeSurface(ix+1,iy,unsigned(li));
            c=NodeSurface(ix,iy+1,unsigned(li));
            d=NodeSurface(ix+1,iy+1,unsigned(li));
        }
        // Both paths share identical interpolation arithmetic and signed results.
        // Foam never contributes to height, slope, pressure, or propagation.
        auto mix=[&](float a,float b,float c,float d){return (a+(b-a)*fx)*(1-fy)+(c+(d-c)*fx)*fy;};
        return {mix(a.height,b.height,c.height,d.height),std::clamp(mix(a.foam,b.foam,c.foam,d.foam),0.0f,1.0f),
            mix(a.driftX,b.driftX,c.driftX,d.driftX),mix(a.driftY,b.driftY,c.driftY,d.driftY)};
    }
    float SampleJetFoamAtLevel(float x,float y,int li) const {
        if(!count || !std::isfinite(x) || !std::isfinite(y) || li<0 || unsigned(li)>=levelCount) return 0;
        const auto &bound=bounds[li];
        if(x<bound.minX || x>bound.maxX || y<bound.minY || y>bound.maxY) return 0;
        const float gx=x/CellSpacing-.5f,gy=y/CellSpacing-.5f;
        const int ix=int(std::floor(gx)),iy=int(std::floor(gy));const float fx=gx-ix,fy=gy-iy;
        auto node=[&](int nx,int ny) {
            const int tx=int(std::floor(float(nx)/TileCells)),ty=int(std::floor(float(ny)/TileCells));
            const int tile=Find(tx,ty,unsigned(li));
            return tile<0 || !tiles[tile].jetWake?0:tiles[tile].jetFoam[(ny-ty*int(TileCells))*TileCells+nx-tx*int(TileCells)];
        };
        const float a=node(ix,iy),b=node(ix+1,iy),c=node(ix,iy+1),d=node(ix+1,iy+1);
        return (a+(b-a)*fx)*(1-fy)+(c+(d-c)*fx)*fy;
    }
    float SampleHeight(float x, float y, float level) const {
        return SampleSurface(x,y,level).height;
    }
    void Clear() {
        turnSourceCount=0;turnTileMask=0;
        count=levelCount=drivingCount=foamDepositCount=physicalSourceCount=physicalJetDepositCount=admittedPhysicalSourceCount=0;
        std::fill(lookup,lookup+HashSize,0u);
    }
};

class Field {
public:
    Field() { Reset(); }
    void Reset() {
        for(auto &t:m_tiles) t.active=false;
        for(auto &s:m_sources) s.active=false;
        for(auto &empty:m_dryTiles) empty.valid=false;
        m_nextDryTile=m_nextDepthTile=0;
        m_snapshot.Clear();
        m_snapshot.drift.clear();
        m_current.clear();
        m_pendingTurns.count=0;
        m_snapshot.foamSurface.Reset();
        m_hasTime=m_hasFrame=m_hadSources=false;
        m_neighboursDirty=true;
        m_time=m_observed=0;
        m_nextSource=m_firstWake=m_wakeCount=m_rotorDriveCount=0;
    }
    // Render reports the most recent measured waterline once per picture.
    // Only the next client sync may consume it. Repeated draws cannot stack
    // impulses or mutate the surface currently being read by the renderer.
    void QueueTurns(unsigned frame,const TurnBatch &batch) {
        if(!batch.count) return;
        m_pendingTurns=batch;
        m_turnFrame=frame;
    }
    bool HasTurnWork() const {return m_pendingTurns.count || !m_current.empty();}
    void StopSource(unsigned owner) {
        m_snapshot.foamSurface.StopSource(owner);
        for(auto &s:m_sources) if(s.active && !s.turn.count && s.owner==owner) s.active=false;
    }
    // Ordinary submissions are fixed-wing passes only. Rotor pressure and foam
    // both originate from an admitted wet spray event.
    void AddSource(unsigned owner,float x,float y,float level,float radius,float strength,unsigned frame,JetPass jet={}) {
        BeginFrame(frame);
        if(jet.speed>0) SubmitSource(owner,x,y,level,radius,strength,frame,jet);
    }
    // Call before any new sources compete. Continuous spraying owners keep
    // their slots; quiet owners release them before this frame's jets/rotors.
    void BeginRotorSprays(const AircraftSurfacePolicy::RotorSpray *sprays,unsigned count,unsigned frame,const bool *valid=nullptr) {
        BeginFrame(frame);
        m_snapshot.foamSurface.BeginRotorFrame(frame,sprays,count,valid);
        for(auto &source:m_sources) if(source.active && source.Rotor() && source.frame!=frame) {
            bool present=false;
            for(unsigned i=0;i<count;++i) present|=(!valid || valid[i]) && sprays[i].owner==source.owner && sprays[i].frame<frame
                && AircraftSurfacePolicy::ValidRotorSpray(sprays[i]);
            if(!present) source.active=false;
        }
    }
private:
    void SubmitSource(unsigned owner,float x,float y,float level,float radius,float strength,unsigned frame,
        JetPass jet={}) {
        BeginFrame(frame);
        if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(level)||!std::isfinite(radius)||!std::isfinite(strength)
            || std::fabs(x)>1000000 || std::fabs(y)>1000000 || radius<=0 || strength<=0) return;
        if(jet.speed!=0 && (!(jet.speed>0) || !std::isfinite(jet.speed) || !std::isfinite(jet.boom)
            || !std::isfinite(jet.forwardX) || !std::isfinite(jet.forwardY)
            || !(jet.length>0 && jet.length<=TileWidth))) return;
        Source *slot=Claim(owner,false);
        if(jet.speed>0 && !slot) m_snapshot.foamSurface.AddSource(owner,x,y,level,radius,strength,frame,jet);
        if(!slot) return; // Existing sources retain fair ownership under overload.
        if(jet.speed>0) slot->restorePhase=false;
        slot->x=x;
        slot->y=y;
        slot->level=level;
        slot->radius=jet.speed>0 ? std::clamp(radius,9.0f,25.0f) : std::clamp(radius,32.0f,112.0f);
        slot->strength=std::clamp(strength,0.0f,1.0f);
        slot->jet=jet;
    }
public:
    void AddRotorSpray(const AircraftSurfacePolicy::RotorSpray &spray,unsigned frame,bool confirmedWet=false) {
        BeginFrame(frame);
        if(spray.frame>=frame || !AircraftSurfacePolicy::ValidRotorSpray(spray)) return;
        RegisterRotorSpray(spray,frame,confirmedWet);
        m_snapshot.foamSurface.AddRotorSpray(spray,frame,confirmedWet);
    }
private:
    void RegisterRotorSpray(const AircraftSurfacePolicy::RotorSpray &spray,unsigned frame,bool confirmedWet) {
        SubmitSource(spray.owner,spray.x,spray.y,spray.level,spray.radius,spray.strength,frame);
        for(auto &source:m_sources) if(source.active && source.frame==frame && source.owner==spray.owner && source.Rotor()) {
            if(source.firstFrame!=spray.firstFrame) {
                source.restorePhase=true;
                source.wavePhase=std::fmod(float(source.owner%997)*.371f,6.283185307f);
            }
            source.firstFrame=spray.firstFrame;source.confirmedWet=confirmedWet;
            for(unsigned i=0;i<m_rotorDriveCount;++i)
                if(m_rotorDrives[i].spray.owner==spray.owner && m_rotorDrives[i].spray.frame==spray.frame) return;
            if(m_rotorDriveCount==MaxRotorDrives) return;
            // Keep each owner's subtick intervals adjacent for one foam union.
            unsigned at=m_rotorDriveCount;
            for(unsigned i=0;i<m_rotorDriveCount;++i) if(m_rotorDrives[i].spray.owner==spray.owner) at=i+1;
            for(unsigned i=m_rotorDriveCount;i>at;--i) m_rotorDrives[i]=m_rotorDrives[i-1];
            m_rotorDrives[at]=RotorDrive{};
            m_rotorDrives[at].spray=spray;
            ++m_rotorDriveCount;
            return;
        }
    }
public:
    // Only planar polygon water consumes physical rotor downwash.
    template<class Water> void AddSource(unsigned owner,float x,float y,float level,float radius,float strength,
        unsigned frame,const Water *water) {
        if(!water || !water->m_polygon || water->m_polygon->isRiver()) {
            BeginFrame(frame);
            StopSource(owner);
            return;
        }
        AddSource(owner,x,y,level,radius,strength,frame);
    }
    // Depth(x,y,level) returns positive depth only for this actual wet water
    // level. Terrain is sampled on admission and bounded refresh, never inside
    // the wave solver.
    template<class Depth> void Advance(unsigned frame,float fps,Depth depth) {
        BeginFrame(frame);
        if(!(fps>0) || !std::isfinite(fps)) return;
        const double now=double(frame)/fps;
        m_foamFps=fps;
        if(!m_hasTime) {
            m_time=now-1.0/fps;
            m_observed=m_time;
            m_hasTime=true;
            for(auto &s:m_sources) if(s.active) s.birth=m_time;
        }
        if(now<=m_observed) return;
        m_snapshot.foamSurface.PrepareRotorSprays(frame,depth);
        for(auto &source:m_sources) {
            if(source.active && source.frame!=frame) source.active=false;
            if(source.active && source.Rotor() && !source.confirmedWet) {
                const float wet=depth(source.x,source.y,source.level);
                if(!(wet>0) || !std::isfinite(wet)) {
                    source.active=false;
                }
            }
        }
        // Jets which ended this frame may have held a reservation during the
        // rotor prepass. Fill those now, without preempting continuing sources.
        bool freeSlot=false;
        for(const auto &source:m_sources) freeSlot|=!source.active;
        if(freeSlot) m_snapshot.foamSurface.ForEachRotorSpray(frame,[&](const auto &spray) {RegisterRotorSpray(spray,frame,true);});
        // Refill slots released during aircraft validation, without taking
        // a continuing owner's slot. Overflow boats already have path foam.
        for(unsigned i=0;i<m_pendingTurns.count;++i) {
            const auto &h=m_pendingTurns.hulls[i];
            if(auto *slot=Claim(h.owner,true)) slot->turn=h;
        }
        m_pendingTurns.count=0;
        bool anySource=false;
        for(const auto &source:m_sources) anySource|=source.active;
        while(m_wakeCount && now-m_wakes[m_firstWake].end>=JetWave::Lifetime) {
            m_firstWake=(m_firstWake+1)%MaxWakes;
            --m_wakeCount;
        }
        if(!anySource && !m_snapshot.count && !m_wakeCount && !m_rotorDriveCount) {
            m_snapshot.Clear();
            m_current.clear();
            m_snapshot.drift.clear();
            m_snapshot.foamSurface.Advance(frame,fps,depth,[](unsigned) {return false;});
            m_snapshot.foamDepositCount=m_snapshot.foamSurface.depositCount;
            std::copy(m_snapshot.foamSurface.depositOwners,
                m_snapshot.foamSurface.depositOwners+m_snapshot.foamDepositCount,m_snapshot.foamDepositOwners);
            // The final jet front may round to zero before its storage expires.
            if(m_hadSources) {
                for(auto &t:m_tiles) t.active=false;
                m_neighboursDirty=true;
            }
            m_hadSources=false;
            m_time=m_observed=now;
            return;
        }
        m_hadSources=true;
        for(auto &source:m_sources) {
            source.admitted=source.deposited=false;
            source.wetEnds=0;
            // A receipt-reserved physical owner keeps the original startup
            // terrain budget instead of also allocating sparse depth tiles.
            source.sprayPhysical=source.active && source.Rotor();
        }
        PrepareTiles(now,depth);
        bool turns=false;
        for(const auto &t:m_tiles) turns|=t.active && now-t.turnDriven<Lifetime;
        if(turns && m_current.empty()) {
            m_current.resize(MaxTiles*TileSamples);
            m_snapshot.drift.resize(MaxTiles*TileSamples);
        } else if(!turns && !m_current.empty()) {
            m_current.clear();
            m_snapshot.drift.clear();
        }
        for(auto &source:m_sources) if(source.active && source.Rotor()) {
            if(source.firstFrame) source.birth=double(source.firstFrame-1)/fps;
            if(source.restorePhase) {
                float phase=0,speed=0,radius=0;double at=0,birth=0;
                if(m_snapshot.foamSurface.RotorPhase(source.owner,phase,speed,radius,at,birth)) {
                    if(!source.firstFrame) source.birth=birth;
                    source.wavePhase=std::fmod(phase+float(std::max(0.0,m_time-at))*6.2142857f*speed/radius,6.283185307f);
                } else {
                    source.wavePhase=std::fmod(source.wavePhase+float(std::max(0.0,m_time-source.birth))*6.2142857f
                        *source.waveSpeed/source.radius,6.283185307f);
                }
                source.restorePhase=false;
            }
        }
        for(unsigned i=0;i<m_rotorDriveCount;++i) {
            auto &drive=m_rotorDrives[i];
            if(drive.prepared) continue;
            drive.prepared=true;
            for(auto &source:m_sources) if(source.active && source.owner==drive.spray.owner && source.admitted && source.Rotor()) {
                drive.admitted=true;drive.birth=source.birth;drive.phase=source.wavePhase;drive.speed=source.waveSpeed;
                source.sprayPhysical=true;
                break;
            }
        }
        // Long unseen gaps decay existing water rather than inventing a path or
        // replaying unbounded forcing from the newest aircraft position.
        if(now-m_observed>0.20) {
            const float decay=std::exp(float(-2.0*(now-m_observed)));
            const float foamDecay=std::exp(float(-(now-m_observed)/.65));
            for(auto &tile:m_tiles) {
                if(!tile.active) continue;
                for(unsigned j=0;j<TileSamples;++j) {
                    tile.height[j]*=decay;
                    tile.velocity[j]*=decay;
                    tile.foam[j]*=foamDecay;
                    if(!m_current.empty()) CurrentAt(tile,j).Fade(decay);
                }
            }
            m_time=now-Tick;
        }
        for(Source &s:m_sources) if(s.admitted && s.jet.speed>0) RecordJetPass(s,now);
        // Jet fronts are analytic. Rotor and hull pressure share one set of substeps.
        bool solve=false;
        for(const Block &t:m_tiles) solve|=t.active && t.pressureWaves;
        if(solve) {
            // Depth values may refresh without changing tile adjacency. Rebuild
            // only after admissions, reclamation, or removal changes the pool.
            if(m_neighboursDirty) RebuildNeighbours();
        } else m_time=now;
        unsigned steps=0;
        while(m_time+Tick<=now+1e-9 && steps<12) {
            Step(float(m_time+Tick));
            m_time+=Tick;
            ++steps;
        }
        m_observed=now;
        unsigned keep=0;
        for(unsigned i=0;i<m_rotorDriveCount;++i) {
            const auto &drive=m_rotorDrives[i];
            if(drive.admitted) m_snapshot.foamSurface.RememberRotorPhase(drive.spray.owner,drive.phase,drive.speed,drive.spray.radius,m_time);
            if(drive.admitted && (double(drive.spray.frame)+1)/fps>m_time+1e-9) m_rotorDrives[keep++]=drive;
        }
        m_rotorDriveCount=keep;
        for(const auto &source:m_sources) if(source.active && source.admitted && source.Rotor())
            m_snapshot.foamSurface.RememberRotorPhase(source.owner,source.wavePhase,source.waveSpeed,source.radius,m_time);
        for(auto &t:m_tiles) if(t.active && now-t.driven>=(t.pressureWaves?Lifetime:JetWave::Lifetime+.25f)) {
            t.active=false;
            m_neighboursDirty=true;
        }
        Publish(now);
        // A physical jet slot without wet-tile admission has not recorded its
        // measured pass. Preserve that piece in foam-only history instead.
        for(const auto &source:m_sources) if(source.active && source.jet.speed>0 && !source.admitted)
            m_snapshot.foamSurface.AddSource(source.owner,source.x,source.y,source.level,source.radius,source.strength,frame,source.jet);
        m_snapshot.foamSurface.Advance(frame,fps,depth,[&](unsigned owner) {
            for(const auto &source:m_sources) if(source.active && !source.turn.count && source.owner==owner) return source.Rotor()?source.sprayPhysical:source.admitted;
            return false;
        });
        for(unsigned i=0;i<m_snapshot.foamSurface.depositCount;++i)
            m_snapshot.foamDepositOwners[m_snapshot.foamDepositCount++]=m_snapshot.foamSurface.depositOwners[i];
    }
    const Snapshot &Published() const {return m_snapshot;}

private:
    // The pool also fits unmerged turns at the maximum supported 30 logic Hz.
    static constexpr unsigned MaxWakes=MaxSources*66;
    static constexpr unsigned MaxRotorDrives=MaxSources*16;
    struct RotorDrive {
        AircraftSurfacePolicy::RotorSpray spray;
        bool prepared=false,admitted=false;
        float phase=0,speed=28;
        double birth=0;
    };
    RotorDrive m_rotorDrives[MaxRotorDrives];
    unsigned m_rotorDriveCount=0;
    struct Source {
        bool active=false,admitted=false,deposited=false;
        VesselTurn turn;
        unsigned wetEnds=0;
        bool Rotor() const {return !turn.count && jet.speed==0;}
        bool sprayPhysical=false;
        bool restorePhase=false,confirmedWet=false;
        unsigned firstFrame=0;
        unsigned owner=0,frame=0;
        float x=0,y=0,level=0,radius=0,strength=0;
        float waveSpeed=28.0f,wavePhase=0;
        JetPass jet;
        unsigned lastWake=MaxWakes;
        double birth=0;
    };
    Source *Claim(unsigned owner,bool vessel) {
        Source *empty=nullptr;
        for(auto &s:m_sources) {
            if(s.active && s.owner==owner && bool(s.turn.count)==vessel) {
                s.frame=m_frame;
                return &s;
            }
            if(!s.active && !empty) empty=&s;
        }
        if(!empty) return nullptr;
        *empty=Source{};
        empty->active=true;
        empty->owner=owner;
        empty->frame=m_frame;
        empty->birth=m_hasTime?m_observed:0;
        empty->restorePhase=!vessel;
        empty->wavePhase=std::fmod(float(owner%997)*.371f,6.283185307f);
        return empty;
    }
    struct Block {
        bool active=false,pressureWaves=false,allWet=false;
        int x=0,y=0;
        float level=0,featureWidth=.55f*112.0f;
        double driven=0,checked=0,turnDriven=-Lifetime;
        int neighbour[4]={-1,-1,-1,-1};
        float height[TileSamples]={},velocity[TileSamples]={},depth[TileSamples]={};
        float pressure[TileSamples]={},nextHeight[TileSamples]={},nextVelocity[TileSamples]={};
        float foam[TileSamples]={},foamDrive[TileSamples]={};
        // Depth changes only on admission or bounded terrain refresh. Reuse
        // its drag factor without changing the solver arithmetic.
        float shallowDrag[TileSamples]={};
    };
    // The height solver tracks divergence. Retain the horizontal momentum
    // as well, so incident wave crests follow the moving water after a turn.
    struct Current {
        Drift velocity,offset;
        void Fade(float k) {velocity.x*=k;velocity.y*=k;offset.x*=k;offset.y*=k;}
    };
    std::vector<Current> m_current;
    Current &CurrentAt(const Block &t,unsigned j) {return m_current[(&t-m_tiles)*TileSamples+j];}
    struct DryTile {
        bool valid=false;
        int x=0,y=0;
        float level=0;
        double checked=0;
    };
    JetWave m_wakes[MaxWakes];
    JetWave::Bounds m_wakeBounds[MaxWakes];
    unsigned m_firstWake=0,m_wakeCount=0;
    Block m_tiles[MaxTiles];
    Source m_sources[MaxSources];
    TurnBatch m_pendingTurns;
    unsigned m_turnFrame=0;
    DryTile m_dryTiles[MaxDryTiles];
    unsigned m_nextDryTile=0,m_nextDepthTile=0;
    Snapshot m_snapshot;
    bool m_hasTime=false,m_hasFrame=false,m_hadSources=false,m_neighboursDirty=true;
    unsigned m_frame=0,m_nextSource=0;
    double m_time=0,m_observed=0;
    float m_foamFps=30;
    void BeginFrame(unsigned frame) {
        if(m_hasFrame && frame==m_frame) return;
        if(m_hasFrame && frame<m_frame) Reset();
        // A missing picture or a time jump cannot replay the old sweep.
        if(frame-m_turnFrame!=1) m_pendingTurns.count=0;
        for(auto &s:m_sources) if(s.active && s.turn.count) {
            s.active=false;
            for(unsigned i=0;i<m_pendingTurns.count;++i) if(m_pendingTurns.hulls[i].owner==s.owner) {
                s.active=true;s.frame=frame;
                break;
            }
        }
        m_frame=frame;
        m_hasFrame=true;
    }
    int Find(int x,int y,float level) const {
        for(unsigned i=0;i<MaxTiles;++i) if(m_tiles[i].active && m_tiles[i].x==x && m_tiles[i].y==y
            && std::fabs(m_tiles[i].level-level)<.25f) return int(i);
        return -1;
    }
    // Negative admissions have separate bounded storage: dry shore neighbours
    // neither occupy simulation tiles nor trigger a full terrain scan every tick.
    // Recheck after two seconds to admit changed water/terrain without requiring
    // a terrain revision API. Reset/rewind invalidate both wet and dry caches.
    bool KnownDry(int x,int y,float level,double now) const {
        for(const auto &empty:m_dryTiles) {
            if(empty.valid && empty.x==x && empty.y==y && std::fabs(empty.level-level)<.25f
                && now-empty.checked<TerrainRecheckSeconds)
                return true;
        }
        return false;
    }
    void RememberDry(int x,int y,float level,double now) {
        DryTile *slot=nullptr;
        for(auto &empty:m_dryTiles) {
            if(empty.valid && empty.x==x && empty.y==y && std::fabs(empty.level-level)<.25f) {
                slot=&empty;
                break;
            }
            if(!slot && (!empty.valid || now-empty.checked>=TerrainRecheckSeconds))
                slot=&empty;
        }
        if(!slot) {
            slot=&m_dryTiles[m_nextDryTile];
            m_nextDryTile=(m_nextDryTile+1)%MaxDryTiles;
        }
        *slot={true,x,y,level,now};
    }
    template<class Depth> void RefreshDepth(Block &t,double now,Depth depth) {
        bool wet=false;
        t.allWet=true;
        for(unsigned j=0;j<TileSamples;++j) {
            const float d=depth(t.x*TileWidth+(j%TileCells+.5f)*CellSpacing,t.y*TileWidth+(j/TileCells+.5f)*CellSpacing,t.level);
            t.depth[j]=std::isfinite(d)&&d>.15f?std::min(d,10000.0f):0;
            wet|=t.depth[j]>0;
            t.allWet&=t.depth[j]>0;
            t.shallowDrag[j]=.54f*(1-Smooth((t.depth[j]-.75f)/2.25f));
            const float floor=-std::min(MaxDisplacement,.45f*t.depth[j]);
            if(t.depth[j]<=0) t.height[j]=t.velocity[j]=t.foam[j]=0;
            else if(t.height[j]<floor) {t.height[j]=floor;t.velocity[j]=0;}
        }
        t.checked=now;
        if(t.active!=wet) m_neighboursDirty=true;
        t.active=wet;
        if(!wet) RememberDry(t.x,t.y,t.level,now);
    }
    bool SourceCentre(const Block &t) const {
        auto matches=[&](float x,float y,float level) {
            return int(std::floor(x/TileWidth))==t.x && int(std::floor(y/TileWidth))==t.y
                && std::fabs(level-t.level)<.25f;
        };
        for(const auto &s:m_sources) if(s.active) {
            if(!s.turn.count && matches(s.x,s.y,s.level)) return true;
            for(unsigned i=0;i<s.turn.count;++i) {
                const auto &p=s.turn.ends[i];
                if(matches(p.x,p.y,p.level)) return true;
            }
        }
        return false;
    }
    template<class Depth> int Admit(int x,int y,float level,double now,Depth depth,bool centre) {
        int slot=-1;
        for(unsigned i=0;i<MaxTiles;++i) if(!m_tiles[i].active) {slot=int(i);break;}
        // Reclaim peripheral water for a new centre without evicting another
        // source's centre, including both ends of an unvisited hull.
        if(slot<0 && centre) {
            for(unsigned i=0;i<MaxTiles;++i)
                if(!SourceCentre(m_tiles[i]) && (slot<0 || m_tiles[i].driven<m_tiles[slot].driven)) slot=int(i);
        }
        if(slot<0) return -1;
        Block candidate;
        candidate.x=x;
        candidate.y=y;
        candidate.level=level;
        candidate.driven=now;
        RefreshDepth(candidate,now,depth);
        // Failed wet admissions must not erase the retained outgoing wake.
        if(!candidate.active) return -1;
        m_tiles[slot]=candidate;
        if(!m_current.empty()) std::fill_n(&CurrentAt(m_tiles[slot],0),TileSamples,Current{});
        m_neighboursDirty=true;
        return slot;
    }
    void Renew(Block &tile,double now,bool turning) {
        // Old published tails already include their finite-lifetime envelope.
        // Bake that envelope into both state variables before renewing support,
        // so a returning rotor cannot resurrect the hidden unfaded field.
        const float fade=TailFade(now,tile.driven);
        if(fade<1) {
            for(unsigned j=0;j<TileSamples;++j) {
                tile.height[j]*=fade;
                tile.velocity[j]*=fade;
                tile.foam[j]*=fade;
            }
        }
        tile.driven=now;
        // An aircraft can keep this tile alive after its last turn has faded.
        // Renew the current on its own clock so an old bend cannot reappear.
        if(turning && tile.turnDriven!=now) {
            const float currentFade=TailFade(now,tile.turnDriven);
            if(currentFade<1 && !m_current.empty())
                for(unsigned j=0;j<TileSamples;++j) CurrentAt(tile,j).Fade(currentFade);
            tile.turnDriven=now;
        }
    }
    void RebuildNeighbours() {
        for(auto &t:m_tiles) if(t.active) {
            t.neighbour[0]=Find(t.x-1,t.y,t.level);
            t.neighbour[1]=Find(t.x+1,t.y,t.level);
            t.neighbour[2]=Find(t.x,t.y-1,t.level);
            t.neighbour[3]=Find(t.x,t.y+1,t.level);
        }
        m_neighboursDirty=false;
    }
    Block *Neighbour(Block &tile,unsigned cell,unsigned direction,int &index) {
        const unsigned x=cell%TileCells;
        const unsigned y=cell/TileCells;
        index=int(cell);
        bool crossesTile=false;
        switch(direction) {
            case 0:
                crossesTile=x==0;
                index+=crossesTile?int(TileCells)-1:-1;
                break;
            case 1:
                crossesTile=x+1==TileCells;
                index+=crossesTile?1-int(TileCells):1;
                break;
            case 2:
                crossesTile=y==0;
                index+=crossesTile?int(TileSamples-TileCells):-int(TileCells);
                break;
            default:
                crossesTile=y+1==TileCells;
                index+=crossesTile?int(TileCells)-int(TileSamples):int(TileCells);
                break;
        }
        if(!crossesTile) return &tile;
        const int neighbour=tile.neighbour[direction];
        return neighbour<0?nullptr:&m_tiles[neighbour];
    }
    bool SprayIntersects(const Block &tile,const RotorDrive &drive,float time) const {
        const auto &spray=drive.spray;
        const float reach=2.6f*.55f*spray.radius;
        return drive.admitted && std::fabs(spray.level-tile.level)<.25f
            && spray.x+reach>=tile.x*TileWidth && spray.x-reach<=(tile.x+1)*TileWidth
            && spray.y+reach>=tile.y*TileWidth && spray.y-reach<=(tile.y+1)*TileWidth
            && AircraftSurfacePolicy::RotorSprayShare(spray,double(time)-Tick,time,m_foamFps)>0;
    }
    void RasterizeRotorDrive(Block &tile,const RotorDrive &drive,float time,float *ownerFoam) {
        if(!SprayIntersects(tile,drive,time)) return;
        const auto &spray=drive.spray;
        const float share=AircraftSurfacePolicy::RotorSprayShare(spray,double(time)-Tick,time,m_foamFps);
        const float sigma=.55f*spray.radius,reach=2.6f*sigma,phase=float(spray.owner%997)*.371f;
        const float foamRamp=Smooth(float((time-drive.birth)/.35));
        const float amplitude=28.0f*28.0f*spray.strength*Smooth(float((time-drive.birth)/.65));
        const int x0=std::max(0,int(std::ceil((spray.x-reach-tile.x*TileWidth)/CellSpacing-.5f)));
        const int x1=std::min(int(TileCells)-1,int(std::floor((spray.x+reach-tile.x*TileWidth)/CellSpacing-.5f)));
        const int y0=std::max(0,int(std::ceil((spray.y-reach-tile.y*TileWidth)/CellSpacing-.5f)));
        const int y1=std::min(int(TileCells)-1,int(std::floor((spray.y+reach-tile.y*TileWidth)/CellSpacing-.5f)));
        bool deposited=false;
        for(int y=y0;y<=y1;++y) for(int x=x0;x<=x1;++x) {
            const unsigned cell=y*TileCells+x;
            if(tile.depth[cell]<=0) continue;
            const float dx=tile.x*TileWidth+(x+.5f)*CellSpacing-spray.x;
            const float dy=tile.y*TileWidth+(y+.5f)*CellSpacing-spray.y;
            const float q=(dx*dx+dy*dy)/(sigma*sigma);
            if(q>=6.76f) continue;
            const float edge=1-Smooth((q-4)/2.76f);
            const float uneven=1+.30f*std::sin(.055f*dx+.039f*dy+.37f*time+phase);
            const float shallow=std::min(1.0f,40.0f*tile.depth[cell]/(28.0f*28.0f))*std::min(1.0f,.35f*tile.depth[cell]);
            const float gaussian=std::exp(-q),annulusQ=(q-1.5f)/1.1f;
            const float outflow=.6f*q*std::exp(-annulusQ*annulusQ)*std::sin(drive.phase-2.0f*q);
            const float shape=gaussian*(1.15f-.8f*q)+outflow;
            tile.pressure[cell]+=amplitude*shallow*shape*edge*uneven*share;
            const float coverage=AircraftSurfacePolicy::RotorFoamCoverage(dx,dy,spray.radius,spray.strength,phase,
                foamRamp,time,tile.depth[cell])*share;
            if(ownerFoam) ownerFoam[cell]+=coverage;
            else tile.foamDrive[cell]+=(1-tile.foamDrive[cell])*coverage;
            deposited|=coverage>1.0f/255;
        }
        if(deposited) for(auto &source:m_sources) if(source.active && source.owner==spray.owner && source.Rotor()) {
            source.deposited=true;break;
        }
    }

    template<class Depth> void PrepareTiles(double now,Depth depth) {
        unsigned terrainTiles=0;
        // Refresh at most one wet tile per frame, before new admissions. A
        // rotating cursor prevents starvation when a full field's refresh cycle
        // takes longer than the minimum age; no periodic 64-tile terrain spike.
        for(unsigned n=0;n<MaxTiles;++n) {
            const unsigned i=(m_nextDepthTile+n)%MaxTiles;
            Block &t=m_tiles[i];
            if(!t.active || now-t.checked<TerrainRecheckSeconds) continue;
            ++terrainTiles;
            RefreshDepth(t,now,depth);
            m_nextDepthTile=(i+1)%MaxTiles;
            break;
        }
        // Admit source centres before spending the remaining tiles on neighbours.
        for(unsigned pass=0;pass<2;++pass) {
            const int ring=int(pass);
            for(int dy=-ring;dy<=ring;++dy) {
                for(int dx=-ring;dx<=ring;++dx) {
                    if(ring && !dx && !dy) continue;
                    // Give each source one neighbour before the next offset.
                    // Sixteen separated rotors share support rather than a few
                    // sources retaining every surrounding tile indefinitely.
                    for(unsigned n=0;n<MaxSources;++n) {
                        const unsigned index=(m_nextSource+n)%MaxSources;
                        Source &s=m_sources[index];
                        if(!s.active) continue;
                        for(unsigned end=0;end<std::max(1u,s.turn.count);++end) {
                            const auto *p=s.turn.count?&s.turn.ends[end]:nullptr;
                            const float x=p?p->x:s.x,y=p?p->y:s.y,level=p?p->level:s.level;
                            const int tx=int(std::floor(x/TileWidth)),ty=int(std::floor(y/TileWidth));
                            int i=Find(tx+dx,ty+dy,level);
                            if(i<0 && terrainTiles<TerrainTilesPerFrame && !KnownDry(tx+dx,ty+dy,level,now)) {
                                ++terrainTiles;
                                i=Admit(tx+dx,ty+dy,level,now,depth,!pass);
                            }
                            if(i<0) continue;
                            auto &tile=m_tiles[i];
                            Renew(tile,now,p!=nullptr);
                            if(s.jet.speed==0) tile.pressureWaves=true;
                            const float width=p ? std::min(p->along,p->across)
                                : (s.jet.speed>0 ? 1.2f*CellSpacing : .55f*s.radius);
                            tile.featureWidth=std::min(tile.featureWidth,width);
                            if(pass) continue;
                            const unsigned ix=unsigned(std::clamp(int((x-tx*TileWidth)/CellSpacing),0,int(TileCells)-1));
                            const unsigned iy=unsigned(std::clamp(int((y-ty*TileWidth)/CellSpacing),0,int(TileCells)-1));
                            const float sourceDepth=tile.depth[iy*TileCells+ix];
                            if(sourceDepth<=.15f) continue;
                            s.admitted=true;
                            if(p) s.wetEnds|=1u<<end;
                            else s.waveSpeed=std::sqrt(std::min(28.0f*28.0f,40.0f*sourceDepth));
                        }
                    }
                }
            }
        }
        m_nextSource=(m_nextSource+1)%MaxSources;
    }
    // Apply the divergence of the sideways push once per shared wet face. A
    // rising shoulder has an equal drawdown behind it, even across tile seams.
    // Banks block the transfer. Once the hull stops only the free waves remain.
    void PushWater(const SurfacePush &p) {
        // Project the three-sigma ellipse onto each grid axis, with a cell of
        // padding for the two staggered faces. Skip the rest of each tile.
        const auto reach=[](float a,float b) {
            return 3*std::sqrt(a*a+b*b)+CellSpacing;
        };
        const float rx=reach(p.ny*p.along,p.nx*p.across),ry=reach(p.nx*p.along,p.ny*p.across);
        // Quadratic at low speed, then proportional to the distance swept.
        // Fast pivots should not pin a wave to the height limiter.
        const float force=p.speed*std::min(2.0f,.10f*std::fabs(p.speed))/CellSpacing;
        for(auto &t:m_tiles) {
            if(!t.active || std::fabs(t.level-p.level)>=.25f) continue;
            const float x0=t.x*TileWidth-p.x,y0=t.y*TileWidth-p.y;
            if(x0>rx || x0+TileWidth< -rx || y0>ry || y0+TileWidth< -ry) continue;
            const int left=std::max(0,int(std::floor((-rx-x0)/CellSpacing)));
            const int right=std::min(int(TileCells),int(std::ceil((rx-x0)/CellSpacing)));
            const int bottom=std::max(0,int(std::floor((-ry-y0)/CellSpacing)));
            const int top=std::min(int(TileCells),int(std::ceil((ry-y0)/CellSpacing)));
            for(int iy=bottom;iy<top;++iy) for(int ix=left;ix<right;++ix) {
                const unsigned j=iy*TileCells+ix;
                if(t.depth[j]<=0) continue;
                const float x=x0+(ix+.5f)*CellSpacing;
                const float y=y0+(iy+.5f)*CellSpacing;
                for(unsigned dir:{1u,3u}) {
                    const float normal=dir==1?p.nx:p.ny;
                    if(normal==0) continue;
                    const float dx=x+(dir==1?.5f*CellSpacing:0),dy=y+(dir==3?.5f*CellSpacing:0);
                    const float along=(dx*p.ny-dy*p.nx)/p.along,across=(dx*p.nx+dy*p.ny)/p.across;
                    const float r2=along*along+across*across;
                    if(r2>=9) continue;
                    int k;
                    Block *other=Neighbour(t,j,dir,k);
                    if(!other || other->depth[k]<=0) continue;
                    const float wet=Smooth(std::min(t.depth[j],other->depth[k])*.25f);
                    const float flux=force*normal*std::exp(-.5f*r2)*wet;
                    t.nextVelocity[j]-=flux;
                    other->nextVelocity[k]+=flux;
                    // Same wet-face transport as the height source. Each
                    // adjacent cell averages this face with its opposite.
                    const float impulse=.5f*float(Tick)*flux*CellSpacing/std::max(1.f,std::min(t.depth[j],other->depth[k]));
                    auto &a=CurrentAt(t,j).velocity,&b=CurrentAt(*other,k).velocity;
                    if(dir==1) {a.x+=impulse;b.x+=impulse;}
                    else {a.y+=impulse;b.y+=impulse;}
                }
            }
        }
    }
    void Step(float time) {
        // c*dt/dx = .0584, well inside the 2-D explicit stability limit.
        constexpr float speed2=28.0f*28.0f, invCell2=1.0f/(CellSpacing*CellSpacing);
        // Carry the narrowest driving scale with wave energy into neighbouring
        // retained tiles. This affects renderer density only, never the solver.
        for(auto &tile:m_tiles) if(tile.active)
            for(int neighbour:tile.neighbour) if(neighbour>=0)
                tile.featureWidth=std::min(tile.featureWidth,m_tiles[neighbour].featureWidth);
        // The pressure train has wavelength approximately one rotor radius.
        // Integrate its phase rather than multiplying absolute time by speed:
        // crossing a depth boundary must change period without a phase jump.
        for(auto &source:m_sources) {
            if(!source.active || !source.admitted || !source.Rotor()) continue;
            source.wavePhase+=float(Tick)*6.2142857f*source.waveSpeed/source.radius;
            if(source.wavePhase>=6.283185307f) source.wavePhase-=6.283185307f;
        }
        for(unsigned i=0;i<m_rotorDriveCount;++i) {
            auto &drive=m_rotorDrives[i];
            if(!drive.admitted) continue;
            drive.phase+=float(Tick)*6.2142857f*drive.speed/drive.spray.radius;
            if(drive.phase>=6.283185307f) drive.phase-=6.283185307f;
        }
        // Evaluate compact pressure once for every wet cell before applying
        // any flux, so all neighbours read the same forcing time.
        for(auto &t:m_tiles) {
            if(!t.active) continue;
            std::fill(t.pressure,t.pressure+TileSamples,0.0f);
            std::fill(t.foamDrive,t.foamDrive+TileSamples,0.0f);
            for(unsigned first=0;first<m_rotorDriveCount;) {
                unsigned last=first+1;
                while(last<m_rotorDriveCount && m_rotorDrives[last].spray.owner==m_rotorDrives[first].spray.owner) ++last;
                if(last==first+1) RasterizeRotorDrive(t,m_rotorDrives[first],time,nullptr);
                else {
                    bool intersects=false;
                    for(unsigned i=first;i<last;++i) intersects|=SprayIntersects(t,m_rotorDrives[i],time);
                    if(intersects) {
                        float ownerFoam[TileSamples]={};
                        for(unsigned i=first;i<last;++i) RasterizeRotorDrive(t,m_rotorDrives[i],time,ownerFoam);
                        for(unsigned j=0;j<TileSamples;++j) t.foamDrive[j]+=(1-t.foamDrive[j])*std::min(1.0f,ownerFoam[j]);
                    }
                }
                first=last;
            }
        }
        if(!m_current.empty()) {
            // nextVelocity is scratch until the integration pass below.
            for(auto &t:m_tiles) if(t.active) std::fill_n(t.nextVelocity,TileSamples,0.0f);
            for(const auto &s:m_sources) if(s.active && s.wetEnds)
                for(unsigned i=0;i<s.turn.count;++i) if(s.wetEnds&(1u<<i)) PushWater(s.turn.ends[i]);
        }
        for(auto &t:m_tiles) {
            if(!t.active) continue;
            const bool drift=!m_current.empty() && time-t.turnDriven<Lifetime;
            // Boundary damping depends only on this tile's neighbours and row
            // or column, not on the cell state. Reuse its 16 edge distances.
            float spongeX[TileCells]={},spongeY[TileCells]={};
            for(unsigned i=0;i<TileCells;++i) {
                if(t.neighbour[0]<0) spongeX[i]+=Smooth((4.0f-i)/4.0f);
                if(t.neighbour[1]<0) spongeX[i]+=Smooth((float(i)-11.0f)/4.0f);
                if(t.neighbour[2]<0) spongeY[i]+=Smooth((4.0f-i)/4.0f);
                if(t.neighbour[3]<0) spongeY[i]+=Smooth((float(i)-11.0f)/4.0f);
            }
            for(unsigned j=0;j<TileSamples;++j) {
                if(t.depth[j]<=0) {
                    t.nextHeight[j]=t.nextVelocity[j]=0;
                    t.foam[j]=0;
                    if(!m_current.empty()) CurrentAt(t,j)={};
                    continue;
                }
                constexpr float foamBuildDenominator=.25f+float(Tick);
                constexpr float foamDecayDenominator=.65f+float(Tick);
                const float foamDenominator=t.foamDrive[j]>t.foam[j]?foamBuildDenominator:foamDecayDenominator;
                t.foam[j]+=(t.foamDrive[j]-t.foam[j])*float(Tick)/foamDenominator;
                const unsigned x=j%TileCells,y=j/TileCells;
                float acceleration=m_current.empty()?0:t.nextVelocity[j];
                Drift downhill;
                unsigned banks=0;
                for(unsigned dir=0;dir<4;++dir) {
                    int ni=0;
                    const Block *n=Neighbour(t,j,dir,ni);
                    if(!n) continue;
                    if(n->depth[ni]<=0) {
                        // Zero normal flux reflects the wave; bank drag below
                        // absorbs part of its returning energy.
                        ++banks;
                        continue;
                    }
                    const float c2=std::min(speed2,40.0f*std::min(t.depth[j],n->depth[ni]));
                    acceleration+=(c2*(n->height[ni]-t.height[j])+n->pressure[ni]-t.pressure[j])*invCell2;
                    if(drift) {
                        const float delta=(dir&1?1.f:-1.f)*(t.height[j]-n->height[ni]);
                        (dir<2?downhill.x:downhill.y)+=delta;
                    }
                }
                // An unallocated outer boundary absorbs outgoing energy. Spread the
                // sponge over four cells so sparse-budget edges do not act as banks.
                const float sponge=spongeX[x]+spongeY[y];
                // Open water carries several outgoing crests. Drag rises
                // only in truly shallow water; banks and sparse-domain edges
                // retain their separate energy losses.
                const float shallowDrag=t.shallowDrag[j];
                const float damping=.18f+shallowDrag+1.4f*banks+8.0f*sponge;
                if(drift) {
                    Current &c=CurrentAt(t,j);
                    // Shallow-water acceleration -g grad(height), with the
                    // same depth cap as c^2 above. Mix away residual drift
                    // instead of leaving the wave texture permanently bent.
                    const float g=std::min(40.f,speed2/t.depth[j])/(2*CellSpacing);
                    const float dt=float(Tick),drag=1/(1+dt*(damping+.75f));
                    c.velocity.x=(c.velocity.x+dt*g*downhill.x)*drag;
                    c.velocity.y=(c.velocity.y+dt*g*downhill.y)*drag;
                    c.offset.x=(c.offset.x+dt*c.velocity.x)/(1+dt*.65f);
                    c.offset.y=(c.offset.y+dt*c.velocity.y)/(1+dt*.65f);
                }
                float velocity=(t.velocity[j]+float(Tick)*acceleration)/(1+float(Tick)*damping);
                const float limit=std::min(MaxDisplacement,.45f*t.depth[j]);
                const float proposed=t.height[j]+float(Tick)*velocity;
                const float height=std::clamp(proposed,-limit,MaxDisplacement);
                if(height!=proposed) velocity=0;
                if(height!=0) t.pressureWaves=true;
                t.nextHeight[j]=height;
                t.nextVelocity[j]=velocity;
            }
        }
        // Commit together: iteration order must not alter interference.
        for(auto &t:m_tiles) {
            if(!t.active) continue;
            std::copy(t.nextHeight,t.nextHeight+TileSamples,t.height);
            std::copy(t.nextVelocity,t.nextVelocity+TileSamples,t.velocity);
        }
    }
    void RecordJetPass(Source &s,double now) {
        const JetPass &p=s.jet;
        if(s.lastWake<MaxWakes) {
            JetWave &last=m_wakes[s.lastWake];
            // Shared predicate preserves the exact original telescoping path.
            const JetWave next={s.x,s.y,s.level,s.radius,s.strength,p,now,s.owner};
            if(last.CanExtend(next)) {
                last.x=s.x;last.y=s.y;last.end=now;
                last.pass.length+=p.length;
                return;
            }
        }
        if(m_wakeCount==MaxWakes) {
            m_firstWake=(m_firstWake+1)%MaxWakes;
            --m_wakeCount;
        }
        s.lastWake=(m_firstWake+m_wakeCount++)%MaxWakes;
        m_wakes[s.lastWake]={s.x,s.y,s.level,s.radius,s.strength,p,now,s.owner};
    }
    bool OpenJetPath(const Block &tile,const JetWave &w) const {
        if(!tile.allWet) return false;
        const int headX=int(std::floor(w.x/TileWidth)),headY=int(std::floor(w.y/TileWidth));
        const int tailX=int(std::floor((w.x-w.pass.forwardX*w.pass.length)/TileWidth));
        const int tailY=int(std::floor((w.y-w.pass.forwardY*w.pass.length)/TileWidth));
        // All possible receiver-to-track rays are inside this small rectangle.
        for(int y=std::min({headY,tailY,tile.y});y<=std::max({headY,tailY,tile.y});++y)
            for(int x=std::min({headX,tailX,tile.x});x<=std::max({headX,tailX,tile.x});++x) {
                if(x==tile.x && y==tile.y) continue;
                const int i=Find(x,y,tile.level);
                if(i<0 || !m_tiles[i].allWet) return false;
            }
        return true;
    }
    bool WetJetPath(const Block &tile,float x,float y,float sourceX,float sourceY) const {
        if(tile.allWet && int(std::floor(sourceX/TileWidth))==tile.x && int(std::floor(sourceY/TileWidth))==tile.y)
            return true;
        const float dx=sourceX-x,dy=sourceY-y;
        const int steps=int(std::ceil(std::max(std::abs(dx),std::abs(dy))/(.75f*CellSpacing)));
        const Block *at=&tile;
        for(int i=1;i<=steps;++i) {
            const float ratio=float(i)/steps;
            const int gx=int(std::floor((x+dx*ratio)/CellSpacing)),gy=int(std::floor((y+dy*ratio)/CellSpacing));
            const int tx=int(std::floor(float(gx)/TileCells)),ty=int(std::floor(float(gy)/TileCells));
            if(at->x!=tx || at->y!=ty) {
                const int found=Find(tx,ty,tile.level);
                if(found<0) return false;
                at=&m_tiles[found];
            }
            if(at->depth[(gy-ty*int(TileCells))*int(TileCells)+gx-tx*int(TileCells)]<=0) return false;
        }
        return true;
    }
    void AddJetWaves(const Block &t,Tile &out,double now) {
        const float x0=t.x*TileWidth+.5f*CellSpacing,y0=t.y*TileWidth+.5f*CellSpacing;
        for(unsigned n=0;n<m_wakeCount;++n) {
            const unsigned index=(m_firstWake+n)%MaxWakes;
            const JetWave &w=m_wakes[index];
            if(std::fabs(w.level-t.level)>=.25f) continue;
            const float age=float(now-w.end);
            if(age>=JetWave::Lifetime) continue;
            const auto &area=m_wakeBounds[index];
            if(area.maxX<x0 || area.maxY<y0 || area.minX>x0+TileWidth || area.minY>y0+TileWidth) continue;
            const int xBegin=std::max(0,int(std::ceil((area.minX-x0)/CellSpacing)));
            const int yBegin=std::max(0,int(std::ceil((area.minY-y0)/CellSpacing)));
            const int xEnd=std::min(int(TileCells)-1,int(std::floor((area.maxX-x0)/CellSpacing)));
            const int yEnd=std::min(int(TileCells)-1,int(std::floor((area.maxY-y0)/CellSpacing)));
            const bool open=OpenJetPath(t,w);
            bool marked=false;
            for(int j=yBegin;j<=yEnd;++j) for(int i=xBegin;i<=xEnd;++i) {
                const unsigned cell=j*TileCells+i;
                if(t.depth[cell]<=0) continue;
                const float x=x0+i*CellSpacing,y=y0+j*CellSpacing,dx=x-w.x,dy=y-w.y;
                const auto wave=w.At(dx,dy,age);
                if(wave.height==0 && wave.foam==0) continue;
                const float along=std::clamp(dx*w.pass.forwardX+dy*w.pass.forwardY,-w.pass.length,0.0f);
                if(!open && !WetJetPath(t,x,y,w.x+along*w.pass.forwardX,w.y+along*w.pass.forwardY)) continue;
                out.jetWake=true;
                const float wet=Smooth(t.depth[cell]/4);
                out.heights[cell]+=wave.height*wet;
                out.foam[cell]+=wave.foam*wet;
                if(!marked && wave.foam*wet>1.0f/255) {
                    for(auto &source:m_sources) if(source.active && source.admitted && source.jet.speed>0 && source.owner==w.owner) {
                        source.deposited=true;break;
                    }
                    marked=true;
                }
            }
        }
    }
    void Publish(double now) {
        m_snapshot.Clear();
        for(unsigned n=0;n<m_wakeCount;++n) {
            const unsigned i=(m_firstWake+n)%MaxWakes;
            m_wakeBounds[i]=m_wakes[i].Extent(float(now-m_wakes[i].end));
        }
        for(const auto &source:m_sources) {
            if(source.active && source.turn.count) ++m_snapshot.turnSourceCount;
            if(source.active) m_snapshot.physicalSourceOwners[m_snapshot.physicalSourceCount++]=source.owner;
            if(source.active && source.admitted) ++m_snapshot.admittedPhysicalSourceCount;
            if(source.active && source.admitted && source.Rotor())
                m_snapshot.drivingOwners[m_snapshot.drivingCount++]=source.owner;
            if(source.active && source.deposited)
                m_snapshot.foamDepositOwners[m_snapshot.foamDepositCount++]=source.owner;
        }
        for(const auto &t:m_tiles) {
            if(!t.active) continue;
            const float fade=TailFade(now,t.driven);
            if(fade<=0)continue;
            Tile &out=m_snapshot.tiles[m_snapshot.count];
            out.jetWake=false;
            if(m_wakeCount) {
                std::fill(out.heights,out.heights+TileSamples,0.0f);
                std::fill(out.foam,out.foam+TileSamples,0.0f);
                AddJetWaves(t,out,now);
            }
            if(!out.jetWake && !t.pressureWaves) continue;
            int li=m_snapshot.Level(t.level);
            if(li<0) {
                if(m_snapshot.levelCount==MaxTiles)continue;
                li=int(m_snapshot.levelCount++);
                m_snapshot.bounds[li]={t.level,t.x*TileWidth,t.y*TileWidth,(t.x+1)*TileWidth,(t.y+1)*TileWidth};
            } else {
                auto &bounds=m_snapshot.bounds[li];
                bounds.minX=std::min(bounds.minX,t.x*TileWidth);
                bounds.minY=std::min(bounds.minY,t.y*TileWidth);
                bounds.maxX=std::max(bounds.maxX,(t.x+1)*TileWidth);
                bounds.maxY=std::max(bounds.maxY,(t.y+1)*TileWidth);
            }
            out.tileX=t.x;
            out.tileY=t.y;
            out.level=t.level;
            out.levelIndex=unsigned(li);
            out.peakMagnitude=0;
            out.peakCell=0;
            out.featureWidth=t.featureWidth;
            const float driftFade=m_current.empty()?0:TailFade(now,t.turnDriven);
            if(driftFade>0) m_snapshot.turnTileMask|=std::uint64_t(1)<<m_snapshot.count;
            for(unsigned j=0;j<TileSamples;++j) {
                const float height=t.height[j]*fade,foam=t.foam[j]*fade;
                if(driftFade>0) {
                    const Drift d=CurrentAt(t,j).offset;
                    // Smoothly bound phase travel to less than half a grid
                    // cell. Opposite pushes cannot invert a shared edge.
                    constexpr float limit=.45f*CellSpacing;
                    const float k=driftFade/std::sqrt(1+(d.x*d.x+d.y*d.y)/(limit*limit));
                    m_snapshot.drift[m_snapshot.count*TileSamples+j]={d.x*k,d.y*k};
                }
                if(out.jetWake) out.jetFoam[j]=std::clamp(out.foam[j],0.0f,1.0f);
                out.heights[j]=out.jetWake ? std::clamp(height+out.heights[j],-std::min(MaxDisplacement,.45f*t.depth[j]),MaxDisplacement) : height;
                out.foam[j]=std::clamp(foam+(out.jetWake?out.foam[j]:0.0f),0.0f,1.0f);
                const float magnitude=std::fabs(out.heights[j]);
                if(magnitude>out.peakMagnitude) {
                    out.peakMagnitude=magnitude;
                    out.peakCell=j;
                }
            }
            unsigned h=Hash(t.x,t.y,unsigned(li));
            while(m_snapshot.lookup[h]) h=(h+1)&(HashSize-1);
            m_snapshot.lookup[h]=++m_snapshot.count;
        }
        for(const auto &source:m_sources) if(source.active && source.jet.speed>0 && source.deposited) {
            m_snapshot.physicalJetDepositOwners[m_snapshot.physicalJetDepositCount++]=source.owner;
            m_snapshot.foamDepositOwners[m_snapshot.foamDepositCount++]=source.owner;
        }
    }
};
}
#endif
