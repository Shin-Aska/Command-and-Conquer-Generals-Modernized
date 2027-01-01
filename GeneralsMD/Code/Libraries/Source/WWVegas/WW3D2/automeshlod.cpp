// Copyright 2026 Generals Modernized contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "automeshlod.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <tuple>

namespace AutoMeshLOD {
namespace {
Point operator-(Point a, Point b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
float dot(Point a, Point b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
Point cross(Point a, Point b)
{
	return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
bool finite(Point a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }
constexpr Index invalid = ~Index(0);

// Area weighted plane quadrics. Only contract to existing endpoints. That gives
// exact UVs, colors and bone links at the end of every transition.
struct Quadric {
	double m[10] = {}, weight = 0;
	void add(Point p, Point n)
	{
		const double area = std::sqrt(dot(n,n));
		if (area <= 1.e-12) return;
		const double plane[] = {n.x, n.y, n.z, -dot(n,p)};
		int k = 0;
		for (int i=0; i<4; ++i)
			for (int j=i; j<4; ++j) m[k++] += plane[i]*plane[j]/area;
		weight += area;
	}
	void merge(const Quadric &q)
	{
		for (int i=0; i<10; ++i) m[i] += q.m[i];
		weight += q.weight;
	}
	float cost(Point p) const
	{
		const double x=p.x, y=p.y, z=p.z;
		const double v = x*(m[0]*x+2*(m[1]*y+m[2]*z+m[3])) +
			y*(m[4]*y+2*(m[5]*z+m[6])) + z*(m[7]*z+2*m[8])+m[9];
		return weight > 0 ? float(std::max(0., v/weight)) : 0.f;
	}
};

using Ring = std::vector<Index>;
struct Node {
	Ring wedges; // vertices sharing a position, possibly split at a hard edge or UV seam
	Ring faces;
	Quadric q;
	bool locked = false;
};
struct Candidate {
	Index from, to;
	float cost;
};

bool validSource(const Source &s)
{
	if (s.vertices.empty() || s.triangles.empty()) return false;
	for (const Vertex &v : s.vertices) {
		if (!finite(v.position) || !finite(v.normal)) return false;
		for (float x : v.uv) if (!std::isfinite(x)) return false;
	}
	for (auto &t : s.triangles)
		for (auto i : t) if (i >= s.vertices.size()) return false;
	return true;
}

float uvArea(const Vertex &a, const Vertex &b, const Vertex &c, int k)
{
	return (b.uv[k]-a.uv[k])*(c.uv[k+1]-a.uv[k+1]) -
		(b.uv[k+1]-a.uv[k+1])*(c.uv[k]-a.uv[k]);
}

class Reducer {
	const std::vector<Vertex> &v;
	std::vector<Triangle> faces;
	std::vector<Index> group, parent;
	std::vector<Node> nodes;
	std::vector<uint8_t> busy;
	float worst = 0;
	Point normal(Triangle t) const
	{
		return cross(v[t[1]].position-v[t[0]].position, v[t[2]].position-v[t[0]].position);
	}
	void groupVertices()
	{
		Ring order(v.size());
		std::iota(order.begin(),order.end(),0u);
		auto key = [&](Index i) {
			auto &p = v[i].position;
			return std::tie(v[i].bone,p.x,p.y,p.z);
		};
		std::sort(order.begin(),order.end(),[&](Index a, Index b){ return key(a)<key(b); });
		Index last = invalid;
		for (Index i : order) {
			if (last==invalid || key(last)!=key(i)) last=i;
			group[i]=last;
			nodes[last].wedges.push_back(i);
			parent[i]=i;
		}
		for (auto &t : faces) {
			const bool joint = v[t[0]].bone!=v[t[1]].bone || v[t[0]].bone!=v[t[2]].bone;
			for (Index i : t) {
				auto &node = nodes[group[i]];
				// Never move a corner of a triangle spanning different bones. The
				// entire joint therefore remains identical in every animation pose.
				if (joint) node.locked=true;
				else node.q.add(v[t[0]].position,normal(t));
			}
		}
	}

	// Map every wedge on one end of a seam to its own connected counterpart.
	// Reject open boundaries, non-manifold edges, flips and UV foldovers.
	bool collapse(Index from, Index to)
	{
		auto &node=nodes[from];
		if (node.wedges.size()>2 || node.faces.size()>64) return false;
		std::array<Index,2> targets{invalid,invalid};
		Index opposite[2]{};
		unsigned shared=0;
		for (Index f : node.faces) {
			Index a=invalid,b=invalid,c=invalid;
			for (Index i : faces[f]) {
				if (group[i]==from) a=i;
				else if (group[i]==to) b=i;
				else c=group[i];
			}
			if (b==invalid) continue;
			if (c==invalid || shared==2) return false;
			opposite[shared++]=c;
			auto &target=targets[a==node.wedges.front()?0:1];
			if (target!=invalid && target!=b) return false;
			if (dot(v[a].normal,v[b].normal)<0.55f || v[a].color[0]!=v[b].color[0] ||
				v[a].color[1]!=v[b].color[1]) return false;
			target=b;
		}
		if (shared!=2 || opposite[0]==opposite[1]) return false;
		if (node.wedges.size()==2 && (targets[1]==invalid || targets[0]==invalid || targets[0]==targets[1])) return false;
		for (Index f : node.faces) {
			const Triangle &old=faces[f];
			Triangle next=old;
			bool remove=false;
			for (Index &i : next) {
				if (group[i]==to) remove=true;
				else if (group[i]==from) i=targets[i==node.wedges.front()?0:1];
			}
			if (remove) continue;
			Point a=normal(old), b=normal(next);
			const float ab=dot(a,b);
			if (!(ab>0 && ab*ab>0.16f*dot(a,a)*dot(b,b))) return false;
			for (int k : {0,2}) {
				float u=uvArea(v[old[0]],v[old[1]],v[old[2]],k);
				float w=uvArea(v[next[0]],v[next[1]],v[next[2]],k);
				if (std::abs(u)>1.e-10f && (w/u<0.05f || w/u>16.f)) return false;
			}
		}
		// The link of a manifold interior edge consists only of its two opposite
		// vertices. A third common neighbour would join unrelated sheets.
		for (Index f : node.faces) for (Index i : faces[f]) {
			Index a=group[i];
			if (a==from || a==to || a==opposite[0] || a==opposite[1]) continue;
			for (Index g : nodes[to].faces)
				for (Index j : faces[g]) if (group[j]==a) return false;
		}
		for (unsigned i=0; i<node.wedges.size(); ++i) parent[node.wedges[i]]=targets[i];
		nodes[to].q.merge(node.q);
		for (Index f : node.faces) for (Index i : faces[f]) busy[group[i]]=1;
		return true;
	}

	// Independent contractions can be evaluated against one snapshot of the mesh.
	// Rebuild the one-rings between batches instead of updating a global heap.
	bool round(float limit)
	{
		std::fill(busy.begin(),busy.end(),0);
		for (Node &n : nodes) n.faces.clear();
		for (Index f=0; f<faces.size(); ++f)
			for (Index i : faces[f]) nodes[group[i]].faces.push_back(f);
		std::vector<Candidate> choices;
		choices.reserve(3*v.size());
		for (Index a=0; a<nodes.size(); ++a) {
			Node &node=nodes[a];
			if (node.locked || node.faces.empty() || node.faces.size()>64 || node.wedges.size()>2) continue;
			const size_t first=choices.size();
			// Count ring edge uses to pin true boundaries, including cut edges
			// between separately textured model parts.
			Index neighbors[128]; unsigned count=0;
			for (Index f : node.faces) for (Index i : faces[f])
				if (group[i]!=a) neighbors[count++]=group[i];
			if (count!=2*node.faces.size()) continue;
			std::sort(neighbors,neighbors+count);
			for (unsigned k=0; k<count; k+=2) {
				Index b=neighbors[k];
				if (neighbors[k+1]!=b || (k && neighbors[k-1]==b)) {
					choices.resize(first); break;
				}
				if (nodes[b].wedges.size()<node.wedges.size() || nodes[b].faces.size()>64) continue;
				Point d=v[b].position-v[a].position;
				float cost=node.q.cost(v[b].position)+0.0025f*dot(d,d);
				if (cost<limit) choices.push_back({a,b,cost});
			}
		}
		std::sort(choices.begin(),choices.end(),[](const Candidate &a,const Candidate &b){
			return a.cost<b.cost || (a.cost==b.cost && a.from<b.from);
		});
		unsigned changed=0;
		for (const auto &c : choices) {
			if (busy[c.from] || busy[c.to]) continue;
			if (collapse(c.from,c.to)) {
				worst=std::max(worst,c.cost);
				++changed;
			}
		}
		if (!changed) return false;
		size_t write=0;
		for (auto t : faces) {
			for (auto &i : t) i=parent[i];
			if (t[0]!=t[1] && t[1]!=t[2] && t[2]!=t[0]) faces[write++]=t;
		}
		faces.resize(write);
		return true;
	}

	Level snapshot(const Ring &previous)
	{
		Level lod;
		lod.error=std::sqrt(worst);
		Ring inverse(v.size(),invalid);
		for (Index i=0; i<previous.size(); ++i) inverse[previous[i]]=i;
		lod.target.reserve(previous.size());
		for (Index i : previous) {
			while (i!=parent[i]) i=parent[i];
			lod.target.push_back(inverse[i]);
		}
		for (Index i : previous) if (parent[i]==i) {
			inverse[i]=Index(lod.vertices.size());
			lod.vertices.push_back(i);
		}
		lod.triangles=faces;
		for (auto &t : lod.triangles) for (auto &i : t) i=inverse[i];
		return lod;
	}
public:
	explicit Reducer(const Source &s) : v(s.vertices), faces(s.triangles), group(v.size()),
		parent(v.size()), nodes(v.size()), busy(v.size()) {}
	Chain run()
	{
		groupVertices();
		Ring original(v.size());
		std::iota(original.begin(),original.end(),0u);
		Chain result;
		Point lo=v.front().position, hi=lo;
		for (auto &p : v) {
			lo={std::min(lo.x,p.position.x),std::min(lo.y,p.position.y),std::min(lo.z,p.position.z)};
			hi={std::max(hi.x,p.position.x),std::max(hi.y,p.position.y),std::max(hi.z,p.position.z)};
		}
		float span=std::sqrt(dot(hi-lo,hi-lo));
		for (float scale : {0.002f,0.005f,0.013f,0.04f}) {
			float limit=span*scale;
			for (int pass=0; pass<9; ++pass)
				if (!round(limit*limit)) break;
			const size_t last=result.empty()?originalCount:result.back().triangles.size();
			if (faces.empty()) break;
			if (faces.size()>=last-last/20) continue;
			result.push_back(snapshot(result.empty()?original:result.back().vertices));
		}
		return result;
	}
private:
	const size_t originalCount=faces.size();
};
} // namespace

Chain simplify(const Source &source)
{
	if (!validSource(source)) return {};
	auto chain=Reducer(source).run();
	return validate(source,chain)?chain:Chain{};
}

bool validate(const Source &s, const Chain &chain)
{
	if (!validSource(s) || chain.size()>MaxLevels) return false;
	const std::vector<Index> *previous=nullptr;
	const auto *faces=&s.triangles;
	float error=0;
	for (const Level &lod : chain) {
		size_t n=previous?previous->size():s.vertices.size();
		if (lod.vertices.empty() || lod.vertices.size()>=n || lod.target.size()!=n ||
			lod.triangles.empty() || lod.triangles.size()>=faces->size() ||
			!std::isfinite(lod.error) || lod.error<error) return false;
		error=lod.error;
		Ring remap(n,invalid);
		size_t retained=0;
		for (Index i=0; i<n; ++i) {
			Index j=lod.target[i];
			if (j>=n || lod.target[j]!=j) return false;
			Index old=previous?(*previous)[i]:i, next=previous?(*previous)[j]:j;
			const Vertex &a=s.vertices[old], &b=s.vertices[next];
			if (a.bone!=b.bone || a.color[0]!=b.color[0] || a.color[1]!=b.color[1]) return false;
			if (i==j) {
				if (retained>=lod.vertices.size() || lod.vertices[retained]!=old) return false;
				remap[i]=Index(retained++);
			}
		}
		if (retained!=lod.vertices.size()) return false;
		// Check the entire morph endpoint, including the indices and winding.
		size_t out=0;
		auto bone=[&](Index i){ return s.vertices[previous?(*previous)[i]:i].bone; };
		for (auto t : *faces) {
			if (bone(t[0])!=bone(t[1]) || bone(t[0])!=bone(t[2]))
				for (Index i : t) if (lod.target[i]!=i) return false;
			for (auto &i : t) i=remap[lod.target[i]];
			if (t[0]==t[1] || t[1]==t[2] || t[2]==t[0]) continue;
			if (out>=lod.triangles.size() || lod.triangles[out++]!=t) return false;
		}
		if (out!=lod.triangles.size()) return false;
		previous=&lod.vertices;
		faces=&lod.triangles;
	}
	return true;
}

float pixelLimit(int detail)
{
	constexpr float limits[]={3.f,1.5f,0.75f,0.25f};
	return detail>=0 && detail<FullGeometry ? limits[detail] : 0.f;
}
int select(const Chain &levels, float pixelsPerUnit, int detail, int current)
{
	if (detail==FullGeometry || !(pixelsPerUnit>0)) return 0;
	int level=0;
	for (const Level &lod : levels) {
		if (lod.error*pixelsPerUnit>pixelLimit(detail)*(level<current?1.1f:0.9f)) break;
		++level;
	}
	return level;
}
} // namespace AutoMeshLOD
