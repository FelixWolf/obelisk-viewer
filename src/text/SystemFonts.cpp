#include "viewer/text/SystemFonts.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <dwrite.h>
#elif defined(__linux__)
#include <dlfcn.h>
#endif

namespace viewer::text
{

namespace
{

// A font file and its face in it.
struct Candidate
{
    std::filesystem::path path;
    int index = 0;
};

// At most this many of the system's suggestions are read for a character.
constexpr size_t kMaxCandidates = 4;
// Bigger files aren't fonts we'd want in memory.
constexpr std::uintmax_t kMaxFileSize = 128u << 20;

// What the system suggests for a character, best first.
class Lookup
{
public:
    virtual ~Lookup() = default;
    virtual std::vector<Candidate> candidates(char32_t codepoint) = 0;
};

#if defined(__linux__)

// fontconfig, loaded at run time (libfontconfig.so.1), its few calls
// declared here as its ABI has them.
class Fontconfig final : public Lookup
{
public:
    static std::unique_ptr<Lookup> open()
    {
        void* library = dlopen("libfontconfig.so.1", RTLD_NOW | RTLD_LOCAL);
        if(!library)
        {
            return nullptr;
        }
        std::unique_ptr<Fontconfig> fc(new Fontconfig());
        fc->library_ = library;
        const bool ok = fc->bind(fc->init_, "FcInit") &&
                        fc->bind(fc->patternCreate_, "FcPatternCreate") &&
                        fc->bind(fc->patternDestroy_, "FcPatternDestroy") &&
                        fc->bind(fc->charSetCreate_, "FcCharSetCreate") &&
                        fc->bind(fc->charSetDestroy_, "FcCharSetDestroy") &&
                        fc->bind(fc->charSetAddChar_, "FcCharSetAddChar") &&
                        fc->bind(fc->charSetHasChar_, "FcCharSetHasChar") &&
                        fc->bind(fc->patternAddCharSet_, "FcPatternAddCharSet") &&
                        fc->bind(fc->patternAddBool_, "FcPatternAddBool") &&
                        fc->bind(fc->configSubstitute_, "FcConfigSubstitute") &&
                        fc->bind(fc->defaultSubstitute_, "FcDefaultSubstitute") &&
                        fc->bind(fc->fontSort_, "FcFontSort") &&
                        fc->bind(fc->fontSetDestroy_, "FcFontSetDestroy") &&
                        fc->bind(fc->patternGetString_, "FcPatternGetString") &&
                        fc->bind(fc->patternGetInteger_, "FcPatternGetInteger") &&
                        fc->bind(fc->patternGetBool_, "FcPatternGetBool") &&
                        fc->bind(fc->patternGetCharSet_, "FcPatternGetCharSet");
        if(!ok || !fc->init_())
        {
            return nullptr;
        }
        return fc;
    }

    ~Fontconfig() override
    {
        if(library_)
        {
            dlclose(library_);
        }
    }

    std::vector<Candidate> candidates(char32_t codepoint) override
    {
        std::vector<Candidate> out;
        CharSet* charset = charSetCreate_();
        Pattern* pattern = patternCreate_();
        if(charset && pattern)
        {
            charSetAddChar_(charset, codepoint);
            patternAddCharSet_(pattern, "charset", charset);
            patternAddBool_(pattern, "scalable", 1);
            patternAddBool_(pattern, "outline", 1);
            configSubstitute_(nullptr, pattern, 0); // FcMatchPattern
            defaultSubstitute_(pattern);
            int result = 0;
            if(FontSet* set = fontSort_(nullptr, pattern, 1, nullptr, &result))
            {
                for(int i = 0; i < set->nfont && out.size() < kMaxCandidates; i++)
                {
                    Pattern* font = set->fonts[i];
                    CharSet* has = nullptr;
                    unsigned char* file = nullptr;
                    int index = 0;
                    int outline = 1;
                    if(patternGetCharSet_(font, "charset", 0, &has) != 0 ||
                       !charSetHasChar_(has, codepoint) ||
                       patternGetString_(font, "file", 0, &file) != 0 || !file)
                    {
                        continue;
                    }
                    if(patternGetBool_(font, "outline", 0, &outline) == 0 && !outline)
                    {
                        continue;
                    }
                    patternGetInteger_(font, "index", 0, &index);
                    // The high bits pick a variable font's named instance;
                    // its default instance is what's drawn.
                    out.push_back({std::filesystem::path(reinterpret_cast<const char*>(file)),
                                   index & 0xFFFF});
                }
                fontSetDestroy_(set);
            }
        }
        if(pattern)
        {
            patternDestroy_(pattern);
        }
        if(charset)
        {
            charSetDestroy_(charset);
        }
        return out;
    }

private:
    struct Pattern;
    struct CharSet;
    struct Config;
    struct FontSet
    {
        int nfont;
        int sfont;
        Pattern** fonts;
    };

    Fontconfig() = default;

