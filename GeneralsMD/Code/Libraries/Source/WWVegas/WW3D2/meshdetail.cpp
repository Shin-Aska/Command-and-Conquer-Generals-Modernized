// Copyright 2026 Generals Modernized contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "automeshlod.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include "mesh.h"
#include "meshmdl.h"
#include "hlod.h"
#include "htree.h"
#include "ww3d.h"
#include "dx8fvf.h"
#include "ffshader.h"
#include "rinfo.h"
#include "Platform/RenderEffects.h"

// Keep the original MeshModelClass attached to its scene object for collision,
// bone lookup, decals, gameplay and material overrides. Only the draw queue
// sees the compact models. All copies of a model share these and the job.
struct MeshModelClass::DetailData {
	AutoMeshLOD::Ticket ticket;
	MeshModelClass *levels[AutoMeshLOD::MaxLevels+1]{};
	MeshModelClass *transitions[AutoMeshLOD::MaxLevels]{};
	bool visible=false;
	unsigned reported=0;

	~DetailData()
	{
		for (auto &level : levels) REF_PTR_RELEASE(level);
		for (auto &level : transitions) REF_PTR_RELEASE(level);
	}
};

// The same mesh address can be recycled after a model unload. A new key
// also invalidates both CPU and GPU results after a geometry/material edit.
unsigned long long MeshModelClass::Skin_Source_Id()
{
	static unsigned long long next = 0;
	if (!SkinSourceId) SkinSourceId = ++next;
	return SkinSourceId;
}

void MeshModelClass::Discard_Detail()
{
	REF_PTR_RELEASE(CanopyModel);
	REF_PTR_RELEASE(LeafModel);
	CanopyChecked=false;
	PairedLeafFaces=-1;
	SkinSourceId = 0;
	delete Detail;
	Detail=nullptr;
}

// An extra End_Render for an off-screen target must not count as a
// visibility gap. Use presentation time so zooming also works when paused.
namespace {
unsigned viewSerial=0;
float viewStep=0;
}
void HLodClass::Begin_Detail_View()
{
	using Clock=std::chrono::steady_clock;
	static auto last=Clock::now();
	static unsigned lastRender=~0u;
	const unsigned frame=WW3D::Get_Frame_Count();
	if (frame==lastRender) return;
	lastRender=frame;
	++viewSerial;
	const auto now=Clock::now();
	viewStep=std::clamp(std::chrono::duration<float>(now-last).count()/0.13f,0.01f,0.45f);
	last=now;
}

// Authored levels do not have a vertex correspondence. Cover each pixel with
// one level during a short handover, with the same mask on a zoom reversal.
// Advance only for the main camera. A newly visible unit can start at its
// requested level without submitting two models on its first frame.
void HLodClass::Transition_LOD(int lod)
{
	const unsigned frame = viewSerial;
	if (frame == LODFrame) return;
	const bool continuous = LODFrame != ~0u && frame - LODFrame == 1;
	LODFrame = frame;
	if (!continuous || (PreviousLOD >= 0 && Get_LOD_With_Required_Bone(PreviousLOD) != PreviousLOD)) {
		PreviousLOD = -1;
		Set_LOD_Level(lod);
		return;
	}
	if (lod != CurLod && (PreviousLOD < 0 || lod == PreviousLOD)) {
		const int old = CurLod;
		LODFade = lod == PreviousLOD ? 1.f - LODFade : 0.f;
		Set_LOD_Level(lod);
		PreviousLOD = old;
	}
	if (PreviousLOD >= 0) {
		LODFade += viewStep;
		if (LODFade >= 1.f) PreviousLOD = -1;
	}
}

bool HLodClass::Full_Level_Only(int bone) const
{
	for (int lod = 0; lod < LodCount - 1; ++lod)
		for (int j = 0; j < Lod[lod].Count(); ++j)
			if (Lod[lod][j].BoneIndex == bone) return false;
	return true;
}

