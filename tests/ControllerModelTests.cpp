#include "ControllerModel.hpp"

#include <doctest/doctest.h>

#include <glm/glm.hpp>

using namespace viewer;

TEST_CASE("Controller model: closed, its faces facing out")
{
    const ControllerModel m = makeControllerModel();
    REQUIRE_FALSE(m.vertices.empty());
    REQUIRE(m.indices.size() % 3 == 0);
    size_t wrong = 0;
    size_t faces = 0;
    for(size_t i = 0; i < m.indices.size(); i += 3)
    {
        const auto& a = m.vertices[m.indices[i]];
        const auto& b = m.vertices[m.indices[i + 1]];
        const auto& c = m.vertices[m.indices[i + 2]];
        const glm::vec3 face = glm::cross(b.position - a.position, c.position - a.position);
        if(glm::length(face) < 1e-10f)
        {
            continue; // a sliver at a pole
        }
        faces++;
        // Counterclockwise from outside (the renderer's front): the way
        // its vertices' normals point.
        if(glm::dot(face, a.normal + b.normal + c.normal) <= 0.0f)
        {
            wrong++;
        }
    }
    CHECK(faces > 100);
    CHECK(wrong == 0);
    // About a controller's size: within 15 cm.
    for(const auto& v : m.vertices)
    {
        CHECK(glm::length(v.position) < 0.15f);
    }
}
