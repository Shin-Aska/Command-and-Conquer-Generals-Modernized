// Flood Physics is a client of the dam's render mesh. The wave guide owns
// damage and toppling, including on maps supplied by mods.
#include "Common/ThingTemplate.h"
#include "Common/ThingFactory.h"
#include "Common/GlobalData.h"
#include "Common/Xfer.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableInfo.h"
#include "GameClient/ObserverCamera.h"
#include "GameClient/WaterInteractions.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/WaterGridMotion.h"
#include "GameLogic/PartitionManager.h"
#include "Platform/WaterFloodDrift.h"
#include "W3DDevice/GameClient/FloodPhysics.h"
#include "W3DDevice/GameClient/FoliagePlacement.h"
#include "W3DDevice/GameClient/W3DGameClient.h"
#include "W3DDevice/GameClient/W3DTreeBuffer.h"
#include "W3DDevice/GameClient/Module/W3DModelDraw.h"
#include "W3DDevice/GameClient/W3DAssetManager.h"
#include "W3DDevice/GameClient/W3DDisplay.h"
#include "W3DDevice/GameClient/W3DScene.h"
#include "WW3D2/hlod.h"
#include "WW3D2/hanim.h"
#include "WW3D2/scene.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>

namespace FloodPhysics {
using namespace WaterFlood;
namespace {
constexpr unsigned MaxActive=192, MaxTrees=128, MaxSwept=4096, MaxDebris=48;

bool trace() {
    static const bool active=[]{
        const char *value=std::getenv("ZH_FLOOD_TRACE");
        return value && *value=='1';
    }();
    return active;
}

struct Release {
    void operator()(RenderObjClass *model) const {
        if(model->Peek_Scene()) model->Remove();
        model->Release_Ref();
    }
};

struct Piece {
    Drift motion,previous;
    Matrix3D pose{true};
    int created=0;
    bool visible=false;
    // A batched tree uses the original atlas. Standalone models use a
    // scene-only instance, never a new Object or Drawable.
    AsciiString type;
    int moduleIndex=0;
    float scale=1,orientation=0;
    Vector3 centre{0,0,0};
    UnsignedByte fragmentModel=0;
    bool prone=false;
    std::unique_ptr<RenderObjClass,Release> copy;
    bool pending() const { return motion.spin==0; }
};

struct State {
    int tick=-1,observer=-1;
    bool rebind=false;
    std::map<unsigned,Piece> pieces;
    // A building can shed several pieces, none of which owns a drawable.
    std::map<std::pair<unsigned,unsigned>,Piece> debris;
    std::set<unsigned> swept;

