#pragma once
#include "Renderer.h"
#include "Tour.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace veg {
// The overlay lives entirely outside the timed rendering path. Hit boxes and
// their labels come from the same layout, including after a window resize.
struct Overlay {
    struct Button {int x,y,w,h;SDL_Keycode key;};
    int width=0,height=0,scale=1,mx=-1,my=-1;
    const Tour* tour=nullptr;
    bool paused=false,visible=true;
    bool interactions=true,details=false,multiMap=false;
    Tool tool=Tool::Pan;
    Scenario scenario=Scenario::Trees;
    std::string message;
    Mesh mesh;
    std::vector<Button> buttons;
    static constexpr Pixel ink=0xff1c1912,white=0xffecf4ee,muted=0xffbfc9c0,
                           mint=0xffa8f0b1,gold=0xff89cdff,slate=0xff39342a,base=0xf51d1a12;

    SDL_Keycode at(float x,float y) const {
        if(visible) for(auto b:buttons) if(x>=b.x && x<b.x+b.w && y>=b.y && y<b.y+b.h) return b.key;
        return 0;
    }
    bool blocks(float x,float y) const {
        if(!visible) return false;
        if(tour) return at(x,y) || y<=29*scale || y>=height-28*scale;
        if(at(x,y) || y<=29*scale || y>=height-(interactions?59:33)*scale) return true;
        if(y>=38*scale && y<=97*scale && interactions && (x<395*scale ||
           (x>width-280*scale && y<=(scenario==Scenario::Nuclear?97:tankDemo(scenario)?76:55)*scale)))
            return true;
        return details && y>height-108*scale && (x<260*scale || x>width-260*scale);
    }
    // Same small bitmap alphabet as the standalone WaterPreviewColorPanel.

    static std::array<uint8_t, 7> glyph(char c)
    {
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        switch (c) {
            case 'A': return {{14,17,17,31,17,17,17}};
            case 'B': return {{30,17,17,30,17,17,30}};
            case 'C': return {{14,17,16,16,16,17,14}};
            case 'D': return {{30,17,17,17,17,17,30}};
            case 'E': return {{31,16,16,30,16,16,31}};
            case 'F': return {{31,16,16,30,16,16,16}};
            case 'G': return {{14,17,16,23,17,17,15}};
            case 'H': return {{17,17,17,31,17,17,17}};
            case 'I': return {{14,4,4,4,4,4,14}};
            case 'J': return {{7,2,2,2,18,18,12}};
            case 'K': return {{17,18,20,24,20,18,17}};
            case 'L': return {{16,16,16,16,16,16,31}};
            case 'M': return {{17,27,21,21,17,17,17}};
            case 'N': return {{17,25,25,21,19,19,17}};
            case 'O': return {{14,17,17,17,17,17,14}};
            case 'P': return {{30,17,17,30,16,16,16}};
            case 'Q': return {{14,17,17,17,21,18,13}};
            case 'R': return {{30,17,17,30,20,18,17}};
            case 'S': return {{15,16,16,14,1,1,30}};
            case 'T': return {{31,4,4,4,4,4,4}};
            case 'U': return {{17,17,17,17,17,17,14}};
            case 'V': return {{17,17,17,17,17,10,4}};
            case 'W': return {{17,17,17,21,21,21,10}};
            case 'X': return {{17,17,10,4,10,17,17}};
            case 'Y': return {{17,17,10,4,4,4,4}};
            case 'Z': return {{31,1,2,4,8,16,31}};
            case '0': return {{14,17,19,21,25,17,14}};
            case '1': return {{4,12,4,4,4,4,14}};
            case '2': return {{14,17,1,2,4,8,31}};
            case '3': return {{30,1,1,14,1,1,30}};
            case '4': return {{2,6,10,18,31,2,2}};
            case '5': return {{31,16,16,30,1,1,30}};
            case '6': return {{14,16,16,30,17,17,14}};
            case '7': return {{31,1,2,4,8,8,8}};
            case '8': return {{14,17,17,14,17,17,14}};
            case '9': return {{14,17,17,15,1,1,14}};
            case '#': return {{10,10,31,10,31,10,10}};
            case '%': return {{25,25,2,4,8,19,19}};
            case '/': return {{1,1,2,4,8,16,16}};
            case '-': return {{0,0,0,31,0,0,0}};
            case '+': return {{0,4,4,31,4,4,0}};
            case '.': return {{0,0,0,0,0,6,6}};
            case ':': return {{0,6,6,0,6,6,0}};
            default: return {{0,0,0,0,0,0,0}};
        }
    }

