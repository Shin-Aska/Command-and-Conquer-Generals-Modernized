#include "Artwork.h"

namespace veg::artwork {
namespace {
constexpr Vec Z{0,0,1},WhiteLight{1,1,1};
Vec perp(Vec a) {return {-a.y,a.x,0};}
Vec cross(Vec a,Vec b) {return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
float unit(float a) {return std::clamp(a,0.f,1.f);}
struct Random {
    int seed,n=0;
    float operator()() {return art::randomAt(seed,++n,211);}
    float range(float a,float b) {return a+(b-a)*(*this)();}
};

struct Paint {
    std::vector<Pixel> pixels=std::vector<Pixel>(AtlasSize*AtlasSize);
    void dab(int tile,int x,int y,Vec c,float alpha=1) {
        if(x<1 || y<1 || x>=Side-1 || y>=Side-1) return;
        int offset=(tile/Across*Side+y)*AtlasSize+(tile%Across*Side+x);
        unsigned a=unsigned(255*unit(alpha)+.5f);
        c={unit(c.x),unit(c.y),unit(c.z)};
        pixels[offset]=colour(c*(a/255.f),a);
    }

    // Lanceolate leaves with a lit vein and a shaded half. Overlapping
    // individual leaves leave small holes through the edge of each clump.
    void leaf(int tile,Vec p,float a,float length,float width,float light) {
        const Vec d=along(a),s=perp(d);
        const float scale=length/width;
        for(float i=0;i<length;i+=.62f) {
            float t=i/length,r=width*(1-fabsf(2*t-1)*fabsf(2*t-1))*(.78f+.40f*(1-t));
            for(float j=-r;j<=r;j+=.6f) {
                Vec xy=p+d*i+s*(j+1.2f*sinf(3.14f*t));
                float gain=light*(.72f+t*.28f)*(fabsf(j)<.4f?1.24f:j<0?.86f:1);
                if(scale>10) gain*=.93f+.07f*sinf(j*4+t*13);
                dab(tile,int(xy.x),int(xy.y),Vec{.97f,1,.88f}*gain);
            }
        }
    }
    void canopy(int tile) {
        Random rnd{tile+82};
        if(tile==Frond) {
            for(int k=4;k<121;++k) {
                for(int j=-1;j<=1;++j) dab(tile,64+j,k,Vec{.87f,.85f,.52f});
                float len=powf(sinf(k*art::Tau/252),.55f)*rnd.range(40,60);
                if(k%3==1) for(float sign:{1.f,-1.f}) {
                    leaf(tile,{64,float(k),0},art::Tau*.25f-sign*rnd.range(.88f,1.30f),len,2.4f,rnd.range(.59f,1));
                }
            }
            return;
        }
        for(int layer=0;layer<3;++layer) for(int k=0;k<21;++k) {
            float a=rnd()*art::Tau;
            Vec d=along(a);
            Vec c=Vec{64,62,0}+d*(sqrtf(rnd())*(47-6*layer));
            float baseline=rnd.range(.47f,.68f)+.105f*layer;
            for(int i=0;i<22;++i) {
                float rot=rnd()*art::Tau;
                Vec pos=c+along(rot)*(sqrtf(rnd())*rnd.range(7,18));
                float light=baseline*rnd.range(.68f,1.32f);
                leaf(tile,pos,rot+rnd.range(-.7f,.7f),rnd.range(6,tile==Needles?19:12),
                     rnd.range(1.8f,tile==Russet?5.f:3.9f)*(tile==Needles?.47f:1),light);
            }
        }
    }
    // Tile the inner 92 texels, continuing the field through the bilinear
    // filter border. Integer rotations keep both axes periodic at every octave.
    static float turbulence(float x,float y,int salt) {
        auto octave=[&](int a,int b,int period) {
            float u=a*x-b*y,v=b*x+a*y;
            int i=int(floorf(u)),j=int(floorf(v));
            float s=art::smooth(u-i),t=art::smooth(v-j);
            auto point=[&](int p,int q) {
                return art::randomAt((p+2*period)%period,(q+2*period)%period,salt+a);
            };
            auto row=[&](int k){return point(i,k)*(1-s)+point(i+1,k)*s;};
            return row(j)*(1-t)+row(j+1)*t;
        };
        return unit(.5f+1.44f*(.50f*octave(4,0,4)+.27f*octave(5,5,5)+
            .15f*octave(0,16,16)+.08f*octave(21,-21,21)-.5f));
    }
    void effects() {
        // Periodic resistance to scorching on leaves. The surrounding 16
        // texels preserve the adjacent tiles' colours at the coarsest mip.
        constexpr int N=Side-2*Guard;
        for(int j=0;j<N;++j) for(int i=0;i<N;++i) {
            float s=(i-1.5f)/(N-4),t=(j-1.5f)/(N-4);
            dab(ScorchNoise,i+Guard,j+Guard,{0,turbulence(s,t,491),0});
        }
        for(int j=0;j<Side;++j) for(int i=0;i<Side;++i) {
            float x=(i+.5f)/Side*2-1,y=(j+.5f)/Side*2-1;
            float r=sqrtf(x*x+y*y);
            float n=noise(x*3,y*3,21)*.55f+noise(x*7,y*7,22)*.27f+
                    noise(x*17,y*17,23)*.13f+noise(x*39,y*39,24)*.05f;
            float v=noise(x*3+5,y*3,25);
            float plume=art::smooth((1-r+(n-.64f)*.82f)*2.2f);
            float edge=art::smooth((1-r)*5);
            dab(Smoke,i,j,WhiteLight*(.43f+.52f*n-.13f*y),plume*edge*(.49f+.49f*v));
            dab(Dust,i,j,Vec{1,.92f,.79f}*(.78f+.22f*n),plume*edge);
            dab(Shadow,i,j,WhiteLight,art::smooth((1-r)*1.36f)*(.76f+.24f*v));
            dab(Halo,i,j,WhiteLight,powf(unit(1-r),2.2f));
            dab(Spark,i,j,Vec{1,.84f,.49f},art::smooth((.85f-r)*4));
            dab(Streak,i,j,WhiteLight,art::smooth(1-r));
            dab(Circle,i,j,WhiteLight,art::smooth((.048f-fabsf(.92f-r))*40));
            dab(Square,i,j,WhiteLight,art::smooth((.04f-fabsf(.92f-std::max(fabsf(x),fabsf(y))))*45));
            float heat=unit(1-r+.64f*(n-.48f));
            Vec fire={1,.19f+.86f*art::smooth(heat*1.5f),.03f+.85f*art::smooth((heat-.43f)*1.95f)};
            dab(Fireball,i,j,fire,art::smooth(heat*2.6f)*edge);
            if(i>=Guard && j>=Guard && i<Side-Guard && j<Side-Guard) {
                float coal=art::smooth((.59f-r*.46f+.42f*(v-.5f)-n)*8);
                float glint=art::smooth((art::randomAt(i,j,875)-.87f)*12);
                dab(Cinders,i,j,{1,.19f+.59f*glint,.028f+.21f*glint},
                    art::smooth((.75f-r)*6)*coal*(.30f+.70f*glint));
                continue;
            }
            // Preserve the pre-existing filter borders at all five levels.
            dab(FilterPad,i,j,WhiteLight);
            float u=(y+1)*.5f;
            float curve=.27f*sinf(y*5+1.1f)+.16f*sinf(y*11+1.2f);
            float tongue=fabsf(x-curve*(1-u))+.31f*(1-u)+.92f*(.5f-n);
            float hot=unit(1.5f*u-tongue*.78f);
            float alpha=art::smooth((.91f*powf(unit(sinf(u*art::Tau*.5f)),.62f)*(.54f+u*.63f)-tongue)*4);
            dab(ScorchNoise,i,j,Vec{1,.12f+.88f*hot,.012f+.67f*hot*hot*hot},alpha*edge);
            dab(Cinders,i,j,Vec{1,.63f,.19f},unit((art::randomAt(i,j,875)-.987f)*140)*edge);
        }
    }
};

struct Geometry {
    Mesh result;
    void face(Vec a,Vec b,Vec c,Vec d,Vec normal,Vec tint,int tile=-1,float from=0,float to=1) {
        const Pixel col=colour(tint,tile<0?0:255);
        if(tile<0) tile=0; // Solid faces do not read a leaf texture.
        auto add=[&](Vec p,float u,float v){
            constexpr float pad=2;
            result.vertices.push_back({p,normal,col,(tile%Across*Side+pad+u*(Side-2*pad))/AtlasSize,
                                                   (tile/Across*Side+pad+v*(Side-2*pad))/AtlasSize});
        };
        add(a,0,from);add(b,1,from);add(c,1,to);add(d,0,to);
        result.quad(false);
    }
    void cylinder(Vec a,Vec b,float lower,float upper,Vec bark,int segments=6) {
        Vec axis=art::normalized(b-a);
        Vec x=art::normalized(cross(axis,fabsf(axis.z)>.8f?Vec{1,0,0}:Z)),y=cross(axis,x);
        auto radial=[&](int n){
            float phi=art::Tau*n/segments;
            return x*cosf(phi)+y*sinf(phi);
        };
        for(int i=0;i<segments;++i) {
            Vec p=radial(i),q=radial(i+1);
            face(a+p*lower,a+q*lower,b+q*upper,b+p*upper,art::normalized(p+q),
                 bark*(.88f+.18f*art::randomAt(i,segments,704)));
        }
    }
    void box(Vec p,Vec extent,Vec c) {
        Vec x{extent.x,0,0},y{0,extent.y,0},z{0,0,extent.z};
        auto panel=[&](Vec a,Vec u,Vec v,Vec n){face(p+a-u-v,p+a+u-v,p+a+u+v,p+a-u+v,n,c);};
        panel(x,y,z,{1,0,0});panel(x*-1,y,z,{-1,0,0});
        panel(y,x,z,{0,1,0});panel(y*-1,x,z,{0,-1,0});
        panel(z,x,y,Z);panel(z*-1,x,y,{0,0,-1});
    }

    void crown(Vec p,float size,int kind,float gain,Random& rnd) {
        float rot=rnd()*art::Tau;
        Vec tint=kind==Maple?Vec{.96f,.48f,.13f}:kind==Pine?Vec{.24f,.51f,.30f}:Vec{.47f,.72f,.21f};
        int tile=kind==Maple?Russet:kind==Pine?Needles:Leaves;
        for(int i=0;i<6;++i) {
            Vec side=along(rot+i*2.4f);
            Vec normal=art::normalized(side+Z*(i==5?6.f:rnd.range(-.27f,1.2f)));
            Vec center=p+normal*(size*(i==5?.45f:.25f));
            Vec x=perp(side)*size*rnd.range(.86f,1.1f);
            Vec y=art::normalized(cross(normal,x))*size*rnd.range(.78f,1.13f);
            face(center-x-y,center+x-y,center+x+y,center-x+y,normal,
                 tint*gain*rnd.range(.79f,1.06f),tile);
        }
    }

    void tree(Model kind) {
        Random rnd{381+kind};
        const Vec bark=kind==Palm?Vec{.49f,.38f,.24f}:Vec{.34f,.235f,.149f};
        Vec stem={0,0,-.036f};
        float radius=kind==Palm?.024f:.031f;
        for(int n=0;n<7;++n) {
            Vec dir=along(n*art::Tau/7);
            cylinder(dir*.076f-Z*.015f,stem+Z*.14f,.012f,.019f,bark,4);
        }
        for(int n=1;n<=7;++n) {
            float k=n/7.f;
            Vec next{kind==Palm?.073f*sinf(k*2):.022f*sinf(k*7),.016f*sinf(4*k),k*(kind==Palm?.87f:.91f)};
            float top=.004f+(kind==Palm?.012f:.024f*(1-k));
            cylinder(stem,next,radius,top,bark,n<4?8:6);
            stem=next;radius=top;
        }
        if(kind==Palm) {
            for(int i=0;i<16;++i) {
                Vec axis=along(i*2.399f);
                float reach=rnd.range(.25f,.42f),drop=rnd.range(.13f,.44f);
                Vec across=perp(axis)*rnd.range(.06f,.092f);
                auto curve=[&](float t){return stem+axis*(t*reach)+Z*(.33f*t-drop*t*t*1.42f);};
                for(int j=0;j<6;++j) {
                    float u=j/6.f,v=(j+1)/6.f;
                    Vec a=curve(u),b=curve(v);
                    face(a-across,a+across,b+across,b-across,art::normalized(cross(across,b-a))*-1,
                         Vec{.38f,.68f,.25f}*(.67f+.33f*i/16.f),Frond,u,v);
                }
            }
            return;
        }
        int count=kind==Pine?25:19;
        for(int i=0;i<count;++i) {
            float t=float(i)/count;
            float z=kind==Pine?.19f+t*.66f:.28f+t*.51f;
            Vec dir=along(i*2.4f+rnd.range(-.23f,.23f));
            float reach=(kind==Pine?.214f*(1-t*.86f):.255f*(1-t*t*.78f))*rnd.range(.81f,1.12f);
            Vec a{.022f*sinf(z*7/.91f),.016f*sinf(4*z/.91f),z};
            Vec b=a+dir*(reach*.54f)+Z*rnd.range(.018f,.085f);
            Vec c=a+dir*reach+Z*(kind==Pine?.02f:rnd.range(.13f,.20f));
            cylinder(a,b,.013f,.008f,bark,5);
            cylinder(b,c,.008f,.002f,bark,4);
            cylinder(b,c+perp(dir)*.06f-Z*.052f,.005f,.001f,bark,3);
            float size=kind==Pine?.158f*(1-.47f*t):rnd.range(.134f,.207f);
            crown(c,size,kind,.64f+.46f*t,rnd);
        }
        crown(stem,kind==Pine?.089f:.133f,kind,1.04f,rnd);
    }

    void crawler(bool tank) {
        const Vec black{.105f,.104f,.094f},rubber{.155f,.143f,.128f},steel{.34f,.35f,.34f};
        const Vec paint=tank?Vec{.74f,.19f,.083f}:Vec{.95f,.55f,.115f};
        const Vec cream{.91f,.86f,.67f},glass{.135f,.235f,.29f};
        box({0,0,2.68f},{7,3.82f,1.65f},rubber);
        for(float sign:{-1.f,1.f}) {
            float y=sign*4.45f;
            box({0,y,1.48f},{7.35f,1.16f,1.42f},black);
            for(int n=-4;n<=4;++n) {
                float x=n*1.53f;
                cylinder({x,y,1.5f},{x,y+sign*1.23f,1.5f},.86f,.86f,steel,9);
                box({x,y+sign*1.25f,1.49f},{.46f,.1f,.46f},rubber);
                box({x,y+sign*1.35f,1.5f},{.23f,.05f,.23f},steel);
            }
            for(int k=-8;k<=8;++k) {
                box({.875f*k,y,2.84f},{.21f,1.29f,.16f},steel);
                box({.875f*k,y,.18f},{.21f,1.29f,.15f},rubber);
            }
            box({.12f,y,3.12f},{7.67f,1.25f,.21f},paint);
            box({5.3f,y,3.6f},{1.2f,.85f,.32f},rubber);
            box({6.52f,y,3.6f},{.05f,.64f,.25f},cream);
        }
        box({0,0,4.3f},{6.6f,3.82f,1.06f},paint);
        if(tank) {
            // Two banded tanks mounted transversely across the rear deck.
            for(float x:{-5.75f,-3.36f}) {
                cylinder({x,-4,5.94f},{x,4,5.94f},1.16f,1.16f,paint,12);
                for(float y:{-4.f,-2.5f,2.5f,4.f}) {
                    cylinder({x,y-.18f,5.94f},{x,y+.18f,5.94f},1.23f,1.23f,steel,12);
                    if(fabsf(y)==4) cylinder({x,y,5.94f},{x,y*1.06f,5.94f},1.12f,.04f,rubber,12);
                }
            }
            for(float y:{-4.4f,4.4f}) {
                box({-2.8f,y,3.5f},{3.9f,.78f,.24f},black);
                for(int i=0;i<7;++i) box({-5.9f+i,y,3.8f},{.16f,.75f,.1f},steel);
                box({3.1f,y,3.49f},{1,.85f,.12f},cream);
            }
            return;
        }
        box({-2.5f,0,5.52f},{3.15f,3.32f,.37f},rubber);
        for(int i=0;i<10;++i) box({-5.2f+.56f*i,0,5.94f},{.12f,2.7f,.09f},steel);
        box({2.86f,0,6.63f},{2.45f,3.15f,1.63f},glass);
        for(float x:{.4f,3.1f,5.34f}) for(float y:{-3.17f,3.17f}) box({x,y,6.7f},{.17f,.17f,1.55f},paint);
        box({2.86f,0,8.27f},{2.77f,3.55f,.31f},cream);
        box({3.1f,0,8.73f},{.54f,1.37f,.16f},rubber);
        box({3.1f,0,9.1f},{.44f,1.25f,.24f},{1,.39f,.042f});
        cylinder({-.49f,3,5},{-.49f,3,9},.27f,.27f,black,7);
        cylinder({-5,-3,5},{-5,-3,12},.09f,.037f,black,4);
        box({7.61f,0,1.89f},{.69f,5.98f,1.42f},steel);
        box({8.12f,0,.63f},{.41f,6.1f,.32f},rubber);
        for(int j=-4;j<=4;++j) box({8.33f,j*1.25f,2.99f},{.046f,.37f,.28f},paint);
    }

    void turret() {
        const Vec dark{.19f,.17f,.15f},iron{.39f,.38f,.34f},rust{.87f,.28f,.09f},brass{1,.68f,.20f};
        cylinder({0,0,5.22f},{0,0,7.02f},3.6f,3.1f,dark,14);
        box({0,0,7.03f},{2.9f,2.67f,.91f},rust);
        cylinder({-.8f,0,7.85f},{-.8f,0,8.3f},1.56f,1.46f,iron,12);
        cylinder({-.8f,0,8.3f},{-.8f,0,8.44f},1.46f,.03f,dark,12);
        box({-.84f,0,8.5f},{.19f,.69f,.08f},iron);
        for(float y:{-2.6f,2.6f}) box({1.8f,y,7.3f},{1.59f,.35f,.5f},brass);
        cylinder({2.32f,0,7.1f},{9.4f,0,7.1f},1.21f,.72f,iron,10);
        for(float x:{4.f,6.f,8.f})
            cylinder({x,0,7.1f},{x+.37f,0,7.1f},1.18f,1.18f,dark,10);
        cylinder({9,0,7.1f},{10.8f,0,7.1f},.85f,1.2f,brass,10);
    }

    // A leaning trunk and broken limbs vary the silhouette as the instance turns.
    void snag() {
        Random rnd{935};
        const Vec bark{.46f,.35f,.24f};
        const Vec trunk[]={{0,0,-.08f},{.017f,-.015f,.15f},{-.031f,.013f,.33f},
            {-.017f,.03f,.53f},{.07f,.026f,.69f},{.098f,.092f,.85f},{.067f,.133f,.99f}};
        const float radius[]={.061f,.038f,.028f,.022f,.015f,.008f,.001f};
        for(int k=0;k<5;++k)
            cylinder(trunk[1]*.62f,along(2.4f*k)*(.082f+.024f*(k%3))-Z*.017f,.031f,.007f,bark*.68f,4);
        for(int i=0;i<6;++i) {
            cylinder(trunk[i],trunk[i+1],radius[i],radius[i+1],bark*(.68f+.083f*i),5);
            if(!i) continue;
            for(int j=0;j<2;++j) {
                Vec d=along(2.4f*i+2.8f*j+rnd.range(-.52f,.52f));
                const float reach=rnd.range(.19f,.41f)*(1.18f-.12f*i)*(d.x<-.4f?.58f:1.f);
                Vec a=trunk[i]+(trunk[i+1]-trunk[i])*(.36f*j);
                Vec b=a+(d+Z*rnd.range(.18f,.98f))*(reach*.55f);
                Vec c=b+(d+perp(d)*rnd.range(-.74f,.74f)+Z*1.14f)*(reach*.53f);
                Vec fork=b+(d*.34f+perp(d)*rnd.range(-.77f,.77f)+Z)*(.49f*reach);
                const float w=radius[i]*.64f;
                cylinder(a,b,w,w*.64f,bark,4);
                cylinder(b,c,w*.64f,.001f,bark,3);
                cylinder(b,fork,w*.46f,.001f,bark,3);
                if(i<4) cylinder((b+c)*.5f,c+(d*.74f-Z*.56f)*(.17f*reach),w*.26f,.001f,bark,3);
            }
        }
    }
    void fir() {
        Random rnd{935};
        cylinder(Z*-.12f,Z*.95f,.033f,.004f,{.31f,.19f,.12f},5);
        for(int i=0;i<12;++i) {
            float t=i/12.f;
            Vec d=along(i*2.4f);
            float reach=(.095f+.24f*(1-t))*rnd.range(.81f,1.08f);
            Vec p=Z*(.23f+.67f*t);
            Vec a=perp(d)*reach*.86f;
            Vec foot=p+d*reach-Z*.09f;
            Vec head=p-d*(reach*.43f)+Z*.18f;
            Vec tint=Vec{.25f,.45f,.24f}*(.73f+.41f*t)*rnd.range(.89f,1.11f);
            face(foot-a,foot+a,head+a*.51f,head-a*.51f,art::normalized(d+Z),tint,Needles);
        }
    }

    void missile() {
        const Vec casing{.74f,.74f,.64f},red{.87f,.16f,.056f},fin{.32f,.34f,.35f};
        cylinder({},Z*7,.08f,2.15f,red,12);
        cylinder(Z*7,Z*22,2.15f,2.15f,casing,12);
        cylinder(Z*22,Z*26,2.15f,1.4f,fin,12);
        for(float z:{8.f,19.f}) cylinder(Z*z,Z*(z+1.3f),2.22f,2.22f,red,12);
        for(int n=0;n<4;++n) {
            Vec side=along(n*art::Tau/4);
            face(Z*16+side*2,Z*23+side*5,Z*26+side*5,Z*26+side,perp(side),red);
        }
    }
    void depot() {
        const Vec pad{.54f,.515f,.46f},wall{.78f,.723f,.596f},metal{.22f,.26f,.265f};
        const Vec roof{.31f,.43f,.46f},ridge{.445f,.535f,.524f},red{.81f,.31f,.135f};
        box({0,0,-2.45f},{PadX,PadY,3.48f},pad);
        box({-1,2,6},{14,9,5.1f},wall);
        for(int i=-15;i<=13;i+=4) {
            box({float(i),-7,6.2f},{.31f,.38f,5.16f},metal);
            box({float(i),11,6.2f},{.31f,.38f,5.16f},metal);
        }
        // An actual pitched roof with raised seams, cap and overhanging eaves.
        for(float sign:{-1.f,1.f}) {
            Vec u{15,0,0},a{-1,2,14.4f},b{-1,2+10.2f*sign,11.1f};
            Vec normal=art::normalized({0,sign*.324f,1});
            face(a-u,a+u,b+u,b-u,normal,roof);
            for(int k=-16;k<=14;k+=2)
                cylinder({float(k),a.y,a.z},{float(k),b.y,b.z},.13f,.13f,ridge,4);
            box(b,{15.16f,.18f,.28f},metal);
            for(float side:{-1.f,1.f}) {
                Vec c={-1+side*14,2,11};
                face(c,c+Z*3.39f,c+Vec{0,sign*9.8f,0},c,{side,0,0},wall);
            }
            for(int j=-1;j<=1;++j) {
                float x=-1+14.06f*sign;
                box({x,2+j*5.f,7.45f},{.08f,1.91f,1.54f},metal);
                box({x+sign*.11f,2+j*5.f,7.45f},{.07f,1.66f,1.28f},{.28f,.42f,.49f});
            }
        }
        box({-1,2,14.48f},{15.11f,.34f,.17f},ridge);
        for(float x:{-8.f,6.f}) {
            box({x,-7.58f,4.83f},{4.32f,.18f,3.93f},metal);
            for(int i=0;i<10;++i) box({x,-7.81f,1.58f+i*.716f},{3.92f,.12f,.31f},ridge);
            box({x,-8,8.94f},{4.45f,.34f,.24f},red);
            for(float sign:{-1.f,1.f}) box({x+4.52f*sign,-9,2.23f},{.19f,.18f,1.27f},{.92f,.64f,.135f});
        }
        for(int i=0;i<8;++i) box({-15.f+4*i,-12.33f,1.07f},{1.f,.16f,.035f},wall);
        for(float x:{-11.f,-5.f}) {
            box({x,5.45f,13.8f},{2.35f,1.71f,1.26f},metal);
            box({x,5.45f,15.15f},{2.53f,1.89f,.18f},pad);
            for(int k=-3;k<=3;++k) box({x+k*.52f,5.45f,15.38f},{.14f,1.35f,.08f},metal);
        }
        for(float x:{16.f,-17.f}) for(float y:{6.f,9.8f}) {
            box({x,y,2.61f},{1.51f,1.66f,1.57f},{.59f,.41f,.23f});
            for(float i:{-.86f,.86f}) box({x+i,y,2.62f},{.13f,1.72f,1.65f},metal);
        }
    }
};
} // namespace

std::vector<Pixel> atlas() {
    Paint p;
    for(int i=Leaves;i<=Needles;++i) p.canopy(i);
    p.effects();
    return std::move(p.pixels);
}
Mesh model(Model type) {
    Geometry g;
    if(type==Depot) g.depot();
    else if(type==Crawler || type==TankHull) g.crawler(type==TankHull);
    else if(type==Turret) g.turret();
    else if(type==Missile) g.missile();
    else if(type==Fir) g.fir();
    else if(type==Snag) g.snag();
    else g.tree(type);
    return std::move(g.result);
}
} // namespace veg::artwork