void HLodClass::Render_Levels(RenderInfoClass &rinfo)
{
	const bool fade = PreviousLOD >= 0 && !rinfo.drawEffect && rinfo.alphaOverride == 1.f &&
		!rinfo.Current_Override_Flags() && !rinfo.Additional_Pass_Count() &&
		!MeshClass::Shadow_Lean_Casters && !ShaderClass::Is_Backface_Culling_Inverted() &&
		RenderEffects::TakesDrawEffect(DRAW_EFFECT_LOD);
	if (!fade) {
		for (int i = 0; i < Lod[CurLod].Count(); ++i) {
			auto *part = Lod[CurLod][i].Model;
			if (part->Class_ID() != CLASSID_OBBOX) part->Render(rinfo);
		}
		return;
	}
	const float oldX = rinfo.drawEffectParameters[0], oldY = rinfo.drawEffectParameters[1];
	const float weight = LODFade * LODFade * (3.f - 2.f * LODFade);
	for (int level : {PreviousLOD, CurLod}) {
		for (int i = 0; i < Lod[level].Count(); ++i) {
			auto &item = Lod[level][i];
			auto *part = item.Model;
			if (part->Class_ID() == CLASSID_OBBOX || !part->Is_Not_Hidden_At_All()) continue;

			// Top-only attachments, shared meshes, glows and sorted draws are
			// submitted exactly once. Leave their material behaviour intact.
			bool blend = part->Class_ID() == CLASSID_MESH && !part->Is_Alpha() && !part->Is_Translucent()
				&& !(level == LodCount - 1 && Full_Level_Only(item.BoneIndex));
			if (blend) {
				auto *model = static_cast<MeshClass *>(part)->Peek_Model();
				blend = model && !model->Get_Flag(MeshGeometryClass::SORT) &&
					model->Get_Pass_Count() == 1 && model->Get_Sort_Level() == SORT_LEVEL_NONE;
				const auto &other = Lod[level == CurLod ? PreviousLOD : CurLod];
				for (int j = 0; blend && j < other.Count(); ++j) blend = other[j].Model != part;
			}
			if (!blend && level != CurLod) continue;
			rinfo.drawEffect = blend ? DRAW_EFFECT_LOD : DRAW_EFFECT_NONE;
			rinfo.drawEffectParameters[0] = CurLod > PreviousLOD ? weight : 1.f - weight;
			rinfo.drawEffectParameters[1] = level == std::max(CurLod, PreviousLOD) ? 1.f : 0.f;
			part->Render(rinfo);
		}
	}
	rinfo.drawEffect = DRAW_EFFECT_NONE;
	rinfo.drawEffectParameters[0] = oldX;
	rinfo.drawEffectParameters[1] = oldY;
}

void HLodClass::Prepare_Detail()
{
	if (LodCount!=1) return;
	uint64_t triangles=0, vertices=0;
	for (int i=0; i<Lod[0].Count(); ++i) {
		auto *part=Lod[0][i].Model;
		if (part->Class_ID()!=CLASSID_MESH) continue;
		auto *model=static_cast<MeshClass *>(part)->Peek_Model();
		if (!model) continue;
		triangles+=model->Get_Polygon_Count();
		vertices+=model->Get_Vertex_Count();
	}
	// Same budgets as the authored W3DModelLOD profile. Retail models all fit.
	DenseGeometry=triangles>65535/3 || vertices>16384;
	if (!DenseGeometry || !AutoMeshLOD::enabled()) return;
	for (int i=0; i<Lod[0].Count(); ++i) {
		auto *part=Lod[0][i].Model;
		if (part->Class_ID()==CLASSID_MESH) static_cast<MeshClass *>(part)->Prepare_Detail();
	}
}

void HLodClass::Select_Detail(float pixelsPerUnit, int quality)
{
	if (!DenseGeometry || LodCount!=1) return;
	for (int i=0; i<Lod[0].Count(); ++i) {
		auto *part=Lod[0][i].Model;
		if (part->Class_ID()==CLASSID_MESH)
			static_cast<MeshClass *>(part)->Select_Detail(pixelsPerUnit,quality);
	}
}

