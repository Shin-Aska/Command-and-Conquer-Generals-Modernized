// Copyright 2026 Generals Modernized contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "treecanopy.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "mesh.h"
#include "meshmdl.h"
#include "hlod.h"
#include "texture.h"

namespace {
bool readTree(MeshModelClass *model, TreeCanopy::Mesh &mesh, const unsigned char *cutout)
{
	if (!model || model->Get_Vertex_Count() < 3 || model->Get_Vertex_Count() > 600 ||
		model->Get_Polygon_Count() < 1 || model->Get_Polygon_Count() > 600 ||
		model->Get_Flag(MeshGeometryClass::SKIN) || model->Get_Flag(MeshGeometryClass::ALIGNED) ||
		model->Get_Flag(MeshGeometryClass::ORIENTED) || model->Get_Pass_Count()!=1 ||
		model->Get_UV_Array_Count()!=1 || model->Has_Material_Array(0) || model->Has_Shader_Array(0) ||
		model->Has_Texture_Array(0,0) || model->Has_Texture_Array(0,1) || model->Peek_Single_Texture(0,1)) return false;
	const auto *p=model->Get_Vertex_Array();
	const auto *n=model->Get_Vertex_Normal_Array();
	const auto *uv=model->Get_UV_Array_By_Index(0);
	const auto *tri=model->Get_Polygon_Array();
	const auto *color=model->Get_Color_Array(0,false);
	if (!p || !n || !uv || !tri) return false;
	mesh.vertices.reserve(model->Get_Vertex_Count());
	for (int i=0; i<model->Get_Vertex_Count(); ++i)
		mesh.vertices.push_back({{p[i].X,p[i].Y,p[i].Z},{n[i].X,n[i].Y,n[i].Z},
			uv[i].U,1.f-uv[i].V,color?color[i]:0xffffffffu,cutout && cutout[i]});
	mesh.faces.reserve(model->Get_Polygon_Count());
	for (int i=0; i<model->Get_Polygon_Count(); ++i)
		mesh.faces.push_back({unsigned(tri[i].I),unsigned(tri[i].J),unsigned(tri[i].K)});
	return true;
}

bool named(MeshClass *mesh, const char *part)
{
	const char *name=mesh->Peek_Model()->Get_Name();
	const char *dot=name?std::strrchr(name,'.'):nullptr;
	return dot && !::strcasecmp(dot+1,part);
}
}

MeshModelClass *MeshClass::Build_Tree_Canopy(const char *name, const unsigned char *cutout, MeshModelClass *coarse)
{
	TreeCanopy::Mesh src, low, out;
	if (!Model || Model->AlternateMatDesc || !readTree(Model,src,cutout)) return nullptr;
	if (coarse && !readTree(coarse,low,nullptr)) return nullptr;
	const bool built=name ? TreeCanopy::build(name,src,out,cutout!=nullptr) :
		TreeCanopy::buildPalm(src,coarse?&low:nullptr,out);
	static const bool profile=std::getenv("ZH_TREE_PROFILE")!=nullptr;
	if (profile) std::fprintf(stderr,"[tree] %s vertices=%zu->%zu triangles=%zu->%zu\n",
		name?name:Model->Get_Name(),src.vertices.size(),out.vertices.size(),src.faces.size(),out.faces.size());
	if (!built) return nullptr;

	auto *copy=Model->New_Draw_Copy(int(out.faces.size()),int(out.vertices.size()));
	// New leaf sheets must be visible from both sides. Joshua tufts already
	// include separate front and back faces, so keep their authored culling.
	if (name && !cutout && ::strcasecmp(name,"PMJoshua")) {
		copy->Set_Flag(MeshGeometryClass::TWO_SIDED,true);
		auto shader=copy->Get_Single_Shader();
		shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
		copy->Set_Single_Shader(shader);
	}
	auto *p=copy->Get_Vertex_Array();
	auto *n=copy->get_vert_normals();
	auto *uv=copy->CurMatDesc->Get_UV_Array_By_Index(0);
	auto *color=copy->Get_Color_Array(0);
	for (size_t i=0; i<out.vertices.size(); ++i) {
		const auto &v=out.vertices[i];
		p[i].Set(v.p.x,v.p.y,v.p.z);
		n[i].Set(v.normal.x,v.normal.y,v.normal.z);
		uv[i].Set(v.u,1.f-v.v);
		color[i]=v.color;
	}
	auto *tri=copy->get_polys();
	for (size_t i=0; i<out.faces.size(); ++i) {
		const auto &f=out.faces[i];
		tri[i].I=f[0]; tri[i].J=f[1]; tri[i].K=f[2];
	}
	return copy;
}

