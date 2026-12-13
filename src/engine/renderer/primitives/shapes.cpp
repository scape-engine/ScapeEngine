#include "shapes.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

namespace Shapes {

using Geometry::MeshData;
using Geometry::VertexData;

// Triangles are wound so cross(b - a, c - a) points along the face normal
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr uint32_t kSegments = 32;

// Point of a revolved profile: distance from the y axis, height and the
// normal's (outward, up) components
struct ProfilePoint {
  float radius, y;
  float normal_out, normal_up;
};

// Sweeps a top-to-bottom profile around the y axis. Repeating a point with a
// different normal gives a hard edge
MeshData Revolve(const std::vector<ProfilePoint>& profile,
                 uint32_t segments = kSegments) {
  MeshData mesh;
  mesh.material_index = 0;

  const uint32_t rows = static_cast<uint32_t>(profile.size());
  for (uint32_t j = 0; j < rows; ++j) {
    const ProfilePoint& p = profile[j];
    for (uint32_t i = 0; i <= segments; ++i) {
      const float u = float(i) / segments;
      const float angle = u * 2.0f * kPi;
      const glm::vec3 out(std::cos(angle), 0.0f, std::sin(angle));

      const glm::vec3 normal = glm::normalize(
          out * p.normal_out + glm::vec3(0.0f, p.normal_up, 0.0f));
      const glm::vec3 tangent(-std::sin(angle), 0.0f, std::cos(angle));
      mesh.vertices.emplace_back(
          out * p.radius + glm::vec3(0.0f, p.y, 0.0f), normal,
          glm::vec2(u, float(j) / (rows - 1)), tangent,
          glm::cross(normal, tangent));
    }
  }

  for (uint32_t j = 0; j + 1 < rows; ++j) {
    for (uint32_t i = 0; i < segments; ++i) {
      const uint32_t a = j * (segments + 1) + i, b = a + 1;
      const uint32_t c = a + segments + 1, d = c + 1;
      mesh.indices.insert(mesh.indices.end(), {a, b, c, b, d, c});
    }
  }
  return mesh;
}

// Rings of a sphere of given radius from latitude phi_from to phi_to (0 = top)
void AddSphereRings(std::vector<ProfilePoint>& profile, float radius,
                    float y_offset, float phi_from, float phi_to,
                    uint32_t rings) {
  for (uint32_t k = 0; k <= rings; ++k) {
    const float phi = phi_from + (phi_to - phi_from) * float(k) / rings;
    profile.push_back({radius * std::sin(phi),
                       y_offset + radius * std::cos(phi), std::sin(phi),
                       std::cos(phi)});
  }
}

}  // namespace

MeshData PlaneData() {
  MeshData mesh;
  mesh.material_index = 0;
  mesh.vertices = {
      VertexData(glm::vec3(-1, 0, -1), glm::vec3(0, 1, 0), glm::vec2(0, 1), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1)),
      VertexData(glm::vec3(1, 0, -1), glm::vec3(0, 1, 0), glm::vec2(1, 1), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1)),
      VertexData(glm::vec3(-1, 0, 1), glm::vec3(0, 1, 0), glm::vec2(0, 0), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1)),
      VertexData(glm::vec3(1, 0, 1), glm::vec3(0, 1, 0), glm::vec2(1, 0), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1))};

  mesh.indices = {
      0, 2, 1,
      1, 2, 3};
  return mesh;
}