void MeshClass::Prepare_Detail(bool visible)
{
	if (!Model || Model->Detail || Model->Get_Polygon_Count()<512 || !AutoMeshLOD::enabled()) return;
	const bool skin=Model->Get_Flag(MeshGeometryClass::SKIN)!=0;
	// Preserve sorted/translucent geometry, scripted material arrays, alternate
	// material sets and tiny parts (weapons, decals, insignia) exactly as authored.
	if (Model->Get_Flag(MeshGeometryClass::SORT) || Model->Get_Flag(MeshGeometryClass::ALIGNED) ||
		Model->Get_Flag(MeshGeometryClass::ORIENTED) || Model->Get_Sort_Level()!=SORT_LEVEL_NONE ||
		Model->AlternateMatDesc || Model->Get_Pass_Count()!=1 || Model->Get_UV_Array_Count()>2 ||
		Model->Has_Material_Array(0) || Model->Has_Shader_Array(0) ||
		Model->Has_Texture_Array(0,0) || Model->Has_Texture_Array(0,1) ||
		!Model->Peek_Single_Material() || Is_Alpha() || Is_Translucent() ||
		(skin && !Model->VertexBoneLink)) return;
	if (!AutoMeshLOD::canSubmit(Model->Get_Vertex_Count(),Model->Get_Polygon_Count(),visible)) return;
	AutoMeshLOD::Source source;
	const Vector3 *p=Model->Get_Vertex_Array(), *n=Model->Get_Vertex_Normal_Array();
	const auto *bone=skin?Model->Get_Vertex_Bone_Links():nullptr;
	const Vector2 *uv[]={Model->Get_UV_Array_By_Index(0),Model->Get_UV_Array_By_Index(1)};
	const unsigned *colors[]={Model->Get_Color_Array(0,false),Model->Get_Color_Array(1,false)};
	const auto *tris=Model->Get_Polygon_Array();
	source.vertices.resize(Model->Get_Vertex_Count());
	source.triangles.resize(Model->Get_Polygon_Count());
	for (size_t i=0; i<source.vertices.size(); ++i) {
		auto &v=source.vertices[i];
		v.position={p[i].X,p[i].Y,p[i].Z};
		v.normal={n[i].X,n[i].Y,n[i].Z};
		v.bone=bone?bone[i]:0;
		for (int j=0; j<2; ++j) {
			if (uv[j]) { v.uv[j*2]=uv[j][i].X; v.uv[j*2+1]=uv[j][i].Y; }
			if (colors[j]) v.color[j]=colors[j][i];
		}
	}
	for (size_t i=0; i<source.triangles.size(); ++i)
		source.triangles[i]={unsigned(tris[i].I),unsigned(tris[i].J),unsigned(tris[i].K)};
	auto ticket=AutoMeshLOD::submit(std::move(source),skin,Model->Get_Name());
	if (!ticket) return;
	Model->Detail=new MeshModelClass::DetailData;
	Model->Detail->ticket=std::move(ticket);
}

// Both automatic detail and procedural palms draw with the source material.
MeshModelClass *MeshModelClass::New_Draw_Copy(int nt, int nv)
{
	MeshModelClass *copy=NEW_REF(MeshModelClass,());
	copy->Reset(nt,nv,1);
	copy->Set_Name(Get_Name());
	copy->Flags=Flags & ~(DIRTY_VNORMALS|ALLOW_NPATCHES);
	copy->BoundBoxMin=BoundBoxMin;
	copy->BoundBoxMax=BoundBoxMax;
	copy->BoundSphereCenter=BoundSphereCenter;
	copy->BoundSphereRadius=BoundSphereRadius;
	copy->Set_Single_Shader(Get_Single_Shader());
	copy->Set_Single_Material(Peek_Single_Material());
	copy->CurMatDesc->Set_DCG_Source(0,Get_DCG_Source(0));
	copy->CurMatDesc->Set_DIG_Source(0,Get_DIG_Source(0));
	for (int k=0; k<2; ++k) {
		copy->Set_Single_Texture(Peek_Single_Texture(0,k),0,k);
		copy->CurMatDesc->Set_UV_Source(0,k,CurMatDesc->Get_UV_Source(0,k));
	}
	return copy;
}

