#include "Artwork.h"
#include "Vegetation/VegetationEvents.h"

namespace veg::artwork {
namespace {
constexpr Vec Z{0,0,1};
Vec side(Vec v) {return {-v.y,v.x,0};}
float saturate(float x) {return std::clamp(x,0.f,1.f);}
float rand01(int seed,int k) {return art::randomAt(seed,k,539);}
float cycle(float value) {return value-floorf(value);}
constexpr Vec WhiteLight{1,1,1};

PackedQuad pack(Vec origin,Pixel tint,Vec right,Vec up,float ground,int tile) {
    auto q=[](float v) {return int16_t(std::clamp(v*128.f,-32768.f,32767.f));};
    return {origin,tint,q(right.x),q(right.y),q(right.z),q(up.x),q(up.y),q(up.z),q(ground),int16_t(tile)};
}

class Effects {
    std::vector<Billboard>& sprites;
    std::vector<Emitter>& emitters;
    const Scene& scene;
    const View& view;
    const float seconds,wind;
    const bool snow;

    void quad(Tile tile,Vec p,Vec right,Vec up,Vec tint,float opacity) {
        if(opacity<.008f || sprites.size()>=8192) return;
        sprites.push_back({p,float(tile),right,colour(tint,unsigned(saturate(opacity)*255+.5f)),up,
                           dot(p-view.eye,view.forward)});
    }
    void puff(Tile tile,Vec p,float w,float h,Vec tint,float alpha,float angle=0) {
        float c=cosf(angle),s=sinf(angle);
        quad(tile,p,(view.right*c+view.up*s)*(w*.5f),(view.up*c-view.right*s)*(h*.5f),tint,alpha);
    }
    Vec slope(Vec p,Vec delta) const {
        return {delta.x,delta.y,(scene.elevation(p.x+delta.x,p.y+delta.y)-
                                 scene.elevation(p.x-delta.x,p.y-delta.y))*.5f};
    }
public:
    Effects(Frame& f,const Interactions& w,const View& camera,float breeze,bool winter)
        :sprites(f.sprites),emitters(f.emitters),scene(w.scene),view(camera),
         seconds(w.tick/float(Hertz)),wind(breeze),snow(winter) {}

