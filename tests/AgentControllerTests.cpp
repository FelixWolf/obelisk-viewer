#include "AgentController.hpp"

#include "viewer/session/Session.hpp"

#include <doctest/doctest.h>

using namespace viewer;
namespace control = viewer::session::control;

TEST_CASE("Agent controller: stop sent for a moment once forward is let go")
{
    AgentController agent;
    agent.setFirstPerson(true);
    agent.update(0.01f, false);
    CHECK((agent.controlFlags() & control::kStop) == 0); // never walked: no stop

    agent.setStick({0.0f, 1.0f});
    agent.update(0.01f, false);
    CHECK((agent.controlFlags() & control::kAtPos) != 0);
    CHECK((agent.controlFlags() & control::kStop) == 0);

    // Let go: stopped for a few frames (long enough to be sent), then not.
    agent.setStick({0.0f, 0.0f});
    agent.update(0.011f, false);
    CHECK((agent.controlFlags() & control::kStop) != 0);
    CHECK((agent.controlFlags() & control::kAtPos) == 0);
    agent.update(0.011f, false);
    CHECK((agent.controlFlags() & control::kStop) != 0);
    for(int i = 0; i < 10; i++)
    {
        agent.update(0.011f, false);
    }
    CHECK((agent.controlFlags() & control::kStop) == 0);

    // Walking again ends it at once.
    agent.setStick({0.0f, 1.0f});
    agent.update(0.011f, false);
    agent.setStick({0.0f, 0.0f});
    agent.update(0.011f, false);
    agent.setStick({0.0f, 1.0f});
    agent.update(0.011f, false);
    CHECK((agent.controlFlags() & control::kStop) == 0);
    CHECK((agent.controlFlags() & control::kAtPos) != 0);
}
