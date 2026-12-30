#include "test_harness.h"
#include "PreRTS.h"
#include "Common/GameMemory.h"
#include "Platform/RenderTypes.h"
#include "assetmgr.h"
#include "chunkio.h"
#include "coltest.h"
#include "dx8wrapper.h"
#include "meshmdl.h"
#include "plane.h"
#include "ramfile.h"
#include "w3d_file.h"
#include "wwmath.h"
#include <cstdlib>
#include <initializer_list>
#include <memory>
#include <stdexcept>

// Supplied by the game executable in normal builds.
static char prefix[] = "";
const Char *g_strFile = "data\\Generals.str";
const Char *g_csfFile = "data\\%s\\Generals.csf";
char *gAppPrefix = prefix;
RenderWindow ApplicationHWnd = NULL;
Bool ApplicationIsBorderless = FALSE;

static void init_mesh_tests()
{
	static bool ready = false;
	if (ready) return;
	initMemoryManager();
	WWMath::Init();
	// Release the default lookup table before the static list's node pool is destroyed.
	std::atexit(WWMath::Shutdown);
	ready = true;
}

struct ReleaseFixtureRef
{
	void operator()(RefCountClass *object) const { object->Release_Ref(); }
};

template<class T> using FixtureRef = std::unique_ptr<T, ReleaseFixtureRef>;

// The W3D file already holds 32-bit indices. Put each triangle at its own height so
// recomputing a plane also verifies that the CPU follows the full vertex index.
enum class MeshFixtureError { None, BadVertex, BadCount, MissingInfluences };

struct TreeFixture {
	uint32 count = 0;
	uint32 firstFace = 0;
	uint32 leafStart = 0;
	bool physical = false;
};

static WW3DErrorType load_triangle_stack(MeshModelClass &mesh, uint32 count,
	MeshFixtureError error = MeshFixtureError::None, bool geometryOnly = false, TreeFixture tree = {})
{
	W3dMeshHeader3Struct header = {};
	header.Version = W3D_CURRENT_MESH_VERSION;
	if (error == MeshFixtureError::MissingInfluences)
		header.Attributes = W3D_MESH_FLAG_GEOMETRY_TYPE_SKIN;
	if (tree.physical) header.Attributes |= W3D_MESH_FLAG_COLLISION_TYPE_PHYSICAL;
	strcpy(header.MeshName, "TRISTACK");
	header.NumTris = error == MeshFixtureError::BadCount ? 0xffffffffu : count;
	header.NumVertices = 3 * count;
	header.VertexChannels = W3D_VERTEX_CHANNEL_LOCATION;
	header.FaceChannels = W3D_FACE_CHANNEL_FACE;
	header.Max.X = header.Max.Y = 1.0f;
	header.Max.Z = float(count - 1);

	const int treeBytes = tree.count ? int(4 * sizeof(ChunkHeader) + sizeof(W3dMeshAABTreeHeader) +
		tree.count * sizeof(uint32) + sizeof(W3dMeshAABTreeNode)) : 0;
	const int bytes = treeBytes + int(4 * sizeof(ChunkHeader) + sizeof(header) +
		count * (3 * sizeof(W3dVectorStruct) + sizeof(W3dTriStruct)));
	RAMFileClass file(NULL, bytes);
	CHECK(file.Open(FileClass::WRITE));
	ChunkSaveClass save(&file);
	save.Begin_Chunk(W3D_CHUNK_MESH);
	save.Begin_Chunk(W3D_CHUNK_MESH_HEADER3);
	save.Write(&header, sizeof(header));
	save.End_Chunk();
	save.Begin_Chunk(W3D_CHUNK_VERTICES);
	W3dVectorStruct vertices[3] = {};
	vertices[1].X = vertices[2].Y = 1.0f;
	for (uint32 i = 0; i < count; ++i) {
		vertices[0].Z = vertices[1].Z = vertices[2].Z = float(i);
		save.Write(vertices, sizeof(vertices));
	}
	save.End_Chunk();
	save.Begin_Chunk(W3D_CHUNK_TRIANGLES);
	W3dTriStruct face = {};
	face.Normal.Z = 1.0f;
	for (uint32 i = 0; i < count; ++i) {
		face.Vindex[0] = i * 3;
		face.Vindex[1] = i * 3 + 1;
		face.Vindex[2] = error == MeshFixtureError::BadVertex ? 65538u : i * 3 + 2;
		face.Dist = float(i);
		save.Write(&face, sizeof(face));
	}
	save.End_Chunk();
	if (tree.count) {
		W3dMeshAABTreeHeader info = {};
		info.NodeCount = 1;
		info.PolyCount = tree.count;
		W3dMeshAABTreeNode leaf = {};
		leaf.Max = header.Max;
		leaf.FrontOrPoly0 = 0x80000000u | tree.leafStart;
		leaf.BackOrPolyCount = tree.count;
		save.Begin_Chunk(W3D_CHUNK_AABTREE);
		save.Begin_Chunk(W3D_CHUNK_AABTREE_HEADER);
		save.Write(&info, sizeof(info));
		save.End_Chunk();
		save.Begin_Chunk(W3D_CHUNK_AABTREE_POLYINDICES);
		for (uint32 i = 0; i < tree.count; ++i) {
			uint32 index = i ? i : tree.firstFace;
			save.Write(&index, sizeof(index));
		}
		save.End_Chunk();
		save.Begin_Chunk(W3D_CHUNK_AABTREE_NODES);
		save.Write(&leaf, sizeof(leaf));
		save.End_Chunk();
		save.End_Chunk();
	}
	save.End_Chunk();
	CHECK_EQ(file.Size(), bytes);
	file.Close();
	CHECK(file.Open(FileClass::READ));
	ChunkLoadClass load(&file);
	CHECK(load.Open_Chunk());
	CHECK_EQ(load.Cur_Chunk_ID(), W3D_CHUNK_MESH);
	// Use the registered mesh pool for both the geometry-only and full readers.
	const WW3DErrorType result = geometryOnly ? mesh.MeshGeometryClass::Load_W3D(load) : mesh.Load_W3D(load);
	CHECK(load.Close_Chunk());
	return result;
}

