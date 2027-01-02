// Copyright 2026 Generals Modernized contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "treecanopy.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <string>

namespace TreeCanopy {
namespace {
bool sameName(std::string_view a,std::string_view b)
{
	auto lower=[](char c){ return c>='A' && c<='Z' ? c+'a'-'A' : c; };
	return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin(),
		[&](char x,char y){return lower(x)==lower(y);});
}

bool avalanche(std::string_view model)
{
	return sameName(model,"AvMnt_A") || sameName(model,"AvMnt_B") || sameName(model,"AvMnt_C");
}

constexpr float tau=6.28318531f, spiral=2.39996f;
constexpr int side[]={-1,1,1,-1}, end[]={-1,-1,1,1};
Point operator+(Point a,Point b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
Point operator-(Point a,Point b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
Point operator*(Point a,float s) { return {a.x*s,a.y*s,a.z*s}; }
Point unit(Point p)
{
	const float n=std::sqrt(p.x*p.x+p.y*p.y+p.z*p.z);
	return n>1e-6f ? p*(1/n) : Point{0,0,1};
}
Point dir(float angle) { return {std::cos(angle),std::sin(angle),0}; }
Point across(Point d) { return {-d.y,d.x,0}; }
Point rotated(Point p,Point d) { return {p.x*d.x-p.y*d.y,p.y*d.x+p.x*d.y,p.z}; }
unsigned shade(float light)
{
	return 0xff000000u | (unsigned(std::clamp(light,0.f,1.f)*255+.5f)*0x10101u);
}
struct Bounds {
	Point lo{1e8f,1e8f,1e8f}, hi{-1e8f,-1e8f,-1e8f};
	void add(Point p)
	{
		lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
		hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
	}
};
struct Patch { float u,v,right,top; };

// A local sequence keyed by model name keeps copies identical across refills,
// independent of map order, frame number and simulation/client random state.
struct Variation {
	uint32_t state=2166136261u;
	explicit Variation(std::string_view key) {
		for (unsigned char c : key) state=(state^c)*16777619u;
	}
	float operator()(float lo,float hi) {
		state=1664525u*state+1013904223u;
		return lo+(hi-lo)*((state>>8)*(1.f/16777216.f));
	}
};

bool valid(const Mesh &m)
{
	if (m.vertices.size()<3 || m.vertices.size()>600 || m.faces.empty() || m.faces.size()>600) return false;
	for (auto &v : m.vertices) {
		for (float f : {v.p.x,v.p.y,v.p.z,v.normal.x,v.normal.y,v.normal.z,v.u,v.v})
			if (!(std::abs(f)<1e6f)) return false;
	}
	for (auto &f : m.faces) for (auto i : f) if (i>=m.vertices.size()) return false;
	return true;
}

// Each disconnected part retains its own UV seams and indices. A foliage
// card can be a fan or a bent strip, so never assume consecutive quads.
struct Part {
	std::vector<unsigned> ids;
	std::vector<std::array<unsigned,3>> faces;
	Bounds bounds;
	Patch uv{1e6f,1e6f,-1e6f,-1e6f};
	Point center{};
	unsigned cutout=0;
	bool leaf=false;

	template<class Transform> void append(Mesh &out,const Mesh &src,Transform transform) const
	{
		const unsigned start=unsigned(out.vertices.size());
		for (auto i : ids) out.vertices.push_back(transform(src.vertices[i]));
		for (auto f : faces) out.faces.push_back({start+f[0],start+f[1],start+f[2]});
	}
	void append(Mesh &out,const Mesh &src) const { append(out,src,[](Vertex v){return v;}); }
};

std::vector<Part> split(const Mesh &m)
{
	std::vector<unsigned> parent(m.vertices.size()), local(parent.size());
	std::iota(parent.begin(),parent.end(),0u);
	auto root=[&](unsigned i) {
		while (parent[i]!=i) i=parent[i]=parent[parent[i]];
		return i;
	};
	for (auto f : m.faces) {
		parent[root(f[1])]=root(f[0]);
		parent[root(f[2])]=root(f[0]);
	}
	std::vector<Part> parts;
	std::vector<int> index(parent.size(),-1);
	for (auto f : m.faces) {
		int &k=index[root(f[0])];
		if (k<0) { k=int(parts.size()); parts.emplace_back(); }
	}
	for (unsigned i=0; i<parent.size(); ++i) {
		const int k=index[root(i)];
		if (k<0) continue;
		auto &g=parts[k];
		const Vertex &v=m.vertices[i];
		local[i]=unsigned(g.ids.size());
		g.ids.push_back(i);
		g.center=g.center+v.p;
		g.bounds.add(v.p);
		g.cutout+=v.cutout;
		g.uv={std::min(g.uv.u,v.u),std::min(g.uv.v,v.v),std::max(g.uv.right,v.u),std::max(g.uv.top,v.v)};
	}
	for (auto &part : parts) part.center=part.center*(1.f/part.ids.size());
	for (auto f : m.faces)
		parts[index[root(f[0])]].faces.push_back({local[f[0]],local[f[1]],local[f[2]]});
	return parts;
}

// PMJoshua has a separate trunk. Each tuft's cards share a branch tip,
// so rotating around the model origin would move leaves off their branches.
bool joshua(const Mesh &src,Mesh &out)
{
	if (src.vertices.size()!=108 || src.faces.size()!=54) return false;
	const auto parts=split(src);
	if (parts.size()!=27) return false;
	Mesh result=src;
	const Point turn=dir(.39f);
	for (const auto &g : parts) {
		if (g.ids.size()!=4 || g.faces.size()!=2 || g.uv.u<0 || g.uv.right>.5f ||
			g.uv.right-g.uv.u<.4f || g.uv.top-g.uv.v<.3f) return false;
		g.append(result,src,[&](Vertex v) {
			v.p=g.center+rotated(v.p-g.center,turn)*.88f;
			v.normal=rotated(v.normal,turn);
			return v;
		});
	}
	out=std::move(result);
	return true;
}

enum class Shape { Broadleaf, Pine, Fir, Spruce, Willow, Bamboo, Bonsai, Cypress, Bare, Generic, Palm };

Shape identify(const std::string &key)
{
	for (auto k : {"ptoakfall5","ptpine03_s","ptpine03_s2","ptxbirch04","ptxbirch05",
		"ptxoak03","ptxoak04","ptxmaple03","ptxmaple04"}) if (key==k) return Shape::Bare;
	auto starts=[&](const char *s){return key.find(s)==0;};
	if (starts("ptpine0")) return Shape::Pine;
	if (starts("ptfir0") || starts("ptxfir")) return Shape::Fir;
	if (starts("ptspruce0") || starts("ptxpine0")) return Shape::Spruce;
	if (starts("ptxwilow0")) return Shape::Willow;
	if (starts("ptxbamb0")) return Shape::Bamboo;
	if (starts("ptxbon0")) return Shape::Bonsai;
	if (starts("ptcypress0")) return Shape::Cypress;
	for (auto s : {"ptdogwod","ptblossom","ptoak","ptorangetr","ptmaple","ptxbirch","ptxoak","ptxmaple"})
		if (starts(s)) return Shape::Broadleaf;
	return Shape::Generic;
}

// Recognise the four-tile sheet by actual UV footprints, including on renamed
// assets. Replacements with arbitrary UVs must never sample these rectangles.
bool tiled(const Part &g)
{
	auto uv=g.uv;
	return g.ids.size()==4 && g.faces.size()==2 &&
		(std::abs(uv.u-.133f)<.01f || std::abs(uv.u-.570f)<.01f) &&
		(std::abs(uv.v-.008f)<.01f || std::abs(uv.v-.508f)<.01f) &&
		std::abs(uv.right-uv.u-.422f)<.01f && std::abs(uv.top-uv.v-.484f)<.01f;
}

struct Crown {
	const Mesh &src;
	Mesh &out;
	const std::string &key;
	Shape shape;
	Variation rand;
	std::vector<Part> parts;
	std::vector<const Part *> leaves;
	std::vector<Point> bark;
	Bounds canopy, trunk;
	Point foot{},head{},mid{};
	float base=1e8f, height=0, radius=0;
	bool hd=false;
	Patch patch[4]{};

	Crown(const Mesh &source,Mesh &result,const std::string &name,Shape kind)
		: src(source),out(result),key(name),shape(kind),rand(name),parts(split(source)) {}

	bool classify(bool hasCutoutMask);
	Point axis(float z) const {
		const float t=std::clamp((z-trunk.lo.z)/std::max(.001f,trunk.hi.z-trunk.lo.z),0.f,1.f);
		return {foot.x+(head.x-foot.x)*t,foot.y+(head.y-foot.y)*t,z};
	}
	Patch pick() { return patch[hd?int(rand(0,4)):0]; }
	void corner(Point p,Point normal,Patch uv,int i,float light) {
		out.vertices.push_back({p,unit(normal),side[i]<0?uv.u:uv.right,end[i]<0?uv.v:uv.top,shade(light),true});
	}
	void quad() {
		const unsigned i=unsigned(out.vertices.size())-4;
		out.faces.push_back({i,i+1,i+2});
		out.faces.push_back({i,i+2,i+3});
	}
	void spray(Point pos,float angle,float width,float length,float tilt,float light,
		float taper=1,float roll=0,float skew=0,int tile=-1);
	void spread();
	void pine();
	void evergreen();
	void broadleaf();
	void birdTree();
	void willow();
	void bamboo();
	void cypress();
	void bonsai();
	void limb(Point tip,float level);
};

bool Crown::classify(bool hasCutoutMask)
{
	const bool maple=key=="ptmaple01" || key=="ptmaple02";
	const bool fan=shape==Shape::Bonsai || shape==Shape::Bamboo;
	const bool bareSheet=shape==Shape::Bare && src.faces.size()==8 && src.vertices.size()==16;
	hd=bareSheet || std::count_if(parts.begin(),parts.end(),tiled)>=3;
	bool compatible=shape!=Shape::Generic;
	unsigned cards=0, alpha=0;
	for (auto &g : parts) {
		auto uv=g.uv;
		if (hd) {
			g.leaf=uv.u>=.12f;
			if (g.leaf && !bareSheet && !tiled(g)) compatible=false;
		} else if (shape==Shape::Cypress) g.leaf=true;
		else if (fan) g.leaf=uv.top<.749f && uv.right-uv.u>.2f;
		else if (maple) g.leaf=uv.v>.12f;
		else g.leaf=uv.u<.5f && uv.right-uv.u>.25f;
		if (g.leaf) {
			++cards;
			alpha+=g.cutout>0;
			if (g.ids.size()>10) compatible=false;
		}
	}
	// Stock cypress and wintry sheets have full-height planes which the
	// wind mask deliberately excludes. The palm path validates its own layout.
	if (hasCutoutMask && !bareSheet && shape!=Shape::Cypress && !alpha) compatible=false;
	if (shape==Shape::Cypress && !hd && (cards!=5 || src.faces.size()!=20)) compatible=false;
	if (hd && !bareSheet) {
		for (auto &g : parts) if (!g.leaf && g.uv.right>.12f) compatible=false;
	}
	if (!hd && shape!=Shape::Palm && shape!=Shape::Cypress && shape!=Shape::Bare) {
		// A replacement can keep the retail name but use the whole texture.
		const bool blossom=key.find("ptblossom")==0 && src.faces.size()==218;
		float right=0, left=1;
		for (auto &g : parts) {
			if (g.leaf) {
				right=std::max(right,g.uv.right);
				left=std::min(left,g.uv.u);
			} else if (!fan && !maple && !blossom && g.uv.u<.79f) compatible=false;
		}
		if (left>.06f || right<.72f || (right>.93f && !fan && !maple && !blossom)) compatible=false;
	}
	if (cards<2 || !compatible) {
		// A custom tree can still gain depth by rotating its own disconnected
		// cutout cards. Don't synthesize a species or sample any new UVs.
		if (!hasCutoutMask || src.faces.size()>90) return false;
		shape=Shape::Generic;
		for (auto &g : parts) g.leaf=g.cutout>=3 && g.ids.size()<=8 && g.faces.size()<=6;
	}
	unsigned count=0;
	for (auto &g : parts) {
		if (g.leaf) leaves.push_back(&g);
		for (auto i : g.ids) {
			const Point p=src.vertices[i].p;
			base=std::min(base,p.z);
			if (g.leaf) { canopy.add(p); mid=mid+p; ++count; }
			else { trunk.add(p); bark.push_back(p); }
		}
	}
	if (leaves.size()<2 || (bark.empty() && shape!=Shape::Cypress)) return false;
	mid=mid*(1.f/count);
	height=canopy.hi.z-base;
	radius=((canopy.hi.x-canopy.lo.x)+(canopy.hi.y-canopy.lo.y))*.25f;
	if (height<.01f || radius<.01f || radius>2*height) return false;
	if (shape==Shape::Generic && (trunk.hi.z-trunk.lo.z<height*.2f ||
		canopy.lo.z<base+.08f*height || trunk.lo.z>base+.05f*height)) return false;
	auto average=[&](float z) {
		Point sum{};
		int n=0;
		for (auto p : bark) if (std::abs(p.z-z)<.053f*height) { sum=sum+p; ++n; }
		return n?sum*(1.f/n):Point{};
	};
	foot=average(trunk.lo.z); head=average(trunk.hi.z);
	if (hd) {
		const float border=shape==Shape::Broadleaf?.008f:0;
		for (int i=0; i<4; ++i) {
			const float u=(i<2?34:146)/256.f,v=(i%2?130:2)/256.f;
			patch[i]={u+border,v+border,u+108/256.f-border,v+124/256.f-border};
		}
	} else if (fan) patch[0]={.02f,.025f,.975f,.70f};
	else if (maple) patch[0]={.02f,.24f,.98f,.97f};
	else {
		float edge=.81f;
		if (key.find("ptdogwod")==0 || key.find("ptblossom")==0 || key.find("ptfir")==0) edge=.76f;
		if (key.find("ptxbirch")==0 || key.find("ptxmaple")==0) edge=.854f;
		patch[0]={.022f,.02f,edge,.975f};
	}
	return true;
}

// Tilt is measured from vertical, so a drooping branch goes past pi/2.
// Tapered edges and rounded normals keep neighbouring cards from reading as a box.
void Crown::spray(Point pos,float angle,float width,float length,float tilt,float light,
	float taper,float roll,float skew,int tile)
{
	const Point d=dir(angle), right=across(d);
	const float a=std::sin(tilt),b=std::cos(tilt);
	Patch uv=tile<0?pick():patch[tile];
	if (rand(0,1)<.5f) std::swap(uv.u,uv.right);
	for (int i=0; i<4; ++i) {
		float s=width*.5f*side[i]*(end[i]>0?taper:1), t=length*.5f*end[i];
		Point p=pos+d*(a*t+skew*s)+right*s;
		p.z+=b*t+s*roll;
		Point n=d*(.77f+.32f*end[i])+right*(.49f*side[i]);
		n.z=.9f+.16f*side[i]*roll+.26f*end[i]*b;
		corner(p,n,uv,i,light*(end[i]>0?1:.79f)*(.97f+.03f*side[i]));
	}
	quad();
}

// Leave bare branches bare. For an unknown cutout tree keep all its original
// faces, adding just one rotated, slightly smaller layer around the stem.
void Crown::spread()
{
	const bool palm=shape==Shape::Palm, generic=shape==Shape::Generic;
	for (int j=0; j<(generic?1:2); ++j) {
		Point d=dir(palm?(j?.69f:.29f):(j?.85f:.39f));
		float scale=palm?(j?.79f:1.06f):(j?.71f:.88f);
		for (auto g : leaves) g->append(out,src,[&](Vertex v) {
			Point pivot=generic?axis(v.p.z):head;
			Point rel=rotated(v.p-pivot,d);
			v.p.x=pivot.x+scale*rel.x;
			v.p.y=pivot.y+scale*rel.y;
			if (palm) v.p.z=trunk.hi.z+(v.p.z-trunk.hi.z)*(j?.9f:1.f)-std::hypot(rel.x,rel.y)*(j?-.17f:.25f);
			else v.p.z-=.045f*(j+1)*(v.p.z-base);
			v.normal=rotated(v.normal,d);
			if (!generic) v.color=shade(.95f);
			return v;
		});
	}
}

void Crown::pine()
{
	std::stable_sort(leaves.begin(),leaves.end(),[](auto a,auto b){return a->bounds.hi.z>b->bounds.hi.z;});
	const float h=canopy.hi.z-canopy.lo.z;
	const bool sparse=key=="ptpine02" || key=="ptpine02_s" || key=="ptpine03";
	const bool tall=key.find("ptpine04")==0;
	// Preserve the actual bough heights. The tiled models have two upright
	// leaders followed by rings of branches. Stock models use one plane per tier.
	std::vector<std::vector<const Part *>> tiers;
	for (size_t j=hd?2:0; j<leaves.size(); ++j) {
		auto g=leaves[j];
		if (!hd || tiers.empty() || std::abs(tiers.back()[0]->center.z-g->center.z)>.055f*h)
			tiers.emplace_back();
		tiers.back().push_back(g);
	}
	if (hd) {
		for (int j=0; j<3; ++j) leaves[j%2]->append(out,src,[&](Vertex v) {
			float w=.94f-.39f*std::max(0.f,1-(canopy.hi.z-v.p.z)/(.31f*h));
			v.p.x*=w; v.p.y*=w;
			if (j==2) {
				v.p=rotated(v.p,dir(.83f));
				v.p.x*=.82f; v.p.y*=.82f;
				v.p.z+=.1f*(leaves[0]->center.z-v.p.z)-.013f*h;
				v.normal=rotated(v.normal,dir(.83f));
			}
			return v;
		});
	} else if (key!="ptpine01_hi") {
		for (float a : {.29f,1.86f}) {
			for (int i=0; i<4; ++i) {
				Point n=dir(a)*side[i], p=n*(h*(end[i]>0?.015f:.060f));
				p.z=canopy.hi.z+h*(end[i]>0?.030f:-.088f);
				n.z=1.1f;
				corner(p,n,leaves[0]->uv,i,.98f);
			}
			quad();
		}
	}
	for (size_t j=0; j<tiers.size(); ++j) {
		float high=1-j/float(std::max(size_t(1),tiers.size()-1));
		float width=hd?1-(sparse?.48f:.12f)*high:1.09f-(sparse?.64f:tall?.58f:.56f)*high*high;
		auto copy=[&](const Part *g,float angle=0,float scale=1,float lift=0,float slope=1) {
			Point d=dir(angle);
			g->append(out,src,[&](Vertex v) {
				v.p=rotated(v.p,d);
				v.p.x*=width*scale; v.p.y*=width*scale;
				const float pitch=hd?(sparse?1.38f:1):(high>.75f?.86f:1);
				v.p.z=g->center.z+lift*h+(v.p.z-g->center.z)*slope*pitch;
				if (angle!=0) {
					Point n=rotated(v.normal,d)*.57f;
					v.normal=unit({n.x+v.p.x*.07f,n.y+v.p.y*.07f,.45f+.48f*n.z});
					v.color=shade(.95f);
				}
				return v;
			});
		};
		auto &tier=tiers[j];
		for (auto g : tier) copy(g);
		if (hd) {
			if (!j) for (auto g : tier) copy(g,.87f,tall?.88f:.69f,tall?.097f:.075f,1.28f);
			const size_t count=std::min(tier.size(),tier.size()>=5?size_t(3):size_t(2));
			for (size_t i=0; i<count; ++i) {
				std::swap(tier[i],tier[std::min(tier.size()-1,size_t(rand(float(i),float(tier.size()))))]);
				const float a=tau/(2*tier.size())+rand(-.13f,.13f), scale=rand(.77f,.99f);
				const float lift=rand(.018f,.044f), slope=rand(1.2f,1.45f);
				copy(tier[i],a,scale,lift,slope);
			}
		} else {
			const float a=rand(.83f,1.48f), scale=rand(.85f,1.10f);
			const float lift=rand(-.022f,.004f), slope=rand(.95f,1.25f);
			copy(tier[0],a,scale,lift,slope);
			if (sparse?j%3!=0:j%2==0) {
				const float angle=rand(2.29f,2.81f), size=rand(.63f,.89f);
				copy(tier[0],angle,size,rand(-.032f,-.013f),.88f);
			}
		}
	}
}

void Crown::evergreen()
{
	const bool spruce=shape==Shape::Spruce;
	const bool longTrunk=key.find("ptspruce")==0 || key=="ptfir01";
	const float low=base+std::clamp(canopy.lo.z-base,.10f*height,.47f*height);
	const float len=canopy.hi.z-low;
	const float r=longTrunk?std::min(.375f*height,.94f*radius):std::min(.89f*radius,len*(spruce?.51f:.66f));
	// One tile depicts the upright top on long-trunked conifers.
	auto branch=[&]() {
		int k=hd?int(rand(0,longTrunk?3:4)):0;
		return longTrunk && k==2?3:k;
	};
	constexpr int count[]={9,8,7,6,5,3};
	constexpr float level[]={.174f,.338f,.49f,.638f,.769f,.89f};
	constexpr float firWidth[]={1,.96f,.81f,.68f,.515f,.34f};
	constexpr float spruceWidth[]={1,.905f,.755f,.61f,.46f,.30f};
	float phase=rand(0,tau);
	for (int j=0; j<6; ++j) {
		const Point center=axis(low+len*level[j]);
		const float reach=r*(spruce?spruceWidth[j]:firWidth[j]);
		phase+=2.4f+rand(-.2f,.2f);
		for (int i=0; i<count[j]; ++i) {
			float a=phase+tau*(i+rand(-.14f,.14f))/count[j], size=reach*rand(.9f,1.1f);
			float drop=std::min(len*(spruce?.19f:.146f),size*(spruce?.61f:.43f))*rand(.72f,1.12f);
			const float width=size*std::min(1.48f,7.35f/count[j]), dz=len*rand(-.016f,.016f);
			for (bool outer : {false,true}) {
				const float t=outer?.67f:.425f, angle=outer?a+rand(-.24f,.24f):a;
				Point pos=center+dir(a)*(size*t);
				pos.z+=dz-drop*(t-(outer?.25f:0));
				const float tilt=1.57f+drop/size+rand(-.15f,.11f), taper=rand(.63f,.92f);
				const float roll=rand(-.52f,.52f), skew=rand(-.13f,.13f);
				spray(pos,angle,width*(outer?.74f:1.17f),std::hypot(size,drop)*(outer?.78f:1.20f),
					tilt,(.87f+.024f*j)*(outer?1.04f:1),taper,roll,skew,branch());
			}
		}
	}
	if (hd && longTrunk) for (int i=0; i<4; ++i) {
		float a=phase+tau*i/4;
		spray(axis(canopy.hi.z-.117f*len)+dir(a)*(.145f*r),a,.32f*r,.39f*r,2.18f,.98f,.74f,rand(-.26f,.26f),0,i==2?3:i%3);
	}
	for (int i=0; i<6; ++i) {
		const float roll=rand(-.1f,.1f);
		spray(axis(low+.48f*len),i*2.4f,1.16f*r,.69f*len,.03f,.82f,.33f,roll,0,branch());
	}
	for (int i=0; i<4; ++i) {
		const float tilt=rand(-.32f,.32f), roll=rand(-.08f,.08f);
		spray(axis(canopy.hi.z-.111f*len),i*.825f,.54f*r,.24f*len,tilt,1,.27f,roll,0,hd && longTrunk?2:-1);
	}
}

// Twenty-one lobes in four staggered rings. Each lobe gets two crossing
// sprays and a sloping cap. Ten planes inside the crown hide gaps overhead.
void Crown::broadleaf()
{
	const bool dogwood=key=="ptdogwod01", low=key=="ptdogwod02";
	const bool birch=key.find("ptxbirch")==0, oak=key.find("oak")!=std::string::npos && key!="ptoak01";
	const bool thin=!hd && key>="ptdogwod03" && key<="ptdogwod07";
	const float floor=low?.16f:std::clamp((canopy.lo.z-base)/height,.33f,.56f);
	const float span=(1-floor)*height;
	float r=low?.86f*height:std::clamp(radius*.94f,.21f*height,.565f*height);
	if (birch) r=std::min(r,.305f*height);
	const float rz=std::min((low?.51f:.74f)*r,.56f*span);
	struct Ring { int count; float reach,level,size; };
	constexpr Ring rings[]={{6,.57f,.22f,.39f},{7,.65f,.44f,.38f},{5,.49f,.65f,.39f},{3,.20f,.82f,.34f}};
	struct Lobe { Point p; float width,height; };
	Lobe lobes[21];
	Bounds bounds;
	Point center{};
	int n=0;
	for (auto ring : rings) {
		const float phase=rand(0,tau);
		for (int i=0; i<ring.count; ++i) {
			const float a=phase+tau*(i+rand(-.17f,.17f))/ring.count;
			float reach=ring.reach*r*rand(.87f,1.08f);
			float z=canopy.hi.z-span*(1-ring.level-rand(-.04f,.04f));
			float w=ring.size*rand(.94f,1.09f), width=1.02f*w*r, rise=w*rz*.93f;
			if (dogwood) {
				// Round dogwood has six low forks, shared by both atlas layouts.
				reach*=1.1f;
				z=base+height*(.43f+(.60f*ring.level+rand(-.05f,.05f))*(hd?.86f:1.f));
				rise=width*.91f;
			}
			Point p=axis(z)+dir(a)*reach;
			lobes[n++]={p,width,std::max(.48f*width,rise)};
			center=center+p;
			bounds.add(p);
		}
	}
	center=center*(1.f/n);
	if (dogwood && out.faces.size()<=28) {
		const Point joint=axis(base+.31f*height);
		const Patch barkUV=hd?Patch{.013f,.28f,.10f,.68f}:Patch{.865f,.28f,.975f,.68f};
		for (int j=0; j<6; ++j) {
			const Point tip=lobes[j].p, d=unit({tip.x-joint.x,tip.y-joint.y,0});
			for (Point v : {across(d),Point{.5f*d.x,.5f*d.y,-1}}) {
				for (int i=0; i<4; ++i) {
					const bool top=end[i]>0;
					Point p=(top?tip:joint)+v*(side[i]*(top?.003f:.010f)*height);
					corner(p,v*side[i]+Point{0,0,.38f},barkUV,i,.84f);
				}
				quad();
			}
		}
	}
	Point ext=bounds.hi-bounds.lo;
	float xy=(hd?.65f:.58f)*(birch?.94f:1);
	ext={ext.x*xy,ext.y*xy,ext.z*(hd?.65f:.59f)*(birch?1.05f:1)};
	constexpr float slopes[]={.21f,.96f,-.42f,1.39f,.54f};
	// On models with extra authored forks, spend fewer planes in the dark
	// interior before giving up any of the silhouette or trunk.
	const int inside=std::clamp((198-int(out.faces.size()))/2-3*n,0,10);
	for (int j=0; j<inside; ++j) {
		const Point d=dir(j*spiral);
		const float tilt=slopes[j%5]+rand(-.12f,.12f);
		Patch uv=pick();
		if (j%2) std::swap(uv.u,uv.right);
		for (int i=0; i<4; ++i) {
			Point v=d*((j<7?.19f:.025f)+.84f*end[i]*std::sin(tilt))+across(d)*(.84f*side[i]);
			v.z=.87f*end[i]*std::cos(tilt)+(j%3-1)*.12f-(hd?.14f:.03f);
			corner(center+Point{v.x*ext.x,v.y*ext.y,v.z*ext.z},{v.x,v.y,.54f+.58f*v.z},uv,i,.69f+.15f*v.z);
		}
		quad();
	}
	const int extra=std::clamp((198-int(out.faces.size()))/2-3*n,0,n);
	for (int k=0; k<n; ++k) {
		const auto &l=lobes[k];
		const Point delta=l.p-center;
		const Point offset={delta.x/std::max(.01f,ext.x),delta.y/std::max(.01f,ext.y),delta.z/std::max(.01f,ext.z)};
		const float a=k*spiral+rand(-.45f,.45f);
		float tilt[]={rand(-.45f,.32f),rand(.04f,.69f),rand(.84f,1.42f)};
		for (int j=0; j<3; ++j) {
			const Point d=dir(a+j*1.65f);
			const float size=(j?.81f:.84f)*rand(.94f,1.06f)*(thin?1.06f:1);
			const float roll=std::sin((k*3+j)*12.85f)*.23f;
			Patch uv=pick();
			if (rand(0,1)<.5f) std::swap(uv.u,uv.right);
			for (int i=0; i<4; ++i) {
				Point v=d*(.12f+size*end[i]*std::sin(tilt[j]))+across(d)*(size*side[i]);
				v.z=size*end[i]*std::cos(tilt[j])*1.08f+(j==2?.18f:-.035f);
				Point p=delta+Point{v.x*l.width,v.y*l.width,l.height*(v.z+roll*side[i])};
				float scale=birch?.92f:oak?1.03f:1;
				p={p.x*scale,p.y*scale,p.z*(birch?1.08f:oak?.96f:1)};
				Point normal={v.x+.55f*offset.x,v.y+.55f*offset.y,.72f+v.z+.33f*offset.z};
				corner(center+p,normal,uv,i,std::max(.61f,.90f+.12f*v.z+.075f*offset.z));
			}
			quad();
		}
		if ((k+1)*extra/n>k*extra/n)
			spray(l.p+unit(delta)*(.38f*l.width),std::atan2(delta.y,delta.x),l.width,1.12f*l.width,1.4f,.98f,.85f);
	}
}

void Crown::birdTree()
{
	// Keep the authored branches under the five birds. Their perches and
	// takeoff paths occupy the +Y side below the top of this dogwood.
	for (auto *g : leaves) {
		const Point branch=g->center-axis(g->center.z);
		Point tip=g->center+branch*.34f;
		float width=.73f*radius;
		if (branch.y>0 && tip.z<base+.84f*height) {
			if (branch.x>0) continue;
			tip.y+=.64f*branch.y;
			width=.52f*radius;
		}
		const float angle=std::atan2(branch.y,branch.x);
		for (int i=0; i<4; ++i) {
			const float tilt=rand(.35f,1.5f);
			spray(tip,angle+i*spiral,width,rand(.56f,.85f)*width,tilt,.96f,.85f);
		}
	}
}

void Crown::willow()
{
	// Keep the original drape and fill between its strands. String and
	// crown cutouts occupy different halves of the sheet.
	if (!hd) patch[1]={.02f,.02f,.80f,.65f};
	for (int i=0; i<27; ++i) {
		const float a=i*spiral, reach=radius*rand(.62f,.97f);
		const float hi=base+height*rand(.54f,.77f), lo=base+height*rand(.08f,.36f);
		const float w=radius*rand(.23f,.52f), tilt=rand(-.27f,.05f), roll=rand(-.2f,.2f);
		Point p=mid+dir(a)*reach;
		p.z=(hi+lo)*.5f;
		spray(p,a,w,hi-lo,tilt,.98f,1.37f,roll,0,hd && rand(0,1)>.5f?3:1);
	}
	for (int i=0; i<33; ++i) {
		const float a=i*2.4f, t=(i+.2f)/33;
		Point p=mid+dir(a)*(.82f*radius*std::pow(t,.51f));
		p.z=base+height*(.835f-.23f*t+rand(-.041f,.04f));
		const float w=radius*rand(.6f,1.02f), len=radius*rand(.64f,1.08f), roll=rand(-.48f,.48f);
		spray(p,a,w,len,1.43f+t*.97f,1,.87f,roll,0,hd && rand(0,1)>.5f?2:0);
	}
}

void Crown::bamboo()
{
	// Preserve the artist's canes and add sprays around their joints.
	for (int j=0; j<6; ++j) {
		float z=base+height*(hd?.36f+j*.102f:.51f+j*.076f);
		Point p=hd?Point{mid.x,mid.y,z}:axis(z);
		const float phase=rand(0,tau);
		for (int i=0; i<9; ++i) {
			const float a=phase+tau*(i+rand(-.21f,.21f))/9;
			Point q=p+dir(a)*(radius*rand(.29f,.7f)*(j<5?1:.72f));
			q.z+=height*rand(-.058f,.058f);
			const float w=radius*rand(.52f,.99f), len=radius*rand(.84f,1.50f);
			const float tilt=hd?rand(-1.22f,-.37f):rand(1.82f,2.85f), roll=rand(-.45f,.45f);
			spray(q,a,w,len,tilt,.96f,.75f,roll,rand(-.21f,.21f));
		}
	}
}

void Crown::cypress()
{
	// A diagonal painting of the entire stock tree must remain upright.
	if (!hd) {
		constexpr float width[]={1.08f,.88f,1.02f,1.12f,.95f};
		for (int j=1; j<=5; ++j) for (auto g : leaves) g->append(out,src,[&](Vertex v) {
			Point d=dir(j*spiral);
			v.p=rotated(v.p,d);
			v.p.x*=width[j-1]; v.p.y*=width[j-1];
			v.p.z=base+(v.p.z-base)*(.98f-.019f*j)+.006f*j*height;
			v.normal=rotated(v.normal,d);
			v.color=shade(.95f);
			return v;
		});
		return;
	}
	constexpr float width[]={.66f,.72f,.69f,.63f,.53f,.44f,.25f};
	for (int j=0; j<7; ++j) for (int i=0; i<9; ++i) {
		float t=.16f+.12f*j, r=radius*width[j], a=i*spiral+j*1.67f;
		Point p=axis(base+t*height)+dir(a)*(.77f*r);
		p.z+=rand(-.027f,.027f)*height;
		float w=r*rand(.86f,1.48f), len=height*rand(.19f,.26f), tilt=rand(-.50f,.28f);
		spray(p,a,w,len,tilt,.9f+.1f*t,.51f,rand(-.28f,.28f));
	}
}

// Use the actual trunk rings to attach the seven separate bonsai pads, even
// when the stem bends or the pivot is above the tree.
void Crown::limb(Point tip,float level)
{
	const float z=std::clamp(std::min({tip.z-.12f*height,base+level*height,trunk.hi.z-.05f*height}),trunk.lo.z,trunk.hi.z);
	float lo=trunk.lo.z,hi=trunk.hi.z;
	for (Point p : bark) {
		if (p.z<=z) lo=std::max(lo,p.z);
		if (p.z>=z) hi=std::min(hi,p.z);
	}
	auto ring=[&](float h) {
		Point c{};
		int count=0;
		for (Point p : bark) if (std::abs(p.z-h)<.001f) { c=c+p; ++count; }
		return c*(1.f/count);
	};
	const Point start=ring(lo)+(ring(hi)-ring(lo))*((z-lo)/std::max(.001f,hi-lo));
	const Point d=unit(tip-start), right=unit(across(d));
	const Point up={-d.z*right.y,d.z*right.x,d.x*right.y-d.y*right.x};
	const unsigned first=unsigned(out.vertices.size());
	for (int j=0; j<2; ++j) for (int i=0; i<4; ++i) {
		Point a=dir(tau*i/3), normal=right*a.x+up*a.y;
		Point p=(j?tip:start)+normal*(height*(j?.005f:.017f));
		float u=hd?.012f+.085f*i/3:.045f+.88f*j;
		float v=hd?.11f+.63f*j:.79f+.17f*i/3;
		out.vertices.push_back({p,normal,u,v,shade(.83f)});
	}
	for (unsigned i=first; i<first+3; ++i) {
		out.faces.push_back({i,i+1,i+5});
		out.faces.push_back({i,i+5,i+4});
	}
}

void Crown::bonsai()
{
	struct Pad { float angle,reach,level,size; };
	constexpr Pad pads[]={{.16f,.60f,.49f,.53f},{2.44f,.64f,.55f,.52f},{4.32f,.64f,.57f,.49f},
		{1.20f,.42f,.69f,.57f},{3.66f,.35f,.74f,.52f},{5.64f,.37f,.71f,.48f},{2.f,.05f,.84f,.53f}};
	float phase=rand(0,1.3f);
	for (auto pad : pads) {
		float a=phase+pad.angle, w=pad.size*radius*.9f;
		Point center=axis(base+height*pad.level)+dir(a)*(pad.reach*radius*.89f);
		limb(center,.27f+std::max(0.f,pad.level-.5f)*.96f);
		for (int i=0; i<(hd?9:18); ++i) {
			const float angle=i*spiral+a;
			const Point d=dir(angle);
			if (hd) {
				Point p=center+d*(w*rand(.14f,.65f));
				p.z+=height*rand(-.061f,.072f);
				const float width=w*rand(.92f,1.41f), length=w*rand(.88f,1.33f);
				const float tilt=rand(1.14f,2.31f), taper=rand(.59f,.9f);
				spray(p,angle,width,length,tilt,.90f+.10f*pad.level,taper,rand(-.32f,.32f));
			} else {
				// The stock texture has triangular fans above a strip of bark.
				float offset=w*rand(-.18f,.29f), spread=w*rand(.35f,.81f);
				float len=w*rand(.65f,1.19f), tilt=rand(-.31f,.27f);
				float z=height*rand(-.04f,.07f), bend=height*rand(-.21f,.04f);
				unsigned first=unsigned(out.vertices.size());
				for (int s : {-1,1,0}) {
					Point p=center+d*(offset+(s?0:len))+across(d)*(s*spread);
					p.z+=z+tilt*s*spread+(s?0:bend);
					Point n=d*.81f+across(d)*(.5f*s);
					n.z=s?1.12f:.58f;
					out.vertices.push_back({p,unit(n),s?.5f+.47f*s:rand(.41f,.65f),s?.71f:.025f,shade(s?.97f:.82f),true});
				}
				out.faces.push_back({first,first+1,first+2});
			}
		}
	}
}

// Select four cross sections of each curved frond, keeping its base and tip.
// The lower level supplies just the trunk. Its leaf budget would lose nine arcs.
bool palmFronds(const Mesh &src,const Mesh &coarse,Mesh &out)
{
	if (src.faces.size()!=552 || src.vertices.size()!=468 ||
		coarse.faces.size()!=134 || coarse.vertices.size()!=141 || !valid(coarse)) return false;
	auto low=split(coarse);
	auto trunk=std::find_if(low.begin(),low.end(),[](auto &g){return g.ids.size()==24 && g.uv.right<.12f;});
	if (trunk==low.end() || trunk->faces.size()!=30) return false;
	trunk->append(out,coarse);
	int count=0;
	for (auto &g : split(src)) {
		if (g.ids.size()==72 && g.uv.right<.12f) continue;
		if (g.ids.size()!=18 || g.faces.size()!=20 || g.uv.u<.12f) return false;
		++count;
		auto &ids=g.ids;
		const auto &v=src.vertices;
		std::sort(ids.begin(),ids.end(),[&](unsigned a,unsigned b){return v[a].v<v[b].v;});
		const unsigned start=unsigned(out.vertices.size());
		for (unsigned row=0; row<6; ++row) {
			auto it=ids.begin()+row*3;
			if (v[it[2]].v-v[it[0]].v>.001f || (row && v[it[0]].v-v[it[-1]].v<.001f)) return false;
			if (row==1 || row==4) continue;
			std::sort(it,it+3,[&](unsigned a,unsigned b){return v[a].u<v[b].u;});
			for (int j : {0,2}) {
				Vertex x=v[it[j]];
				const auto &ridge=v[it[1]];
				x.p.z+=.32f*(ridge.p.z-x.p.z);
				x.normal=unit(x.normal*.55f+ridge.normal*.45f);
				out.vertices.push_back(x);
			}
		}
		for (unsigned i=start; i<start+6; i+=2) {
			out.faces.push_back({i,i+1,i+3});
			out.faces.push_back({i,i+3,i+2});
		}
	}
	return count==22;
}

constexpr float cardTolerance=1e-4f, uvTolerance=1e-5f;

// The two triangles of an isolated card have two private corners and two
// corners shared only with each other. Recover their boundary in winding
// order, starting on the diagonal. The triangles need not be consecutive.
struct Card {
	unsigned first, second;
	std::array<unsigned,4> corners;
	int partner=-1;
	unsigned offset=0;
};

std::vector<Card> isolatedCards(const Mesh &mesh)
{
	struct Use { unsigned count=0, sum=0; };
	std::vector<Use> use(mesh.vertices.size());
	for (unsigned i=0; i<mesh.faces.size(); ++i)
		for (auto v : mesh.faces[i]) {
			++use[v].count;
			use[v].sum+=i;
		}
	std::vector<Card> out;
	for (unsigned i=0; i<mesh.faces.size(); ++i) {
		const auto &f=mesh.faces[i];
		for (unsigned k=0; k<3; ++k) {
			const auto a=f[k], b=f[(k+1)%3], c=f[(k+2)%3];
			if (use[b].count!=1 || use[a].count!=2 || use[c].count!=2 || use[a].sum!=use[c].sum) continue;
			// Each end of the diagonal occurs twice, so the sum identifies
			// the other face without building an adjacency list.
			const auto j=use[a].sum-i;
			if (j<=i) continue;
			const auto &g=mesh.faces[j];
			for (unsigned t=0; t<3; ++t) {
				const auto d=g[(t+2)%3];
				if (g[t]==a && g[(t+1)%3]==c && use[d].count==1)
					out.push_back({i,j,{a,b,c,d}});
			}
		}
	}
	return out;
}

float dot(Point a,Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
Point cross(Point a,Point b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }

// Accept a flat, convex sheet and its reverse, including a mirrored atlas
// patch. Crossing branches, separate layers and UV seams must stay distinct.
bool sameLeaf(const Mesh &m,const Card &a,const Card &b)
{
	auto front=[&](unsigned k) -> const Vertex & { return m.vertices[a.corners[k%4]]; };
	auto back=[&](unsigned k) -> const Vertex & { return m.vertices[b.corners[(a.offset+4-k)%4]]; };
	const Point e1=front(1).p-front(0).p, e2=front(2).p-front(0).p, e3=front(3).p-front(0).p;
	const Point plane=cross(e1,e2);
	const float area=dot(plane,plane);
	if (area<1e-10f) return false;
	const Point n=unit(plane);
	if (std::abs(dot(e3,n))>cardTolerance) return false;
	for (unsigned k=0; k<4; ++k) {
		const auto &v=front(k), &w=back(k);
		if (dot(n,cross(front(k+1).p-v.p,front(k+2).p-v.p))<1e-5f ||
			std::abs(dot(v.normal,v.normal)-1.f)>.002f || std::abs(dot(w.normal,w.normal)-1.f)>.002f ||
			dot(v.normal,n)<.999f || dot(w.normal,n)>-.999f || v.color!=w.color) return false;
	}
	// Changing the back's diagonal must not warp its texture. Its fourth
	// UV must lie on the same affine mapping as the other three corners.
	const float s=dot(cross(e3,e2),plane)/area, t=dot(cross(e1,e3),plane)/area;
	const auto &p=back(0), &q=back(1), &r=back(2), &w=back(3);
	if (std::abs((q.u-p.u)*(r.v-p.v)-(q.v-p.v)*(r.u-p.u))<1e-8f ||
		std::abs(p.u+s*(q.u-p.u)+t*(r.u-p.u)-w.u)>uvTolerance ||
		std::abs(p.v+s*(q.v-p.v)+t*(r.v-p.v)-w.v)>uvTolerance) return false;
	for (unsigned start=0; start<4; ++start) for (unsigned step : {1u,3u}) {
		unsigned k=0;
		for (; k<4; ++k) {
			const auto &other=back((start+step*k)%4);
			if (std::abs(front(k).u-other.u)>uvTolerance || std::abs(front(k).v-other.v)>uvTolerance) break;
		}
		if (k==4) return true;
	}
	return false;
}
} // namespace

unsigned buildMovingLeaves(Mesh &mesh)
{
	if (mesh.vertices.size()<8 || mesh.faces.size()<4 || !valid(mesh)) return 0;
	auto sheets=isolatedCards(mesh);
	// Match all four corners before touching any positions. A stack of three
	// or more sheets has no unambiguous front/back pairing.
	for (int i=0; i<int(sheets.size()); ++i) for (int j=0; j<i; ++j) {
		auto &a=sheets[i], &b=sheets[j];
		for (unsigned offset=0; offset<4; ++offset) {
			unsigned k=0;
			for (; k<4; ++k) {
				const Point delta=mesh.vertices[a.corners[k]].p-mesh.vertices[b.corners[(offset+4-k)%4]].p;
				if (dot(delta,delta)>cardTolerance*cardTolerance) break;
			}
			if (k!=4) continue;
			a.partner=a.partner==-1 ? j : -2;
			b.partner=b.partner==-1 ? i : -2;
			a.offset=b.offset=offset;
		}
	}
	std::vector<std::array<unsigned,3>> faces;
	std::vector<bool> paired;
	for (int i=0; i<int(sheets.size()); ++i) {
		const auto &a=sheets[i];
		// An even offset already uses the same diagonal.
		if (a.partner<=i || a.offset%2==0) continue;
		const auto &b=sheets[a.partner];
		if (b.partner!=i || !sameLeaf(mesh,a,b)) continue;
		if (faces.empty()) {
			faces.reserve(2*mesh.faces.size());
			paired.resize(mesh.faces.size());
		}
		std::array<unsigned,4> reverse;
		for (unsigned k=0; k<4; ++k) {
			reverse[k]=b.corners[(a.offset+4-k)%4];
			mesh.vertices[reverse[k]].p=mesh.vertices[a.corners[k]].p;
		}
		// Each side retains its own normals and UVs. Both now bend across
		// the same edge and evaluate the wind at bit-identical positions.
		faces.push_back({a.corners[0],a.corners[1],a.corners[2]});
		faces.push_back({a.corners[0],a.corners[2],a.corners[3]});
		faces.push_back({reverse[0],reverse[2],reverse[1]});
		faces.push_back({reverse[0],reverse[3],reverse[2]});
		paired[a.first]=paired[a.second]=paired[b.first]=paired[b.second]=true;
	}
	const unsigned count=unsigned(faces.size());
	if (!count) return 0;
	// Keep ordinary faces two-sided in one draw, using the same vertices.
	// The tree batch already draws them two-sided and skips the suffix.
	for (unsigned i=0; i<mesh.faces.size(); ++i) if (!paired[i]) faces.push_back(mesh.faces[i]);
	for (unsigned i=count; i<mesh.faces.size(); ++i) {
		const auto &f=faces[i];
		faces.push_back({f[0],f[2],f[1]});
	}
	mesh.faces.swap(faces);
	return count;
}

bool hasEmbeddedTrees(std::string_view model)
{
	return avalanche(model) || sameName(model,"CINE_TreeBirds") || sameName(model,"PMJoshua");
}

const char *embeddedProfile(std::string_view model,std::string_view mesh,std::string_view texture)
{
	const auto dot=mesh.find('.');
	if (dot==mesh.npos || !sameName(mesh.substr(0,dot),model)) return nullptr;
	const auto part=mesh.substr(dot+1);
	texture=texture.substr(0,texture.rfind('.'));
	if (sameName(model,"CINE_TreeBirds") && sameName(part,"OBJECT17") && sameName(texture,"PTDogwod03"))
		return "CINE_TreeBirds";
	if (sameName(model,"PMJoshua") && sameName(part,"JOSHUA TREE") && sameName(texture,"PMJosh"))
		return "PMJoshua";
	// Use the same seed on both sides of the scripted mountain swap.
	if (avalanche(model) && sameName(texture,"PTSpruce01_s") && sameName(part.substr(0,5),"TREE_") &&
		(part.size()==7 || part.size()==8) && part.find_first_not_of("0123456789",5)==part.npos)
		return "PTSpruce01_s";
	return nullptr;
}

bool build(std::string_view name,const Mesh &src,Mesh &out,bool hasCutoutMask)
{
	if (!valid(src) || name.empty()) return false;
	// INI ModelName may explicitly select a submesh, e.g. PTXBirch04.PTXbir04.
	std::string key(name.substr(0,name.find('.')));
	for (char &c : key) if (c>='A' && c<='Z') c+=('a'-'A');
	if (key=="pmjoshua") return joshua(src,out);
	const bool birdTree=key=="cine_treebirds";
	if (birdTree) key="ptdogwod03";
	for (auto s : {"bush","stump","shrub","grass","plant","debris","fallen","rock","burn","vine","hedge","cactus","_b1","_b2","_b3"})
		if (key.find(s)!=std::string::npos) return false;
	// Damaged and toppled states can share the standing tree's prefix.
	if (key.size()>=2 && key.compare(key.size()-2,2,"_t")==0) return false;
	const Shape shape=identify(key);
	if (src.faces.size()>90 && !(key.find("ptblossom")==0 && src.faces.size()==218)) return false;
	Mesh result;
	Crown c(src,result,key,shape);
	if (!c.classify(hasCutoutMask)) return false;
	result.vertices.reserve(400);
	result.faces.reserve(MaxTriangles);
	const bool keep=birdTree || c.shape==Shape::Generic || c.shape==Shape::Bare || c.shape==Shape::Cypress ||
		c.shape==Shape::Bamboo || c.shape==Shape::Willow;
	if (keep) result=src;
	else for (auto &g : c.parts) if (!g.leaf) g.append(result,src);
	switch (c.shape) {
		case Shape::Broadleaf:
			if (birdTree) c.birdTree();
			else c.broadleaf();
			break;
		case Shape::Pine: c.pine(); break;
		case Shape::Fir: case Shape::Spruce: c.evergreen(); break;
		case Shape::Willow: c.willow(); break;
		case Shape::Bamboo: c.bamboo(); break;
		case Shape::Bonsai: c.bonsai(); break;
		case Shape::Cypress: c.cypress(); break;
		case Shape::Bare: case Shape::Generic: c.spread(); break;
		default: return false;
	}
	if (result.faces.size()>MaxTriangles || !valid(result)) return false;
	out=std::move(result);
	return true;
}

bool buildPalm(const Mesh &src,const Mesh *coarse,Mesh &out)
{
	if (!valid(src)) return false;
	Mesh result;
	if (coarse) {
		if (!palmFronds(src,*coarse,result)) return false;
	} else {
		if (src.faces.size()!=30 || (src.vertices.size()!=51 && src.vertices.size()!=52)) return false;
		const std::string key="palm";
		Crown c(src,result,key,Shape::Palm);
		if (!c.classify(false) || c.leaves.size()!=7 || c.canopy.lo.z<c.base+c.height*.5f) return false;
		result=src;
		c.spread();
	}
	if (result.faces.size()>MaxTriangles || !valid(result)) return false;
	out=std::move(result);
	return true;
}
} // namespace TreeCanopy