    template <typename F>
    bool bind(F& function, const char* name)
    {
        function = reinterpret_cast<F>(dlsym(library_, name));
        return function != nullptr;
    }

    void* library_ = nullptr;
    int (*init_)() = nullptr;
    Pattern* (*patternCreate_)() = nullptr;
    void (*patternDestroy_)(Pattern*) = nullptr;
    CharSet* (*charSetCreate_)() = nullptr;
    void (*charSetDestroy_)(CharSet*) = nullptr;
    int (*charSetAddChar_)(CharSet*, unsigned int) = nullptr;
    int (*charSetHasChar_)(const CharSet*, unsigned int) = nullptr;
    int (*patternAddCharSet_)(Pattern*, const char*, const CharSet*) = nullptr;
    int (*patternAddBool_)(Pattern*, const char*, int) = nullptr;
    int (*configSubstitute_)(Config*, Pattern*, int) = nullptr;
    void (*defaultSubstitute_)(Pattern*) = nullptr;
    FontSet* (*fontSort_)(Config*, Pattern*, int, CharSet**, int*) = nullptr;
    void (*fontSetDestroy_)(FontSet*) = nullptr;
    int (*patternGetString_)(const Pattern*, const char*, int, unsigned char**) = nullptr;
    int (*patternGetInteger_)(const Pattern*, const char*, int, int*) = nullptr;
    int (*patternGetBool_)(const Pattern*, const char*, int, int*) = nullptr;
    int (*patternGetCharSet_)(const Pattern*, const char*, int, CharSet**) = nullptr;
};

std::unique_ptr<Lookup> openLookup()
{
    return Fontconfig::open();
}

#elif defined(_WIN32)

// A COM pointer, released when it goes.
template <typename T>
class Com
{
public:
    Com() = default;
    ~Com()
    {
        if(p_)
        {
            p_->Release();
        }
    }
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    T** put() { return &p_; }
    T* operator->() const { return p_; }
    T* get() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }

private:
    T* p_ = nullptr;
};

// DirectWrite's system font collection: a family's regular face, if it has
// the character, read from its file. Families Windows ships for each script
// first (Japanese before Chinese for shared characters, as the official
// viewer's fonts.xml has it), then any family.
class DirectWrite final : public Lookup
{
public:
    static std::unique_ptr<Lookup> open()
    {
        std::unique_ptr<DirectWrite> dw(new DirectWrite());
        if(FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                      reinterpret_cast<IUnknown**>(dw->factory_.put()))) ||
           FAILED(dw->factory_->GetSystemFontCollection(dw->collection_.put(), FALSE)))
        {
            return nullptr;
        }
        return dw;
    }

    std::vector<Candidate> candidates(char32_t codepoint) override
    {
        static constexpr const wchar_t* kPreferred[] = {
            L"Segoe UI",
            L"Segoe UI Symbol",
            L"Yu Gothic UI",
            L"Meiryo UI",
            L"Meiryo",
            L"MS Gothic",
            L"Malgun Gothic",
            L"Microsoft YaHei UI",
            L"Microsoft YaHei",
            L"Microsoft JhengHei UI",
            L"SimSun",
            L"Leelawadee UI",
            L"Nirmala UI",
            L"Ebrima",
            L"Gadugi",
            L"Myanmar Text",
            L"Khmer UI",
            L"Lao UI",
            L"Microsoft Himalaya",
            L"Mongolian Baiti",
            L"Segoe UI Historic",
            L"Cambria Math",
            L"Arial Unicode MS",
            L"Microsoft Sans Serif",
        };
        std::vector<Candidate> out;
        std::vector<UINT32> tried;
        const auto consider = [&](UINT32 family)
        {
            tried.push_back(family);
            if(std::optional<Candidate> c = fromFamily(family, codepoint))
            {
                out.push_back(std::move(*c));
            }
        };
        for(const wchar_t* name : kPreferred)
        {
            UINT32 index = 0;
            BOOL exists = FALSE;
            if(out.size() < kMaxCandidates &&
               SUCCEEDED(collection_->FindFamilyName(name, &index, &exists)) && exists)
            {
                consider(index);
            }
        }
        const UINT32 count = collection_->GetFontFamilyCount();
        for(UINT32 i = 0; i < count && out.size() < kMaxCandidates; i++)
        {
            if(std::find(tried.begin(), tried.end(), i) == tried.end())
            {
                consider(i);
            }
        }
        return out;
    }

