#ifndef SHAPES_H
#define SHAPES_H

#include <string>

#include "engine/core/types/geometry_data.h"
#include <vector>

#include "engine/math/l_system.h"
#include "engine/math/super_formula.h"
#include "engine/renderer/model/mesh.h"

// Built-in shapes spanning -1..1, y up. The caller owns the returned mesh
namespace Shapes {

Mesh* CreatePlane();
Mesh* CreateCube();
// `segments` round the equator, half as many rings
Mesh* CreateSphere(uint32_t segments = 32);
Mesh* CreateCylinder();
Mesh* CreateCapsule();
Mesh* CreatePyramid();

// Geometry the Create functions upload
Geometry::MeshData PlaneData();
Geometry::MeshData CubeData();
Geometry::MeshData SphereData(uint32_t segments = 32);
Geometry::MeshData CylinderData();
Geometry::MeshData CapsuleData();
Geometry::MeshData PyramidData();

// The supershape (Math::SuperPoint), radius 1 for a sphere: `segments`
// round the y axis, half as many rings pole to pole
Geometry::MeshData SuperShapeData(const Math::SuperFormula& longitude,
                                  const Math::SuperFormula& latitude,
                                  uint32_t segments = 96);

// A tube round each segment (an L-system's branches), `sides` round, its
// radius going from the segment's start radius to its end radius, open
// at the ends: segments meeting end to start overlap at the joint. v runs
// along each segment, u round it. Segments with no length or radius are
// left out
Geometry::MeshData TubesData(const std::vector<Math::TurtleSegment>& segments,
                             uint32_t sides = 8);

// A supershape as a primitive's shape name ("supershape:" and the two
// curves' m, n1, n2, n3, a, b, longitude first), and back; false when
// `name` isn't one
std::string SuperShapeName(const Math::SuperFormula& longitude,
                           const Math::SuperFormula& latitude);
bool ParseSuperShape(const std::string& name, Math::SuperFormula& longitude,
                     Math::SuperFormula& latitude);

}  // namespace Shapes

#endif  // SHAPES_H
