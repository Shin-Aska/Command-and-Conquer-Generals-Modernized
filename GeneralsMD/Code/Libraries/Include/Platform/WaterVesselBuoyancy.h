// The visible pose follows the incident swell, before the ship itself damps it.
// The simulation, collision geometry and the drawable's transform never use this field.
#pragma once
#include "Platform/WaterFftSpectrum.h"
#include "Platform/WaterHullContact.h"
#include "Platform/WaterSurfaceModel.h"

namespace WaterVesselBuoyancy {
struct Pose {float heave=0,pitch=0,roll=0;};
constexpr float MaxHeave=1.25f;
inline float Sinc(float x) {return std::abs(x)<.001f ? 1-x*x/6 : std::sin(x)/x;}

// The boat locomotors can hold a floating model three or four units above
// the map plane. Recover a little draft before adding the swell. Leave an
// already immersed hull alone and fade out on larger scripted offsets.
inline float DraftCorrection(float abovePlane) {
    if(!(abovePlane>0) || abovePlane>=7) return 0;
    const float t=(std::max)(0.f,(abovePlane-4)/3);
    return (std::min)(abovePlane,3.f)*(1-t*t*(3-2*t));
}

// Water-only hover locomotors lift the origin, but a model can already
// extend down through the water. Seat only a raised keel, allowing for
// upward heave without burying a small gap or reaching the bed in shallows.
inline float HoverDraftCorrection(float keelAboveWater,float depth) {
    if(!std::isfinite(keelAboveWater) || !std::isfinite(depth) ||
        keelAboveWater<=0 || keelAboveWater>WaterHullContact::MaxHoverHeight || depth<=0) return 0;
    return keelAboveWater+(std::min)({keelAboveWater,MaxHeave,depth*.5f});
}

// Integrating a sinusoid over the length and beam multiplies it by two sinc
// factors. The averaged slopes are the differences between the heights at
// bow/stern and port/starboard, divided by their respective spans.
class Swell {
    struct Mode {float x,y,omega,re,im;};
    std::vector<Mode> modes;
    float halfTexel=0;
public:
    // Consume the seed the device just uploaded. No spectrum generation or
    // texture readback on the first frame in which a ship comes into view.
    void Prepare(unsigned resolution,const std::vector<float>& initial) {
        using namespace WaterFftSpectrum;
        modes.clear();
        if(ForResolution(resolution).resolution!=resolution || initial.size()<4*resolution*resolution) return;
        const float tile=Sizes[0]*WorldScale;
        halfTexel=tile/(2*resolution);
        std::vector<Mode> all;
        all.reserve(resolution*resolution);
        for(unsigned y=0;y<resolution;++y) for(unsigned x=0;x<resolution;++x) {
            const auto h=&initial[4*(y*resolution+x)];
            if(h[0]==0 && h[1]==0) continue;
            const float kx=float(2*Pi/tile)*(int(x)-int(resolution/2));
            const float ky=float(2*Pi/tile)*(int(y)-int(resolution/2));
            const float omega=std::sqrt(9.81f*WorldScale*std::sqrt(kx*kx+ky*ky));
            // Both members of the conjugate pair, and the bilinear texel footprint.
            const float filter=Sinc(kx*halfTexel)*Sinc(ky*halfTexel);
            const float gain=2*WorldScale*filter*filter;
            all.push_back({kx,ky,omega,gain*h[0],gain*h[1]});
        }
        // Bound per-ship cost independently of FFT resolution. Use the dominant
        // long-band modes from the same seeded spectrum, without GPU readback.
        constexpr unsigned limit=1024;
        if(all.size()>limit) {
            std::nth_element(all.begin(),all.begin()+limit,all.end(),[](const Mode& a,const Mode& b) {
                return a.re*a.re+a.im*a.im>b.re*b.re+b.im*b.im;
            });
            all.resize(limit);
        }
        modes.assign(all.begin(),all.end());
    }

    WaterSurfaceModel::Sample Sample(float x,float y,float phaseTime,float cx,float cy,
        float halfLength,float halfBeam) const {
        WaterSurfaceModel::Sample wave{};
        for(const Mode& m:modes) {
            const float theta=m.x*(x-halfTexel)+m.y*(y-halfTexel)+m.omega*phaseTime;
            const float u=std::cos(theta),v=std::sin(theta);
            const float weight=Sinc((m.x*cx+m.y*cy)*halfLength)*Sinc((m.y*cx-m.x*cy)*halfBeam);
            const float slope=-(m.re*v+m.im*u)*weight;
            wave.height+=(m.re*u-m.im*v)*weight;
            wave.dx+=m.x*slope;
            wave.dy+=m.y*slope;
        }
        return wave;
    }
};

// Spectrum uploads and vessel poses both run on the render thread. Until
// the first successful upload there are no modes and Sample returns zero.
inline Swell& RenderSwell() {
    static thread_local Swell swell;
    return swell;
}

inline Pose Response(WaterSurfaceModel::Sample wave,float cx,float cy,float halfLength,float halfBeam,float damping) {
    if(!std::isfinite(wave.height) || !std::isfinite(wave.dx) || !std::isfinite(wave.dy) ||
        !std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(damping) ||
        !std::isfinite(halfLength) || !std::isfinite(halfBeam) || !(halfLength>0) || !(halfBeam>0)) return {};
    const float gain=(std::max)(0.f,(std::min)(1.f,damping));
    const float pitchLimit=(std::min)(.042f,1.5f/halfLength);
    const float rollLimit=(std::min)(.065f,1.f/halfBeam);
    return {gain*MaxHeave*std::tanh(.48f*wave.height),
        -gain*pitchLimit*std::tanh(.8f*(wave.dx*cx+wave.dy*cy)/pitchLimit),
        gain*rollLimit*std::tanh(.88f*(wave.dy*cx-wave.dx*cy)/rollLimit)};
}
}