    bool visible(Vec p,float r) const {
        return view.sees(Patch{0,0,0,0,p,{r,r,r}});
    }
    bool fireVisible(Vec root,float size) const {
        // Rising smoke can still be in view when its source is off screen.
        return view.sees(Patch{0,0,0,0,root+Vec{wind,0,2}*size,Vec{3+wind,3,4}*size});
    }
    void decal(Tile tile,Vec p,Vec x,Vec y,Vec tint,float alpha,float z=1.f) {
        p.z=scene.elevation(p.x,p.y)+z;
        quad(tile,p,slope(p,x),slope(p,y),tint,alpha);
    }
    void shade(Vec p,Vec dir,float w,float h,float a) {
        decal(Shadow,p,dir*w,side(dir)*h,{.031f,.045f,.026f},a,1.4f);
    }
    // Keep static undergrowth separate from the animated particles. A
    // moving vehicle or a puff of smoke must not upload every plant shadow.
    PackedQuad rootShadow(Model model,Vec root,float scale,Vec lay,float angle) const {
        const bool tall=model==Fir || model==Snag;
        const float radius=scale*(tall?.46f:model==Fern?.86f:1.27f);
        Vec pos=root+(lay*sinf(angle)-flat(scene.sun)*cosf(angle))*(scale*(tall?.42f:.25f));
        pos.z=scene.elevation(pos.x,pos.y)+(tall?1.1f:.48f);
        const unsigned alpha=model==Snag?55:tall?109:model==Fern?75:158;
        return pack(pos,colour({.031f,.045f,.026f},alpha),slope(pos,{radius,0,0}),
                    slope(pos,{0,radius*(tall?.75f:.86f),0}),-256,Shadow);
    }
    PackedQuad trunkShadow(Vec base,float height) const {
        Vec d=flat(scene.sun)*(-.28f*height);
        Vec p=base+d*.63f;
        p.z=scene.elevation(p.x,p.y)+.45f;
        return pack(p,colour({.055f,.039f,.024f},165),slope(p,d*1.33f),
                    slope(p,side(d)*.38f),-256,Shadow);
    }
    void tree(const Tree& t,float extent,Vec axis) {
        const float f=extent/t.height,live=1-std::max(t.charred,t.scorch);
        Vec crown=t.root+axis*(extent*.72f);
        float h=crown.z-t.root.z;
        Vec shadow=crown-flat(scene.sun)*(h*.82f);
        Vec delta=flat(shadow-t.root);
        const float r=sqrtf(dot(delta,delta));
        if(r>1) shade(t.root+delta*.50f,delta*(1/r),.65f*r,1.5f*f,.54f);
        shade(shadow,{1,0,0},extent*.5f,extent*.38f,.58f*(.11f+.89f*live));
        shade(t.root,{1,0,0},extent*.19f,extent*.18f,.61f);
        if(snow && t.fall>=0) {
            // Release the snow load when the crown starts to fall.
            float dt=seconds-t.fall/float(Hertz);
            if(dt>0 && dt<.94f) for(int j=0;j<7;++j) {
                float k=rand01(t.seed,j),age=dt-.14f*k;
                if(age<=0) continue;
                Vec a=along(k*art::Tau);
                Vec p=t.root+Z*(extent*(.5f+.4f*k)-22*age*age)+a*(extent*(.12f+.48f*age));
                p=p+t.dir*(extent*.53f*age)+Vec{4*wind*age,0,0};
                puff(Dust,p,4+13*age,5+10*age,WhiteLight,.53f*art::smooth(1-dt/.94f),k*6);
            }
        }
    }
    void vehicle(const Vehicle& v,int tick) {
        shade(v.position+Vec{1.5f,1.1f,0},v.dir,14,10,.83f);
        for(int i=0;i<10;++i) {
            float t=cycle(seconds*1.25f+.2f*(i/2));
            if(v.stopped>=0 && t<(tick-v.stopped)/24.f) continue;
            float distance=6.5f+v.speed*.8f*t;
            Vec p=v.position-v.dir*distance+side(v.dir)*((i&1?1.f:-1.f)*(4+3*t));
            p.z=scene.elevation(p.x,p.y)+2+3*t;
            puff(Dust,p,6+t*12,5+9*t,{.72f,.61f,.44f},.32f*(1-t),i+seconds*.37f);
        }
        if(v.stopped<0) {
            Vec beacon=v.position+v.dir*3+Z*9.2f;
            puff(Halo,beacon,5.1f,4.5f,{1,.55f,.088f},.47f+.4f*sinf(seconds*16));
        }
    }

    // These are density sources, never drawn as camera-facing geometry. The
    // field is independent of the observer's yaw, pitch and update history.
    void source(Vec p,Vec radius,float amount,float shear) {
        if(fabsf(amount)>.005f) emitters.push_back({p,amount,radius,shear});
    }

    void jet(Vec nozzle,Vec target,Vec dir) {
        // The visible jet connects the nozzle to the wall. The segment at
        // its impact point owns the damage interval.
        Vec delta=target-nozzle;
        int count=std::max(2,int(ceilf(sqrtf(dot(delta,delta))/1.9f)));
        for(int i=0;i<=count;++i) {
            float t=float(i)/count;
            float wave=seconds*15-t*12;
            float r=3.4f+t*(2.1f+.73f*sinf(wave*1.6f));
            Vec p=nozzle+delta*t+side(dir)*(t*sinf(wave));
            p.z+=t*(1-t)*(23+4*cosf(wave));
            source(p,{r,r,r*1.29f},1.65f-.54f*t,.06f*wind);
        }
    }

    // Reconstruct where a hot parcel left a branch. A falling tree must not
    // drag previously emitted smoke back down to the ground.
    static Vec sourceAt(const Tree& tree,float age,float size) {
        Vec axis=Z;
        float fall=age+(tree.ignition-tree.fall)/float(Hertz);
        if(tree.fall>=0 && fall>0) {
            float u=saturate(fall/tree.fallTime);
            float angle=tree.rest*u*u;
            axis=tree.dir*sinf(angle)+Z*cosf(angle);
        }
        float climb=art::smooth(3.1f*age*Hertz/tree.burnTime);
        return tree.root+axis*(size*.82f*climb);
    }