private:
    DirectWrite() = default;

    std::optional<Candidate> fromFamily(UINT32 index, char32_t codepoint) const
    {
        Com<IDWriteFontFamily> family;
        Com<IDWriteFont> font;
        BOOL has = FALSE;
        if(FAILED(collection_->GetFontFamily(index, family.put())) ||
           FAILED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL,
                                               DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                               font.put())) ||
           FAILED(font->HasCharacter(codepoint, &has)) || !has)
        {
            return std::nullopt;
        }
        Com<IDWriteFontFace> face;
        UINT32 files = 0;
        if(FAILED(font->CreateFontFace(face.put())) || FAILED(face->GetFiles(&files, nullptr)) ||
           files != 1)
        {
            return std::nullopt;
        }
        Com<IDWriteFontFile> file;
        Com<IDWriteFontFileLoader> loader;
        Com<IDWriteLocalFontFileLoader> local;
        const void* key = nullptr;
        UINT32 keySize = 0;
        UINT32 length = 0;
        if(FAILED(face->GetFiles(&files, file.put())) ||
           FAILED(file->GetReferenceKey(&key, &keySize)) || FAILED(file->GetLoader(loader.put())) ||
           FAILED(loader->QueryInterface(__uuidof(IDWriteLocalFontFileLoader),
                                         reinterpret_cast<void**>(local.put()))) ||
           FAILED(local->GetFilePathLengthFromKey(key, keySize, &length)))
        {
            return std::nullopt; // not a file on disk
        }
        std::wstring path(static_cast<size_t>(length) + 1, L'\0');
        if(FAILED(local->GetFilePathFromKey(key, keySize, path.data(), length + 1)))
        {
            return std::nullopt;
        }
        path.resize(length);
        return Candidate{std::filesystem::path(path), static_cast<int>(face->GetIndex())};
    }

    Com<IDWriteFactory> factory_;
    Com<IDWriteFontCollection> collection_;
};

std::unique_ptr<Lookup> openLookup()
{
    return DirectWrite::open();
}

#else

std::unique_ptr<Lookup> openLookup()
{
    return nullptr;
}

#endif

// Blanks a font may rightly draw nothing for.
bool isBlank(char32_t c)
{
    return c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x205F || c == 0x3000;
}

// Whether `font` draws `codepoint` (some fonts map characters to glyphs
// that only a bitmap or a color table other than COLR v0 draws, which
// Font can't).
bool draws(const Font& font, char32_t codepoint)
{
    const int glyph = font.glyphIndex(codepoint);
    return glyph != 0 && (font.hasOutline(glyph) || font.hasColor(glyph) || isBlank(codepoint));
}

std::shared_ptr<const Font> readFont(const Candidate& candidate)
{
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(candidate.path, error);
    if(error || size == 0 || size > kMaxFileSize)
    {
        return nullptr;
    }
    std::ifstream in(candidate.path, std::ios::binary);
    std::vector<uint8_t> data(static_cast<size_t>(size));
    if(!in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size)))
    {
        return nullptr;
    }
    return Font::load(std::move(data), candidate.index);
}

} // namespace

struct SystemFonts::Impl
{
    mutable std::mutex mutex;
    std::vector<std::shared_ptr<const Font>> fonts;  // that drew something asked for
    std::unordered_map<char32_t, const Font*> found; // null: none has it
    // Every file read, by path and face (null: not a font we read).
    std::map<std::pair<std::filesystem::path::string_type, int>, std::shared_ptr<const Font>> files;
    std::unique_ptr<Lookup> lookup;
    bool opened = false;
};

SystemFonts::SystemFonts() : impl_(std::make_unique<Impl>()) {}

SystemFonts::~SystemFonts() = default;

SystemFonts& SystemFonts::instance()
{
    // Never destroyed: fonts it gave out stay valid to the very end.
    static SystemFonts* fonts = new SystemFonts();
    return *fonts;
}

const Font* SystemFonts::find(char32_t codepoint)
{
    Impl& s = *impl_;
    const std::lock_guard lock(s.mutex);
    if(const auto it = s.found.find(codepoint); it != s.found.end())
    {
        return it->second;
    }
    const Font* result = nullptr;
    for(const auto& font : s.fonts)
    {
        if(draws(*font, codepoint))
        {
            result = font.get();
            break;
        }
    }
    if(!result)
    {
        if(!s.opened)
        {
            s.opened = true;
            s.lookup = openLookup();
        }
        if(s.lookup)
        {
            for(const Candidate& candidate : s.lookup->candidates(codepoint))
            {
                const auto key = std::make_pair(candidate.path.native(), candidate.index);
                auto it = s.files.find(key);
                if(it == s.files.end())
                {
                    it = s.files.emplace(key, readFont(candidate)).first;
                }
                const std::shared_ptr<const Font>& font = it->second;
                if(font && draws(*font, codepoint))
                {
                    if(std::find(s.fonts.begin(), s.fonts.end(), font) == s.fonts.end())
                    {
                        s.fonts.push_back(font);
                    }
                    result = font.get();
                    break;
                }
            }
        }
    }
    s.found.emplace(codepoint, result);
    return result;
}

std::vector<std::shared_ptr<const Font>> SystemFonts::loaded() const
{
    const std::lock_guard lock(impl_->mutex);
    return impl_->fonts;
}

size_t SystemFonts::loadedCount() const
{
    const std::lock_guard lock(impl_->mutex);
    return impl_->fonts.size();
}

} // namespace viewer::text
