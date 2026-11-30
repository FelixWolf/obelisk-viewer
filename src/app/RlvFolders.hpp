#pragma once

// RLV's shared folders: "#RLV" directly in the inventory's root, and what's
// under it, which scripts may list, and make us wear or take off. A folder
// whose name starts with '.' is hidden from them. Paths are folder names
// from #RLV down, separated by '/', ignoring case; a name may hold a slash
// itself, and is matched first ("a/b" before "b" in "a").

#include "viewer/core/Uuid.hpp"
#include "viewer/inventory/Model.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace viewer::rlv
{

inline constexpr std::string_view kSharedRootName = "#RLV";

// #RLV in the root folder (null: not there, or not fetched).
const inventory::Folder* findSharedRoot(const inventory::Model& model, const Uuid& inventoryRoot);
// A folder by its path under `root` (empty: root itself; null: none).
const inventory::Folder* findPath(const inventory::Model& model, const Uuid& root,
                                  std::string_view path);
// A folder's path under `root` (nothing: it isn't under it; empty: root).
std::optional<std::string> pathOf(const inventory::Model& model, const Uuid& root,
                                  const Uuid& folder);
// Whether `folder` is `root` or under it.
bool isUnder(const inventory::Model& model, const Uuid& root, const Uuid& folder);
// How many folders up from `folder` `ancestor` is (0: itself; nothing: it
// isn't one).
std::optional<int> depthBelow(const inventory::Model& model, const Uuid& ancestor,
                              const Uuid& folder);
bool hidden(const inventory::Folder& folder);

// What a folder holds that can be worn: objects, clothing and body parts
// (links as what they point to).
std::vector<const inventory::Item*> wearableItems(const inventory::Model& model,
                                                  const Uuid& folder);
// Its folders not hidden.
std::vector<const inventory::Folder*> visibleFolders(const inventory::Model& model,
                                                     const Uuid& folder);

// The folders a command wearing or taking off `folder` looks in: it, and
// all its folders not hidden (`recursive`), or only those of them named
// for a point (a no-modify item's).
std::vector<Uuid> foldersToWear(const inventory::Model& model, const Uuid& folder, bool recursive);
// Links in a folder whose items aren't known (not fetched, or broken).
size_t unknownLinks(const inventory::Model& model, const Uuid& folder);

// @getinv: the names of its folders not hidden, comma separated.
std::string listFolders(const inventory::Model& model, const Uuid& folder);
// @getinvworn: "|xy" for the folder, then ",name|xy" for each of its
// folders, x for what's in it, y for what's under it: 0 nothing to wear,
// 1 none worn, 2 some, 3 all.
std::string listWorn(const inventory::Model& model, const Uuid& folder,
                     const std::function<bool(const Uuid& item)>& worn);
// @findfolder(s): the paths of folders whose names hold every one of
// `terms` (ignoring case), depth first; the first, or all. Hidden folders
// and their contents aren't searched, nor ones starting with '~' (given
// to us, not ours yet).
std::vector<std::string> findFolders(const inventory::Model& model, const Uuid& root,
                                     const std::vector<std::string>& terms, bool all);

} // namespace viewer::rlv