    void fire(Vec base,int seed,float age,float progress,float size,const Tree* tree=nullptr,Vec axis=Z) {
        const bool seen=fireVisible(base,size);
        const float fuel=art::smooth(age*4+.12f)*art::smooth((.94f-progress)*2.67f);
        const float smoke=art::smooth((1-progress)*6);
        const float phase=rand01(seed,78),n=rand01(seed,54);
        float gust=wind*(.24f+.115f*sinf(seconds*2.75f-base.x*.046f+base.y*.038f)+.14f*(n-.5f));
        const float pulse=.87f+.13f*sinf(phase*17+7*age);
        if(!tree) {
            Vec dir=along(phase*art::Tau);
            base=base+dir*(2.7f*n);
            base.z=scene.elevation(base.x,base.y);
            float h=size*(1.43f+1.91f*phase)*pulse*(.46f+.54f*fuel);
            float r=5.0f+3.40f*n;
            source(base+Z*1.5f,{r,r*.92f,h},1.16f*fuel,gust);
            Vec edge=base+along(n*art::Tau)*(3+2.4f*phase);
            edge.z=scene.elevation(edge.x,edge.y)+1;
            source(edge,{r*.71f,r*.82f,h*(.38f+.43f*n)},.92f*fuel,gust*1.3f);
            if(seen) decal(Cinders,base,dir*9,side(dir)*8,{1,.92f,.84f},smoke*pulse,.62f);
        } else {
            float climb=art::smooth(progress*3.1f);
            for(int i=0;i<6;++i) {
                float j=rand01(seed,8+i),k=rand01(seed,i);
                float f=art::smooth(5*(climb-.59f*j)+.52f);
                Vec root=base+axis*(size*climb*(.14f+.87f*j));
                root=root+along(i*2.4f+phase*6)*(size*(.11f+.31f*k)*climb);
                float h=size*(.71f+.67f*k)*pulse*(.55f+.45f*fuel);
                float r=size*(.24f+.17f*j);
                source(root+Z*1.1f,{r,r,h},.93f*fuel*f,gust);
            }
            base=base+axis*(size*.82f*climb);
        }

        // The rising plumes overlap, mix and shade one another in the grid.
        const int plumes=tree?8:2;
        const float rate=(.35f+.095f*phase)*(tree?.82f:1.f);
        for(int i=0;i<plumes;++i) {
            float time=age*rate-(i+.45f*n)/plumes;
            if(time<0) continue;
            float t=cycle(time);
            float a=art::smooth(6.1f*t)*art::smooth(2.3f*(1-t))*smoke;
            if(a<.01f) continue;
            float j=rand01(seed,i+42);
            Vec drift={wind*t*(.35f+phase*.42f+1.42f*t),.37f*sinf(4*t+6*j),.54f+3.0f*t};
            Vec from=tree?sourceAt(*tree,age-t/rate,size):base;
            float r=size*(.62f+.86f*t)*(.83f+.35f*j);
            source(from+drift*size,{r,r*(1.24f-.36f*j),1.24f*r},-a*(tree?.54f:.47f),wind*(.17f+.36f*t));
        }
        if(!seen) return;
        if(tree || seed%4==0) for(int i=0;i<(tree?11:2);++i) {
            float k=rand01(seed,i+13);
            float speed=.78f+.61f*k;
            float time=age*speed-rand01(seed,i+51);
            if(time<0) continue;
            float t=cycle(time);
            Vec from=tree?sourceAt(*tree,age-t/speed,size):base;
            Vec rise=along(k*art::Tau)*.62f+Z*(1.62f+.53f*k);
            Vec drift={wind*.87f*t,0,0};
            Vec ember=from+(rise+drift)*(size*t);
            Vec velocity=rise+drift*2;
            float angle=-atan2f(dot(velocity,view.right),dot(velocity,view.up));
            puff(Spark,ember,.37f+size*.013f,size*(.022f+.06f*k),{1,.89f,.46f},fuel*(1-t*t),angle);
        }
    }