// Materialize on the display thread and only for a level that will be used.
// Rigid meshes normally use static buffers. During the morph only, route a
// shared copy through the dynamic vertex fill with the object's world matrix.
MeshModelClass *MeshModelClass::Build_Detail(unsigned level, bool dynamic)
{
	if (!level && !dynamic) return this;
	auto &slot=dynamic?Detail->transitions[level]:Detail->levels[level];
	if (slot) return slot;
	const auto *lod=level?&(*AutoMeshLOD::result(Detail->ticket))[level-1]:nullptr;
	const int nv=lod?int(lod->vertices.size()):VertexCount;
	const int nt=lod?int(lod->triangles.size()):PolyCount;
	auto *copy=New_Draw_Copy(nt,nv);
	if (dynamic) copy->Set_Flag(SKIN,true);
	auto gather=[&](auto *dst,const auto *src) {
		for (int i=0; i<nv; ++i) dst[i]=src[lod?lod->vertices[i]:i];
	};
	gather(copy->Get_Vertex_Array(),Get_Vertex_Array());
	gather(copy->get_vert_normals(),Get_Vertex_Normal_Array());
	if (Get_Flag(SKIN)) gather(copy->get_bone_links(),Get_Vertex_Bone_Links());
	else if (dynamic) std::fill_n(copy->get_bone_links(),nv,uint16(0));
	for (int k=0; k<2; ++k) {
		if (const auto *uv=Get_UV_Array_By_Index(k))
			gather(copy->CurMatDesc->Get_UV_Array_By_Index(k),uv);
		if (const auto *color=Get_Color_Array(k,false)) gather(copy->Get_Color_Array(k),color);
	}
	auto *polys=copy->get_polys();
	for (int i=0; i<nt; ++i) {
		if (lod) {
			const auto &tri=lod->triangles[i];
			polys[i].I=tri[0]; polys[i].J=tri[1]; polys[i].K=tri[2];
		} else polys[i]=Get_Polygon_Array()[i];
	}
	slot=copy;
	return copy;
}

void MeshClass::Select_Detail(float pixelsPerUnit,int quality)
{
	if (!Model || Model->Get_Polygon_Count()<512) return;
	const unsigned frame=viewSerial;
	if (DetailFrame==frame) return;
	const bool newlyVisible=frame-DetailFrame>1 || DetailFrame==~0u;
	DetailFrame=frame;
	if (quality==AutoMeshLOD::FullGeometry || !AutoMeshLOD::enabled()) {
		DetailPosition=0; DetailTarget=0;
		return;
	}
	if (!Model->Detail) {
		DetailTarget=0;
		DetailPosition=0;
		Prepare_Detail(true);
	}
	auto *data=Model->Detail;
	if (!data) return;
	const auto *chain=AutoMeshLOD::result(data->ticket);
	if (!chain) {
		if (!data->visible) AutoMeshLOD::prioritize(data->ticket);
		data->visible=true;
		DetailTarget=0; DetailPosition=0;
		return;
	}
	if (chain->empty()) {
		DetailTarget=0;
		DetailPosition=0;
		return;
	}
	DetailTarget=AutoMeshLOD::select(*chain,pixelsPerUnit,quality,DetailTarget);
	if (newlyVisible) DetailPosition=float(DetailTarget);
	// Reversing zoom reverses the same interpolation. Late arrivals start from
	// the currently drawn level. No two meshes are drawn together.
	DetailPosition+=std::clamp(float(DetailTarget)-DetailPosition,-viewStep,viewStep);
	unsigned level=unsigned(DetailPosition);
	Model->Build_Detail(level,Is_Morphing() && !Model->Get_Flag(MeshGeometryClass::SKIN));
	static const bool log=std::getenv("ZH_MODEL_LOD_PROFILE")!=nullptr;
	if (log && !(data->reported & (1u<<DetailTarget))) {
		data->reported|=1u<<DetailTarget;
		std::fprintf(stderr,"[model-lod] select %u %s detail=%d pixels/unit=%.3f level=%d/%zu position=%.3f vertices=%d->%zu\n",
			frame,Model->Get_Name(),quality,pixelsPerUnit,DetailTarget,chain->size(),DetailPosition,Model->Get_Vertex_Count(),
			DetailTarget?(*chain)[DetailTarget-1].vertices.size():size_t(Model->Get_Vertex_Count()));
	}
}

