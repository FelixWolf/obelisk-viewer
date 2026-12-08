#include "viewer/gui/Gui.hpp"

#include "FontEngineInterfaceHarfBuzz.h"
#include "GuiRenderer.hpp"

#include "viewer/core/Log.hpp"
#include "viewer/text/Font.hpp"
#include "viewer/text/SystemFonts.hpp"

#include <RmlUi/Core.h>

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_timer.h>

#include <glm/gtc/matrix_transform.hpp>

namespace viewer::gui
{

// RmlUi's view of the system: the time, its log, the cursor it wants, the
// clipboard, and the keyboard (a text field focused).
class System final : public Rml::SystemInterface
{
public:
    double GetElapsedTime() override { return static_cast<double>(SDL_GetTicksNS()) * 1e-9; }

    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override
    {
        switch(type)
        {
        case Rml::Log::LT_ERROR:
        case Rml::Log::LT_ASSERT:
            log::error("interface: {}", message);
            break;
        case Rml::Log::LT_WARNING:
            log::warn("interface: {}", message);
            break;
        case Rml::Log::LT_INFO:
            log::info("interface: {}", message);
            break;
        default:
            break;
        }
        return true;
    }

    // Pages' links: res://PATH from the documents folder's top, other URIs
    // (asset://...) as they are, paths from the page's folder.
    void JoinPath(Rml::String& joined, const Rml::String& documentPath,
                  const Rml::String& path) override
    {
        if(path.starts_with("res://"))
        {
            joined = (documents / path.substr(6)).generic_string();
            return;
        }
        if(path.find("://") != Rml::String::npos)
        {
            joined = path;
            return;
        }
        Rml::SystemInterface::JoinPath(joined, documentPath, path);
    }

    void SetClipboardText(const Rml::String& text) override { SDL_SetClipboardText(text.c_str()); }
    void GetClipboardText(Rml::String& text) override
    {
        char* clipboard = SDL_GetClipboardText();
        text = clipboard ? clipboard : "";
        SDL_free(clipboard);
    }
    void ActivateKeyboard(Rml::Vector2f /*caret*/, float /*lineHeight*/) override
    {
        if(keyboard)
        {
            keyboard(true);
        }
    }
    void DeactivateKeyboard() override
    {
        if(keyboard)
        {
            keyboard(false);
        }
    }

