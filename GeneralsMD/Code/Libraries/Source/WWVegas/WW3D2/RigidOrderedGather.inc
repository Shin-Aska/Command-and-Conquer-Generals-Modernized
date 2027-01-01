#include "Platform/RigidTaskRunGuard.h"
#include "Platform/RigidTaskLifetimeGuard.h"
#include "Platform/RigidLightSnapshot.h"
#include "lightenvironment.h"
#include <cmath>

namespace RigidOrderedGather {
using namespace RigidOrderedRanges;

// Preserve the verified source eligibility and independent backend validation.
static bool Is_Eligible_Mesh(MeshClass *mesh)
{
    if (!mesh || mesh->Num_Refs() <= 1
        || mesh->Get_Base_Vertex_Offset() == VERTEX_BUFFER_OVERFLOW
        || mesh->Get_Alpha_Override() != 1.0f || mesh->Get_User_Data()
        || mesh->Get_Draw_Effect() || mesh->Get_ObjectScale() != 1.0f) {
        return false;
    }
    auto *model = mesh->Peek_Model();
    if (!model || model->Get_Flag(MeshModelClass::SKIN)
        || model->Get_Flag(MeshGeometryClass::SORT)
        || model->Get_Flag(MeshGeometryClass::TEAM_GLOW)
        || model->Get_Flag(MeshModelClass::ALIGNED)
        || model->Get_Flag(MeshModelClass::ORIENTED)
        || (DX8RendererDebugger::Is_Enabled() && mesh->Is_Disabled_By_Debugger())) {
        return false;
    }
    Matrix4x4 world;
    if (mesh->Is_Transform_Identity()) {
        world.Make_Identity();
    } else {
        world = Matrix4x4(mesh->Get_Transform()).Transpose();
    }
    const float *values = reinterpret_cast<const float *>(&world);
    for (unsigned i = 0; i < 16; ++i) {
        if (!std::isfinite(values[i])) {
            return false;
        }
    }
    return true;
}

struct Run {
    bool RefuseCategory = false;
    unsigned Count = 0;
    unsigned Kind = Opaque;
    PolyRenderTaskClass *CycleTail = nullptr;
    PolyRenderTaskClass *Tasks[256];
    Range Ranges[256];
    float Worlds[256][16];
};

static void Gather(Run &run, PolyRenderTaskClass *head, DX8TextureCategoryClass *category,
    VertexMaterialClass *material, const ShaderClass &shader, bool sorting, bool multiply, unsigned pass)
{
    run.RefuseCategory = false;
    run.Count = 0;
    run.CycleTail = nullptr;
    run.Kind = RigidOrderedEligibility::Classify(material, shader, sorting, multiply);
    if (!Enabled() || !ActiveView().Pass || !head || !head->Get_Next_Visible()
        || run.Kind == InvalidCategory) {
        return;
    }
#ifdef MESH_RENDER_SNAPSHOT_ENABLED
    if (WW3D::Is_Snapshot_Activated()) {
        return;
    }
#endif
#ifdef WWDEBUG
    if (WW3D::Expose_Prelit()) {
        return;
    }
#endif
    if (!head->Get_Next_Visible()->Belongs_To(category)) {
        return;
    }

    RigidLightSnapshot::Key firstLights;
    bool haveLights = false;
    const unsigned frame = WW3D::Get_Frame_Count();
    // Every mesh must retain a non-task reference after ALL gathered releases.
    // This preserves destructor timing at the original individual task boundary.
    RigidTaskLifetimeGuard::Counter<MeshClass> lifetime;
    auto *task = head;
    for (; task && run.Count < 256; task = task->Get_Next_Visible()) {
        if (RigidTaskRunGuard::RejectDuplicate(run.Tasks, run.Count, task, &run.CycleTail)) {
            return;
        }
        if (!task->Belongs_To(category) || task->Get_Queued_Frame() != frame) {
            break;
        }
        auto *renderer = task->Peek_Polygon_Renderer();
        auto *mesh = task->Peek_Mesh();
        if (!renderer || !Is_Eligible_Mesh(mesh)
            || renderer->Get_Texture_Category() != category || renderer->Get_Pass() != pass
            || renderer->Get_Mesh_Model_Class() != mesh->Peek_Model() || renderer->Is_Strip()) {
            break;
        }
        RigidLightSnapshot::Key lights;
        if (!RigidLightSnapshot::Capture(mesh->Get_Lighting_Environment(), lights)
            || (haveLights && !RigidLightSnapshot::Same(firstLights, lights))) {
            break;
        }
        if (!haveLights) {
            firstLights = lights;
            haveLights = true;
        }
        auto &range = run.Ranges[run.Count];
        range = {mesh->Get_Base_Vertex_Offset(), renderer->Get_Index_Offset(),
            renderer->Get_Index_Count(), renderer->Get_Min_Vertex_Index(),
            renderer->Get_Vertex_Index_Range()};
        // The native draw validates the range against the bound buffers and their index format.
        if (range.BaseVertex < 0 || !range.IndexCount || range.IndexCount % 3 || !range.VertexCount) {
            break;
        }
        if (!lifetime.Append(mesh, unsigned(mesh->Num_Refs()))) {
            run.Count = 0;
            run.RefuseCategory = true;
            return;
        }
        Matrix4x4 world;
        if (mesh->Is_Transform_Identity()) {
            world.Make_Identity();
        } else {
            world = Matrix4x4(mesh->Get_Transform()).Transpose();
        }
        std::memcpy(run.Worlds[run.Count], &world, 64);
        run.Tasks[run.Count++] = task;
    }
    if (run.Count == 256 && task
        && RigidTaskRunGuard::RejectDuplicate(run.Tasks, run.Count, task, &run.CycleTail)) {
        return;
    }
    if (run.Count < 2) {
        run.Count = 0;
    }
}

static void Restore(const Run &run)
{
    auto *mesh = run.Tasks[run.Count - 1]->Peek_Mesh();
    DX8Wrapper::Set_Light_Environment(mesh->Get_Lighting_Environment());
    if (mesh->Is_Transform_Identity()) {
        DX8Wrapper::Set_World_Identity();
    } else {
        DX8Wrapper::Set_Transform(D3DTS_WORLD, mesh->Get_Transform());
    }
    DX8Wrapper::Set_Index_Buffer_Index_Offset(run.Ranges[run.Count - 1].BaseVertex);
    DX8Wrapper::Apply_Render_State_Changes();
}
}