MeshData CubeData() {
  MeshData mesh;
  mesh.material_index = 0;
  mesh.vertices = {
      // Front Face
      VertexData(glm::vec3(-1, -1, 1), glm::vec3(0, 0, 1), glm::vec2(0, 0), glm::vec3(1, 0, 0), glm::vec3(0, 1, 0)),
      VertexData(glm::vec3(1, -1, 1), glm::vec3(0, 0, 1), glm::vec2(1, 0), glm::vec3(1, 0, 0), glm::vec3(0, 1, 0)),
      VertexData(glm::vec3(1, 1, 1), glm::vec3(0, 0, 1), glm::vec2(1, 1), glm::vec3(1, 0, 0), glm::vec3(0, 1, 0)),
      VertexData(glm::vec3(-1, 1, 1), glm::vec3(0, 0, 1), glm::vec2(0, 1), glm::vec3(1, 0, 0), glm::vec3(0, 1, 0)),

      // Back Face
      VertexData(glm::vec3(1, -1, -1), glm::vec3(0, 0, -1), glm::vec2(0, 0), glm::vec3(-1, 0, 0), glm::vec3(0, 1, 0)),
      VertexData(glm::vec3(-1, -1, -1), glm::vec3(0, 0, -1), glm::vec2(1, 0), glm::vec3(-1, 0, 0), glm::vec3(0, 1, 0)),
      VertexData(glm::vec3(-1, 1, -1), glm::vec3(0, 0, -1), glm::vec2(1, 1), glm::vec3(-1, 0, 0), glm::vec3(0, 1, 0)),
      VertexData(glm::vec3(1, 1, -1), glm::vec3(0, 0, -1), glm::vec2(0, 1), glm::vec3(-1, 0, 0), glm::vec3(0, 1, 0)),

      // Left Face
      VertexData(glm::vec3(-1, -1, -1), glm::vec3(-1, 0, 0), glm::vec2(0, 0), glm::vec3(0, 0, 1), glm::vec3(0, 1, 0)),
      VertexData(glm::vec3(-1, -1, 1), glm::vec3(-1, 0, 0), glm::vec2(1, 0), glm::vec3(0, 0, 1), glm::vec3(0, 1, 0)),
      VertexData(glm::vec3(-1, 1, 1), glm::vec3(-1, 0, 0), glm::vec2(1, 1), glm::vec3(0, 0, 1), glm::vec3(0, 1, 0)),
      VertexData(glm::vec3(-1, 1, -1), glm::vec3(-1, 0, 0), glm::vec2(0, 1), glm::vec3(0, 0, 1), glm::vec3(0, 1, 0)),

      // Right Face
      VertexData(glm::vec3(1, -1, 1), glm::vec3(1, 0, 0), glm::vec2(0, 0), glm::vec3(0, 0, -1), glm::vec3(0, 1, 0)),
      VertexData(glm::vec3(1, -1, -1), glm::vec3(1, 0, 0), glm::vec2(1, 0), glm::vec3(0, 0, -1), glm::vec3(0, 1, 0)),
      VertexData(glm::vec3(1, 1, -1), glm::vec3(1, 0, 0), glm::vec2(1, 1), glm::vec3(0, 0, -1), glm::vec3(0, 1, 0)),
      VertexData(glm::vec3(1, 1, 1), glm::vec3(1, 0, 0), glm::vec2(0, 1), glm::vec3(0, 0, -1), glm::vec3(0, 1, 0)),

      // Bottom Face
      VertexData(glm::vec3(-1, -1, -1), glm::vec3(0, -1, 0), glm::vec2(0, 0), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1)),
      VertexData(glm::vec3(1, -1, -1), glm::vec3(0, -1, 0), glm::vec2(1, 0), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1)),
      VertexData(glm::vec3(1, -1, 1), glm::vec3(0, -1, 0), glm::vec2(1, 1), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1)),
      VertexData(glm::vec3(-1, -1, 1), glm::vec3(0, -1, 0), glm::vec2(0, 1), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1)),

      // Top Face
      VertexData(glm::vec3(-1, 1, 1), glm::vec3(0, 1, 0), glm::vec2(0, 0), glm::vec3(1, 0, 0), glm::vec3(0, 0, 1)),
      VertexData(glm::vec3(1, 1, 1), glm::vec3(0, 1, 0), glm::vec2(1, 0), glm::vec3(1, 0, 0), glm::vec3(0, 0, 1)),
      VertexData(glm::vec3(1, 1, -1), glm::vec3(0, 1, 0), glm::vec2(1, 1), glm::vec3(1, 0, 0), glm::vec3(0, 0, 1)),
      VertexData(glm::vec3(-1, 1, -1), glm::vec3(0, 1, 0), glm::vec2(0, 1), glm::vec3(1, 0, 0), glm::vec3(0, 0, 1))};

  mesh.indices = {
      // Front Face
      0, 1, 2,  0, 2, 3,
      // Back Face
      4, 5, 6,  4, 6, 7,
      // Left Face
      8, 9, 10,  8, 10, 11,
      // Right Face
      12, 13, 14,  12, 14, 15,
      // Bottom Face
      16, 17, 18,  16, 18, 19,
      // Top Face
      20, 21, 22,  20, 22, 23};
  return mesh;
}