    std::filesystem::path documents;
    std::function<void(bool)> keyboard;
};

namespace
{

Rml::Input::KeyIdentifier keyIdentifier(SDL_Keycode key)
{
    using namespace Rml::Input;
    if(key >= SDLK_A && key <= SDLK_Z)
    {
        return static_cast<KeyIdentifier>(KI_A + static_cast<int>(key - SDLK_A));
    }
    if(key >= SDLK_0 && key <= SDLK_9)
    {
        return static_cast<KeyIdentifier>(KI_0 + static_cast<int>(key - SDLK_0));
    }
    switch(key)
    {
    case SDLK_SPACE:
        return KI_SPACE;
    case SDLK_BACKSPACE:
        return KI_BACK;
    case SDLK_TAB:
        return KI_TAB;
    case SDLK_RETURN:
        return KI_RETURN;
    case SDLK_KP_ENTER:
        return KI_NUMPADENTER;
    case SDLK_ESCAPE:
        return KI_ESCAPE;
    case SDLK_PAGEUP:
        return KI_PRIOR;
    case SDLK_PAGEDOWN:
        return KI_NEXT;
    case SDLK_END:
        return KI_END;
    case SDLK_HOME:
        return KI_HOME;
    case SDLK_LEFT:
        return KI_LEFT;
    case SDLK_UP:
        return KI_UP;
    case SDLK_RIGHT:
        return KI_RIGHT;
    case SDLK_DOWN:
        return KI_DOWN;
    case SDLK_DELETE:
        return KI_DELETE;
    default:
        return KI_UNKNOWN;
    }
}

int keyModifiers(SDL_Keymod mod)
{
    int out = 0;
    if(mod & SDL_KMOD_CTRL)
    {
        out |= Rml::Input::KM_CTRL;
    }
    if(mod & SDL_KMOD_SHIFT)
    {
        out |= Rml::Input::KM_SHIFT;
    }
    if(mod & SDL_KMOD_ALT)
    {
        out |= Rml::Input::KM_ALT;
    }
    if(mod & SDL_KMOD_GUI)
    {
        out |= Rml::Input::KM_META;
    }
    return out;
}

// A character or two of each script the built-in fonts lack, for which
// the system's fonts are found at the start (Gui::create).
constexpr char32_t kScriptSamples[] = {
    U'\u3042',     // Japanese: hiragana
    U'\u30A2',     // katakana
    U'\u6F22',     // kanji
    U'\u4E2D',     // Chinese, simplified
    U'\u8AAA',     // and traditional
    U'\uD55C',     // Korean
    U'\u0E01',     // Thai
    U'\u0E81',     // Lao
    U'\u1780',     // Khmer
    U'\u1000',     // Myanmar
    U'\u0915',     // Devanagari
    U'\u0995',     // Bengali
    U'\u0A15',     // Gurmukhi
    U'\u0A95',     // Gujarati
    U'\u0B95',     // Tamil
    U'\u0C15',     // Telugu
    U'\u0C95',     // Kannada
    U'\u0D15',     // Malayalam
    U'\u0D9A',     // Sinhala
    U'\u0F40',     // Tibetan
    U'\u1200',     // Ethiopic
    U'\u13A0',     // Cherokee
    U'\u1401',     // Canadian syllabics
    U'\u16A0',     // runes
    U'\U0001D4D0', // math script letters
    U'\U0001D504', // math fraktur letters
};

} // namespace

std::unique_ptr<Gui> Gui::create(SDL_GPUDevice* device, const Options& options)
{
    std::unique_ptr<Gui> gui(new Gui);
    gui->documents_ = options.documents;
    gui->system_ = std::make_unique<System>();
    gui->system_->documents = options.documents;
    gui->renderer_ = std::make_unique<Renderer>(device);
    if(!gui->renderer_->create(options.windowFormat))
    {
        return nullptr;
    }
    Rml::SetSystemInterface(gui->system_.get());
    // HarfBuzz shaping (ligatures, emoji sequences, scripts that join), in
    // fallback fonts too.
    auto* fontEngine = new FontEngineInterfaceHarfBuzz();
    gui->fontEngine_.reset(fontEngine);
    Rml::SetFontEngineInterface(fontEngine);
    Rml::SetRenderInterface(gui->renderer_.get());
    if(!Rml::Initialise())
    {
        log::error("starting RmlUi failed");
        return nullptr;
    }
    gui->initialised_ = true;
    // The built-in fonts (kept by the text module for as long as the
    // program runs, as RmlUi needs), all fallback faces: the font engine
    // tries them in this order for characters a document's own font lacks
    // (Inter, then DejaVu Sans, then the system's as they're found), but
    // Twemoji, the emoji face, first for emoji (U+1F000 to U+1FFFF, or
    // asked for with U+FE0F: as world text does) and last for the rest.
    fontEngine->SetEmojiFamily("Twemoji");
    struct Face
    {
        std::span<const uint8_t> data;
        const char* family;
    };
    for(const Face& face : {Face{text::Font::builtinData(), "Inter"},
                            Face{text::Font::builtinFallbackData(), "DejaVu Sans"},
                            Face{text::Font::builtinEmojiData(), "Twemoji"}})
    {
        if(!Rml::LoadFontFace(Rml::Span<const Rml::byte>(face.data.data(), face.data.size()),
                              face.family, Rml::Style::FontStyle::Normal,
                              Rml::Style::FontWeight::Auto, true))
        {
            log::error("the interface's font {} didn't load", face.family);
        }
    }
    // RmlUi can't ask for a font when it misses a character, so the
    // system's fonts for a character or two of each script the built-in
    // fonts lack are looked for now, away from this thread (reading them
    // takes a while); each surface's update hands RmlUi what's found, as it
    // does what world text finds later.
    gui->fontFinder_ = std::jthread(
        [](std::stop_token stop)
        {
            const text::FontStack builtin({text::Font::builtin(), text::Font::builtinFallback()});
            const uint64_t started = SDL_GetTicks();
            for(const char32_t c : kScriptSamples)
            {
                if(stop.stop_requested())
                {
                    return;
                }
                if(!builtin.empty() && builtin.find(c).glyph == 0)
                {
                    text::SystemFonts::instance().find(c);
                }
            }
            log::info("interface: {} system fonts for other scripts ({} ms)",
                      text::SystemFonts::instance().loadedCount(), SDL_GetTicks() - started);
        });
    log::info("interface: RmlUi {}, documents in {}", Rml::GetVersion(), gui->documents_.string());
    return gui;
}

void Gui::addSystemFonts()
{
    const auto fonts = text::SystemFonts::instance().loaded();
    for(; systemFonts_ < fonts.size(); systemFonts_++)
    {
        // The text module keeps the file as long as the program runs.
        const std::span<const uint8_t> data = fonts[systemFonts_]->data();
        const std::string family = "System fallback " + std::to_string(systemFonts_ + 1);
        if(!Rml::LoadFontFace(Rml::Span<const Rml::byte>(data.data(), data.size()), family,
                              Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal, true,
                              fonts[systemFonts_]->faceIndex()))
        {
            log::warn("the interface couldn't use a system font ({})", family);
        }
    }
}

Gui::~Gui()
{
    if(initialised_)
    {
        Rml::Shutdown();
    }
}

void Gui::setKeyboard(std::function<void(bool)> keyboard)
{
    system_->keyboard = std::move(keyboard);
}

void Gui::addImageScheme(const std::string& scheme,
                         std::function<std::optional<SchemeImage>(std::string_view)> resolve)
{
    renderer_->addScheme(scheme, std::move(resolve));
}

void Gui::setImage(const std::string& name, Pixels pixels)
{
    renderer_->setImage(name, std::move(pixels));
}

void Gui::removeImage(const std::string& name)
{
    renderer_->removeImage(name);
}

void Gui::forgetStyles()
{
    Rml::Factory::ClearStyleSheetCache();
    Rml::Factory::ClearTemplateCache();
}

void Gui::setTheme(const std::string& name)
{
    for(int i = 0; i < Rml::GetNumContexts(); ++i)
    {
        Rml::Context* context = Rml::GetContext(i);
        for(int d = 0; d < context->GetNumDocuments(); ++d)
        {
            Rml::ElementDocument* document = context->GetDocument(d);
            if(!theme_.empty())
            {
                document->SetClass("theme-" + theme_, false);
            }
            document->SetClass("theme-" + name, true);
        }
    }
    theme_ = name;
}

std::unique_ptr<Surface> Gui::createSurface(const std::string& name, glm::ivec2 size)
{
    SDL_GPUTextureCreateInfo info = {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = Renderer::kPageFormat;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = static_cast<Uint32>(size.x);
    info.height = static_cast<Uint32>(size.y);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    Rml::Context* context = Rml::CreateContext(name, {size.x, size.y}, renderer_.get());
    if(!context)
    {
        log::error("the interface page {} couldn't be made", name);
        return nullptr;
    }
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(renderer_->device(), &info);
    if(!texture)
    {
        log::error("the interface page {}'s image: {}", name, SDL_GetError());
        Rml::RemoveContext(name);
        return nullptr;
    }
    return std::unique_ptr<Surface>(new Surface(*this, context, size, texture));
}

void Gui::drawOver(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* target, glm::uvec2 targetSize,
                   const Surface& surface, const glm::vec4& rect)
{
    if(targetSize.x == 0 || targetSize.y == 0)
    {
        return;
    }
    const glm::vec2 size(targetSize);
    const glm::vec2 topLeft = glm::vec2(rect.x, rect.y) / size;
    const glm::vec2 bottomRight = glm::vec2(rect.x + rect.z, rect.y + rect.w) / size;
    // Pixels (y down) to clip space (y up).
    const glm::vec4 clip(topLeft.x * 2.0f - 1.0f, 1.0f - topLeft.y * 2.0f,
                         bottomRight.x * 2.0f - 1.0f, 1.0f - bottomRight.y * 2.0f);
    renderer_->blit(commands, target, surface.texture(), clip);
}

namespace
{

// A click on something that can be pressed: what's under the pointer shows
// the pointing hand (the pages give every key, tab and row they take
// clicks on `cursor: pointer`, and those that are off another).
class ClickListener final : public Rml::EventListener
{
public:
    explicit ClickListener(const std::function<void()>& click) : click_(click) {}

    void ProcessEvent(Rml::Event& event) override
    {
        const Rml::Element* target = event.GetTargetElement();
        if(click_ && target && target->GetComputedValues().cursor() == "pointer")
        {
            click_();
        }
    }

private:
    const std::function<void()>& click_; // the Gui's (it outlives its pages)
};

} // namespace

Surface::Surface(Gui& gui, Rml::Context* context, glm::ivec2 size, SDL_GPUTexture* texture)
    : gui_(gui), context_(context), size_(size), texture_(texture),
      clicks_(std::make_unique<ClickListener>(gui.click_))
{
}

Surface::~Surface()
{
    Rml::RemoveContext(context_->GetName());
    SDL_ReleaseGPUTexture(gui_.renderer_->device(), texture_);
}

Rml::ElementDocument* Surface::load(const std::string& path)
{
    if(document_)
    {
        context_->UnloadDocument(document_);
        document_ = nullptr;
    }
    path_ = path;
    const std::filesystem::path full = gui_.documents() / path;
    document_ = context_->LoadDocument(full.string());
    if(document_ && !gui_.theme_.empty())
    {
        document_->SetClass("theme-" + gui_.theme_, true);
    }
    if(document_)
    {
        document_->AddEventListener(Rml::EventId::Click, clicks_.get());
        document_->Show();
    }
    else
    {
        log::warn("interface page {} didn't load", full.string());
    }
    return document_;
}

Rml::ElementDocument* Surface::loadLayer(const std::string& path)
{
    const std::filesystem::path full = gui_.documents() / path;
    Rml::ElementDocument* document = context_->LoadDocument(full.string());
    // Kept unread too, so reload tries it again.
    layers_.emplace_back(path, document);
    if(!document)
    {
        log::warn("interface page {} didn't load", full.string());
        return nullptr;
    }
    document->AddEventListener(Rml::EventId::Click, clicks_.get());
    return document;
}

Rml::ElementDocument* Surface::layer(const std::string& path) const
{
    for(const auto& [p, document] : layers_)
    {
        if(p == path)
        {
            return document;
        }
    }
    return nullptr;
}

Rml::ElementDocument* Surface::reload()
{
    std::vector<std::string> layers;
    for(const auto& [path, document] : layers_)
    {
        layers.push_back(path);
        if(document)
        {
            context_->UnloadDocument(document);
        }
    }
    layers_.clear();
    Rml::ElementDocument* page = path_.empty() ? nullptr : load(path_);
    for(const std::string& path : layers)
    {
        loadLayer(path);
    }
    return page;
}

void Surface::update()
{
    if(text::SystemFonts::instance().loadedCount() != gui_.systemFonts_)
    {
        gui_.addSystemFonts();
    }
    context_->Update();
}

void Surface::render(SDL_GPUCommandBuffer* commands)
{
    Renderer& renderer = *gui_.renderer_;
    renderer.begin(size_);
    context_->Render();
    renderer.record(commands, texture_);
}

namespace
{

// How far (pixels) a press moves before it drags what scrolls instead of
// clicking: past a hand's shake on a ray.
constexpr float kDragSlop = 12.0f;

} // namespace

std::optional<Surface::DragScroll> Surface::dragScrollAt() const
{
    Rml::Element* hover = context_->GetHoverElement();
    if(!hover)
    {
        return std::nullopt;
    }
    // Not what takes the pointer's drags itself: a text field (selecting),
    // a scroll bar, the map (moving it).
    const Rml::String cursor = hover->GetComputedValues().cursor();
    if(cursor == "text" || cursor == "move")
    {
        return std::nullopt;
    }
    for(const Rml::Element* e = hover; e; e = e->GetParentNode())
    {
        const Rml::String& tag = e->GetTagName();
        if(tag == "input" || tag == "textarea" || tag == "select" ||
           tag.starts_with("scrollbar") || tag.starts_with("slider") ||
           e->HasAttribute("data-event-mousemove") || e->HasAttribute("data-event-drag"))
        {
            return std::nullopt;
        }
    }
    // The nearest that scrolls and has more than shows.
    for(Rml::Element* e = hover; e; e = e->GetParentNode())
    {
        const auto& style = e->GetComputedValues();
        auto scrolls = [](Rml::Style::Overflow o)
        { return o == Rml::Style::Overflow::Auto || o == Rml::Style::Overflow::Scroll; };
        const bool down = scrolls(style.overflow_y()) &&
                          e->GetScrollHeight() > e->GetClientHeight() + 0.5f;
        const bool across = scrolls(style.overflow_x()) &&
                            e->GetScrollWidth() > e->GetClientWidth() + 0.5f;
        if(down || across)
        {
            return DragScroll{e->GetObserverPtr(), pointer_,
                              glm::vec2(e->GetScrollLeft(), e->GetScrollTop()), false};
        }
    }
    return std::nullopt;
}

void Surface::pointerMove(glm::vec2 pixel)
{
    pointer_ = pixel;
    if(dragScroll_)
    {
        Rml::Element* target = dragScroll_->target.get();
        if(!target)
        {
            dragScroll_.reset(); // gone (the page changed under it)
        }
        else
        {
            const glm::vec2 moved = pixel - dragScroll_->from;
            if(!dragScroll_->dragging && glm::length(moved) > kDragSlop)
            {
                // Dragging now, not clicking: nothing's under the pointer
                // until it's let go, so the press clicks nothing.
                dragScroll_->dragging = true;
                context_->ProcessMouseLeave();
            }
            if(dragScroll_->dragging)
            {
                const glm::vec2 to = dragScroll_->scrolledFrom - moved;
                target->SetScrollLeft(to.x);
                target->SetScrollTop(to.y);
                return;
            }
        }
    }
    context_->ProcessMouseMove(static_cast<int>(pixel.x), static_cast<int>(pixel.y), modifiers_);
}

void Surface::pointerLeave()
{
    if(!(dragScroll_ && dragScroll_->dragging))
    {
        context_->ProcessMouseLeave();
    }
}

void Surface::pointerButton(int button, bool down)
{
    if(down)
    {
        context_->ProcessMouseButtonDown(button, modifiers_);
        if(button == 0)
        {
            dragScroll_ = dragScrollAt();
        }
        return;
    }
    context_->ProcessMouseButtonUp(button, modifiers_);
    if(button != 0)
    {
        return;
    }
    const bool dragged = dragScroll_ && dragScroll_->dragging;
    dragScroll_.reset();
    if(dragged)
    {
        // Back over what it's on.
        context_->ProcessMouseMove(static_cast<int>(pointer_.x), static_cast<int>(pointer_.y),
                                   modifiers_);
    }
}

void Surface::scroll(glm::vec2 lines)
{
    context_->ProcessMouseWheel(Rml::Vector2f(lines.x, lines.y), modifiers_);
}

bool Surface::text(std::string_view utf8)
{
    return !context_->ProcessTextInput(Rml::String(utf8));
}

bool Surface::key(SDL_Keycode key, SDL_Keymod modifiers, bool down)
{
    modifiers_ = keyModifiers(modifiers);
    const Rml::Input::KeyIdentifier id = keyIdentifier(key);
    if(id == Rml::Input::KI_UNKNOWN)
    {
        return false;
    }
    // RmlUi answers whether the key went on to the rest of the program.
    return down ? !context_->ProcessKeyDown(id, modifiers_)
                : !context_->ProcessKeyUp(id, modifiers_);
}

bool Surface::pointerOver() const
{
    const Rml::Element* hover = context_->GetHoverElement();
    return hover && hover != context_->GetRootElement() && hover != document_;
}

std::string Surface::cursor() const
{
    // Each page's own (RmlUi tells the system one cursor for all pages).
    const Rml::Element* hover = context_->GetHoverElement();
    return hover ? hover->GetComputedValues().cursor() : std::string();
}

bool Surface::typing() const
{
    const Rml::Element* focus = context_->GetFocusElement();
    return focus && (focus->GetTagName() == "input" || focus->GetTagName() == "textarea");
}

} // namespace viewer::gui
