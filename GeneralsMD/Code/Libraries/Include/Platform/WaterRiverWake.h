// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Platform/WaterFord.h"
#include <deque>
#include <unordered_map>

namespace WaterRiverWake {
// One packet per river patch. Rivers have no ship hulls, so use the two
// otherwise idle arrays in the water constants. Slot zero describes the rest.
struct Packet {
    static constexpr unsigned Capacity = 79;
    float source[Capacity+1][4]; // x, y, seconds since deposit, half-width (zero for a step, negative for bow)
    float motion[Capacity+1][4]; // world velocity, strength, river level
};

inline bool AtCrossing(const std::vector<WaterFord::Deck> &decks, float x, float y, float z, float level)
{
    if (std::abs(z-level)>4.f) return false;
    for (const auto &d : decks) {
        const float along=(x-d.x)*d.ux+(y-d.y)*d.uy;
        const float across=(x-d.x)*d.uy-(y-d.y)*d.ux;
        if (along<0 || along>d.length || across<0 || across>d.width) continue;
        if (std::abs(d.z+(d.endZ-d.z)*(along/d.length)-level)<=4.f) return true;
    }
    return false;
}

// Sample paths once per logic tick. The water presentation clock ages the
// deposits independently of the unit, including after it leaves the ford.
class History {
    struct Deposit {
        float x,y,level,time,width,vx,vy,strength;
    };
    struct Track {
        unsigned frame;
        float x,y,level,time,remaining,foot;
        bool vehicle;
        Deposit bow={};
    };
    std::unordered_map<unsigned,Track> tracks;
    std::deque<Deposit> drops;
    unsigned frame=0, previous=0;
    float time=0;
    bool started=false;

public:
    void Clear() {
        tracks.clear();
        drops.clear();
        started=false;
    }

    bool Begin(unsigned tick, float now, bool enabled, bool paused) {
        if (!enabled || tick<frame || now<time) Clear();
        if (!enabled || paused || (started && tick==frame)) return false;
        for (auto i=tracks.begin(); i!=tracks.end();) {
            if (i->second.frame!=frame) i=tracks.erase(i);
            else ++i;
        }
        while (!drops.empty() && now-drops.front().time>=2.f) drops.pop_front();
        previous=frame;
        frame=tick;
        time=now;
        started=true;
        return true;
    }

    // Spacing by distance prevents standing units and high refresh rates
    // from producing extra foam. Interpolate both position and birth time.
    void Observe(unsigned id, float x, float y, float level, float width, float front=0) {
        const bool vehicle=width>0;
        auto [it,added]=tracks.try_emplace(id,Track{frame,x,y,level,time,1.f,.65f,vehicle});
        Track &t=it->second;
        if (added || t.frame==frame) return;
        const float dt=time-t.time, dx=x-t.x, dy=y-t.y, distance=std::hypot(dx,dy);
        if (t.frame!=previous || t.vehicle!=vehicle || std::abs(t.level-level)>2.f ||
            dt<=0 || dt>.25f || distance>20.f || distance>200.f*dt+2.f) {
            t={frame,x,y,level,time,1.f,.65f,vehicle};
            return;
        }
        t.bow={};
        if (distance>.01f) {
            const float speed=distance/dt;
            const float strength=std::clamp(speed/(vehicle?38.f:24.f),0.f,1.f);
            const float ux=dx/distance, uy=dy/distance;
            // The bow stays on the moving vehicle. Once released, each
            // section of the trail travels independently with the river.
            if (vehicle && front>0)
                t.bow={x+front*ux,y+front*uy,level,time,-width,dx/dt,dy/dt,strength};
            while (t.remaining<=distance) {
                const float f=t.remaining/distance, side=vehicle?0.f:t.foot;
                if (drops.size()==512) drops.pop_front();
                drops.push_back({t.x+dx*f+front*ux-side*uy,t.y+dy*f+front*uy+side*ux,
                    level,t.time+dt*f,width,dx/dt,dy/dt,strength});
                t.foot=-t.foot;
                t.remaining+=vehicle?6.5f:6.f;
            }
            t.remaining-=distance;
        }
        t.x=x; t.y=y; t.time=time; t.frame=frame; t.level=level;
    }

    unsigned Pack(float now, float minX, float minY, float maxX, float maxY, Packet &p) const {
        unsigned count=0;
        float left=maxX, bottom=maxY, right=minX, top=minY;
        auto add=[&](const Deposit &d) {
            const float age=d.width<0?0.f:now-d.time;
            if (age<0 || age>=(d.width>0?2.f:1.35f)) return;
            // Include expansion, a short bow and up to 12 world units/s of drift.
            const float reach=std::abs(d.width)+14.f+26.f*age;
            if (d.x+reach<minX || d.x-reach>maxX || d.y+reach<minY || d.y-reach>maxY) return;
            left=(std::min)(left,d.x-reach); bottom=(std::min)(bottom,d.y-reach);
            right=(std::max)(right,d.x+reach); top=(std::max)(top,d.y+reach);
            ++count;
            float *a=p.source[count], *b=p.motion[count];
            a[0]=d.x; a[1]=d.y; a[2]=age; a[3]=d.width;
            b[0]=d.vx; b[1]=d.vy; b[2]=d.strength; b[3]=d.level;
        };
        for (const auto &entry : tracks) {
            const Track &t=entry.second;
            if (t.frame==frame && t.bow.width<0) add(t.bow);
            if (count==Packet::Capacity) break;
        }
        for (auto it=drops.rbegin(); it!=drops.rend() && count<Packet::Capacity; ++it) add(*it);
        p.source[0][0]=float(count);
        p.source[0][1]=p.source[0][2]=p.source[0][3]=0;
        p.motion[0][0]=left; p.motion[0][1]=bottom; p.motion[0][2]=right; p.motion[0][3]=top;
        return count;
    }
};
} // namespace WaterRiverWake