MeshData SphereData(uint32_t segments) {
  segments = std::max(segments, 4u);
  std::vector<ProfilePoint> profile;
  AddSphereRings(profile, 1.0f, 0.0f, 0.0f, kPi, segments / 2);
  return Revolve(profile, segments);
}

MeshData CylinderData() {
  // Top cap, side, bottom cap; each edge repeated for its own normal
  return Revolve({{0, 1, 0, 1},
                  {1, 1, 0, 1},
                  {1, 1, 1, 0},
                  {1, -1, 1, 0},
                  {1, -1, 0, -1},
                  {0, -1, 0, -1}});
}

MeshData CapsuleData() {
  // Radius 0.5 hemispheres around a 1-unit side; the side is the band
  // between the two equators
  std::vector<ProfilePoint> profile;
  AddSphereRings(profile, 0.5f, 0.5f, 0.0f, kPi * 0.5f, kSegments / 4);
  AddSphereRings(profile, 0.5f, -0.5f, kPi * 0.5f, kPi, kSegments / 4);
  return Revolve(profile);
}

MeshData PyramidData() {
  MeshData mesh;
  mesh.material_index = 0;

  // Base corners counter-clockwise seen from above (x, z)
  const glm::vec3 apex(0, 1, 0);
  const glm::vec3 base[4] = {
      {-1, -1, 1}, {1, -1, 1}, {1, -1, -1}, {-1, -1, -1}};

  // Side faces
  for (uint32_t i = 0; i < 4; ++i) {
    const glm::vec3 a = base[i], b = base[(i + 1) % 4];
    const glm::vec3 normal = glm::normalize(glm::cross(b - a, apex - a));
    const glm::vec3 tangent = glm::normalize(b - a);
    const glm::vec3 bitangent = glm::cross(normal, tangent);
    const uint32_t first = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.emplace_back(a, normal, glm::vec2(0, 0), tangent, bitangent);
    mesh.vertices.emplace_back(b, normal, glm::vec2(1, 0), tangent, bitangent);
    mesh.vertices.emplace_back(apex, normal, glm::vec2(0.5f, 1), tangent,
                               bitangent);
    mesh.indices.insert(mesh.indices.end(), {first, first + 1, first + 2});
  }

  // Bottom face
  const uint32_t first = static_cast<uint32_t>(mesh.vertices.size());
  mesh.vertices.insert(mesh.vertices.end(), {
      VertexData(glm::vec3(-1, -1, -1), glm::vec3(0, -1, 0), glm::vec2(0, 0), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1)),
      VertexData(glm::vec3(1, -1, -1), glm::vec3(0, -1, 0), glm::vec2(1, 0), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1)),
      VertexData(glm::vec3(1, -1, 1), glm::vec3(0, -1, 0), glm::vec2(1, 1), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1)),
      VertexData(glm::vec3(-1, -1, 1), glm::vec3(0, -1, 0), glm::vec2(0, 1), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1))});
  mesh.indices.insert(mesh.indices.end(), {first, first + 1, first + 2,
                                           first, first + 2, first + 3});
  return mesh;
}

MeshData TubesData(const std::vector<Math::TurtleSegment>& segments,
                   uint32_t sides) {
  sides = std::max(sides, 3u);
  MeshData mesh;
  mesh.material_index = 0;
  for (const Math::TurtleSegment& segment : segments) {
    const glm::vec3 along = segment.end - segment.start;
    const float length = glm::length(along);
    if (length <= 1e-6f || segment.radius <= 0.0f)
      continue;
    const glm::vec3 dir = along / length;
    // u x v = dir, so rings wind outward (glTF's front faces)
    const glm::vec3 helper =
        std::abs(dir.y) < 0.99f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    const glm::vec3 u = glm::normalize(glm::cross(helper, dir));
    const glm::vec3 v = glm::cross(dir, u);
    const uint32_t first = static_cast<uint32_t>(mesh.vertices.size());
    for (int end = 0; end < 2; ++end)
      for (uint32_t i = 0; i <= sides; ++i) {
        const float a = 2.0f * glm::pi<float>() * i / sides;
        const glm::vec3 normal = std::cos(a) * u + std::sin(a) * v;
        const glm::vec3 tangent = -std::sin(a) * u + std::cos(a) * v;
        mesh.vertices.emplace_back(
            (end ? segment.end : segment.start) +
                normal * (end ? segment.EndRadius() : segment.radius),
            normal, glm::vec2(float(i) / sides, float(end)), tangent, dir);
      }
    for (uint32_t i = 0; i < sides; ++i) {
      const uint32_t a0 = first + i, a1 = a0 + 1;
      const uint32_t b0 = first + sides + 1 + i, b1 = b0 + 1;
      mesh.indices.insert(mesh.indices.end(), {a0, a1, b0, b0, a1, b1});
    }
  }
  return mesh;
}

