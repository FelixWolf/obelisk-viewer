#pragma once

// The login screen (RmlUi, assets/ui/login.rml): a view of the LoginFlow,
// which does the logging in, as the ImGui LoginPanel was. In the middle,
// the remembered accounts (their profile pictures, from the disk cache:
// AccountPicture) to log in with a click, and Add account: the form
// (username, password, grid, where to start, remember). Over them, what
// the grid asked back (an authenticator code, the terms of service, a
// critical message) or why a login failed, and "Logging in..." while one
// is on its way. It doesn't own the Session: it tells the App what was
// asked for (LoginAction). The typed password is kept only until "Log in"
// takes its hash.

#include "LoginFlow.hpp"
#include "TermsPage.hpp"
#include "Updater.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/core/MessageQueue.hpp"
#include "viewer/gui/Gui.hpp"
#include "viewer/net/HttpClient.hpp"
#include "viewer/session/Credentials.hpp"
#include "viewer/session/Session.hpp"

#include <RmlUi/Core/DataModelHandle.h>

#include <glm/glm.hpp>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace viewer
{

class LoginScreen
{
public:
    // The page's size in pixels (fitted to the window, as the main menu).
    static constexpr glm::ivec2 kSize{720, 900};

    // Null if the interface can't be set up (the ImGui panel stays then).
    static std::unique_ptr<LoginScreen> create(gui::Gui& gui, net::HttpClient& http,
                                               LoginFlow& flow, const std::string& loginUri);
    ~LoginScreen();
    LoginScreen(const LoginScreen&) = delete;
    LoginScreen& operator=(const LoginScreen&) = delete;

    // Shown while there's no session, it's logging in, or it failed.
    static bool wanted(const session::Session* session);

    // The page's values from the flow and session, then its layout (once
    // a frame while shown, before render()); what the page asked for.
    LoginAction update(const session::Session* session);
    void render(SDL_GPUCommandBuffer* commands) { surface_->render(commands); }
    gui::Surface& surface() { return *surface_; }
    void reload() { surface_->reload(); }

    // Logs in with details from a credentials file (--login-file), filling
    // in the form so retries (terms, codes) work as if they'd been typed.
    LoginAction logInWith(const session::Credentials& credentials);
    // Where the next login starts: "last", "home" or "Region[/x/y/z]".
    void setStart(const std::string& where);

    // A newer version, if there is one (the launcher installs it).
    void setUpdate(const Updater::Status& status);
    // Update was clicked (once): the viewer closes, for the launcher.
    bool takeUpdate() { return std::exchange(update_, false); }
    // Quit was clicked (once): the viewer closes.
    bool takeQuit() { return std::exchange(quit_, false); }
    // A link clicked (in the terms), to open in the web browser (once).
    std::optional<std::string> takeLink() { return std::exchange(link_, std::nullopt); }
    // In a headset: links are said to open on the desktop.
    void setHeadset(bool headset);

    // A remembered account, as the page shows it.
    struct Account
    {
        Rml::String name;
        Rml::String grid;    // empty: Second Life (the usual one)
        Rml::String image;   // asset://... ; empty: none known
        Rml::String initial; // shown without a picture
        bool operator==(const Account&) const = default;
    };

private:
    LoginScreen() = default;
    // The terms of service, asked for from the web; and what came of it.
    void fetchTerms();
    void termsArrived();
    // Whether the prompt can be agreed to: its terms are shown (or can't
    // be had, and are linked to).
    bool acceptable() const { return termsState_ != "loading"; }
    void selectGrid(const std::string& loginUri);
    std::string start() const;
    void submitForm();
    void wipeSecrets();
    template <typename T>
    void put(const char* variable, T& field, T value);

    LoginFlow* flow_ = nullptr;
    std::unique_ptr<gui::Surface> surface_;
    Rml::DataModelHandle model_;
    Rml::String appName_{branding::kName};
    LoginAction action_; // asked for by the page this frame

    // The page's values (data-model="login").
    Rml::String view_ = "accounts"; // "accounts" or "form"
    std::vector<Account> accounts_;
    bool busy_ = false;
    Rml::String busyText_;
    Rml::String prompt_; // "", "code", "terms", "critical", "error"
    Rml::String promptText_;
    Rml::String promptReason_;
    // The grid's terms: "" (it only has its message), "loading", "shown"
    // or "failed".
    Rml::String termsState_;
    std::vector<TermsBlock> terms_;
    bool headset_ = false;
    std::optional<std::string> link_;
    Rml::String code_;
    bool accepted_ = false;
    Rml::String username_;
    Rml::String password_;
    int grid_ = 0; // kKnownGrids; the last: custom
    Rml::String customUri_;
    int start_ = 0; // last, home, region
    Rml::String region_;
    bool remember_ = true;
    Rml::String formError_;
    std::vector<Rml::String> gridNames_;
    Rml::String updateText_; // empty: no update
    bool update_ = false;
    bool quit_ = false;

    std::shared_ptr<MessageQueue<net::HttpResponse>> termsReplies_ =
        std::make_shared<MessageQueue<net::HttpResponse>>();
    std::unique_ptr<net::HttpRequestGroup> group_;
};

} // namespace viewer