TEST(w3d_picking_falls_back_to_the_mesh_when_the_embedded_tree_is_stale)
{
	init_mesh_tests();
	WW3DAssetManager manager;
	for (bool geometryOnly : {false, true}) {
		for (TreeFixture tree : {TreeFixture{12}, TreeFixture{34, 25}, TreeFixture{12, 25},
				TreeFixture{12, 0, 1}, TreeFixture{34, 25, 0, true}}) {
			FixtureRef<MeshModelClass> mesh(new MeshModelClass);
			const auto result = load_triangle_stack(*mesh, 12, MeshFixtureError::None, geometryOnly, tree);
			CHECK_EQ(result, WW3D_ERROR_OK);
			if (result != WW3D_ERROR_OK) continue;
			const bool valid = tree.count == 12 && tree.firstFace == 0 && tree.leafStart == 0;
			CHECK_EQ(mesh->Has_Cull_Tree(), valid || tree.physical);
			CastResultStruct hit;
			LineSegClass line(Vector3(.25f,.25f,12.f), Vector3(.25f,.25f,10.f));
			RayCollisionTestClass ray(line, &hit);
			CHECK(mesh->Cast_Ray(ray));
			CHECK_NEAR(hit.Fraction, .5f, .001f);
		}
	}
}

TEST(w3d_model_preserves_large_triangle_and_vertex_indices)
{
	init_mesh_tests();
	WW3DAssetManager manager;
	FixtureRef<MeshModelClass> mesh(new MeshModelClass);
	const WW3DErrorType result = load_triangle_stack(*mesh, 65537);
	CHECK_EQ(result, WW3D_ERROR_OK);
	if (result != WW3D_ERROR_OK) return;
	CHECK_EQ(mesh->Get_Polygon_Count(), 65537);
	CHECK_EQ(mesh->Get_Vertex_Count(), 196611);
	if (mesh->Get_Polygon_Count() != 65537 || mesh->Get_Vertex_Count() != 196611) return;
	const TriIndex *faces = mesh->Get_Polygon_Array();
	CHECK_EQ(faces[21845].I, 65535);
	CHECK_EQ(faces[21845].J, 65536);
	CHECK_EQ(faces[21845].K, 65537);
	CHECK_EQ(faces[65536].K, 196610);
	PlaneClass last;
	mesh->Compute_Plane(65536, &last);
	CHECK_NEAR(last.D, 65536.0f, 0.1f);
}