    void rect(int x,int y,int w,int h,Pixel colour) {
        if(mesh.vertices.size()>65531) throw std::runtime_error("Overlay exceeded its 16-bit index range");
        for(int i:{0,1,2,3}) {
            float u=(x+(i==1 || i==2?w:0))*2.f/width-1;
            float v=1-(y+(i>=2?h:0))*2.f/height;
            mesh.vertices.push_back({{u,v,0},{},colour,0,0});
        }
        mesh.quad(false);
    }

    void text(int x,int y,const std::string& label,Pixel colour,int unit=0) {
        if(!unit) unit=scale;
        for(auto ch:label) {
            const auto rows=glyph(ch);
            for(int row=0;row<7;++row) for(int col=0;col<5;) {
                int start=col;
                while(col<5 && (rows[row]&(16>>col))) ++col;
                if(col==start) ++col;
                else rect(x+start*unit,y+row*unit,(col-start)*unit,unit,colour);
            }
            x+=6*unit;
        }
    }

    int button(int x,int y,int w,const std::string& label,SDL_Keycode key,bool active) {
        int h=17*scale;
        buttons.push_back({x,y,w,h,key});
        bool hot=at(mx,my)==key;
        rect(x,y,w,h,active?mint:hot?0xff554d3d:slate);
        text(x+(w-int(label.size()*6-1)*scale)/2,y+5*scale,label,active?ink:white);
        return x+w+2*scale;
    }

    void underline(int x,int y,const std::string& name,Pixel colour) {
        rect(x,y,4*scale,7*scale,colour);
        text(x+9*scale,y,name,colour);
    }

    void summary(int x,int y,int w,Mode mode,const Stats& s) {
        const int k=scale;
        const bool gpu=mode==Mode::Instanced;
        Pixel tint=gpu?mint:gold;
        char data[96];
        auto name=gpu?"GPU INSTANCED":mode==Mode::Current?"CURRENT":"CPU EXPANDED";
        rect(x,y,w,36*k,base);
        underline(x+9*k,y+7*k,name,tint);
        std::snprintf(data,sizeof data,"%u CLUMPS",s.clumps);
        text(x+w-(9+int(std::strlen(data))*6)*k,y+7*k,data,white);
        std::snprintf(data,sizeof data,"%.2f MIB  %u BLADE DRAWS",s.geometry/1048576.,s.bladeDraws);
        text(x+9*k,y+22*k,data,muted);
        if(w>=240*k) {
            std::snprintf(data,sizeof data,"%u TUFTS",s.tufts);
            text(x+w-(9+int(std::strlen(data))*6)*k,y+22*k,data,muted);
        }
    }

    void health(const Stats& s) {
        const int k=scale;
        const int px=int(s.probeX*width),py=int(s.probeY*height);
        if(s.probeHp<0 || px<=26*k || px>=width-26*k ||
           py<=(tour?35:103)*k || py>=height-(tour?37:75)*k) return;
        rect(px-24*k,py-5*k,48*k,7*k,ink);
        rect(px-22*k,py-3*k,44*k,3*k,slate);
        rect(px-22*k,py-3*k,44*k*s.probeHp/100,3*k,s.exposed?gold:mint);
        rect(px-2*k,py+2*k,4*k,2*k,ink);
        rect(px-k,py+4*k,2*k,k,ink);
    }

    void guide(const std::string& scene,const Stats& s) {
        const int k=scale;
        char info[96];
        std::snprintf(info,sizeof info,"%02d / %02d   %s",tour->chapter+1,int(Tour::Count),scene.substr(0,23).c_str());
        text(34*k,11*k,info,mint);
        int x=button(width-319*k,6*k,63*k,"PGUP PREV",SDLK_PAGEUP,false);
        x=button(x,6*k,69*k,"PGDN NEXT",SDLK_PAGEDOWN,false);
        x=button(x,6*k,85*k,paused?"SPACE PLAY":"SPACE PAUSE",SDLK_SPACE,paused);
        button(x,6*k,86*k,"F9 MANUAL",SDLK_F9,false);
        if(s.falloutLeft)
            std::snprintf(info,sizeof info,"FIELD %.1f S  /  %u FIRES",s.falloutLeft/float(Hertz),s.groundFires);
        else if(scenario==Scenario::Nuclear)
            std::snprintf(info,sizeof info,"%s  /  %u DOWN",s.tick<Fallout::Impact?"INBOUND":"CLEAR",s.falling);
        else if(scenario==Scenario::Trees && tour->chapter!=Tour::Brush)
            std::snprintf(info,sizeof info,"%u CLUMPS / %u SHRUBS / %u FERNS / %u EDGE TREES",
                          s.clumps,s.shrubs,s.ferns,s.edgeTrees);
        else
            std::snprintf(info,sizeof info,"%u DOWN  /  %u FIRES  /  %u PATCHES",
                          s.falling,s.burning+s.fires,s.hotZones);
        health(s);
        std::string readout=info;
        if(s.probeHp>=0) readout+="  /  "+std::to_string(s.probeHp)+" HP";
        rect(0,height-28*k,width,28*k,base);
        rect(0,height-28*k,width*(tour->frame+1)/Tour::length,2*k,mint);
        text(12*k,height-16*k,tour->caption,white);
        if(int(readout.size()+std::strlen(tour->caption))*6+30<=width/k)
            text(width-(12+int(readout.size())*6)*k,height-16*k,readout,s.exposed?gold:mint);
    }