    // These are observations of a source, not secondary ignitions. The
    // emitting footprint follows it and switches off on its first absent
    // tick. Past positions can only contribute cooled smoke.
    void contact(const FlameContact& c,int tick,Scenario scenario) {
        bool drop=c.brushStamp<0 && scenario==Scenario::Quench && tick<QuenchTick && c.birth<=SweepEnd;
        int remaining=(drop?QuenchTick:c.end)-tick;
        if(drop && remaining<=17) {
            // One short water drop. The spray reaches the whole line before
            // the simulation removes its hazards on the same fixed tick.
            float t=1-remaining/18.f;
            int id=c.birth*43;
            for(int i=0;i<16;++i) {
                float q=t*1.51f-.61f*rand01(id,i+32);
                if(q<=0 || q>=1) continue;
                Vec p=c.center+along(art::Tau*rand01(id,i))*(c.radius*rand01(id,i+16));
                p=p+Vec{7,-4,0}*(1-q);
                p.z+=43*(1-q*q);
                Vec stroke=Vec{-.24f,.18f,1}*(1.9f+2.1f*q);
                quad(Streak,p,view.right*(.23f+.25f*q),stroke,{.64f,.88f,1},.94f*art::smooth((1-q)*5));
            }
            float a=art::smooth((t-.35f)*3);
            puff(Dust,c.center+Z*(a*7),6+21*a,5+12*a,{.68f,.87f,.99f},.72f*a,id*.63f);
        }
        int seed=int(fp::hash(int(c.start.x*8),int(c.start.y*8),c.birth));
        const float r=c.radius;
        int age=tick-c.birth;
        float phase=rand01(seed,19);
        if(c.active(tick)) {
            // Grow and subside inside the source's lifetime. Even a single
            // tick of damage must still be visible on that tick.
            float life=c.end-c.birth==1?1.f:std::min(art::smooth((age+1)/6.f),
                                                      art::smooth(remaining/9.f));
            float lift=.36f+.64f*life;
            float pulse=.87f+.13f*sinf(6*seconds+phase*14);
            float lean=wind*(.23f+.13f*sinf(seconds*3-c.center.x*.047f));
            float h=r*(1.91f+1.4f*phase)*pulse*lift;
            source(c.center+Z,{r*.68f,r*.62f,h},1.24f,lean);
            for(int j=0;j<3;++j) {
                float k=rand01(seed,j+4);
                Vec dir=along((phase+j/3.f)*art::Tau);
                Vec p=c.center+dir*(r*.40f);
                p.z=scene.elevation(p.x,p.y)+.5f;
                float bend=.86f+.18f*sinf(9.f*seconds+phase*8+j*2);
                source(p,{r*.41f,r*.44f,r*(.73f+1.34f*k)*lift*bend},1.06f,lean*.75f);
            }
            for(int j=0;j<5;++j) {
                float k=rand01(seed,j+10),time=age/float(Hertz)*(1.2f+k*.52f)-.55f*rand01(seed,j);
                if(time<0) continue;
                float t=cycle(time);
                Vec pos=c.center+along(k*art::Tau)*(r*.59f)+Vec{wind*t*t,.13f*t,2.4f*t}*r;
                puff(Spark,pos,.43f,1.2f,{1,.8f,.34f},.94f*(1-t*t)*lift,-.39f*wind*t);
            }
        }
        // Rebuild a bounded history of emitted parcels, including after a
        // large seek. Ground left behind by a moving source never reheats.
        constexpr int interval=8;
        int last=std::min(age,c.end-c.birth-1)/interval;
        for(int j=last;j>=0;--j) {
            int elapsed=age-j*interval;
            if(elapsed>=SmokeTicks) break;
            float t=elapsed/float(SmokeTicks);
            float k=rand01(seed,j+37);
            Vec p=c.start+c.velocity*(j*interval/float(Hertz));
            p.z=scene.elevation(p.x,p.y);
            Vec center=p+Vec{wind*(.78f+.62f*k+1.6f*t)*t,.37f*sinf(4*t+8*k),.48f+4.55f*t}*r;
            float size=r*(.63f+.90f*t)*(.85f+.34f*k);
            float opacity=art::smooth(t*5)*art::smooth(2.15f*(1-t));
            if(c.residue==Residue::Scorch) opacity*=art::smooth(remaining/21.f);
            source(center,{size,size,size*1.18f},-.50f*opacity,wind*(.17f+.33f*t));
        }
        if(snow && c.active(tick)) {
            // Dense steam just above the melting surface. The existing volume
            // handles depth and occlusion. This contributes zero heat.
            float u=cycle(age/21.f+phase);
            float width=r*(.78f+u*.58f);
            float fade=art::smooth(age/7.f)*art::smooth(remaining/9.f);
            Vec mist=c.center+Vec{wind*u*r,2.f*sinf(phase*19+u*3),3+u*18};
            source(mist,{width,width,width*1.35f},-1.23f*fade*art::smooth(4*u*(1-u)),.27f*wind);
        }
    }