// Cache misses too. Picking, attachment points and file data stay on the source.
MeshModelClass *MeshModelClass::Leaf_Draw_Model(int *pairedFaces)
{
	if (PairedLeafFaces<0) {
		PairedLeafFaces=0;
		LeafModel=Build_Leaf_Model();
	}
	if (pairedFaces) *pairedFaces=PairedLeafFaces;
	return LeafModel ? LeafModel : this;
}

MeshModelClass *MeshModelClass::Build_Leaf_Model()
{
	if (!Get_Flag(TWO_SIDED) || Get_Flag(SORT) || Get_Sort_Level()!=SORT_LEVEL_NONE ||
		AlternateMatDesc || Get_Gap_Filler() || Get_Pass_Count()!=1 || Has_Shader_Array(0)) return nullptr;
	auto shader=Get_Single_Shader();
	if (shader.Get_Alpha_Test()!=ShaderClass::ALPHATEST_ENABLE ||
		shader.Get_Cull_Mode()!=ShaderClass::CULL_MODE_DISABLE ||
		shader.Get_Depth_Mask()!=ShaderClass::DEPTH_WRITE_ENABLE ||
		shader.Get_Src_Blend_Func()!=ShaderClass::SRCBLEND_ONE ||
		shader.Get_Dst_Blend_Func()!=ShaderClass::DSTBLEND_ZERO) return nullptr;

	TreeCanopy::Mesh mesh;
	if (!readTree(this,mesh,nullptr) || !Peek_Single_Texture() || !Peek_Single_Material()) return nullptr;
	PairedLeafFaces=int(TreeCanopy::buildMovingLeaves(mesh));
	if (!PairedLeafFaces) return nullptr;

	const int nv=Get_Vertex_Count(), nt=int(mesh.faces.size());
	auto *copy=New_Draw_Copy(nt,nv);
	copy->Set_Flag(TWO_SIDED,false);
	shader.Set_Cull_Mode(ShaderClass::CULL_MODE_ENABLE);
	copy->Set_Single_Shader(shader);
	auto *p=copy->Get_Vertex_Array();
	for (int i=0; i<nv; ++i) {
		const auto &v=mesh.vertices[i].p;
		p[i].Set(v.x,v.y,v.z);
	}
	std::copy_n(Get_Vertex_Normal_Array(),nv,copy->get_vert_normals());
	std::copy_n(Get_UV_Array_By_Index(0),nv,copy->CurMatDesc->Get_UV_Array_By_Index(0));
	for (int k=0; k<2; ++k)
		if (const auto *color=Get_Color_Array(k,false))
			std::copy_n(color,nv,copy->Get_Color_Array(k));
	auto *tri=copy->get_polys();
	for (int i=0; i<nt; ++i) {
		const auto &f=mesh.faces[i];
		tri[i]=TriIndex(f[0],f[1],f[2]);
	}
	static const bool profile=std::getenv("ZH_TREE_PROFILE")!=nullptr;
	if (profile) std::fprintf(stderr,"[leaf-cards] %s pairs=%d triangles=%d->%d\n",Get_Name(),PairedLeafFaces/4,Get_Polygon_Count(),nt);
	return copy;
}

bool MeshClass::CanopiesEnabled=false;
void MeshClass::Enable_Tree_Canopies(bool enabled) { CanopiesEnabled=enabled; }

