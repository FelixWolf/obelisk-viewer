#include "ControllerModel.hpp"

#include <glm/gtc/constants.hpp>

#include <cmath>

namespace viewer
{

namespace
{

constexpr int kAround = 20; // segments round each piece

// A ring of `around` vertices round the X axis at `x`, `radius` out, its
// normals as given (each a function of the angle); their first index.
template <typename Normal>
uint32_t ring(ControllerModel& m, float x, float radius, Normal normal)
{
    const auto first = static_cast<uint32_t>(m.vertices.size());
    for(int i = 0; i <= kAround; i++)
    {
        const float a = glm::two_pi<float>() * static_cast<float>(i) / kAround;
        render::ObjectVertex v;
        v.position = glm::vec3(x, radius * std::cos(a), radius * std::sin(a));
        v.normal = glm::normalize(normal(a));
        v.uv = glm::vec2(static_cast<float>(i) / kAround, x);
        m.vertices.push_back(v);
    }
    return first;
}

// The faces between two rings (wound so their outsides face out).
void band(ControllerModel& m, uint32_t a, uint32_t b)
{
    for(uint32_t i = 0; i < static_cast<uint32_t>(kAround); i++)
    {
        m.indices.insert(m.indices.end(), {a + i, a + i + 1, b + i, a + i + 1, b + i + 1, b + i});
    }
}

// A cap: the ring's points to a point on the axis at `x`.
void cap(ControllerModel& m, uint32_t ringFirst, float x, bool facingForward)
{
    render::ObjectVertex tip;
    tip.position = glm::vec3(x, 0.0f, 0.0f);
    tip.normal = glm::vec3(facingForward ? 1.0f : -1.0f, 0.0f, 0.0f);
    const auto t = static_cast<uint32_t>(m.vertices.size());
    m.vertices.push_back(tip);
    for(uint32_t i = 0; i < static_cast<uint32_t>(kAround); i++)
    {
        if(facingForward)
        {
            m.indices.insert(m.indices.end(), {ringFirst + i + 1, t, ringFirst + i});
        }
        else
        {
            m.indices.insert(m.indices.end(), {ringFirst + i, t, ringFirst + i + 1});
        }
    }
}

} // namespace

ControllerModel makeControllerModel()
{
    ControllerModel m;
    // The handle: from behind the grip to ahead of it, a little wider at
    // the front, closed at the back.
    constexpr float kBack = -0.08f;
    constexpr float kFront = 0.03f;
    const auto side = [](float a) { return glm::vec3(0.0f, std::cos(a), std::sin(a)); };
    const uint32_t back = ring(m, kBack, 0.017f, side);
    const uint32_t front = ring(m, kFront, 0.021f, side);
    band(m, back, front);
    const uint32_t backCap = ring(m, kBack, 0.017f, [](float) { return glm::vec3(-1, 0, 0); });
    cap(m, backCap, kBack, false);
    // The dome at its tip.
    constexpr int kDomeSteps = 5;
    uint32_t previous = front;
    for(int s = 1; s <= kDomeSteps; s++)
    {
        const float t = glm::half_pi<float>() * static_cast<float>(s) / kDomeSteps;
        const float x = kFront + 0.021f * std::sin(t);
        const float r = 0.021f * std::cos(t);
        const uint32_t next = ring(m, x, std::max(r, 0.0005f),
                                   [t](float a)
                                   {
                                       return glm::vec3(std::sin(t), std::cos(t) * std::cos(a),
                                                        std::cos(t) * std::sin(a));
                                   });
        band(m, previous, next);
        previous = next;
    }
    // The ring round the tip: a torus about the X axis.
    constexpr float kRing = 0.045f;
    constexpr float kTube = 0.006f;
    constexpr int kTubeSteps = 10;
    const auto ringStart = static_cast<uint32_t>(m.vertices.size());
    for(int j = 0; j <= kTubeSteps; j++)
    {
        const float b = glm::two_pi<float>() * static_cast<float>(j) / kTubeSteps;
        for(int i = 0; i <= kAround; i++)
        {
            const float a = glm::two_pi<float>() * static_cast<float>(i) / kAround;
            const glm::vec3 out(0.0f, std::cos(a), std::sin(a));
            const glm::vec3 normal = glm::vec3(std::sin(b), 0.0f, 0.0f) + out * std::cos(b);
            render::ObjectVertex v;
            v.position = glm::vec3(kFront, 0.0f, 0.0f) + out * kRing + normal * kTube;
            v.normal = glm::normalize(normal);
            m.vertices.push_back(v);
        }
    }
    const auto row = static_cast<uint32_t>(kAround + 1);
    for(uint32_t j = 0; j < static_cast<uint32_t>(kTubeSteps); j++)
    {
        for(uint32_t i = 0; i < static_cast<uint32_t>(kAround); i++)
        {
            const uint32_t a = ringStart + j * row + i;
            const uint32_t b = a + row;
            m.indices.insert(m.indices.end(), {a, a + 1, b, a + 1, b + 1, b});
        }
    }
    return m;
}

} // namespace viewer