    void strike(Frame& frame,const Interactions& world,bool flames) {
        const auto& zone=world.fallout;
        const Vec p=zone.center;
        const float age=zone.age(world.tick);
        if(age<0) {
            if(!world.exposed(p)) return;
            // The nose accelerates down to the ground, leaving the older
            // exhaust at its birth height. Replay and seeks use the same arc.
            auto altitude=[](float t){return -t*(156+26*t);};
            const Vec nose=p+Z*altitude(age);
            frame.groups[Missile].push_back({nose,1,1,0,0,0,0,1,0,0});
            source(nose+Z*27,{2.7f,2.7f,15},1.8f,0);
            for(int j=0;j<18;++j) {
                float t=cycle((j+.2f)/18-seconds);
                Vec at=p+Z*(altitude(age-t)+31)+Vec{wind*13,2,3}*t;
                float width=3+13*t;
                source(at,{width,width,width+6},-.47f*(1-t),.18f);
            }
            return;
        }
        if(!zone.active(world.tick)) return;
        if(age<5.f && visible(p,260)) {
            // A flash followed by a rising column and rolling cap. Once the
            // pressure front has passed, only the live field can supply heat.
            const float rise=1-expf(-age*.98f);
            const float lift=18+139*rise+age*7;
            const Vec top=p+Vec{wind*age*4,0,lift};
            const float fade=1-art::smooth((age-2.2f)/2.8f);
            const float flash=1-art::smooth(age/.93f);
            const float r=25+75*rise;
            source(p+Z*12,{r,r,r*1.35f},flash*2.6f,0);
            for(int j=0;j<10;++j) {
                float t=j/9.f;
                float size=(15+18*rise)*(1-.55f*sinf(t*3.14f));
                Vec at=p+(top-p)*t;
                source(at,{size,size,size*1.6f},-fade*.66f,.1f*wind);
            }
            for(int j=0;j<22;++j) {
                Vec out=along(art::Tau*j/22);
                float k=rand01(j,182);
                float width=(13+29*rise)*(.74f+.5f*k);
                Vec at=top+out*((7+60*rise)*(.76f+.27f*k))+Z*(k*15+9*sinf(3*age+j));
                source(at,{width,width,width*.87f},-.68f*fade,.07f*wind);
                source(at-Z*(width*.47f),{width*.9f,width*.9f,width*.7f},1.44f*flash,0);
            }
        }
        if(!flames) return;
        const float fade=art::smooth(zone.left(world.tick)*.75f);
        for(const auto& site:zone.fires) {
            if(!fireVisible(site.root,site.radius) || !world.allowed(Tool::Fire,site.root)) continue;
            if(site.append(emitters,p,Fallout::Radius,seconds,age,fade,wind)) ++frame.groundFires;
        }
    }