    const Mesh& paint(int w,int h,const std::string& scene,const std::string& device,
                      const Camera& c,const Options& o,const Stats& left,const Stats& right,float fps) {
        width=w;height=h;scale=std::clamp(std::min(w/(tour?620:660),h/350),1,4);
        buttons.clear();mesh.vertices.clear();mesh.indices.clear();
        if(!visible) return mesh;
        const int k=scale;
        bool split=o.mode==Mode::Split;
        if(split) {
            int x=int(o.split*w),y=h/2;
            rect(x-k,0,2*k,h,0x60000000);
            rect(x,0,1,h,white);
            rect(x-10*k,y-15*k,20*k,30*k,base);
            for(int i:{-3,2}) rect(x+i*k,y-5*k,k,10*k,white);
        }
        rect(0,0,w,29*k,base);
        // Three leaves, with the taller one at the centre.
        for(int i=0;i<13;++i) {
            rect((17+i/4)*k,(20-i)*k,2*k,k,mint);
            if(i<10) rect((15-i/2)*k,(20-i)*k,2*k,k,0xff67b486);
            if(i<8) rect((20+i/2)*k,(20-i)*k,2*k,k,0xff79d2a7);
        }
        if(tour) {guide(scene,right);return mesh;}
        if(w<580*k) {
            text(34*k,11*k,"VEGETATION",white);
            text(w-81*k,11*k,split?"COMPARE":modesForUI(o.mode),mint);
            return mesh;
        }
        text(34*k,11*k,"VEGETATION",white);
        int x=w/2-151*k;
        if(interactions && x>=168*k) button(104*k,6*k,60*k,"F9 TOUR",SDLK_F9,false);
        x=button(x,6*k,70*k,"1 CURRENT",SDLK_1,o.mode==Mode::Current);
        x=button(x,6*k,78*k,"2 EXPANDED",SDLK_2,o.mode==Mode::Expanded);
        x=button(x,6*k,82*k,"3 INSTANCED",SDLK_3,o.mode==Mode::Instanced);
        button(x,6*k,68*k,"4 SPLIT",SDLK_4,split);
        std::string gpu=device;
        if(gpu.find("UHD Graphics 770")!=std::string::npos) gpu="INTEL UHD 770";
        else if(gpu.find("RTX 4060")!=std::string::npos) gpu="RTX 4060";
        else gpu=gpu.substr(0,16);
        char data[96];
        if(paused) gpu+="  /  PAUSED";
        else if(fps>0) {
            std::snprintf(data,sizeof data,"  /  %.0f FPS",fps);
            gpu+=data;
        } else gpu+="  /  VULKAN";
        if(gpu.size()>25 && w<680*k) gpu=gpu.substr(0,gpu.find("  /"));
        text(w-(11+int(gpu.size())*6)*k,11*k,gpu,mint);

        auto label=scene.substr(0,24);
        std::snprintf(data,sizeof data,"  /  SPAN %.0f  /  %u PATCHES",c.span,right.visible);
        label+=data;
        const auto foliage=o.mode==Mode::Current?Foliage::Base:o.foliage;
        if(left.waiting || right.waiting) label+="  /  FILLING";
        if(interactions) {
            x=button(9*k,59*k,57*k,"Y LIVE",SDLK_Y,scenario==Scenario::Tank);
            x=button(x,59*k,61*k,"N LATE",SDLK_N,scenario==Scenario::Timed);
            x=button(x,59*k,65*k,"U QUENCH",SDLK_U,scenario==Scenario::Quench);
            x=button(x,59*k,64*k,"O SNOW",SDLK_O,o.snow);
            button(x,59*k,71*k,"F4 NUKE",SDLK_F4,scenario==Scenario::Nuclear);
            x=button(9*k,80*k,70*k,"F1 BASE",SDLK_F1,foliage==Foliage::Base);
            x=button(x,80*k,70*k,"F2 HIGH",SDLK_F2,foliage==Foliage::High);
            x=button(x,80*k,77*k,"F3 ULTRA",SDLK_F3,foliage==Foliage::Ultra);
            if(multiMap) x=button(x+7*k,80*k,68*k,"F7 MAP",SDLK_F7,false);
            button(x,80*k,68*k,"F8 VIEW",SDLK_F8,false);
        }
        if(split) button(w-9*k-133*k,38*k,133*k,"M MATCH COVERAGE",SDLK_M,o.match);
        if(interactions && !split) {
            if(scenario==Scenario::Nuclear)
                std::snprintf(data,sizeof data,"RADIATION %.1f S  /  %u FIRES  /  %u DOWN",
                    right.falloutLeft/float(Hertz),right.groundFires,right.falling);
            else if(tankDemo(scenario))
                std::snprintf(data,sizeof data,"%.1f S  /  WALL %u  /  SCORCHED TREES %u",
                              right.tick/float(Hertz),right.hotZones,right.scorchedTrees);
            else if(tool==Tool::Fire)
                std::snprintf(data,sizeof data,"HOLD OR DRAG  /  4 S  /  %u ACTIVE PATCHES",right.hotZones);
            else if(scenario==Scenario::Firewall || scenario==Scenario::Impact || right.hotZones)
                std::snprintf(data,sizeof data,"%u TREES  /  %u DOWN  /  %u ACTIVE PATCHES",
                              right.visibleTrees,right.falling,right.hotZones);
            else
                std::snprintf(data,sizeof data,"%u TREES  /  %u DOWN  /  %u BURNING  /  %u FIRES",
                              right.visibleTrees,right.falling,right.burning,right.fires);
            int n=14+int(std::strlen(data))*6;
            const char* tier=foliage==Foliage::Base?"  /  BASE FOLIAGE":
                             foliage==Foliage::High?"  /  HIGH FOLIAGE":"  /  ULTRA FOLIAGE";
            if(39+n+6*int(label.size()+std::strlen(tier))<=w/k) label+=tier;
            rect(w-(n+9)*k,38*k,n*k,17*k,base);
            text(w-(n+2)*k,43*k,data,right.hotZones||right.fires||right.burning?gold:white);
        }
        rect(9*k,38*k,int(14+label.size()*6)*k,17*k,base);
        text(16*k,43*k,label,white);
        if(scenario==Scenario::Nuclear) {
            const int bw=w<620*k?62:78;
            x=button(w-(3*bw+14)*k,80*k,(bw+1)*k,"F5 CLEAR",SDLK_F5,false);
            x=button(x,80*k,bw*k,"F6 FIRES",SDLK_F6,o.falloutFires);
            button(x,80*k,bw*k,"F10 HEAT",SDLK_F10,o.falloutHeat);
        }
        if(tankDemo(scenario) || scenario==Scenario::Nuclear) {
            int panelX=w-248*k;
            rect(panelX,59*k,239*k,17*k,base);
            const char* state=scenario==Scenario::Nuclear?
                (right.tick<Fallout::Impact?"INBOUND":right.falloutLeft?"ACTIVE":"CLEAR"):
                right.spraying?"SWEEP":right.hotZones?"WALL":
                              right.tick<SweepStart?"READY":"CLEAR";
            text(panelX+7*k,64*k,state,right.falloutLeft || right.fires || right.hotZones || right.burning?gold:mint);
            if(right.probeHp<0) text(panelX+91*k,64*k,
                scenario==Scenario::Nuclear && right.tick>=Fallout::Impact+3*Hertz?"NO CROSSING":"AWAITING VEHICLE",muted);
            else {
                auto tint=right.exposed?gold:mint;
                std::snprintf(data,sizeof data,"VEHICLE %d HP",right.probeHp);
                text(panelX+70*k,64*k,data,tint);
                rect(panelX+168*k,65*k,63*k,5*k,slate);
                rect(panelX+168*k,65*k,63*k*right.probeHp/100,5*k,tint);
                health(right);
            }
        }
        if(!message.empty()) {
            int box=int(16+message.size()*6)*k;
            const int top=103*k;
            rect((w-box)/2,top,box,19*k,ink);
            text((w-box)/2+8*k,top+6*k,message,mint);
        }

        int card=std::min((w-40*k)/2,248*k);
        int bottom=h-(interactions?26:0)*k;
        if(split) summary(10*k,bottom-79*k,card,o.match?Mode::Expanded:Mode::Current,left);
        if(split || details || !interactions)
            summary(split?w-10*k-card:10*k,bottom-79*k,card,split?Mode::Instanced:o.mode,right);
        if(!split && (details || !interactions) && w>590*k) {
            std::snprintf(data,sizeof data,"GRASS %.2f MIB   /   %u TRIANGLES",right.grassBytes()/1048576.,right.triangles);
            int n=14+int(std::strlen(data))*6;
            rect(w-(n+10)*k,bottom-61*k,n*k,18*k,base);
            text(w-(n+3)*k,bottom-56*k,data,white);
            if(interactions) {
                std::snprintf(data,sizeof data,"EFFECTS %.2f MIB  /  %u DRAWS",
                              (right.effectBytes+right.fireTargetBytes)/1048576.,right.effectDraws);
                int m=14+int(std::strlen(data))*6;
                rect(w-(m+10)*k,bottom-79*k,m*k,18*k,base);
                text(w-(m+3)*k,bottom-74*k,data,mint);
                std::snprintf(data,sizeof data,"%u SHRUBS  /  %u FERNS  /  %u EDGE TREES",
                             right.shrubs,right.ferns,right.edgeTrees);
                int a=14+int(std::strlen(data))*6;
                rect(w-(a+10)*k,bottom-97*k,a*k,18*k,base);
                text(w-(a+3)*k,bottom-92*k,data,white);
            }
        }
        if(interactions) {
            int y=h-52*k;
            rect(0,h-59*k,w,27*k,base);
            x=button(10*k,y,46*k,"Q PAN",SDLK_Q,tool==Tool::Pan);
            x=button(x,y,59*k,"E BLAST",SDLK_E,tool==Tool::Blast);
            x=button(x,y,53*k,"I FIRE",SDLK_I,tool==Tool::Fire);
            x=button(x,y,71*k,"V VEHICLE",SDLK_V,tool==Tool::Vehicle);
            x=button(x,y,59*k,"B BUILD",SDLK_B,tool==Tool::Build);
            x=button(x,y,59*k,"X CLEAR",SDLK_X,tool==Tool::Clear);
            x=button(x+7*k,y,59*k,"J GROVE",SDLK_J,false);
            x=button(x,y,53*k,"D DEMO",SDLK_D,scenario==Scenario::Mixed);
            x=button(x,y,59*k,"R RESET",SDLK_R,false);
            if(w>=x+148*k) x=button(x,y,53*k,"A WALL",SDLK_A,scenario==Scenario::Firewall);
            if(w>=x+142*k) x=button(x,y,47*k,"P HIT",SDLK_P,scenario==Scenario::Impact);
            if(w>=x+148*k) x=button(x,y,53*k,"K WAVE",SDLK_K,scenario==Scenario::Shockwave);
            if(w>=x+85*k) button(w-84*k,y,74*k,"TAB STATS",SDLK_TAB,details);
        }
        rect(0,h-33*k,w,33*k,base);
        int y=h-25*k;
        x=button(10*k,y,55*k,"F CLOSE",SDLK_F,c.span<100);
        x=button(x,y,52*k,"G GAME",SDLK_G,c.span>=100 && c.span<355);
        x=button(x,y,45*k,"Z FAR",SDLK_Z,c.span>=355);
        x=button(x+6*k,y,52*k,"W WIND",SDLK_W,o.wind>0);
        x=button(x,y,58*k,"L LIGHT",SDLK_L,o.light);
        x=button(x,y,73*k,"C CONTACTS",SDLK_C,o.contacts);
        std::snprintf(data,sizeof data,"DENSITY %d%%",int(o.density*100+.5f));
        x=button(x+6*k,y,17*k,"-",SDLK_MINUS,false);
        text(x+3*k,y+5*k,data,white);
        x=button(x+78*k,y,17*k,"+",SDLK_EQUALS,false);
        x=button(x+6*k,y,57*k,"T TUFTS",SDLK_T,o.field);
        if(w>=x+88*k) x=button(x,y,81*k,paused?"SPACE PLAY":"SPACE PAUSE",SDLK_SPACE,paused);
        if(w>=x+61*k) button(w-62*k,y,52*k,"H HIDE",SDLK_H,false);
        return mesh;
    }

    static const char* modesForUI(Mode mode) {
        return mode==Mode::Current?"CURRENT":mode==Mode::Expanded?"EXPANDED":"INSTANCED";
    }
};
} // namespace veg
