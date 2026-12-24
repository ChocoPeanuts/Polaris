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
}