    void explosion(const Burst& b,int tick) {
        const float t=(tick-b.birth)/float(Hertz),r=b.radius;
        const Vec p=b.center;
        const int seed=b.birth+int(p.x);
        if(b.kind==Impulse::Pressure) {
            // The remote pressure front can knock down trees. Dust is
            // lifted from the ground as it passes, without any ignition.
            for(int i=0;i<59;++i) {
                float j=rand01(seed,i),k=rand01(seed,i+103);
                float age=t-.09f*j;
                if(age<=0 || age>1.54f) continue;
                Vec dir=along(art::Tau*(i+.8f*k)/59);
                constexpr float duration=WaveTicks/float(Hertz);
                float travel=std::min(1.f,age/duration);
                float trail=std::max(0.f,age-duration);
                Vec q=p+dir*r*((.84f+.19f*k)*travel+.14f*trail);
                q.z=scene.elevation(q.x,q.y)+r*(.03f+(.06f+j*.13f)*age);
                float w=r*(.09f+.17f*age+.16f*k)*art::smooth(11*age);
                float strength=art::smooth(10*age)*art::smooth((1.17f+.37f*j-age)*1.44f);
                if(snow) {
                    // The front lifts light powder. A few heavier clumps
                    // leave the edge, follow short arcs and settle first.
                    q.z+=r*(.15f+.08f*k)*age;
                    q.x+=wind*(3+5*k)*age*age;
                    for(int h=0;h<2;++h) {
                        const float d=rand01(seed+i,432+h);
                        const float lift=.15f+.82f*d,dt=age-duration*lift;
                        const float z=dt*(19+21*k-49*dt);
                        if(z<=0) continue;
                        Vec v=p+dir*(r*((.84f+.19f*k)*lift+(1.38f-.35f*d)*dt));
                        v.z=scene.elevation(v.x,v.y)+z;
                        float size=.38f+.57f*j;
                        puff(Streak,v,size,size*(1.f+k),WhiteLight,.98f*art::smooth(z),i+d);
                    }
                }
                puff(Dust,q,w*1.6f,w,{.8f,.74f,.61f},.56f*strength,i+.3f*t);
            }
            return;
        }
        if(t<.65f) {
            float wave=1-expf(-6.25f*t);
            float length=(.22f+.94f*wave)*r;
            decal(Circle,p,{length,0,0},{0,length,0},{1,.75f,.43f},.43f*art::smooth(1-t/.65f),2);
            puff(Halo,p+Z*(r*.17f),3*r,2.3f*r,{1,.69f,.24f},1-art::smooth(t/.54f));
            puff(Fireball,p+Z*(r*.17f),r*1.32f,r*.98f,WhiteLight,1-art::smooth(t/.55f));
        }
        for(int i=0;i<19;++i) {
            float j=rand01(seed,i),k=rand01(seed,100+i);
            Vec d=along(art::Tau*j);
            float travel=1-expf(-t*4.8f);
            float dust=t/(1.28f+1.58f*k);
            if(dust<1) {
                Vec pos=p+d*(r*travel*(.54f+.57f*k))+Z*(r*(.055f+dust*.27f));
                float w=r*(.27f+.51f*dust)*(.74f+j*.72f);
                puff(Dust,pos,w,w*.79f,{.68f,.58f,.43f},.71f*art::smooth(2*(1-dust)),i+t*.46f);
            }
            float age=t-.21f*k;
            if(age<=0) continue;
            Vec mid=p+d*(r*(.03f+.32f*j)*travel)+Vec{.1f*age*age,0,.14f+age*(.29f+.19f*k)}*r;
            float life=age/(.58f+.51f*j);
            if(life<1) {
                float w=r*(.24f+.49f*k)*(.45f+travel);
                puff(Fireball,mid,w,w*(1+.34f*k),{1,.91f,.73f},art::smooth((1-life)*2),i*.83f+life);
            }
            float smoke=age/2.75f;
            if(smoke<1) {
                float w=r*(.44f+.71f*smoke);
                float v=.31f+.42f*j;
                puff(Smoke,mid+Z*r*.12f,w,w*1.08f,{v,v*.93f,v*.83f},
                     .86f*art::smooth(age*2.8f)*art::smooth(1.75f*(1-smoke)),i-.7f*age);
            }
        }
        if(t>=1.65f) return;
        for(int i=0;i<70;++i) {
            float k=rand01(seed,271+i);
            Vec d=along(art::Tau*rand01(seed,199+i));
            Vec v=d*((.47f+rand01(seed,502+i)*1.53f)*r)+Z*((.45f+1.67f*k)*r);
            Vec q=p+v*t+Z*(1-r*1.53f*t*t);
            if(q.z<scene.elevation(q.x,q.y)) continue;
            Vec a=v-Z*(r*3.06f*t);
            float alpha=art::smooth(1.6f-t);
            Vec velocity=art::normalized(a-view.forward*dot(a,view.forward));
            Vec across=art::normalized(view.up*dot(velocity,view.right)-view.right*dot(velocity,view.up));
            if(i%3) quad(Streak,q,across*.48f,velocity*(3.5f-1.34f*t),{1,.71f,.27f},alpha);
            else puff(Spark,q,.64f+k,.72f+2*k,{.25f,.19f,.14f},alpha,i+7*t);
        }
    }

