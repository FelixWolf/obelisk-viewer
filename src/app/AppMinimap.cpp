// The minimap in the app: where we are and face, those around, the map
// server's tiles; over the window's top left on the desktop (the wrist's
// in VR is placed with the controls: updateControls).

#include "App.hpp"
#include "ViewerSettings.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>

namespace viewer
{

void App::updateMinimap()
{
    minimapShown_ = false;
    if(!minimapPage_ || !minimapMap_ || !settings_->get(setting::kMinimap) || !session_ ||
       session_->state() != session::SessionState::Connected || !session_->login() ||
       (rlv_ && rlv_->mapHidden()))
    {
        return;
    }
    const auto here = agentGlobalPosition();
    if(!here)
    {
        return;
    }
    minimapMap_->setServer(session_->login()->reply["map-server-url"].asString());
    // Those around (not us), friends marked.
    std::vector<MinimapPage::Person> people;
    const Uuid self = session_->login()->agentId;
    for(const Nearby::Person& p : nearby_.all())
    {
        if(p.id != self)
        {
            const glm::dvec3 g = globalPosition(p.regionHandle, p.position);
            people.push_back({glm::dvec2(g.x, g.y), friends_.find(p.id) != nullptr});
        }
    }
    // The way we face: the view's (the camera, or a headset's head).
    const glm::vec3 forward = scene_.camera.forward();
    const float heading = std::atan2(forward.y, forward.x);
    minimapPage_->update(*minimapMap_, glm::dvec2(here->x, here->y), heading,
                         static_cast<float>(settings_->get(setting::kMinimapRange)), people);
    minimapShown_ = true;
}

glm::vec4 App::minimapRect() const
{
    // The window's top left: at the display's scale, or smaller to fit.
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_.get(), &width, &height);
    const glm::vec2 window(static_cast<float>(width), static_cast<float>(height));
    const glm::vec2 size(MinimapPage::kSize);
    const float scale = std::min({SDL_GetWindowDisplayScale(window_.get()) * 0.8f,
                                  window.x * 0.25f / size.x, window.y * 0.3f / size.y});
    const glm::vec2 fitted = glm::floor(size * scale);
    const float margin = std::floor(16.0f * scale);
    return glm::vec4(margin, margin, fitted);
}

} // namespace viewer
