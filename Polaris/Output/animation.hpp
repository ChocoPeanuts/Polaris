#pragma once
#include "Output/writer.hpp"
#include "Simulation/shape_aero.hpp"
namespace polaris::desktop {
// Where the Ground Camera of the files below stands: east and north of the launch point and the height.
Vec3 ground_camera_location(const OutputContext&);
// Writes Blender files directly without launching an external process.
void write_blend(const OutputContext&,const QString& destination,const std::string& scope,const Vec3& ground_camera);
// Writes the same flight for Google Earth Pro.
void write_kmz(const OutputContext&,const QString& destination,const std::string& scope,const Vec3& ground_camera);
}

namespace polaris::desktop {
struct ModelMesh{std::vector<Vec3> vertices;std::vector<std::vector<uint32_t>> faces;std::vector<int> materials;};
ModelMesh generated_model(double length,double diameter);
ModelMesh generated_payload_model(double length,double diameter);
ModelMesh shaped_model(const BodyShape&);
}