    void cursor(const Cursor& c) {
        if(!c.show || c.tool==Tool::Pan) return;
        Vec tint=c.valid?Vec{.69f,1,.79f}:Vec{1,.24f,.073f};
        float r=c.tool==Tool::Blast || c.tool==Tool::Clear?ShockRadius:
                c.tool==Tool::Fire?ContactRadius:9;
        bool pad=c.tool==Tool::Build;
        decal(pad?Square:Circle,c.at,{(pad?PadX:r)/.92f,0,0},{0,(pad?PadY:r)/.92f,0},tint,.92f,2.5f);
        if(c.drag && c.tool==Tool::Vehicle) {
            Vec v=c.destination-c.at;
            int n=std::min(100,int(sqrtf(dot(v,v))/5));
            for(int i=1;i<=n;++i) {
                Vec p=c.at+v*(float(i)/n);
                decal(Halo,p,{2.8f,0,0},{0,2.8f,0},tint,1,2.2f);
            }
        }
    }
};
} // namespace

void Frame::understory(const Interactions& world,const View& view,Foliage level) {
    shrubs=flowers=ferns=edgeTrees=scrub=0;
    rootShadows.clear();
    if(level==Foliage::Base) return;
    const bool lush=level==Foliage::Ultra;
    const auto& scene=world.scene;
    const Effects fx(*this,world,view,0,false);
    constexpr Model models[]={Bush,Lilac,Brush,Fern,Fir,Snag};
    static_assert(std::size(models)==unsigned(Species::Count));
    for(unsigned i=0;i<scene.field.size();++i) {
        Patch block=scene.field[i];
        block.center.z+=16;
        block.extent=block.extent+Vec{18,18,42};
        if(!view.sees(block)) continue;
        for(unsigned j=scene.offsets[i];j<scene.offsets[i+1];++j) {
            const auto& plant=scene.cover[j];
            if(!lush && !plant.high) continue;
            Model model=models[int(plant.kind)];
            if(!lush && model==Lilac) model=Bush;
            const bool tall=model==Fir || model==Snag;
            const bool bush=isShrub(model);
            const float scale=plant.size*(lush && bush?1.14f:1.f);
            const auto root=plant.root;
            if(!view.sees(Patch{0,0,0,0,root,{scale,scale,scale*1.5f}}) ||
               !world.exposed(root) || world.covered(root)) continue;
            // The parked tank has no moving treads to flatten this patch.
            // Keep the bed under the hull clear while the demo is active.
            if(world.tank.present && fabsf(root.x-world.tank.hull.x)<7 &&
               fabsf(root.y-world.tank.hull.y)<10) continue;
            const Pixel mark=world.surface.sample(root);
            Vec lay={(int(mark&255)-128)/127.f,(int((mark>>8)&255)-128)/127.f,0};
            float length=sqrtf(dot(lay,lay));
            if(length>.001f) lay=lay*(1/length);
            const float soot=((mark>>16)&255)/255.f;
            const float angle=std::min(length,1.f)*(tall?1.3f:1.12f);
            const float size=scale*(tall?1.f:1-.47f*std::min(length,1.f)-.25f*soot);
            const float a=plant.yaw*(art::Tau/256);
            Model shape=model;
            constexpr Model green[]={Bush,BushBroad,BushLow};
            if(model==Bush) shape=plant.tint<32?BushBerry:green[plant.tint%3];
            if(model==Lilac && (plant.tint&1)) shape=LilacTall;
            if(model==Brush) shape=Model(Brush+plant.tint%3);
            groups[shape].push_back({root,size,cosf(a),sinf(a),lay.x,lay.y,
                                     sinf(angle),cosf(angle),soot,plant.tint/255.f});
            if(tall || size>view.span*.004f)
                rootShadows.push_back(fx.rootShadow(model,root,size,lay,angle));
            if(tall && angle<.38f) rootShadows.push_back(fx.trunkShadow(root,size));
            edgeTrees+=tall;shrubs+=bush;flowers+=model==Lilac;
            ferns+=model==Fern;scrub+=model==Brush;
        }
    }
}

void Frame::compose(const Interactions& world,const View& view,float wind,bool snow,bool falloutFires,Foliage level) {
    for(auto& batch:groups) batch.clear();
    objects.clear();sprites.clear();emitters.clear();fallen=visible=groundFires=0;
    Effects fx(*this,world,view,wind,snow);
    for(const auto& t:world.trees) {
        if(t.hidden || t.growth<=.002f) continue;
        bool inView=fx.visible(t.root,t.height*1.2f);
        if(!inView && !t.burning) continue;
        float h=t.height*t.growth,s=sinf(t.angle),c=cosf(t.angle);
        Vec axis=t.dir*s+Z*c;
        if(inView) {
            groups[t.species].push_back({t.root,h,cosf(t.yaw),sinf(t.yaw),t.dir.x,t.dir.y,s,c,
                                         std::max(t.charred,t.scorch),t.burning?-1-t.tint:t.tint});
            ++visible;
            fallen+=t.fall>=0;
            fx.tree(t,h,axis);
        }
        if(t.burning) {
            float age=float(world.tick-t.ignition),progress=age/t.burnTime;
            fx.fire(t.root,int(t.seed),age/Hertz,progress,h*.83f,&t,axis);
        }
    }
    for(Vec p:world.buildings) if(fx.visible(p,36)) {
        Vec pad=p;
        // Put the slab just above the highest corner. Keep the plinth embedded.
        for(int j=-1;j<=1;++j) for(int i=-1;i<=1;++i)
            pad.z=std::max(pad.z,world.scene.elevation(p.x+PadX*i,p.y+PadY*j));
        groups[Depot].push_back({pad,1,1,0,0,0,0,1,0,0});
        fx.shade(p+Vec{6,4,0},{1,0,0},30,22,.9f);
    }
    if(world.tank.present) {
        const auto& tank=world.tank;
        Vec pivot=tank.hull+Vec{0,1.5f,0};
        Vec dir=art::normalized(flat(tank.aim-pivot));
        if(fx.visible(tank.hull,25)) {
            groups[TankHull].push_back({tank.hull,1,0,1,0,0,0,1,0,0});
            groups[Turret].push_back({pivot,1,dir.x,dir.y,0,0,0,1,0,0});
            fx.shade(tank.hull+Vec{1,1,0},{0,1,0},14,10,.88f);
        }
        if(tank.firing) fx.jet(pivot+dir*10.8f+Z*7.1f,tank.aim+Z,dir);
    }
    for(const auto& v:world.vehicles) if(fx.visible(v.position,28)) {
        Vec a=v.position+v.dir*7,b=v.position-v.dir*7;
        float pitch=atanf((world.scene.elevation(a.x,a.y)-world.scene.elevation(b.x,b.y))/14);
        groups[Crawler].push_back({v.position,1,v.dir.x,v.dir.y,v.dir.x,v.dir.y,-sinf(pitch),cosf(pitch),
                                   (100-v.hp)*.006f,0});
        fx.vehicle(v,world.tick);
    }
    for(const auto& f:world.flames) {
        float age=float(world.tick-f.birth);
        fx.fire(f.center,f.cell,age/Hertz,age/f.duration,7.6f+5.3f*rand01(f.cell,72));
    }
    for(const auto& c:world.contacts) fx.contact(c,world.tick,world.scenario);
    for(const auto& b:world.bursts) if(fx.visible(b.center,b.radius*2.1f)) fx.explosion(b,world.tick);
    if(world.scenario==Scenario::Nuclear) fx.strike(*this,world,falloutFires);
    understory(world,view,level);
    fx.cursor(world.cursor);
    for(auto& batch:groups) objects.insert(objects.end(),batch.begin(),batch.end());
    std::sort(sprites.begin(),sprites.end(),[](const Billboard& a,const Billboard& b){return a.depth>b.depth;});
    quads.clear();quads.reserve(sprites.size());
    for(const auto& q:sprites) {
        bool fixed=q.tile==Shadow || q.tile==Circle || q.tile==Square || q.tile==Cinders;
        float ground=fixed?-256.f:world.scene.elevation(q.origin.x,q.origin.y);
        quads.push_back(pack(q.origin,q.colour,q.right,q.up,ground,int(q.tile)));
    }
}
} // namespace veg::artwork
