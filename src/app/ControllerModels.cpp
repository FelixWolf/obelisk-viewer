#include "ControllerModels.hpp"

#include "viewer/core/Log.hpp"
#include "viewer/llsd/Serialization.hpp"

#define TINYGLTF_IMPLEMENTATION
#define TINYGLTF_NO_STB_IMAGE
#define TINYGLTF_NO_STB_IMAGE_WRITE
#define TINYGLTF_NO_EXTERNAL_IMAGE
#define TINYGLTF_NO_FS
#include <tiny_gltf.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <charconv>
#include <cstring>
#include <format>
#include <fstream>
#include <map>

namespace viewer
{

namespace
{

namespace fs = std::filesystem;

// OpenXR's (and glTF's, and OpenVR's) axes to ours: +X right, +Y up, -Z
// forward to +X forward, +Y left, +Z up. A rotation (windings kept).
const glm::mat4 kToOurs(glm::vec4(0.0f, -1.0f, 0.0f, 0.0f), glm::vec4(0.0f, 0.0f, 1.0f, 0.0f),
                        glm::vec4(-1.0f, 0.0f, 0.0f, 0.0f), glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));

std::optional<std::vector<uint8_t>> readFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if(!in)
    {
        return std::nullopt;
    }
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

// Moves a part's vertices by `m` (into the grip's space, our axes).
void place(ControllerPart& part, const glm::mat4& m)
{
    const glm::mat3 normals = glm::transpose(glm::inverse(glm::mat3(m)));
    for(render::ObjectVertex& v : part.vertices)
    {
        v.position = glm::vec3(m * glm::vec4(v.position, 1.0f));
        v.normal = glm::normalize(normals * v.normal);
    }
}

// --- glTF ---------------------------------------------------------------------

// tinygltf's images, decoded by the viewer's own stb.
bool decodeGltfImage(tinygltf::Image* image, int, std::string* err, std::string*, int, int,
                     const unsigned char* bytes, int size, void*)
{
    auto pixels = gui::decodeImage(std::span(bytes, static_cast<size_t>(size)));
    if(!pixels)
    {
        if(err)
        {
            *err = "an image that can't be read";
        }
        return false;
    }
    image->width = pixels->size.x;
    image->height = pixels->size.y;
    image->component = 4;
    image->bits = 8;
    image->pixel_type = TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE;
    image->image = std::move(pixels->rgba);
    return true;
}

glm::mat4 nodeMatrix(const tinygltf::Node& node)
{
    if(node.matrix.size() == 16)
    {
        glm::mat4 m(1.0f);
        for(int i = 0; i < 16; i++)
        {
            glm::value_ptr(m)[i] = static_cast<float>(node.matrix[static_cast<size_t>(i)]);
        }
        return m;
    }
    glm::mat4 m(1.0f);
    if(node.translation.size() == 3)
    {
        m = glm::translate(m, glm::vec3(static_cast<float>(node.translation[0]),
                                        static_cast<float>(node.translation[1]),
                                        static_cast<float>(node.translation[2])));
    }
    if(node.rotation.size() == 4)
    {
        // glTF's quaternions are x, y, z, w.
        m *= glm::mat4_cast(
            glm::quat(static_cast<float>(node.rotation[3]), static_cast<float>(node.rotation[0]),
                      static_cast<float>(node.rotation[1]), static_cast<float>(node.rotation[2])));
    }
    if(node.scale.size() == 3)
    {
        m = glm::scale(m, glm::vec3(static_cast<float>(node.scale[0]),
                                    static_cast<float>(node.scale[1]),
                                    static_cast<float>(node.scale[2])));
    }
    return m;
}

// An accessor's element `i`, component `c`, as a float (normalized integers
// scaled to 0..1).
float element(const tinygltf::Model& model, const tinygltf::Accessor& a, size_t i, int c)
{
    const tinygltf::BufferView& view = model.bufferViews[static_cast<size_t>(a.bufferView)];
    const tinygltf::Buffer& buffer = model.buffers[static_cast<size_t>(view.buffer)];
    const size_t componentSize = static_cast<size_t>(
        tinygltf::GetComponentSizeInBytes(static_cast<uint32_t>(a.componentType)));
    const size_t stride = static_cast<size_t>(a.ByteStride(view)) > 0
                              ? static_cast<size_t>(a.ByteStride(view))
                              : componentSize;
    const size_t at =
        view.byteOffset + a.byteOffset + i * stride + static_cast<size_t>(c) * componentSize;
    if(at + componentSize > buffer.data.size())
    {
        return 0.0f;
    }
    const uint8_t* p = buffer.data.data() + at;
    switch(a.componentType)
    {
    case TINYGLTF_COMPONENT_TYPE_FLOAT:
    {
        float f = 0.0f;
        std::memcpy(&f, p, sizeof(f));
        return f;
    }
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
        return static_cast<float>(*p) / 255.0f;
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT:
    {
        uint16_t u = 0;
        std::memcpy(&u, p, sizeof(u));
        return static_cast<float>(u) / 65535.0f;
    }
    default:
        return 0.0f;
    }
}

uint32_t index(const tinygltf::Model& model, const tinygltf::Accessor& a, size_t i)
{
    const tinygltf::BufferView& view = model.bufferViews[static_cast<size_t>(a.bufferView)];
    const tinygltf::Buffer& buffer = model.buffers[static_cast<size_t>(view.buffer)];
    const size_t size = static_cast<size_t>(
        tinygltf::GetComponentSizeInBytes(static_cast<uint32_t>(a.componentType)));
    const size_t stride = static_cast<size_t>(a.ByteStride(view)) > 0
                              ? static_cast<size_t>(a.ByteStride(view))
                              : size;
    const size_t at = view.byteOffset + a.byteOffset + i * stride;
    if(at + size > buffer.data.size())
    {
        return 0;
    }
    const uint8_t* p = buffer.data.data() + at;
    if(size == 1)
    {
        return *p;
    }
    if(size == 2)
    {
        uint16_t u = 0;
        std::memcpy(&u, p, sizeof(u));
        return u;
    }
    uint32_t u = 0;
    std::memcpy(&u, p, sizeof(u));
    return u;
}

// The glTF images already among `out`'s pictures and surface maps (by
// image: their index there, -1 unreadable).
struct Seen
{
    std::map<int, int> pictures;
    std::map<int, int> surfaces;
};

// The glTF image's picture among `out`'s (added the first time); -1 if it
// can't be read.
int pictureOf(const tinygltf::Model& model, int source, LoadedController& out, Seen& added)
{
    if(const auto it = added.pictures.find(source); it != added.pictures.end())
    {
        return it->second;
    }
    const tinygltf::Image& image = model.images[static_cast<size_t>(source)];
    int at = -1;
    if(!image.image.empty() && image.component == 4)
    {
        out.pictures.push_back(gui::Pixels{glm::ivec2(image.width, image.height), image.image});
        at = static_cast<int>(out.pictures.size()) - 1;
    }
    added.pictures.emplace(source, at);
    return at;
}

// Its metallic-roughness map among `out`'s surface maps (G rough, B metal;
// R, glTF's occlusion if packed in, made 1: not used).
int surfaceOf(const tinygltf::Model& model, int source, LoadedController& out, Seen& added)
{
    if(const auto it = added.surfaces.find(source); it != added.surfaces.end())
    {
        return it->second;
    }
    const tinygltf::Image& image = model.images[static_cast<size_t>(source)];
    int at = -1;
    if(!image.image.empty() && image.component == 4)
    {
        gui::Pixels map{glm::ivec2(image.width, image.height), image.image};
        for(size_t i = 0; i + 3 < map.rgba.size(); i += 4)
        {
            map.rgba[i] = 255;
            map.rgba[i + 3] = 255;
        }
        out.surfaces.push_back(std::move(map));
        at = static_cast<int>(out.surfaces.size()) - 1;
    }
    added.surfaces.emplace(source, at);
    return at;
}

void addPrimitive(const tinygltf::Model& model, const tinygltf::Primitive& primitive,
                  const glm::mat4& transform, LoadedController& out, Seen& added)
{
    if(primitive.mode != TINYGLTF_MODE_TRIANGLES && primitive.mode != -1)
    {
        return;
    }
    const auto attribute = [&](const char* name) -> const tinygltf::Accessor*
    {
        const auto it = primitive.attributes.find(name);
        if(it == primitive.attributes.end() || it->second < 0 ||
           static_cast<size_t>(it->second) >= model.accessors.size())
        {
            return nullptr;
        }
        const tinygltf::Accessor& a = model.accessors[static_cast<size_t>(it->second)];
        return a.bufferView >= 0 ? &a : nullptr;
    };
    const tinygltf::Accessor* positions = attribute("POSITION");
    if(!positions)
    {
        return;
    }
    const tinygltf::Accessor* normals = attribute("NORMAL");
    const tinygltf::Accessor* uvs = attribute("TEXCOORD_0");
    ControllerPart part;
    part.vertices.resize(positions->count);
    for(size_t i = 0; i < positions->count; i++)
    {
        render::ObjectVertex& v = part.vertices[i];
        v.position = glm::vec3(element(model, *positions, i, 0), element(model, *positions, i, 1),
                               element(model, *positions, i, 2));
        if(normals && i < normals->count)
        {
            v.normal = glm::vec3(element(model, *normals, i, 0), element(model, *normals, i, 1),
                                 element(model, *normals, i, 2));
        }
        if(uvs && i < uvs->count)
        {
            v.uv = glm::vec2(element(model, *uvs, i, 0), element(model, *uvs, i, 1));
        }
    }
    if(primitive.indices >= 0 && static_cast<size_t>(primitive.indices) < model.accessors.size())
    {
        const tinygltf::Accessor& a = model.accessors[static_cast<size_t>(primitive.indices)];
        for(size_t i = 0; a.bufferView >= 0 && i < a.count; i++)
        {
            part.indices.push_back(index(model, a, i));
        }
    }
    else
    {
        for(uint32_t i = 0; i < positions->count; i++)
        {
            part.indices.push_back(i);
        }
    }
    std::erase_if(part.indices, [&](uint32_t i) { return i >= part.vertices.size(); });
    part.indices.resize(part.indices.size() / 3 * 3);
    // Its material's base color and picture.
    if(primitive.material >= 0 && static_cast<size_t>(primitive.material) < model.materials.size())
    {
        const auto& pbr =
            model.materials[static_cast<size_t>(primitive.material)].pbrMetallicRoughness;
        if(pbr.baseColorFactor.size() == 4)
        {
            part.color = glm::vec4(static_cast<float>(pbr.baseColorFactor[0]),
                                   static_cast<float>(pbr.baseColorFactor[1]),
                                   static_cast<float>(pbr.baseColorFactor[2]),
                                   static_cast<float>(pbr.baseColorFactor[3]));
        }
        // (An image by a texture's index; -1: none.)
        const auto imageOf = [&](int t)
        {
            if(t < 0 || static_cast<size_t>(t) >= model.textures.size())
            {
                return -1;
            }
            const int source = model.textures[static_cast<size_t>(t)].source;
            return source >= 0 && static_cast<size_t>(source) < model.images.size() ? source : -1;
        };
        if(const int source = imageOf(pbr.baseColorTexture.index); source >= 0)
        {
            part.picture = pictureOf(model, source, out, added);
        }
        part.roughness = static_cast<float>(pbr.roughnessFactor);
        part.metallic = static_cast<float>(pbr.metallicFactor);
        if(const int source = imageOf(pbr.metallicRoughnessTexture.index); source >= 0)
        {
            part.surface = surfaceOf(model, source, out, added);
        }
    }
    place(part, kToOurs * transform);
    if(!part.indices.empty())
    {
        out.parts.push_back(std::move(part));
    }
}

void addNode(const tinygltf::Model& model, int n, const glm::mat4& parent, LoadedController& out,
             Seen& added, int depth)
{
    if(n < 0 || static_cast<size_t>(n) >= model.nodes.size() || depth > 32)
    {
        return;
    }
    const tinygltf::Node& node = model.nodes[static_cast<size_t>(n)];
    const glm::mat4 m = parent * nodeMatrix(node);
    if(node.mesh >= 0 && static_cast<size_t>(node.mesh) < model.meshes.size())
    {
        for(const tinygltf::Primitive& p : model.meshes[static_cast<size_t>(node.mesh)].primitives)
        {
            addPrimitive(model, p, m, out, added);
        }
    }
    for(const int child : node.children)
    {
        addNode(model, child, m, out, added, depth + 1);
    }
}

// --- SteamVR's render models --------------------------------------------------

std::string_view trim(std::string_view s)
{
    while(!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r'))
    {
        s.remove_prefix(1);
    }
    while(!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
    {
        s.remove_suffix(1);
    }
    return s;
}

std::vector<std::string_view> words(std::string_view s)
{
    std::vector<std::string_view> out;
    while(true)
    {
        s = trim(s);
        if(s.empty())
        {
            return out;
        }
        const size_t gap = s.find_first_of(" \t");
        out.push_back(s.substr(0, gap));
        if(gap == std::string_view::npos)
        {
            return out;
        }
        s = s.substr(gap);
    }
}

float number(std::string_view s)
{
    float f = 0.0f;
    std::from_chars(s.data(), s.data() + s.size(), f);
    return f;
}

// A material's color and picture file (MTL: Kd, map_Kd), and how much it
// shines and where (Ks, map_Ks).
struct Material
{
    glm::vec4 color{1.0f};
    std::string picture;
    std::optional<glm::vec3> specular;
    std::string specularPicture;
};

// How rough a surface is that shines this much (a specular color's, 0..1):
// a third or so of the light back is about polished plastic.
float roughnessOf(float specular)
{
    return std::clamp(1.0f - 0.6f * specular, 0.0f, 1.0f);
}

std::map<std::string, Material> parseMtl(std::string_view text)
{
    std::map<std::string, Material> out;
    Material* current = nullptr;
    while(!text.empty())
    {
        const size_t end = text.find('\n');
        const std::string_view line = trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        const auto w = words(line);
        if(w.empty())
        {
            continue;
        }
        if(w[0] == "newmtl" && w.size() > 1)
        {
            current = &out[std::string(w[1])];
        }
        else if(current && w[0] == "Kd" && w.size() >= 4)
        {
            current->color = glm::vec4(number(w[1]), number(w[2]), number(w[3]), 1.0f);
        }
        else if(current && w[0] == "map_Kd" && w.size() >= 2)
        {
            current->picture = std::string(w.back());
        }
        else if(current && w[0] == "Ks" && w.size() >= 4)
        {
            current->specular = glm::vec3(number(w[1]), number(w[2]), number(w[3]));
        }
        else if(current && w[0] == "map_Ks" && w.size() >= 2)
        {
            current->specularPicture = std::string(w.back());
        }
    }
    return out;
}

} // namespace

std::vector<ObjGroup> parseObj(std::string_view text)
{
    std::vector<glm::vec3> positions;
    std::vector<glm::vec2> uvs;
    std::vector<glm::vec3> normals;
    std::vector<ObjGroup> groups;
    // The vertex for each "v/vt/vn" seen in the group being filled.
    std::map<std::tuple<int, int, int>, uint32_t> seen;
    auto group = [&]() -> ObjGroup&
    {
        if(groups.empty())
        {
            groups.emplace_back();
        }
        return groups.back();
    };
    // An OBJ index (1-based, or negative from the end) into a list of n.
    auto resolve = [](std::string_view s, size_t n) -> int
    {
        if(s.empty())
        {
            return -1;
        }
        int i = 0;
        std::from_chars(s.data(), s.data() + s.size(), i);
        const int at = i < 0 ? static_cast<int>(n) + i : i - 1;
        return at >= 0 && static_cast<size_t>(at) < n ? at : -1;
    };
    while(!text.empty())
    {
        const size_t end = text.find('\n');
        const std::string_view line = trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        const auto w = words(line);
        if(w.empty())
        {
            continue;
        }
        if(w[0] == "v" && w.size() >= 4)
        {
            positions.emplace_back(number(w[1]), number(w[2]), number(w[3]));
        }
        else if(w[0] == "vt" && w.size() >= 3)
        {
            uvs.emplace_back(number(w[1]), 1.0f - number(w[2]));
        }
        else if(w[0] == "vn" && w.size() >= 4)
        {
            normals.emplace_back(number(w[1]), number(w[2]), number(w[3]));
        }
        else if(w[0] == "usemtl" && w.size() >= 2)
        {
            groups.push_back(ObjGroup{std::string(w[1]), {}, {}});
            seen.clear();
        }
        else if(w[0] == "f" && w.size() >= 4)
        {
            ObjGroup& g = group();
            std::vector<uint32_t> corners;
            for(size_t k = 1; k < w.size(); k++)
            {
                const std::string_view c = w[k];
                const size_t a = c.find('/');
                const size_t b = a == std::string_view::npos ? a : c.find('/', a + 1);
                const int p = resolve(c.substr(0, a), positions.size());
                const int t = a == std::string_view::npos
                                  ? -1
                                  : resolve(c.substr(a + 1, b == std::string_view::npos
                                                                ? std::string_view::npos
                                                                : b - a - 1),
                                            uvs.size());
                const int n =
                    b == std::string_view::npos ? -1 : resolve(c.substr(b + 1), normals.size());
                if(p < 0)
                {
                    corners.clear();
                    break;
                }
                const auto key = std::tuple(p, t, n);
                auto it = seen.find(key);
                if(it == seen.end())
                {
                    render::ObjectVertex v;
                    v.position = positions[static_cast<size_t>(p)];
                    if(t >= 0)
                    {
                        v.uv = uvs[static_cast<size_t>(t)];
                    }
                    if(n >= 0)
                    {
                        v.normal = normals[static_cast<size_t>(n)];
                    }
                    it = seen.emplace(key, static_cast<uint32_t>(g.vertices.size())).first;
                    g.vertices.push_back(v);
                }
                corners.push_back(it->second);
            }
            // A polygon: fanned into triangles.
            for(size_t k = 1; k + 1 < corners.size(); k++)
            {
                g.indices.insert(g.indices.end(), {corners[0], corners[k], corners[k + 1]});
            }
        }
    }
    std::erase_if(groups, [](const ObjGroup& g) { return g.indices.empty(); });
    return groups;
}

glm::mat4 steamVrComponent(const glm::vec3& origin, const glm::vec3& degrees)
{
    const glm::vec3 r = glm::radians(degrees);
    // About X first, then Y, then Z.
    const glm::mat4 rotation = glm::rotate(glm::mat4(1.0f), r.z, glm::vec3(0.0f, 0.0f, 1.0f)) *
                               glm::rotate(glm::mat4(1.0f), r.y, glm::vec3(0.0f, 1.0f, 0.0f)) *
                               glm::rotate(glm::mat4(1.0f), r.x, glm::vec3(1.0f, 0.0f, 0.0f));
    return glm::translate(glm::mat4(1.0f), origin) * rotation;
}

std::optional<LoadedController> loadGltfController(std::span<const uint8_t> file)
{
    tinygltf::TinyGLTF loader;
    loader.SetImageLoader(decodeGltfImage, nullptr);
    tinygltf::Model model;
    std::string error;
    std::string warning;
    const bool binary = file.size() >= 4 && std::memcmp(file.data(), "glTF", 4) == 0;
    const bool ok = binary ? loader.LoadBinaryFromMemory(&model, &error, &warning, file.data(),
                                                         static_cast<unsigned int>(file.size()))
                           : loader.LoadASCIIFromString(&model, &error, &warning,
                                                        reinterpret_cast<const char*>(file.data()),
                                                        static_cast<unsigned int>(file.size()), "");
    if(!ok)
    {
        log::warn("controller model: the glTF can't be read: {}", error);
        return std::nullopt;
    }
    LoadedController out;
    Seen added;
    const int scene = model.defaultScene >= 0 ? model.defaultScene : 0;
    if(static_cast<size_t>(scene) < model.scenes.size())
    {
        for(const int n : model.scenes[static_cast<size_t>(scene)].nodes)
        {
            addNode(model, n, glm::mat4(1.0f), out, added, 0);
        }
    }
    if(out.parts.empty())
    {
        return std::nullopt;
    }
    return out;
}

std::optional<LoadedController> loadSteamVrController(const fs::path& folder)
{
    const auto json = readFile(folder / (folder.filename().string() + ".json"));
    if(!json)
    {
        return std::nullopt;
    }
    const auto doc =
        llsd::fromJson(std::string_view(reinterpret_cast<const char*>(json->data()), json->size()));
    if(!doc || !(*doc)["components"].isMap())
    {
        log::warn("controller model: {} can't be read", folder.string());
        return std::nullopt;
    }
    const llsd::Value& components = (*doc)["components"];
    const auto local = [](const llsd::Value& c)
    {
        const llsd::Value& l = c["component_local"];
        const auto vec = [](const llsd::Value& v)
        {
            return glm::vec3(static_cast<float>(v[0].asReal()), static_cast<float>(v[1].asReal()),
                             static_cast<float>(v[2].asReal()));
        };
        return l.isMap() ? steamVrComponent(vec(l["origin"]), vec(l["rotate_xyz"]))
                         : glm::mat4(1.0f);
    };
    // Where the grip is (OpenXR's grip pose), in the model's space.
    glm::mat4 grip(1.0f);
    if(components["openxr_grip"].isMap())
    {
        grip = local(components["openxr_grip"]);
    }
    else if(components["handgrip"].isMap())
    {
        grip = local(components["handgrip"]);
    }
    const glm::mat4 toGrip = kToOurs * glm::inverse(grip);
    LoadedController out;
    std::map<std::string, int> pictures; // by file: of out.pictures, -1: unreadable
    std::map<std::string, int> surfaces; // by file and Ks: of out.surfaces
    const auto* map = components.get<llsd::Map>();
    if(!map)
    {
        return std::nullopt;
    }
    for(const auto& [name, component] : *map)
    {
        const std::string file = component["filename"].asString();
        // Only what shows at rest (not a touch's or a scroll's).
        const llsd::Value& visibility = component["visibility"];
        if(file.empty() || (visibility.isMap() && !visibility["default"].isUndefined() &&
                            !visibility["default"].asBoolean()))
        {
            continue;
        }
        const auto obj = readFile(folder / file);
        if(!obj)
        {
            continue;
        }
        const std::string_view objText(reinterpret_cast<const char*>(obj->data()), obj->size());
        // Its materials (the mtllib beside it).
        std::map<std::string, Material> materials;
        {
            size_t at = objText.find("mtllib ");
            if(at != std::string_view::npos)
            {
                const size_t end = objText.find('\n', at);
                const std::string lib(trim(objText.substr(at + 7, end - at - 7)));
                if(const auto mtl = readFile(folder / lib))
                {
                    materials = parseMtl(
                        std::string_view(reinterpret_cast<const char*>(mtl->data()), mtl->size()));
                }
            }
        }
        for(ObjGroup& g : parseObj(objText))
        {
            ControllerPart part;
            part.vertices = std::move(g.vertices);
            part.indices = std::move(g.indices);
            if(const auto m = materials.find(g.material); m != materials.end())
            {
                part.color = m->second.color;
                if(!m->second.picture.empty())
                {
                    auto it = pictures.find(m->second.picture);
                    if(it == pictures.end())
                    {
                        const auto bytes = readFile(folder / m->second.picture);
                        auto pixels = bytes ? gui::decodeImage(*bytes) : std::nullopt;
                        int at = -1;
                        if(pixels)
                        {
                            out.pictures.push_back(std::move(*pixels));
                            at = static_cast<int>(out.pictures.size()) - 1;
                        }
                        it = pictures.emplace(m->second.picture, at).first;
                    }
                    part.picture = it->second;
                    if(part.picture >= 0)
                    {
                        part.color = glm::vec4(1.0f); // the picture's colors as they are
                    }
                }
                // How it shines: by its map (as rough as each texel's
                // specular), else its color's; not metal.
                const glm::vec3 ks = m->second.specular.value_or(glm::vec3(0.5f));
                const float shine = (ks.r + ks.g + ks.b) / 3.0f;
                part.metallic = 0.0f;
                part.roughness = roughnessOf(shine);
                if(!m->second.specularPicture.empty())
                {
                    const std::string key = std::format("{} {}", m->second.specularPicture, shine);
                    auto it = surfaces.find(key);
                    if(it == surfaces.end())
                    {
                        const auto bytes = readFile(folder / m->second.specularPicture);
                        auto pixels = bytes ? gui::decodeImage(*bytes) : std::nullopt;
                        int at = -1;
                        if(pixels)
                        {
                            for(size_t i = 0; i + 3 < pixels->rgba.size(); i += 4)
                            {
                                const float texel =
                                    static_cast<float>(pixels->rgba[i] + pixels->rgba[i + 1] +
                                                       pixels->rgba[i + 2]) /
                                    (3.0f * 255.0f);
                                pixels->rgba[i] = 255;
                                pixels->rgba[i + 1] = static_cast<uint8_t>(
                                    std::lround(roughnessOf(texel * shine) * 255.0f));
                                pixels->rgba[i + 2] = 0;
                                pixels->rgba[i + 3] = 255;
                            }
                            out.surfaces.push_back(std::move(*pixels));
                            at = static_cast<int>(out.surfaces.size()) - 1;
                        }
                        it = surfaces.emplace(key, at).first;
                    }
                    part.surface = it->second;
                    if(part.surface >= 0)
                    {
                        part.roughness = 1.0f; // the map's
                    }
                }
            }
            place(part, toGrip);
            out.parts.push_back(std::move(part));
        }
    }
    if(out.parts.empty())
    {
        return std::nullopt;
    }
    return out;
}

std::string steamVrModelName(std::string_view profile, int hand)
{
    const std::string side = hand == 0 ? "left" : "right";
    if(profile == "/interaction_profiles/valve/index_controller")
    {
        return "valve_controller_knu_1_0_" + side;
    }
    if(profile == "/interaction_profiles/htc/vive_controller")
    {
        return "vr_controller_vive_1_5";
    }
    if(profile == "/interaction_profiles/htc/vive_focus3_controller")
    {
        return "vive_focus3_controller_" + side;
    }
    if(profile == "/interaction_profiles/oculus/touch_controller")
    {
        return "oculus_quest2_controller_" + side;
    }
    if(profile == "/interaction_profiles/meta/touch_pro_controller" ||
       profile == "/interaction_profiles/facebook/touch_controller_pro")
    {
        return "oculus_quest_pro_controller_" + side;
    }
    if(profile == "/interaction_profiles/meta/touch_plus_controller")
    {
        return "oculus_quest_plus_controller_" + side;
    }
    if(profile == "/interaction_profiles/meta/touch_controller_rift_cv1")
    {
        return "oculus_cv1_controller_" + side;
    }
    if(profile == "/interaction_profiles/meta/touch_controller_quest_1_rift_s")
    {
        return "oculus_rifts_controller_" + side;
    }
    if(profile == "/interaction_profiles/bytedance/pico4_controller")
    {
        return "pico_4_controller_" + side;
    }
    if(profile == "/interaction_profiles/bytedance/pico4s_controller")
    {
        return "pico_4_ultra_controller_" + side;
    }
    return {};
}

} // namespace viewer