    bool roomForTree() const {
        // Reserve room for wrecks. An arriving group of units does not count
        // towards the tree quota on a densely planted bank.
        if(pieces.size()<MaxTrees) return true;
        return pieces.size()<MaxActive && std::count_if(pieces.begin(),pieces.end(),
            [](const auto &piece){return piece.second.motion.tree();})<MaxTrees;
    }
};
State state;

bool enabled() {
    return WaterInteractions::enabled() && TheGlobalData->m_floodPhysics;
}
bool clearAt(Vec p) {
    const Coord3D at={p.x,p.y,0.f};
    return ThePartitionManager && ThePartitionManager->getShroudStatusForPlayer(
        TheObserverCamera.getShroudPlayerIndex(),&at)==CELLSHROUD_CLEAR;
}

// Resolve the same draw module from the active mod after loading. Never
// request an arbitrary model file from a save or instantiate the unit again.
const ModelConditionInfo *remnantModel(const Piece &p,bool &prone) {
    const auto *type=TheThingFactory ? TheThingFactory->findTemplate(p.type,FALSE) : nullptr;
    if(!type) return nullptr;
    const auto &modules=type->getDrawModuleInfo();
    if(p.moduleIndex<0 || p.moduleIndex>=modules.getCount()) return nullptr;
    const auto *data=modules.getNthData(p.moduleIndex);
    const auto *draw=data ? data->getAsW3DModelDrawModuleData() : nullptr;
    if(!draw) return nullptr;
    ModelConditionFlags flags;
    const auto *base=draw->findBestInfo(flags);
    if(p.motion.tree()) return base;
    flags.set(p.motion.kind==Cargo::Vehicle ? MODELCONDITION_REALLY_DAMAGED : MODELCONDITION_DYING);
    const auto *damaged=draw->findBestInfo(flags);
    if(!damaged || damaged->m_modelName.isEmpty() || damaged->m_modelName.compareNoCase("None")==0)
        return base;
    prone=p.motion.kind==Cargo::Infantry && damaged!=base && !damaged->m_animations.empty();
    return damaged;
}

bool createCopy(Piece &p,unsigned id) {
    if(!W3DDisplay::m_assetManager || !W3DDisplay::m_3DScene) return false;
    const auto *art=remnantModel(p,p.prone);
    if(!art || art->m_modelName.isEmpty()) return false;
    // The muted house paint and damaged mesh distinguish an inert hull from
    // a live unit at game zoom. Keep gun flashes off at every model LOD.
    const int paint=p.motion.tree()?0:0x544e42;
    auto *copy=W3DDisplay::m_assetManager->Create_Render_Obj(art->m_modelName.str(),p.scale,paint);
    if(!copy) return false;
    p.copy.reset(copy);
    applyStaticModelVisibility(copy,art);
    copy->Set_Collision_Type(0);
    copy->Set_User_Data(nullptr,true);
    if(!art->m_animations.empty() && copy->Class_ID()==RenderObjClass::CLASSID_HLOD) {
        const auto &name=art->m_animations[id%art->m_animations.size()].getName();
        HAnimClass *anim=W3DDisplay::m_assetManager->Get_HAnim(name.str());
        if(anim && anim->Get_Num_Frames()>0)
            copy->Set_Animation(anim,p.prone ? float(anim->Get_Num_Frames()-1) : 0.f);
        else p.prone=false;
        REF_PTR_RELEASE(anim);
    } else p.prone=false;
    static_cast<SimpleSceneClass *>(W3DDisplay::m_3DScene)->Add_Render_Object(copy);
    return true;
}

void createFragment(Piece &p,Fragment fragment) {
    if(!W3DDisplay::m_assetManager || !W3DDisplay::m_3DScene) return;
    // Use loose props from the stock collapse effects, including for houses
    // that only switch their model to rubble. Lay standing slabs on a face.
    const unsigned variant=fragment.seed()>>29;
    const char *name=nullptr;
    if(p.fragmentModel) {
        const auto &model=WaterInteractions::CollapseArt::models[p.fragmentModel];
        name=model.name;
        if(model.upright) p.orientation=1.57079633f;
    } else switch(fragment.slot) {
        case 0:
            if(variant<3) {name="PMLumber"; p.scale=variant==1 ? .92f : .76f;}
            else if(variant<5) name="PMCrates01";
            else if(variant==5) {name="PMBarrel"; p.orientation=1.57079633f;}
            else {name="ABPwrPlant_d07"; p.orientation=1.57079633f; p.scale=2.1f;}
            break;
        case 1:
            if(variant<2) name="CVGeneric_X03";
            else {name=variant<5?"ABPwrPlant_d03":"ABPwrPlant_d05"; p.orientation=1.57079633f;}
            break;
        case 2: name=variant<4?"CVGeneric_X01":"CVGeneric_X02"; break;
        case 3:
            if((Fragment{fragment.source,0}.seed()>>29)>=6) name="PMLumber";
            else {name="ABPwrPlant_d07"; p.orientation=1.57079633f; p.scale=1.8f;}
            break;
        default: return;
    }
    p.type=name;
    auto *copy=W3DDisplay::m_assetManager->Create_Render_Obj(name,p.scale,0);
    if(!copy) return;
    p.copy.reset(copy);
    AABoxClass bounds;
    copy->Get_Obj_Space_Bounding_Box(bounds);
    p.centre=bounds.Center;
    copy->Set_Collision_Type(0);
    copy->Set_User_Data(nullptr,true);
    static_cast<SimpleSceneClass *>(W3DDisplay::m_3DScene)->Add_Render_Object(copy);
    if(trace()) std::fprintf(stderr,"flood-debris: tick=%d source=%u slot=%u model=%s x=%.1f y=%.1f ocl=%u\n",
        state.tick,fragment.source,fragment.slot,name,p.motion.at.x,p.motion.at.y,unsigned(p.fragmentModel));
}

void place(Piece &p,Field &field,const WaterGridMotion::MeshPoint *mesh) {
    const auto &now=p.motion,&prev=p.previous;
    const float a=TheSmoothMotionActive ? sat(TheSmoothMotionAlpha) : 1.f;
    Drift m=now;
    m.age=mix(prev.age,now.age,a);
    m.heading=mix(prev.heading,now.heading,a);
    const Vec xy=prev.at+(now.at-prev.at)*a;
    const float phase=m.age*3.1f+7.f*m.spin;
    const float roll=std::sin(phase),pitch=std::sin(phase*.73f+1.6f);
    const float fall=m.fall(),sink=m.sink();
    float z=mix(prev.z,now.z,a);
    auto &mat=p.pose;
    mat.Make_Identity();
    mat.Rotate_Z(m.heading);
    if(m.tree()) {
        // Tip the crown downstream about the foot. A batched tree already
        // includes its authored azimuth in the local vertex coordinates.
        // Support the trunk at two points so a long palm follows the
        // roller under its crown instead of teetering above the water.
        const float length=.78f*m.extent;
        const Vec tip=xy+Vec{std::cos(m.heading),std::sin(m.heading)}*length;
        const auto crown=field.current(tip,mesh);
        const float slope=crown.wet() ? std::clamp((crown.z-z)/length,-.20f,.20f) : 0.f;
        mat.Rotate_Y(fall*(1.535f-slope+.058f*pitch+.13f*sink));
        mat.Rotate_Z(p.orientation-m.heading+fall*(.34f*roll+m.spin*m.age*.4f));
        z+=fall*(.48f*roll-.75f)-sink*(.65f*m.extent+3.f);
    } else if(m.kind==Cargo::Vehicle) {
        // Lighter chassis are carried farther. Heavier wrecks ship water,
        // list and dive nose first, without changing the underlying hull.
        mat.Rotate_Y(fall*(.19f*pitch+.12f)+.72f*sink);
        mat.Rotate_X(fall*(.23f*roll+m.spin*.43f)+m.spin*sink);
        z+=fall*(.74f*roll-m.extent*(.21f+.12f*m.weight()))-sink*(m.extent*1.6f+4.f);
    } else if(m.debris()) {
        mat.Rotate_Y(.12f*pitch+sink*.62f);
        mat.Rotate_X(.19f*roll+m.spin*(.3f+.77f*sink));
        mat.Rotate_Y(p.orientation);
        z+=.12f+.32f*roll-sink*(m.extent+2.f);
    } else if(p.prone) {
        mat.Rotate_Y(.14f*pitch);
        mat.Rotate_X(.24f*roll);
        z+=.45f*roll-.8f-sink*(m.extent+2.f);
    } else {
        mat.Rotate_Y(fall*(1.54f+.08f*pitch));
        mat.Rotate_Z(fall*(roll*.63f+1.38f));
        z+=fall*(.36f*roll-.2f)-sink*(m.extent+2.f);
    }
    Vector3 position(xy.x,xy.y,z);
    if(m.debris()) position-=mat.Rotate_Vector(p.centre);
    mat.Set_Translation(position);
    p.visible=clearAt(xy) && (!m.debris() || field.current(xy,mesh).wet());
    if(p.visible && fall>0 && sink<.7f) {
        const float strength=fall*sat(1.f-1.42f*sink);
        if(m.tree()) {
            const auto up=mat.Get_Z_Vector();
            const Vec tip=xy+Vec{up.X,up.Y}*(.76f*m.extent);
            if(clearAt(tip)) field.contact(tip,m.velocity,m.extent*.27f,.58f*strength);
            field.contact(xy,m.velocity,(std::min)(8.f,m.extent*.5f),.32f*strength);
        } else if(m.kind==Cargo::Vehicle) {
            field.contact(xy,m.velocity,m.extent*1.52f,.85f*strength);
        } else if(m.debris()) {
            field.contact(xy,m.velocity,m.extent,.38f*strength);
        } else {
            field.contact(xy,m.velocity,7.f,.28f*strength);
        }
    }
    if(p.copy) {
        p.copy->Set_Hidden(!p.visible);
        p.copy->Set_Transform(mat);
    }
}

void capture(Drawable *draw,const Coord3D &at,float heading) {
    if(!enabled() || !TheGameLogic || !draw || draw->isDrawableEffectivelyHidden() ||
       draw->getStealthLook()==STEALTHLOOK_INVISIBLE || !clearAt({at.x,at.y}) ||
       state.pieces.size()>=MaxActive || state.swept.size()>=MaxSwept) return;
    const unsigned id=draw->getID();
    if(id==INVALID_DRAWABLE_ID || !draw->getTemplate() || draw->getTemplate()->getName().isEmpty() ||
       draw->getTemplate()->getName().getLength()>255 ||
       !(draw->getScale()>0 && draw->getScale()<=100) || state.pieces.count(id) || state.swept.count(id)) return;
    const Cargo kind=draw->isKindOf(KINDOF_INFANTRY) ? Cargo::Infantry :
                     draw->isKindOf(KINDOF_VEHICLE) ? Cargo::Vehicle : Cargo::Tree;
    if(kind==Cargo::Tree && !state.roomForTree()) return;
    const auto &modules=draw->getTemplate()->getDrawModuleInfo();
    for(DrawModule **dm=draw->getDrawModulesNonDirty(); *dm; ++dm) {
        auto *di=(*dm)->getObjectDrawInterface();
        if(!di) continue;
        auto *model=static_cast<W3DModelDraw *>(di)->getRenderObject();
        if(!model || model->Is_Hidden()) continue;
        int index=0;
        for(;index<modules.getCount();++index) {
            const auto *data=modules.getNthData(index);
            if(data && data->getModuleTagNameKey()==(*dm)->getModuleTagNameKey() &&
               data->getAsW3DModelDrawModuleData()) break;
        }
        if(index==modules.getCount() || index>4096) continue;
        const auto &box=model->Get_Bounding_Box();
        // Standalone tree props have already passed the ToppleUpdate or
        // shrub check in WaterInteractions::flooded.
        if(kind==Cargo::Tree && !FoliagePlacement::floodCanLift(
            draw->getTemplate()->getName().str(),true,2*box.Extent.Z)) continue;
        const auto &geometry=draw->getTemplate()->getTemplateGeometryInfo();
        const float radius=geometry.getMajorRadius()*draw->getScale();
        auto &p=state.pieces[id];
        p.created=int(TheGameLogic->getFrame());
        p.type=draw->getTemplate()->getName();
        p.moduleIndex=index;
        p.scale=draw->getScale();
        p.orientation=heading;
        p.motion.kind=kind;
        p.motion.at={at.x,at.y};
        p.motion.z=at.z;
        p.motion.heading=heading;
        p.motion.extent=std::clamp(kind==Cargo::Tree ? 2*box.Extent.Z :
            kind==Cargo::Vehicle ? radius : box.Extent.Z,2.f,150.f);
        if(trace()) std::fprintf(stderr,"flood-request: tick=%d id=%u kind=%u type=%s x=%.1f y=%.1f z=%.1f size=%.1f\n",
            p.created,id,unsigned(kind),p.type.str(),at.x,at.y,at.z,p.motion.extent);
        break;
    }
}
} // namespace

void clear() { state={}; }
bool empty() { return state.pieces.empty() && state.swept.empty() && state.debris.empty(); }
bool masksSource(unsigned id) {
    if(state.swept.count(id)) return true;
    const auto i=state.pieces.find(id);
    return i!=state.pieces.end() && i->second.copy!=nullptr;
}
bool replaces(RenderObjClass *model) {
    if(empty()) return false;
    const auto *info=static_cast<DrawableInfo *>(model->Get_User_Data());
    return info && info->m_drawable && masksSource(info->m_drawable->getID());
}
const Matrix3D *treePose(unsigned id) {
    const auto i=state.pieces.find(id);
    return i==state.pieces.end() ? nullptr : &i->second.pose;
}

#if ZH_VULKAN_WATER
TreeState tree(const Surface &water,unsigned id,float x,float y,float z,float extent) {
    if(state.swept.count(id)) return TreeState::Gone;
    const auto i=state.pieces.find(id);
    if(i!=state.pieces.end())
        return i->second.visible ? TreeState::Floating : TreeState::Gone;
    if(state.pieces.size()>=MaxActive || state.swept.size()>=MaxSwept) return TreeState::Standing;
    const auto c=water.field->current({x,y},water.mesh);
    if(!Drift::catches(c,z,Cargo::Tree) || !clearAt({x,y}) || !state.roomForTree()) return TreeState::Standing;
    auto &p=state.pieces[id];
    p.created=state.tick;
    auto &m=p.motion;
    m.at={x,y};m.z=z;
    m.extent=(std::min)(extent,150.f);
    m.release(c,id);
    p.previous=m;
    place(p,*water.field,water.mesh);
    if(trace()) std::fprintf(stderr,"flood-tree: tick=%d id=%u x=%.1f y=%.1f z=%.1f h=%.1f vx=%.1f vy=%.1f\n",
        state.tick,id,x,y,z,extent,c.velocity.x,c.velocity.y);
    return TreeState::Floating;
}

static void stepDebris(const Surface &water,float dt) {
    const auto sample=[&](Vec p){return water.field->current(p,water.mesh);};
    const auto &frame=WaterInteractions::published();
    for(unsigned i=0;i<frame.foamCount && state.debris.size()<MaxDebris;++i) {
        const auto &c=frame.foam[i];
        if(!c.source) continue;
        for(unsigned slot=0;slot<Fragment::count(c.radius) && state.debris.size()<MaxDebris;++slot) {
            const auto key=std::make_pair(c.source,slot);
            if(state.debris.count(key)) continue;
            const Fragment fragment{c.source,slot};
            const Vec at=fragment.site({c.base.x,c.base.y},c.radius);
            Drift m;
            if(!fragment.launch(m,at,c.base.z,sample(at)) || !clearAt(at)) continue;
            auto &p=state.debris[key];
            p.motion=p.previous=m;
            p.created=state.tick;
            p.fragmentModel=c.art.forSlot(slot);
        }
    }
    for(auto i=state.debris.begin();i!=state.debris.end();) {
        auto &p=i->second;
        auto &m=p.motion;
        if(dt>0 && p.created<state.tick) {
            p.previous=m;
            m.advance(dt,sample);
        }
        if(m.done()) {
            i=state.debris.erase(i);
            continue;
        }
        const auto [source,slot]=i->first;
        if(p.type.isEmpty()) createFragment(p,{source,slot});
        if(p.copy) place(p,*water.field,water.mesh);
        if(trace() && dt>0 && state.tick%30==0)
            std::fprintf(stderr,"flood-debris-pose: tick=%d source=%u slot=%u x=%.1f y=%.1f z=%.1f age=%.2f visible=%d\n",
                state.tick,source,slot,m.at.x,m.at.y,m.z,m.age,int(p.visible));
        ++i;
    }
}

void step(const Surface &water,W3DTreeBuffer *trees) {
    if(!trees || !TheGameLogic) return;
    const bool active=enabled();
    if(!active && empty()) return;
    const int viewer=TheObserverCamera.getShroudPlayerIndex();
    const int now=int(TheGameLogic->getFrame());
    const float rate=LOGICFRAMES_PER_GAME_SECOND_REAL;
    if(!active || (state.observer>=0 && state.observer!=viewer) || now<state.tick) {
        if(!empty()) trees->stepFloodTrees({});
        clear();
        return;
    }
    // A restored mesh may precede the dam and its first published flow.
    if(!water.field || !water.field->flowing()) {
        if(!state.rebind || now-state.tick>rate*9.f) state.debris.clear();
        // A missing receiver must not leave captured models frozen on a mod
        // map that disables its grid. Allow a short gap while rebinding a save.
        if(!state.pieces.empty() && std::all_of(state.pieces.begin(),state.pieces.end(),
            [=](const auto &piece){return now-piece.second.created>rate*13.f;})) {
            trees->stepFloodTrees({});
            clear();
        }
        return;
    }
    const float dt=state.tick<0 ? 0.f : (now-state.tick)/rate;
    state.observer=viewer;
    state.tick=now;
    stepDebris(water,dt);
    // Resolve pairs in stable drawable order, once per tick. No world
    // collision queries and no interaction with living units.
    if(dt>0) {
        std::array<Drift *,MaxActive> hulls;
        unsigned count=0;
        for(auto &[id,p]:state.pieces) {
            if(p.pending() || p.motion.kind!=Cargo::Vehicle) continue;
            for(unsigned j=0;j<count;++j) p.motion.deflect(*hulls[j],dt);
            hulls[count++]=&p.motion;
        }
    }
    const auto sample=[&](Vec p){return water.field->current(p,water.mesh);};
    for(auto i=state.pieces.begin();i!=state.pieces.end();) {
        auto &p=i->second;
        auto &m=p.motion;
        const unsigned id=i->first;
        if(p.pending()) {
            const auto c=sample(m.at);
            if(!Drift::catches(c,m.z,m.kind)) {
                if(now-p.created>rate*1.6f) i=state.pieces.erase(i);
                else ++i;
                continue;
            }
            m.release(c,id);
            p.previous=m;
        } else if(dt>0) {
            p.previous=m;
            m.advance(dt,sample);
        }
        if(m.done()) {
            if(trace()) std::fprintf(stderr,"flood-sunk: tick=%d id=%u kind=%u x=%.1f y=%.1f\n",now,id,unsigned(m.kind),m.at.x,m.at.y);
            state.swept.insert(id);
            i=state.pieces.erase(i);
            continue;
        }
        if(!p.type.isEmpty() && !p.copy) {
            if(!createCopy(p,id)) {
                i=state.pieces.erase(i);
                continue;
            }
            if(trace()) std::fprintf(stderr,"flood-copy: tick=%d id=%u kind=%u type=%s x=%.1f y=%.1f\n",
                now,id,unsigned(m.kind),p.type.str(),m.at.x,m.at.y);
        }
        place(p,*water.field,water.mesh);
        if(trace() && dt>0 && now%30==0)
            std::fprintf(stderr,"flood-pose: tick=%d id=%u kind=%u x=%.3f y=%.3f z=%.3f age=%.3f visible=%d\n",
                now,id,unsigned(m.kind),m.at.x,m.at.y,m.z,m.age,int(p.visible));
        ++i;
    }
    trees->stepFloodTrees(water,state.rebind);
    state.rebind=false;
}
#endif

static void xferMotion(Xfer *x,Drift &m) {
    x->xferReal(&m.at.x);
    x->xferReal(&m.at.y);
    x->xferReal(&m.z);
    x->xferReal(&m.velocity.x);
    x->xferReal(&m.velocity.y);
    x->xferReal(&m.heading);
    x->xferReal(&m.extent);
    x->xferReal(&m.spin);
    x->xferReal(&m.age);
}

// Store only visual motion and the model identifiers needed to rebuild a
// vanished unit. Batched tree geometry stays in the normal terrain snapshot.
void xfer(Xfer *x) {
    const bool loading=x->getXferMode()==XFER_LOAD;
    if(loading) clear();
    XferVersion version=state.debris.empty()?1:2;
    x->xferVersion(&version,2);
    x->xferInt(&state.tick);
    x->xferInt(&state.observer);
    unsigned count=unsigned(state.pieces.size());
    x->xferUnsignedInt(&count);
    if(count>MaxActive || state.tick< -1) throw XFER_INVALID_PARAMETERS;
    auto it=state.pieces.begin();
    for(unsigned n=0;n<count;++n) {
        unsigned id=loading?0:it->first;
        x->xferUnsignedInt(&id);
        if(loading && (id==INVALID_DRAWABLE_ID || state.pieces.count(id))) throw XFER_INVALID_PARAMETERS;
        auto &p=loading ? state.pieces[id] : (it++)->second;
        auto &m=p.motion;
        UnsignedByte kind=static_cast<UnsignedByte>(m.kind);
        x->xferUnsignedByte(&kind);
        m.kind=static_cast<Cargo>(kind);
        x->xferInt(&p.created);
        xferMotion(x,m);
        x->xferAsciiString(&p.type);
        if(!p.type.isEmpty()) {
            x->xferReal(&p.scale);
            x->xferReal(&p.orientation);
            x->xferInt(&p.moduleIndex);
        }
        if(!m.valid() || m.debris() || p.created<0 || (!m.tree() && p.type.isEmpty()) ||
           !(p.scale>0 && p.scale<=100 && std::abs(p.orientation)<=1000 && p.moduleIndex>=0 && p.moduleIndex<=4096))
            throw XFER_INVALID_PARAMETERS;
        if(loading) p.previous=m;
    }
    unsigned swept=unsigned(state.swept.size());
    x->xferUnsignedInt(&swept);
    if(swept>MaxSwept+MaxActive) throw XFER_INVALID_PARAMETERS;
    if(loading) {
        for(unsigned n=0;n<swept;++n) {
            unsigned id=0;
            x->xferUnsignedInt(&id);
            if(id==INVALID_DRAWABLE_ID || state.pieces.count(id) || !state.swept.insert(id).second) throw XFER_INVALID_PARAMETERS;
        }
    } else {
        for(unsigned id:state.swept) x->xferUnsignedInt(&id);
    }
    if(version>=2) {
        unsigned fragments=unsigned(state.debris.size());
        x->xferUnsignedInt(&fragments);
        if(fragments>MaxDebris) throw XFER_INVALID_PARAMETERS;
        auto piece=state.debris.begin();
        for(unsigned n=0;n<fragments;++n) {
            unsigned source=loading?0:piece->first.first,slot=loading?0:piece->first.second;
            x->xferUnsignedInt(&source);
            x->xferUnsignedInt(&slot);
            const auto key=std::make_pair(source,slot);
            if(!source || slot>=Fragment::MaxSlots || (loading && state.debris.count(key))) throw XFER_INVALID_PARAMETERS;
            auto &p=loading ? state.debris[key] : (piece++)->second;
            if(loading) p.motion.kind=Fragment{source,slot}.kind();
            x->xferUnsignedByte(&p.fragmentModel);
            if(p.fragmentModel>=std::size(WaterInteractions::CollapseArt::models) ||
               (p.fragmentModel && p.motion.kind!=Cargo::Rubble)) throw XFER_INVALID_PARAMETERS;
            xferMotion(x,p.motion);
            if(!p.motion.valid() || !p.motion.spin || p.motion.done()) throw XFER_INVALID_PARAMETERS;
            if(loading) p.previous=p.motion;
        }
    }
    if(trace()) std::fprintf(stderr,"flood-%s: tick=%d active=%u swept=%u debris=%zu\n",
        loading?"load":"save",state.tick,count,swept,state.debris.size());
    if(loading) {
        if(enabled()) state.rebind=true;
        else clear();
    }
}
} // namespace FloodPhysics

void W3DGameClient::floodedDrawable(Drawable *draw,const Coord3D &at,Real heading) {
    FloodPhysics::capture(draw,at,heading);
}
