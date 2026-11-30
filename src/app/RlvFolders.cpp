#include "RlvFolders.hpp"

#include "Rlv.hpp"

#include <algorithm>

namespace viewer::rlv
{

namespace
{

bool wearable(const inventory::Item& item)
{
    return item.type == inventory::kObject || item.type == inventory::kClothingAsset ||
           item.type == inventory::kBodyPartAsset;
}

// Folders by name, for a stable order (the model's isn't).
std::vector<const inventory::Folder*> sortedFolders(const inventory::Model& model,
                                                    const Uuid& folder)
{
    std::vector<const inventory::Folder*> folders = model.folders(folder);
    std::ranges::sort(folders, [](const inventory::Folder* a, const inventory::Folder* b)
                      { return lowerCase(a->name) < lowerCase(b->name); });
    return folders;
}

const inventory::Folder* findPathIn(const inventory::Model& model, const Uuid& folder,
                                    std::string_view path)
{
    if(path.empty())
    {
        return model.folder(folder);
    }
    // The longest name that matches the start of the path, up to a slash or
    // its end, first.
    const inventory::Folder* best = nullptr;
    size_t bestLength = 0;
    for(const inventory::Folder* child : model.folders(folder))
    {
        if(hidden(*child) || child->name.size() > path.size() || child->name.size() <= bestLength)
        {
            continue;
        }
        const size_t n = child->name.size();
        if((n == path.size() || path[n] == '/') &&
           equalsIgnoringCase(child->name, path.substr(0, n)))
        {
            best = child;
            bestLength = n;
        }
    }
    if(!best)
    {
        return nullptr;
    }
    if(bestLength == path.size())
    {
        return best;
    }
    if(const inventory::Folder* found = findPathIn(model, best->id, path.substr(bestLength + 1)))
    {
        return found;
    }
    // Shorter names that also match.
    for(const inventory::Folder* child : model.folders(folder))
    {
        const size_t n = child->name.size();
        if(child == best || hidden(*child) || n >= bestLength || path[n] != '/' ||
           !equalsIgnoringCase(child->name, path.substr(0, n)))
        {
            continue;
        }
        if(const inventory::Folder* found = findPathIn(model, child->id, path.substr(n + 1)))
        {
            return found;
        }
    }
    return nullptr;
}

// What's to wear in a folder (`worn` of `total`), and under it.
struct Count
{
    int total = 0;
    int worn = 0;
};

Count countIn(const inventory::Model& model, const Uuid& folder,
              const std::function<bool(const Uuid&)>& worn)
{
    Count c;
    for(const inventory::Item* item : wearableItems(model, folder))
    {
        c.total++;
        if(worn(item->id))
        {
            c.worn++;
        }
    }
    return c;
}

void countUnder(const inventory::Model& model, const Uuid& folder,
                const std::function<bool(const Uuid&)>& worn, Count& c)
{
    for(const inventory::Folder* child : visibleFolders(model, folder))
    {
        const Count here = countIn(model, child->id, worn);
        c.total += here.total;
        c.worn += here.worn;
        countUnder(model, child->id, worn, c);
    }
}

char digit(const Count& c)
{
    if(c.total == 0)
    {
        return '0';
    }
    if(c.worn == 0)
    {
        return '1';
    }
    return c.worn == c.total ? '3' : '2';
}

std::string wornDigits(const inventory::Model& model, const Uuid& folder,
                       const std::function<bool(const Uuid&)>& worn)
{
    Count under;
    countUnder(model, folder, worn, under);
    return std::string{digit(countIn(model, folder, worn)), digit(under)};
}

void search(const inventory::Model& model, const Uuid& folder, const std::string& path,
            const std::vector<std::string>& terms, bool all, std::vector<std::string>& found)
{
    for(const inventory::Folder* child : sortedFolders(model, folder))
    {
        if(!all && !found.empty())
        {
            return;
        }
        if(hidden(*child) || child->name.starts_with('~'))
        {
            continue;
        }
        const std::string childPath = path.empty() ? child->name : path + "/" + child->name;
        const bool matches = std::ranges::all_of(terms, [&](const std::string& t)
                                                 { return containsIgnoringCase(child->name, t); });
        if(matches)
        {
            found.push_back(childPath);
            if(!all)
            {
                return;
            }
        }
        search(model, child->id, childPath, terms, all, found);
    }
}

} // namespace

bool hidden(const inventory::Folder& folder)
{
    return folder.name.starts_with('.');
}

const inventory::Folder* findSharedRoot(const inventory::Model& model, const Uuid& inventoryRoot)
{
    for(const inventory::Folder* folder : model.folders(inventoryRoot))
    {
        if(equalsIgnoringCase(folder->name, kSharedRootName))
        {
            return folder;
        }
    }
    return nullptr;
}

const inventory::Folder* findPath(const inventory::Model& model, const Uuid& root,
                                  std::string_view path)
{
    while(path.starts_with('/'))
    {
        path.remove_prefix(1);
    }
    while(path.ends_with('/'))
    {
        path.remove_suffix(1);
    }
    return findPathIn(model, root, path);
}

std::optional<std::string> pathOf(const inventory::Model& model, const Uuid& root,
                                  const Uuid& folder)
{
    std::vector<std::string_view> names;
    Uuid at = folder;
    for(int guard = 0; guard < 256; guard++)
    {
        if(at == root)
        {
            std::string path;
            for(auto it = names.rbegin(); it != names.rend(); ++it)
            {
                if(!path.empty())
                {
                    path += '/';
                }
                path += *it;
            }
            return path;
        }
        const inventory::Folder* f = model.folder(at);
        if(!f || f->parent.isNull())
        {
            return std::nullopt;
        }
        names.push_back(f->name);
        at = f->parent;
    }
    return std::nullopt;
}

std::optional<int> depthBelow(const inventory::Model& model, const Uuid& ancestor,
                              const Uuid& folder)
{
    Uuid at = folder;
    for(int depth = 0; depth < 256; depth++)
    {
        if(at == ancestor)
        {
            return depth;
        }
        const inventory::Folder* f = model.folder(at);
        if(!f || f->parent.isNull())
        {
            return std::nullopt;
        }
        at = f->parent;
    }
    return std::nullopt;
}

bool isUnder(const inventory::Model& model, const Uuid& root, const Uuid& folder)
{
    return !root.isNull() && depthBelow(model, root, folder).has_value();
}

std::vector<const inventory::Item*> wearableItems(const inventory::Model& model, const Uuid& folder)
{
    std::vector<const inventory::Item*> out;
    for(const inventory::Item* item : model.items(folder))
    {
        const inventory::Item* target = model.resolve(item->id);
        if(target && wearable(*target) && std::ranges::find(out, target) == out.end())
        {
            out.push_back(target);
        }
    }
    std::ranges::sort(out, [](const inventory::Item* a, const inventory::Item* b)
                      { return lowerCase(a->name) < lowerCase(b->name); });
    return out;
}

std::vector<const inventory::Folder*> visibleFolders(const inventory::Model& model,
                                                     const Uuid& folder)
{
    std::vector<const inventory::Folder*> out = sortedFolders(model, folder);
    std::erase_if(out, [](const inventory::Folder* f) { return hidden(*f); });
    return out;
}

std::vector<Uuid> foldersToWear(const inventory::Model& model, const Uuid& folder, bool recursive)
{
    std::vector<Uuid> out{folder};
    for(const inventory::Folder* child : visibleFolders(model, folder))
    {
        if(recursive)
        {
            const std::vector<Uuid> under = foldersToWear(model, child->id, true);
            out.insert(out.end(), under.begin(), under.end());
        }
        else if(attachPointInName(child->name))
        {
            out.push_back(child->id);
        }
    }
    return out;
}

size_t unknownLinks(const inventory::Model& model, const Uuid& folder)
{
    size_t n = 0;
    for(const inventory::Item* item : model.items(folder))
    {
        if(item->type == inventory::kLink && !model.resolve(item->id))
        {
            n++;
        }
    }
    return n;
}

std::string listFolders(const inventory::Model& model, const Uuid& folder)
{
    std::string out;
    for(const inventory::Folder* child : visibleFolders(model, folder))
    {
        if(!out.empty())
        {
            out += ',';
        }
        out += child->name;
    }
    return out;
}

std::string listWorn(const inventory::Model& model, const Uuid& folder,
                     const std::function<bool(const Uuid&)>& worn)
{
    std::string out = "|" + wornDigits(model, folder, worn);
    for(const inventory::Folder* child : visibleFolders(model, folder))
    {
        out += "," + child->name + "|" + wornDigits(model, child->id, worn);
    }
    return out;
}

std::vector<std::string> findFolders(const inventory::Model& model, const Uuid& root,
                                     const std::vector<std::string>& terms, bool all)
{
    std::vector<std::string> found;
    if(terms.empty())
    {
        return found;
    }
    search(model, root, {}, terms, all, found);
    return found;
}

} // namespace viewer::rlv