MeshData SuperShapeData(const Math::SuperFormula& longitude,
                        const Math::SuperFormula& latitude,
                        uint32_t segments) {
  segments = std::max(segments, 8u);
  const uint32_t rings = segments / 2;
  const auto point = [&](float lon, float lat) {
    return Math::SuperPoint(longitude, latitude, lon, lat);
  };
  MeshData mesh;
  mesh.material_index = 0;
  // Rows top to bottom, each round the axis as Revolve's, so the winding
  // matches; normals across the surface's own slopes
  const float e = 1e-3f;
  for (uint32_t j = 0; j <= rings; ++j) {
    const float v = float(j) / rings;
    const float lat = kPi * 0.5f - v * kPi;
    for (uint32_t i = 0; i <= segments; ++i) {
      const float u = float(i) / segments;
      const float lon = -kPi + u * 2.0f * kPi;
      const glm::vec3 p = point(lon, lat);
      const glm::vec3 along = point(lon + e, lat) - point(lon - e, lat);
      const glm::vec3 down = point(lon, lat - e) - point(lon, lat + e);
      glm::vec3 normal = glm::cross(along, down);
      if (glm::dot(normal, normal) < 1e-12f)
        normal = glm::vec3(0.0f, lat > 0.0f ? 1.0f : -1.0f, 0.0f);
      normal = glm::normalize(normal);
      glm::vec3 tangent = glm::dot(along, along) > 1e-12f
                              ? glm::normalize(along)
                              : glm::vec3(-std::sin(lon), 0.0f, std::cos(lon));
      mesh.vertices.emplace_back(p, normal, glm::vec2(u, v), tangent,
                                 glm::cross(normal, tangent));
    }
  }
  for (uint32_t j = 0; j < rings; ++j)
    for (uint32_t i = 0; i < segments; ++i) {
      const uint32_t a = j * (segments + 1) + i, b = a + 1;
      const uint32_t c = a + segments + 1, d = c + 1;
      mesh.indices.insert(mesh.indices.end(), {a, b, c, b, d, c});
    }
  return mesh;
}

std::string SuperShapeName(const Math::SuperFormula& longitude,
                           const Math::SuperFormula& latitude) {
  std::string name = "supershape:";
  char buffer[32];
  bool first = true;
  for (const Math::SuperFormula* f : {&longitude, &latitude})
    for (float v : {f->m, f->n1, f->n2, f->n3, f->a, f->b}) {
      std::snprintf(buffer, sizeof(buffer), "%s%g", first ? "" : ",", v);
      name += buffer;
      first = false;
    }
  return name;
}

bool ParseSuperShape(const std::string& name, Math::SuperFormula& longitude,
                     Math::SuperFormula& latitude) {
  constexpr const char* kPrefix = "supershape:";
  if (name.rfind(kPrefix, 0) != 0)
    return false;
  std::istringstream in(name.substr(std::char_traits<char>::length(kPrefix)));
  float v[12];
  char comma;
  for (int k = 0; k < 12; ++k)
    if (!(in >> v[k]) || (k < 11 && !(in >> comma && comma == ',')))
      return false;
  longitude = {v[0], v[1], v[2], v[3], v[4], v[5]};
  latitude = {v[6], v[7], v[8], v[9], v[10], v[11]};
  return true;
}

Mesh* CreatePlane() { return new Mesh(PlaneData()); }
Mesh* CreateCube() { return new Mesh(CubeData()); }
Mesh* CreateSphere(uint32_t segments) {
  return new Mesh(SphereData(segments));
}
Mesh* CreateCylinder() { return new Mesh(CylinderData()); }
Mesh* CreateCapsule() { return new Mesh(CapsuleData()); }
Mesh* CreatePyramid() { return new Mesh(PyramidData()); }

}  // namespace Shapes