TEST(w3d_legacy_geometry_keeps_original_triangle_order)
{
	init_mesh_tests();
	FixtureRef<MeshModelClass> mesh(new MeshModelClass);
	const WW3DErrorType result = load_triangle_stack(*mesh, 2, MeshFixtureError::None, true);
	CHECK_EQ(result, WW3D_ERROR_OK);
	if (result != WW3D_ERROR_OK) return;
	CHECK_EQ(mesh->Get_Polygon_Count(), 2);
	CHECK_EQ(mesh->Get_Vertex_Count(), 6);
	const TriIndex *faces = mesh->Get_Polygon_Array();
	CHECK_EQ(faces[0], TriIndex(0, 1, 2));
	CHECK_EQ(faces[1], TriIndex(3, 4, 5));
}

TEST(w3d_skin_flag_without_bone_links_uses_rigid_geometry)
{
	init_mesh_tests();
	WW3DAssetManager manager;
	FixtureRef<MeshModelClass> mesh(new MeshModelClass);
	CHECK_EQ(load_triangle_stack(*mesh, 2, MeshFixtureError::MissingInfluences), WW3D_ERROR_OK);
	CHECK(!mesh->Get_Flag(MeshGeometryClass::SKIN));
}

TEST(w3d_loaders_reject_invalid_indices_and_counts_before_narrowing)
{
	init_mesh_tests();
	WW3DAssetManager manager;
	for (MeshFixtureError error : { MeshFixtureError::BadVertex, MeshFixtureError::BadCount }) {
		FixtureRef<MeshModelClass> geometry(new MeshModelClass);
		FixtureRef<MeshModelClass> model(new MeshModelClass);
		CHECK_EQ(load_triangle_stack(*geometry, 1, error, true), WW3D_ERROR_LOAD_FAILED);
		CHECK_EQ(load_triangle_stack(*model, 1, error), WW3D_ERROR_LOAD_FAILED);
	}
}

static void check_index_locks(IndexBufferClass *buffer, unsigned count, bool wide)
{
	CHECK_EQ(buffer->Get_Index_Count(), count);
	CHECK_EQ(buffer->Is_Wide(), wide);
	CHECK_EQ(buffer->Get_Index_Size(), wide ? 4u : 2u);
	if (buffer->Get_Index_Count() != count || buffer->Is_Wide() != wide) return;

	const unsigned offset = count - 3;
	{
		IndexBufferClass::WriteLockClass lock(buffer);
		CHECK_EQ(lock.Get_Index_Array() == NULL, wide);
		CHECK_EQ(lock.Get_Index_Array32() != NULL, wide);
		if (wide) lock.Get_Index_Array32()[0] = 1;
		else lock.Get_Index_Array()[0] = 1;
	}
	{
		IndexBufferClass::AppendLockClass lock(buffer, offset, 3);
		CHECK_EQ(lock.Get_Index_Array() == NULL, wide);
		CHECK_EQ(lock.Get_Index_Array32() != NULL, wide);
		if (wide) lock.Get_Index_Array32()[0] = 123456u;
		else lock.Get_Index_Array()[0] = 65535u;
	}
	unsigned short below = 42;
	unsigned above = wide ? 65536u : 23u;
	buffer->Copy(&below, offset + 1, 1);
	buffer->Copy(&above, offset + 2, 1);
	{
		IndexBufferClass::WriteLockClass lock(buffer);
		CHECK_EQ(wide ? lock.Get_Index_Array32()[0] : lock.Get_Index_Array()[0], 1u);
		CHECK_EQ(wide ? lock.Get_Index_Array32()[offset] : lock.Get_Index_Array()[offset],
			wide ? 123456u : 65535u);
		CHECK_EQ(wide ? lock.Get_Index_Array32()[offset+1] : lock.Get_Index_Array()[offset+1], below);
		CHECK_EQ(wide ? lock.Get_Index_Array32()[offset+2] : lock.Get_Index_Array()[offset+2], above);
	}
	bool rejected = false;
	try {
		IndexBufferClass::AppendLockClass overflow(buffer, count - 1, 2);
	} catch (const std::out_of_range &) {
		rejected = true;
	}
	CHECK(rejected);
}

