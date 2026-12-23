#pragma once
#include "Output/writer.hpp"
#include "Simulation/shape_aero.hpp"
namespace polaris::desktop {
// Writes Blender files directly without launching an external process.
void write_blend(const OutputContext&,const QString& destination,const std::string& scope="hard");
}

namespace polaris::desktop {
struct ModelMesh{std::vector<Vec3> vertices;std::vector<std::vector<uint32_t>> faces;std::vector<int> materials;};
ModelMesh generated_model(double length,double diameter,const Json& design=Json::object());
ModelMesh generated_payload_model(double length,double diameter);
ModelMesh shaped_model(const BodyShape&);
ModelMesh imported_model(const QString& path);
ModelMesh read_blend_model(const QString& path);
// Loads the selected animation model files into the in-process cache (in the background while a case computes).
void preload_animation_models(const Json& state);
void transform_model(ModelMesh&,double multiplier,const Vec3& angles_degrees);
}
