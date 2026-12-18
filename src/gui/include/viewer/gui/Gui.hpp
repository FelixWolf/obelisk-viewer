#pragma once

// The viewer's own interface, made with RmlUi: pages written as documents
// (RML, like HTML) and style sheets (RCSS, like CSS) in a folder read at run
// time, so they can be changed and reloaded without building. Each page is
// a Surface: drawn into its own image, which goes over the window or onto a
// panel in the scene (VR), and given the pointers' input in its pixels.
//
// Pages name files by path from where they are, or as URIs:
//   res://PATH    a file in the documents folder (from its top),
//   image://NAME  an image the app decoded and gave (setImage: pictures
//                 from the web),
//   SCHEME://...  an image from the app (addImageScheme: asset://UUID is
//                 a texture from the grid's asset servers).
//
// RmlUi keeps its interfaces (rendering, the system, fonts) process-wide,
// so there's one Gui at a time: the app's, made and torn down with it.
// Its surfaces must go before it does.

#include <RmlUi/Core/ObserverPtr.h>

#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_keycode.h>

#include <glm/glm.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace Rml
{
class Context;
class Element;
class ElementDocument;
class EventListener;
class FontEngineInterface;
} // namespace Rml

namespace viewer::gui
{

class Renderer;
class System;
class Surface;

// An image from the app (not a file): what it is this frame.
struct ExternalImage
{
    SDL_GPUTexture* texture = nullptr; // nothing yet: nothing drawn there
    bool linear = false;               // sampled as linear light (an sRGB texture)
    bool premultiplied = false;        // its colors already times its alpha
    bool bottomUp = false;             // its first row is the image's bottom
};
// A scheme's image (addImageScheme): the size it's laid out at when the
// page doesn't say (it may not be known yet: pages should give such
// images a size), and what it is, asked each frame it's drawn.
struct SchemeImage
{
    glm::ivec2 size{0};
    std::function<ExternalImage()> image;
};

// An image's pixels: RGBA8, premultiplied, sRGB-encoded, top row first.
struct Pixels
{
    glm::ivec2 size{0};
    std::vector<uint8_t> rgba;
};
// A PNG, JPEG or TGA file's pixels (from any thread); nothing if it can't
// be read.
std::optional<Pixels> decodeImage(std::span<const uint8_t> file);

class Gui
{
public:
    struct Options
    {
        // Where the documents, style sheets and images are.
        std::filesystem::path documents;
        // The window's image format (drawOver draws into it).
        SDL_GPUTextureFormat windowFormat = SDL_GPU_TEXTUREFORMAT_INVALID;
    };
    // Null if RmlUi or the GPU pipelines can't be set up.
    static std::unique_ptr<Gui> create(SDL_GPUDevice* device, const Options& options);
    ~Gui();

    Gui(const Gui&) = delete;
    Gui& operator=(const Gui&) = delete;

    const std::filesystem::path& documents() const { return documents_; }

    // A page `size` pixels (its image's), named (unique among them).
    std::unique_ptr<Surface> createSurface(const std::string& name, glm::ivec2 size);

    // A text field took the keyboard (true) or let it go: the app shows
    // one where there's none (VR), or starts the window's text input.
    void setKeyboard(std::function<void(bool)> keyboard);
    // Something that can be pressed (it shows the pointing hand: a key, a
    // tab, a row; not one that's off) was clicked on a page: the app
    // makes the click's sound.
    void setClick(std::function<void()> click) { click_ = std::move(click); }
    // Images named SCHEME://REST: `resolve` gets REST and says what the
    // image is (nothing: there's no such image).
    void addImageScheme(const std::string& scheme,
                        std::function<std::optional<SchemeImage>(std::string_view)> resolve);

    // The image image://NAME is (replacing one of that name; pages already
    // showing that one keep it until they load it again), or no longer is.
    // Pages should show one only once it's here (data-if): its size is
    // known from then, so it can be laid out (and fitted: cover, contain).
    void setImage(const std::string& name, Pixels pixels);
    void removeImage(const std::string& name);

    // Forgets the style sheets and templates read, so pages loaded after
    // this read them again (Surface::reload).
    void forgetStyles();

    // The theme the pages are in, by name: the class theme-NAME on every
    // page's body, which themes.rcss's .theme-NAME (theme.rcss's for
    // "classic") sets the palette for. Pages loaded later get it too.
    void setTheme(const std::string& name);

    // A surface's image over a window's image (`target`, `targetSize`
    // pixels) in `rect`: x, y, width, height, pixels.
    void drawOver(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* target, glm::uvec2 targetSize,
                  const Surface& surface, const glm::vec4& rect);

private:
    friend class Surface;
    Gui() = default;

