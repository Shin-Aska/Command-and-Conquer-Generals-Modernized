// Uses the offscreen device in test_renderer_lighting.cpp. Only the last two
// triangles cover pixels, so a truncated draw count or vertex ID leaves black.
#include "camera.h"
#include "dx8renderer.h"
#include "dx8polygonrenderer.h"
#include "htree.h"
#include "mesh.h"
#include "meshmdl.h"
#include "rinfo.h"

namespace {
class LargeMeshTestModel : public MeshModelClass
{
public:
    LargeMeshTestModel(int triangles, int vertices, int passes, bool skin)
    {
        Reset(triangles, vertices, passes);
        Set_Name("Test.Panel");
        const int first = vertices - 6;
        Vector3 *points = Get_Vertex_Array();
        Vector3 *normals = get_vert_normals();
        for (int i = 0; i < vertices; ++i) normals[i].Set(0, 0, -1);
        for (int i = 0; i < 6; ++i) points[first+i].Set(plane[i].x, plane[i].y, plane[i].z);
        // Reset clears the other triangle indices to zero.
        get_polys()[triangles-2] = TriIndex(first, first+1, first+2);
        get_polys()[triangles-1] = TriIndex(first+3, first+4, first+5);
        Compute_Bounds(points);
        if (skin) {
            Set_Flag(SKIN, true);
            auto *links = get_bone_links();
            for (int i = 0; i < vertices; ++i) links[i] = 0;
        }
        for (int pass = 0; pass < passes; ++pass) {
            auto *material = new VertexMaterialClass;
            material->Set_Lighting(true);
            material->Set_Ambient(0, 0, 0);
            material->Set_Diffuse(0, 0, 0);
            material->Set_Emissive(.2f, .2f, .2f);
            material->Set_Opacity(1);
            Set_Single_Material(material, pass);
            material->Release_Ref();
            ShaderClass shader;
            shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
            shader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);
            if (pass) shader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ONE);
            Set_Single_Shader(shader, pass);
        }
    }

    void check_registration()
    {
        CHECK(PolygonRendererList.Count() == Get_Pass_Count());
        DX8PolygonRendererListIterator it(&PolygonRendererList);
        for (; !it.Is_Done(); it.Next()) {
            auto *renderer = it.Peek_Obj();
            auto *indices = renderer->Get_Texture_Category()->Get_Container()->Peek_Index_Buffer();
            CHECK(renderer->Get_Index_Count() == 3u * Get_Polygon_Count());
            CHECK(indices->Get_Index_Count() >= renderer->Get_Index_Offset() + renderer->Get_Index_Count());
            if (renderer->Get_Pass()) CHECK(renderer->Get_Index_Offset() >= 3u * Get_Polygon_Count());
            if (Get_Vertex_Count() > 65535) CHECK(indices->Is_Wide());
            if (Get_Polygon_Count() == 2) CHECK(!indices->Is_Wide());
        }
    }

    void check_material_groups()
    {
        // Registration used to have room for only 64 combinations per pass.
        for (int i = 0; i < Get_Polygon_Count(); ++i) Set_Shader(i, ShaderClass(unsigned(i % 65)));
        Register_For_Rendering();
        CHECK(PolygonRendererList.Count() == 65);
        unsigned indices = 0;
        DX8PolygonRendererListIterator it(&PolygonRendererList);
        for (; !it.Is_Done(); it.Next()) indices += it.Peek_Obj()->Get_Index_Count();
        CHECK(indices == 3u * Get_Polygon_Count());
    }
};

class LargeMeshTestObject : public MeshClass
{
public:
    LargeMeshTestObject(int triangles, int vertices, int passes, bool skin)
    {
        Model = new LargeMeshTestModel(triangles, vertices, passes, skin);
    }
};

class LargeMeshTestSkeleton : public MeshClass
{
public:
    explicit LargeMeshTestSkeleton(float offset)
    {
        tree.Init_Default();
        Matrix3D pose(1);
        pose.Set_Translation(Vector3(offset, 0, 0));
        tree.Base_Update(pose);
    }
    const HTreeClass *Get_HTree() const override { return &tree; }
private:
    HTreeClass tree;
};
}

static void check_large_mesh_render(PosixDevice9 *device)
{
    CameraClass camera;
    camera.Set_Position(Vector3(0, 0, 5));
    camera.Set_Clip_Planes(1, 20);
    TheDX8MeshRenderer.Set_Camera(&camera);
    RenderInfoClass info(camera);
    DX8Wrapper::Set_Transform(D3DTS_VIEW, Matrix3D(1));
    DX8Wrapper::Set_Projection_Transform_With_Z_Bias(Matrix4x4(true), 0, 1);
    const auto draw = [&](LargeMeshTestObject &object, MeshClass *other = nullptr) {
        device->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0, 1, 0);
        object.Render(info);
        if (other) other->Render(info);
        auto *model = static_cast<LargeMeshTestModel *>(object.Peek_Model());
        model->check_registration();
        TheDX8MeshRenderer.Flush();
        std::vector<uint8_t> pixels;
        CHECK(device->Get_Gpu()->Read_Back(device->Get_Gpu()->Back_Buffer(), 64, 64, pixels));
        CHECK(device->Draw_Refusals().empty());
        if (pixels.size() != 64*64*4) return -1;
        CHECK(pixels[(32*64+16)*4+2] == pixels[(32*64+48)*4+2]);
        return int(pixels[(32*64+16)*4+2]);
    };

    LargeMeshTestObject ordinary(2, 6, 1, false);
    const int reference = draw(ordinary);
    CHECK(reference > 0);
    LargeMeshTestObject manyFaces(65538, 6, 1, false);
    CHECK(draw(manyFaces) == reference);
    LargeMeshTestObject twoPass(2, 6, 2, false);
    const int additive = draw(twoPass);
    CHECK(additive > reference);
    LargeMeshTestObject landmark(250000, 70006, 2, false);
    CHECK(draw(landmark) == additive);
    // Two instances share the model. Each fills its own batch and covers one
    // half of the screen, so reusing either pose for both draws fails.
    LargeMeshTestSkeleton left(-1), right(1);
    LargeMeshTestObject skin(70000, 70006, 1, true);
    MeshClass second(skin);
    skin.Set_Container(&left);
    second.Set_Container(&right);
    CHECK(draw(skin, &second) == reference);
    skin.Set_Container(nullptr);
    second.Set_Container(nullptr);
    CHECK(draw(ordinary) == reference);
    LargeMeshTestObject parts(130, 6, 1, false);
    static_cast<LargeMeshTestModel *>(parts.Peek_Model())->check_material_groups();
    TheDX8MeshRenderer.Set_Camera(nullptr);
}
