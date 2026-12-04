#include "CameraPage.hpp"

#include "viewer/core/Log.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>

#include <algorithm>
#include <format>

namespace viewer
{

namespace
{

// The viewfinder's box (dp): the picture fitted in it.
constexpr int kFinderWidth = 488;
constexpr int kFinderHeight = 300;

} // namespace

std::unique_ptr<CameraPage> CameraPage::create(gui::Gui& gui)
{
    std::unique_ptr<CameraPage> page(new CameraPage(gui));
    if(!page->setUp())
    {
        return nullptr;
    }
    return page;
}

void CameraPage::act(Action::Kind kind, int step, std::string placement)
{
    action_ = Action{kind, step, std::move(placement)};
}

bool CameraPage::setUp()
{
    surface_ = gui_.createSurface("camera", kSize);
    if(!surface_)
    {
        return false;
    }
    Rml::DataModelConstructor model = surface_->context()->CreateDataModel("camera");
    if(!model)
    {
        return false;
    }
    model.Bind("resolution", &resolution_);
    model.Bind("portrait", &portrait_);
    model.Bind("rate", &rate_);
    model.Bind("fov", &fov_);
    model.Bind("timer", &timer_);
    model.Bind("placement", &placement_);
    model.Bind("desktopView", &desktopView_);
    model.Bind("headset", &headset_);
    model.Bind("countdown", &countdown_);
    model.Bind("photo", &photo_);
    model.Bind("status", &status_);
    model.Bind("saved", &saved_);
    model.Bind("uploaded", &uploaded_);
    model.Bind("uploadAsked", &uploadAsked_);
    model.Bind("uploadLine", &uploadLine_);
    model.Bind("uploadArmed", &uploadArmed_);
    model.Bind("uploadProblem", &uploadProblem_);
    model.Bind("finderWidth", &finderWidth_);
    model.Bind("finderHeight", &finderHeight_);
    using Kind = Action::Kind;
    auto on = [&](const char* name, Kind kind)
    {
        model.BindEventCallback(
            name, [this, kind](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
            { act(kind, a.empty() ? 0 : a[0].Get<int>(0)); });
    };
    on("shutter", Kind::Shutter);
    on("timer", Kind::Timer);
    on("resolution", Kind::Resolution);
    on("rate", Kind::Rate);
    on("fov", Kind::Fov);
    on("orientation", Kind::Orientation);
    on("desktopView", Kind::DesktopView);
    on("close", Kind::Close);
    on("here", Kind::Here);
    on("save", Kind::Save);
    on("upload", Kind::Upload);
    on("back", Kind::Back);
    on("discard", Kind::Discard);
    // (not before it's armed: the app checks again)
    model.BindEventCallback("confirmUpload",
                            [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                            {
                                if(uploadArmed_)
                                {
                                    act(Kind::ConfirmUpload);
                                }
                            });
    model.BindEventCallback("place",
                            [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            {
                                if(!a.empty())
                                {
                                    act(Kind::Placement, 0, a[0].Get<Rml::String>());
                                }
                            });
    model_ = model.GetModelHandle();
    if(!surface_->load("camera.rml"))
    {
        log::error("the camera page couldn't be read");
        return false;
    }
    return true;
}

void CameraPage::update(const CameraShown& shown)
{
    if(shown_ && *shown_ == shown)
    {
        surface_->update();
        return;
    }
    shown_ = shown;
    resolution_ = std::format("{}p", shown.lines);
    portrait_ = shown.portrait;
    rate_ = static_cast<int>(shown.rate);
    fov_ = shown.fov;
    timer_ = shown.timer == 0 ? std::string("Off") : std::format("{} s", shown.timer);
    placement_ = shown.placement;
    desktopView_ = shown.desktopView;
    headset_ = shown.headset;
    countdown_ = shown.countdown ? *shown.countdown : -1;
    photo_ = shown.photo;
    status_ = shown.status;
    saved_ = shown.saved;
    uploaded_ = shown.uploaded;
    uploadAsked_ = shown.uploadAsked;
    uploadLine_ = std::format("Upload this photo for L${}? It goes to your Photo Album, {}x{}.",
                              shown.uploadPrice, shown.uploadSize.x, shown.uploadSize.y);
    uploadArmed_ = shown.uploadArmed;
    uploadProblem_ = shown.uploadProblem;
    // 16:9 (or 9:16), as big as fits the box.
    const double shape = shown.portrait ? 9.0 / 16.0 : 16.0 / 9.0;
    finderHeight_ = kFinderHeight;
    finderWidth_ = static_cast<int>(kFinderHeight * shape);
    if(finderWidth_ > kFinderWidth)
    {
        finderWidth_ = kFinderWidth;
        finderHeight_ = static_cast<int>(kFinderWidth / shape);
    }
    model_.DirtyAllVariables();
    surface_->update();
}

} // namespace viewer
