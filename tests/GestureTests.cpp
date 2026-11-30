#include "Gestures.hpp"

#include <doctest/doctest.h>

#include <string>
#include <vector>

using namespace viewer;

namespace
{

const Uuid kWave = *Uuid::parse("11111111-2222-3333-4444-555555555555");
const Uuid kSound = *Uuid::parse("66666666-7777-8888-9999-aaaaaaaaaaaa");

// As LLMultiGesture::serialize writes it: a value a line.
std::string gestureText(const std::vector<std::string>& steps, int count)
{
    std::string out = "2\n0\n0\n/wave\n\n" + std::to_string(count) + "\n";
    for(const std::string& s : steps)
    {
        out += s + "\n";
    }
    return out;
}

struct Recorder
{
    std::vector<std::string> did;
    GestureActions actions()
    {
        return {[this](const Uuid& id, bool start)
                { did.push_back((start ? "start " : "stop ") + id.toString()); },
                [this](const Uuid& id) { did.push_back("sound " + id.toString()); },
                [this](const std::string& text) { did.push_back("say " + text); }};
    }
};

} // namespace

TEST_CASE("Gestures: the asset's text")
{
    const auto g =
        parseGesture(gestureText({"0", "wave\r", kWave.toString(), "0", "1", "boing",
                                  kSound.toString(), "0", "2", "Hello!", "0", "3", "1.500000", "1"},
                                 4));
    REQUIRE(g);
    CHECK(g->trigger == "/wave");
    CHECK(g->replacement.empty());
    REQUIRE(g->steps.size() == 4);
    CHECK(g->steps[0].kind == GestureStep::Kind::Animation);
    CHECK(g->steps[0].text == "wave"); // the \r saved by some is dropped
    CHECK(g->steps[0].asset == kWave);
    CHECK(g->steps[1].kind == GestureStep::Kind::Sound);
    CHECK(g->steps[2].text == "Hello!");
    CHECK(g->steps[3].seconds == 1.5f);
    CHECK(g->steps[3].flags == kGestureWaitTime);

    CHECK_FALSE(parseGesture("1\n0\n0\n\n\n0\n"));            // another version
    CHECK_FALSE(parseGesture(gestureText({"0", "wave"}, 1))); // cut short
    CHECK_FALSE(parseGesture(gestureText({"9"}, 1)));         // unknown step
    CHECK(parseGesture(gestureText({}, 0))->steps.empty());
}

TEST_CASE("Gestures: steps run in order, waiting as they say")
{
    Gesture g;
    g.steps = {{GestureStep::Kind::Animation, "wave", kWave, 0, 0.0f},
               {GestureStep::Kind::Wait, {}, {}, kGestureWaitTime, 1.0f},
               {GestureStep::Kind::Chat, "Hi", {}, 0, 0.0f},
               {GestureStep::Kind::Sound, "boing", kSound, 0, 0.0f}};
    GesturePlayer p(g, false);
    Recorder r;
    std::unordered_set<Uuid> playing;
    CHECK(p.step(0.0, playing, r.actions()));
    CHECK(r.did == std::vector<std::string>{"start " + kWave.toString()});
    CHECK(p.step(0.5, playing, r.actions())); // waiting
    CHECK(r.did.size() == 1);
    // The simulator says it plays; a second on, the rest runs, and the
    // gesture lasts while the animation does.
    playing.insert(kWave);
    CHECK(p.step(1.1, playing, r.actions()));
    CHECK(r.did == std::vector<std::string>{"start " + kWave.toString(), "say Hi",
                                            "sound " + kSound.toString()});
    CHECK(p.step(2.0, playing, r.actions()));
    playing.clear();
    CHECK_FALSE(p.step(3.0, playing, r.actions()));
}

TEST_CASE("Gestures: a key's release is waited for when a key played it")
{
    Gesture g;
    g.steps = {{GestureStep::Kind::Wait, {}, {}, kGestureWaitKeyRelease, 0.0f},
               {GestureStep::Kind::Chat, "let go", {}, 0, 0.0f}};
    Recorder r;
    GesturePlayer byKey(g, true);
    CHECK(byKey.step(0.0, {}, r.actions()));
    CHECK(byKey.waitingForRelease());
    CHECK(byKey.step(5.0, {}, r.actions()));
    CHECK(r.did.empty());
    byKey.release();
    CHECK_FALSE(byKey.step(5.1, {}, r.actions()));
    CHECK(r.did == std::vector<std::string>{"say let go"});

    // Not by a key: no wait.
    Recorder r2;
    GesturePlayer other(g, false);
    CHECK_FALSE(other.step(0.0, {}, r2.actions()));
    CHECK(r2.did.size() == 1);

    // Never let go: it goes on after 10 minutes.
    Recorder r3;
    GesturePlayer held(g, true);
    CHECK(held.step(0.0, {}, r3.actions()));
    CHECK_FALSE(held.step(601.0, {}, r3.actions()));
}

TEST_CASE("Gestures: waiting for animations, and stopping")
{
    Gesture g;
    g.steps = {{GestureStep::Kind::Animation, "wave", kWave, 0, 0.0f},
               {GestureStep::Kind::Wait, {}, {}, kGestureWaitAnimations, 0.0f},
               {GestureStep::Kind::Chat, "done", {}, 0, 0.0f}};
    Recorder r;
    GesturePlayer p(g, false);
    std::unordered_set<Uuid> playing{kWave};
    CHECK(p.step(0.0, {}, r.actions()));
    CHECK(p.step(0.1, playing, r.actions())); // started
    CHECK(p.step(10.0, playing, r.actions()));
    CHECK(r.did.size() == 1);
    CHECK_FALSE(p.step(10.1, {}, r.actions())); // it ended
    CHECK(r.did.back() == "say done");

    Recorder r2;
    GesturePlayer stopped(g, false);
    stopped.step(0.0, {}, r2.actions());
    stopped.stop(r2.actions());
    CHECK(r2.did.back() == "stop " + kWave.toString());
}

TEST_CASE("Gestures: names as addresses give them")
{
    CHECK(gestureKey("Hello There") == "hello_there");
    CHECK(gestureKey("hello_there") == "hello_there");
    CHECK(gestureKey("Hello%20There") == "hello_there");
    CHECK(gestureKey("100%") == "100%");
}