    // Gives RmlUi, as fallback faces, the system fonts loaded since the
    // last call (text::SystemFonts: for the scripts asked for at the start,
    // and any world text found since).
    void addSystemFonts();

    std::filesystem::path documents_;
    size_t systemFonts_ = 0; // how many RmlUi has
    std::string theme_;      // setTheme's
    std::function<void()> click_;
    std::jthread fontFinder_; // finding them for the scripts (create)
    std::unique_ptr<System> system_;
    std::unique_ptr<Renderer> renderer_;
    // Shapes text (HarfBuzz), fallback fonts and emoji sequences too.
    std::unique_ptr<Rml::FontEngineInterface> fontEngine_;
    bool initialised_ = false;
};

class Surface
{
public:
    ~Surface();

    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;

    Rml::Context* context() const { return context_; }
    glm::ivec2 size() const { return size_; }
    // The page drawn by the last render(): premultiplied, sRGB-encoded
    // values (as the window's), RGBA8.
    SDL_GPUTexture* texture() const { return texture_; }

    // A document from the documents folder (a path in it), shown; null if
    // it can't be read. The surface keeps it until reload or destruction.
    Rml::ElementDocument* load(const std::string& path);
    // Reads the document (and, after Gui::forgetStyles, its style sheets)
    // again; returns the new one. The page's data models stay.
    Rml::ElementDocument* reload();
    Rml::ElementDocument* document() const { return document_; }
    // Another document from the documents folder, in the same context but
    // laid out on its own: changes to the page don't lay it out again, nor
    // its changes the page. It's drawn over the page (its body should have
    // a z-index, so focusing the page doesn't raise the page over it) and
    // starts hidden. Read again by reload(); null if it can't be read.
    Rml::ElementDocument* loadLayer(const std::string& path);
    // The layer loaded from `path` (as it is since the last reload), or null.
    Rml::ElementDocument* layer(const std::string& path) const;

    // Layout and animations: once a frame, before render().
    void update();
    // Into texture(), outside any render pass.
    void render(SDL_GPUCommandBuffer* commands);

    // The pointer (mouse, or a ray on the panel) in the page's pixels.
    // Pressed (the left button, a trigger) in something that scrolls and
    // moved, it drags it along, as a finger on a phone; a press that moves
    // that far clicks nothing. Not from a text field, a scroll bar, or
    // what follows the pointer itself (the map).
    void pointerMove(glm::vec2 pixel);
    void pointerLeave();
    // Buttons: 0 left (a trigger), 1 right, 2 middle.
    void pointerButton(int button, bool down);
    // Scrolling, in lines (positive: down, right).
    void scroll(glm::vec2 lines);
    // Typed text (UTF-8), and keys (Backspace, arrows, Enter, ...); true if
    // the page used them.
    bool text(std::string_view utf8);
    bool key(SDL_Keycode key, SDL_Keymod modifiers, bool down);
    // The pointer is over something on the page (not just its empty body).
    bool pointerOver() const;
    // The cursor what the pointer is over asks for (CSS names: "pointer",
    // "text", ...; empty: the usual one, or the pointer isn't on it).
    std::string cursor() const;
    // A text field has the keyboard.
    bool typing() const;

private:
    friend class Gui;
    Surface(Gui& gui, Rml::Context* context, glm::ivec2 size, SDL_GPUTexture* texture);

    Gui& gui_;
    Rml::Context* context_ = nullptr;
    glm::ivec2 size_{0};
    SDL_GPUTexture* texture_ = nullptr;
    std::string path_;
    Rml::ElementDocument* document_ = nullptr;
    // loadLayer's: path, document.
    std::vector<std::pair<std::string, Rml::ElementDocument*>> layers_;
    int modifiers_ = 0; // RmlUi's, from the last key
    // Hears the page's clicks (for setClick's sound).
    std::unique_ptr<Rml::EventListener> clicks_;
    // Where the pointer last was, and a press that may drag what scrolls:
    // what, where it went down and how far that was scrolled then, and
    // whether it's moved far enough to be dragging (no longer a click).
    glm::vec2 pointer_{0.0f};
    struct DragScroll
    {
        Rml::ObserverPtr<Rml::Element> target;
        glm::vec2 from{0.0f};
        glm::vec2 scrolledFrom{0.0f};
        bool dragging = false;
    };
    std::optional<DragScroll> dragScroll_;
    std::optional<DragScroll> dragScrollAt() const; // what a press now would drag
};

} // namespace viewer::gui