TEST(index_count_and_vertex_reference_width_are_independent)
{
	init_mesh_tests();
	const unsigned bytes = IndexBufferClass::Get_Total_Allocated_Memory();
	for (const unsigned count : { 6u, 750000u }) {
		for (const bool wide : { false, true }) {
			FixtureRef<SortingIndexBufferClass> sorted(new SortingIndexBufferClass(count, wide));
			FixtureRef<DX8IndexBufferClass> direct(
				new DX8IndexBufferClass(count, DX8IndexBufferClass::USAGE_DEFAULT, wide));
			CHECK_EQ(IndexBufferClass::Get_Total_Allocated_Memory(), bytes + 2 * count * (wide ? 4 : 2));
			check_index_locks(sorted.get(), count, wide);
			check_index_locks(direct.get(), count, wide);
		}
	}
	CHECK_EQ(IndexBufferClass::Get_Total_Allocated_Memory(), bytes);
}

TEST(large_skin_buffers_do_not_displace_the_shared_ring_or_queued_sorting_vertices)
{
	init_mesh_tests();
	const unsigned count = 75000;
	for (const unsigned type : { BUFFER_TYPE_DYNAMIC_SORTING, BUFFER_TYPE_DYNAMIC_DX8 }) {
		DynamicVBAccessClass::_Reset(true);
		VertexBufferClass *ring = NULL;
		{
			DynamicVBAccessClass small(type, dynamic_fvf_type, 3);
			ring = small.Peek_Vertex_Buffer();
			CHECK_EQ(small.Get_Vertex_Buffer_Offset(), 0);
		}
		FixtureRef<VertexBufferClass> pending;
		for (unsigned pose = 1; pose <= 2; ++pose) {
			DynamicVBAccessClass large(type, dynamic_fvf_type, count);
			CHECK_EQ(large.Get_Vertex_Count(), count);
			CHECK_EQ(large.Get_Vertex_Buffer_Offset(), 0);
			CHECK_NE(large.Peek_Vertex_Buffer(), ring);
			CHECK(large.Peek_Vertex_Buffer()->Get_Vertex_Count() >= count);
			if (large.Peek_Vertex_Buffer()->Get_Vertex_Count() < count) continue;
			DynamicVBAccessClass::WriteLockClass lock(&large);
			auto *vertices = lock.Get_Formatted_Vertex_Array();
			vertices[count-1].x = float(pose);
			if (type == BUFFER_TYPE_DYNAMIC_SORTING) {
				if (pose == 1) {
					// The sorted queue holds a reference until its eventual flush.
					large.Peek_Vertex_Buffer()->Add_Ref();
					pending.reset(large.Peek_Vertex_Buffer());
				} else {
					CHECK_NE(large.Peek_Vertex_Buffer(), pending.get());
				}
			}
		}
		if (pending) {
			VertexBufferClass::WriteLockClass lock(pending.get());
			CHECK_EQ(static_cast<VertexFormatXYZNDUV2 *>(lock.Get_Vertex_Array())[count-1].x, 1.0f);
		}
		DynamicVBAccessClass small(type, dynamic_fvf_type, 3);
		CHECK_EQ(small.Peek_Vertex_Buffer(), ring);
		CHECK_EQ(small.Get_Vertex_Buffer_Offset(), 3);
	}
	DynamicVBAccessClass::_Deinit();
}