MeshModelClass *MeshClass::Peek_Draw_Model(const RenderInfoClass *submission) const
{
	auto *model=Peek_Detail_Model();
	// Render selects the mesh before Take_Draw_Effect stores the submission.
	// Queued draws must subsequently select the same mesh from the stored tag.
	const unsigned effect=submission ? submission->drawEffect : m_drawEffect;
	if ((effect==DRAW_EFFECT_TREE_LEAVES || effect==DRAW_EFFECT_TREE_BOTH) && model &&
		(submission ? submission->drawEffectParameters[3] : m_drawEffectParameters[3])>=0.f && !Is_Morphing())
		return model->Leaf_Draw_Model();
	return model;
}

MeshModelClass *MeshClass::Peek_Detail_Model() const
{
	if (CanopyPart && CanopiesEnabled && Model && Model->CanopyModel) return Model->CanopyModel;
	if (DetailPosition<=0 || !Model || !Model->Detail || !AutoMeshLOD::enabled()) return Model;
	const unsigned level=unsigned(DetailPosition);
	const bool dynamic=Is_Morphing() && !Model->Get_Flag(MeshGeometryClass::SKIN);
	auto *m=dynamic?Model->Detail->transitions[level]:Model->Detail->levels[level];
	return m?m:Model;
}

void MeshClass::Fill_Draw_Vertices(Vector3 *positions,Vector3 *normals)
{
	auto *draw=Peek_Draw_Model();
	if (Model->Get_Flag(MeshGeometryClass::SKIN)) {
		draw->get_deformed_vertices(positions,normals,Container->Get_HTree());
	} else {
		const auto *p=draw->Get_Vertex_Array(), *n=draw->Get_Vertex_Normal_Array();
		for (int i=0; i<draw->Get_Vertex_Count(); ++i) {
			Matrix3D::Transform_Vector(Transform,p[i],positions+i);
			Matrix3D::Rotate_Vector(Transform,n[i],normals+i);
		}
	}
}

void MeshClass::Morph_Draw_Vertices(VertexFormatXYZNDUV2 *vertices) const
{
	if (!Model->Detail || !Is_Morphing() || !AutoMeshLOD::enabled()) return;
	const auto *chain=AutoMeshLOD::result(Model->Detail->ticket);
	unsigned level=unsigned(DetailPosition);
	if (!chain || level>=chain->size()) return;
	const auto &map=(*chain)[level].target;
	if (map.size()!=size_t(Peek_Draw_Model()->Get_Vertex_Count())) return;
	float t=DetailPosition-level;
	t=t*t*(3-2*t);
	for (size_t i=0; i<map.size(); ++i) {
		if (map[i]==i) continue;
		auto &a=vertices[i];
		const auto &b=vertices[map[i]];
		a.x+=(b.x-a.x)*t; a.y+=(b.y-a.y)*t; a.z+=(b.z-a.z)*t;
		a.nx+=(b.nx-a.nx)*t; a.ny+=(b.ny-a.ny)*t; a.nz+=(b.nz-a.nz)*t;
		a.u1+=(b.u1-a.u1)*t; a.v1+=(b.v1-a.v1)*t;
		a.u2+=(b.u2-a.u2)*t; a.v2+=(b.v2-a.v2)*t;
	}
}
