#pragma once

#include "Platform/ModernWaterBuild.h"

class Matrix3D;
class RenderObjClass;
class W3DTreeBuffer;
class Xfer;
namespace WaterFlood { class Field; }

namespace FloodPhysics {
void clear();
bool empty();
void xfer(Xfer *xfer);
bool replaces(RenderObjClass *model);
bool masksSource(unsigned id);
enum class TreeState : unsigned char { Standing, Floating, Gone };
const Matrix3D *treePose(unsigned id);

#if ZH_VULKAN_WATER
// The grid and mesh are borrowed only during this client read barrier.
struct Surface;
void step(const Surface &water,W3DTreeBuffer *trees);
TreeState tree(const Surface &water,unsigned id,float x,float y,float z,float extent);
#endif
}

#if ZH_VULKAN_WATER
#include "GameLogic/WaterGridMotion.h"
struct FloodPhysics::Surface {
    WaterFlood::Field *field;
    const WaterGridMotion::MeshPoint *mesh;
};
#endif