void MeshClass::Prepare_Scenery_Tree(RenderObjClass *object, const char *name)
{
	if (!object || !name) return;
	auto prepare=[](MeshClass *mesh,const char *profile) {
		auto *model=mesh->Model;
		// A rigid, alpha-tested scenery mesh can use the known tree layouts.
		// Only the batched path can sample per-face cutouts from its CPU atlas.
		if (!model || model->Get_Polygon_Count()>90 || model->Get_Pass_Count()!=1 ||
			model->Has_Shader_Array(0) || model->Get_Single_Shader().Get_Alpha_Test()==ShaderClass::ALPHATEST_DISABLE)
			return;
		if (!model->CanopyChecked) {
			model->CanopyChecked=true;
			model->CanopyModel=mesh->Build_Tree_Canopy(profile,nullptr);
		}
		mesh->CanopyPart=model->CanopyModel!=nullptr;
	};
	auto *hlod=object->Class_ID()==CLASSID_HLOD?static_cast<HLodClass *>(object):nullptr;
	if (TreeCanopy::hasEmbeddedTrees(name)) {
		// Only change the draw copy on the original bone. Birds, rocks,
		// particle attachments and the prop's trunk keep their own meshes.
		if (!hlod || hlod->Get_LOD_Count()!=1) return;
		for (int i=0; i<hlod->Get_Lod_Model_Count(0); ++i) {
			auto *part=hlod->Peek_Lod_Model(0,i);
			if (!part || part->Class_ID()!=CLASSID_MESH) continue;
			auto *mesh=static_cast<MeshClass *>(part);
			auto *model=mesh->Model;
			if (!model || !model->Get_Name() || model->Get_Pass_Count()!=1 || model->Has_Texture_Array(0,0)) continue;
			auto *texture=model->Peek_Single_Texture();
			if (!texture) continue;
			if (auto *profile=TreeCanopy::embeddedProfile(name,model->Get_Name(),texture->Get_Texture_Name().Peek_Buffer()))
				prepare(mesh,profile);
		}
		return;
	}
	if (hlod && hlod->Get_LOD_Count()==1 && hlod->Get_Lod_Model_Count(0)==1)
		object=hlod->Peek_Lod_Model(0,0);
	if (object && object->Class_ID()==CLASSID_MESH) {
		prepare(static_cast<MeshClass *>(object),name);
		return;
	}
	// Palms have separate fruit and frond parts. Only the two finest
	// authored levels change. Keep each part on its original bone.
	if (!hlod) return;
	if (hlod->Get_LOD_Count()!=1 && hlod->Get_LOD_Count()!=4) return;
	MeshClass *trees[2]{}, *fruit[2]{}, *lowTree=nullptr, *lowFruit=nullptr;
	for (int l=0; l<hlod->Get_LOD_Count(); ++l) {
		if (hlod->Get_Lod_Model_Count(l)!=2) return;
		for (int i=0; i<2; ++i) {
			auto *part=hlod->Peek_Lod_Model(l,i);
			if (!part || part->Class_ID()!=CLASSID_MESH) return;
			auto *mesh=static_cast<MeshClass *>(part);
			if (!mesh->Model) return;
			if (named(mesh,"TREE")) trees[0]=mesh;
			if (named(mesh,"TREE_L1")) trees[1]=mesh;
			if (named(mesh,"BRANCHES")) fruit[0]=mesh;
			if (named(mesh,"BRANCHES_L1")) fruit[1]=mesh;
			if (named(mesh,"TREE_L2")) lowTree=mesh;
			if (named(mesh,"BRANCHES_L2")) lowFruit=mesh;
		}
	}
	if (!trees[0] || !fruit[0]) return;
	const bool layered=hlod->Get_LOD_Count()==4;
	if (layered && (!trees[1] || !fruit[1] || !lowTree || !lowFruit)) return;
	for (int i=0; i<(layered?2:1); ++i) {
		auto *tree=trees[i]->Model;
		auto *branches=fruit[i]->Model;
		if (layered && (branches->Get_Polygon_Count()!=40 || lowFruit->Model->Get_Polygon_Count()!=24 ||
			branches->Get_Pass_Count()!=1 || lowFruit->Model->Get_Pass_Count()!=1 ||
			branches->Get_Flag(MeshGeometryClass::SKIN) || lowFruit->Model->Get_Flag(MeshGeometryClass::SKIN) ||
			branches->Has_Texture_Array(0,0) || lowFruit->Model->Has_Texture_Array(0,0) ||
			branches->Peek_Single_Texture()!=lowFruit->Model->Peek_Single_Texture())) continue;
		if (!layered && branches->Get_Polygon_Count()!=4) continue;
		if (!tree->CanopyChecked) {
			tree->CanopyChecked=true;
			tree->CanopyModel=trees[i]->Build_Tree_Canopy(nullptr,nullptr,lowTree?lowTree->Model:nullptr);
		}
		if (!tree->CanopyModel) continue;
		trees[i]->CanopyPart=true;
		if (layered) {
			if (branches->CanopyModel!=lowFruit->Model) REF_PTR_SET(branches->CanopyModel,lowFruit->Model);
			fruit[i]->CanopyPart=true;
		}
	}
}
