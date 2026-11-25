#include "content_browser_model.hpp"
#include "model_meta.hpp" // SourceFileOf, SplitSubAssetPath
#include "reflection.hpp"
#include "component_registry.hpp"
#include "material_fields.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <system_error>

namespace fs = std::filesystem;

namespace {
    std::string Lowercase(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(),
                       [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    bool LessNoCase(const std::string& a, const std::string& b) {
        return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                            [](const unsigned char x, const unsigned char y) {
                                                return std::tolower(x) < std::tolower(y);
                                            });
    }

    bool EqualNoCase(const std::string& a, const std::string& b) {
        return a.size() == b.size() && Lowercase(a) == Lowercase(b);
    }

    // "props/crates" → "props", "props" → ""
    std::string ParentOf(const std::string& path) {
        const size_t slash = path.rfind('/');
        return slash == std::string::npos ? std::string() : path.substr(0, slash);
    }

    std::string FileNameOf(const std::string& path) {
        const size_t slash = path.rfind('/');
        return slash == std::string::npos ? path : path.substr(slash + 1);
    }

    std::string StemOf(const std::string& fileName) {
        const size_t dot = fileName.rfind('.');
        return dot == std::string::npos || dot == 0 ? fileName : fileName.substr(0, dot);
    }

    // path is folder itself or somewhere below it ("" contains everything).
    // Case-insensitive, like the file system.
    bool IsAtOrUnder(const std::string& path, const std::string& folder) {
        if (folder.empty()) return true;
        if (path.size() < folder.size()) return false;
        if (!EqualNoCase(path.substr(0, folder.size()), folder)) return false;
        return path.size() == folder.size() || path[folder.size()] == '/';
    }

    // The same for an asset path, where a model also contains its
    // sub-assets ("props/crate.glb|mesh:Lid" is under "props/crate.glb")
    bool IsAssetAtOrUnder(const std::string& path, const std::string& at) {
        if (IsAtOrUnder(path, at)) return true;
        return path.size() > at.size() && path[at.size()] == kSubAssetSeparator &&
               EqualNoCase(path.substr(0, at.size()), at);
    }

    std::string Normalise(std::string path) {
        std::replace(path.begin(), path.end(), '\\', '/');
        while (!path.empty() && path.back() == '/') path.pop_back();
        return path;
    }

    // Folders first, then name, then type, then path — a total order, so the
    // grid never shuffles between frames
    bool TileLess(const BrowserItem& a, const BrowserItem& b) {
        const bool aFolder = a.kind == BrowserItemKind::Folder;
        const bool bFolder = b.kind == BrowserItemKind::Folder;
        if (aFolder != bFolder) return aFolder;
        if (LessNoCase(a.name, b.name)) return true;
        if (LessNoCase(b.name, a.name)) return false;
        if (a.kind != b.kind) return a.kind < b.kind;
        return a.path < b.path;
    }

    // A model's sub-assets: meshes, skeletons, clips, materials, textures; then by name
    int SubAssetRank(const BrowserItemKind kind) {
        switch (kind) {
            case BrowserItemKind::Mesh:      return 0;
            case BrowserItemKind::Skeleton:  return 1;
            case BrowserItemKind::Animation: return 2;
            case BrowserItemKind::Material:  return 3;
            case BrowserItemKind::Texture:   return 4;
            default:                         return 5;
        }
    }

    bool SubAssetLess(const BrowserItem* a, const BrowserItem* b) {
        if (SubAssetRank(a->kind) != SubAssetRank(b->kind)) return SubAssetRank(a->kind) < SubAssetRank(b->kind);
        if (LessNoCase(a->name, b->name)) return true;
        if (LessNoCase(b->name, a->name)) return false;
        return a->path < b->path;
    }

    BrowserItemKind KindOf(const AssetType type) {
        switch (type) {
            case AssetType::Mesh:     return BrowserItemKind::Mesh;
            case AssetType::Texture:  return BrowserItemKind::Texture;
            case AssetType::Material: return BrowserItemKind::Material;
            case AssetType::Model:    return BrowserItemKind::Model;
            case AssetType::Skeleton:      return BrowserItemKind::Skeleton;
            case AssetType::AnimationClip: return BrowserItemKind::Animation;
            case AssetType::Environment:   return BrowserItemKind::Environment;
        }
        return BrowserItemKind::Mesh;
    }
}

// ── ListSourceTree ─────────────────────────────────────────────────────────

SourceTreeListing ListSourceTree(const std::string& sourceRoot) {
    SourceTreeListing listing;
    std::error_code   error;
    const fs::path    root = sourceRoot;
    if (!fs::is_directory(root, error)) return listing;

    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error), end;
         !error && it != end; it.increment(error)) {
        const fs::path relative = fs::relative(it->path(), root, error);
        if (error) break;
        const std::string path = relative.generic_string();

        if (it->is_directory(error)) listing.folders.push_back(path);
        else if (Lowercase(it->path().extension().string()) == ".noxscene") listing.scenes.push_back(path);
    }
    return listing;
}

// ── ContentBrowserModel ────────────────────────────────────────────────────

ContentBrowserModel::ContentBrowserModel(std::string rootName) : m_rootName(std::move(rootName)) {
    m_folders.push_back({"", m_rootName, -1, {}});
}

void ContentBrowserModel::Rebuild(const AssetDatabase& database, const SourceTreeListing& listing) {
    m_assets = database.Snapshot();

    // ── Folders: listed ones plus every parent of every file ───────────────
    // (an asset the database knows about but the listing missed — a race
    // with the watcher — still gets its folder). A sub-asset's folder is its
    // model's: a key may contain '/'.
    std::vector<std::string> folderPaths;
    auto addFolderChain = [&](std::string folder) {
        while (!folder.empty()) {
            folderPaths.push_back(folder);
            folder = ParentOf(folder);
        }
    };
    for (const std::string& folder : listing.folders) addFolderChain(Normalise(folder));
    for (const AssetRecord& record : m_assets) addFolderChain(ParentOf(SourceFileOf(record.sourcePath)));
    for (const std::string& scene : listing.scenes) addFolderChain(ParentOf(Normalise(scene)));

    std::sort(folderPaths.begin(), folderPaths.end());
    folderPaths.erase(std::unique(folderPaths.begin(), folderPaths.end()), folderPaths.end());

    m_folders.clear();
    m_folders.push_back({"", m_rootName, -1, {}});
    // Sorted paths put every parent before its children, so the parent's
    // index is always known when a child arrives
    for (const std::string& path : folderPaths) {
        const int32_t parent = FindFolder(ParentOf(path));
        if (parent < 0) continue; // can't happen with sorted input; skip rather than corrupt the tree
        m_folders.push_back({path, FileNameOf(path), parent, {}});
        m_folders[static_cast<size_t>(parent)].children.push_back(static_cast<uint32_t>(m_folders.size() - 1));
    }
    for (BrowserFolder& folder : m_folders)
        std::sort(folder.children.begin(), folder.children.end(), [&](const uint32_t a, const uint32_t b) {
            return LessNoCase(m_folders[a].name, m_folders[b].name);
        });

    // ── Every tile ─────────────────────────────────────────────────────────
    m_all.clear();
    for (size_t i = 1; i < m_folders.size(); ++i)
        m_all.push_back({BrowserItemKind::Folder, m_folders[i].path, m_folders[i].name, m_folders[i].name, {}, {}, 0});
    for (const AssetRecord& record : m_assets) {
        std::string file, key;
        if (SplitSubAssetPath(record.sourcePath, &file, &key)) {
            m_all.push_back({KindOf(record.type), record.sourcePath, key, AssetDatabase::SubAssetName(record),
                             record.id, file, 0});
            continue;
        }
        const std::string fileName = FileNameOf(record.sourcePath);
        m_all.push_back({KindOf(record.type), record.sourcePath, fileName, StemOf(fileName), record.id, {}, 0});
    }
    for (const std::string& raw : listing.scenes) {
        const std::string path     = Normalise(raw);
        const std::string fileName = FileNameOf(path);
        m_all.push_back({BrowserItemKind::Scene, path, fileName, StemOf(fileName), {}, {}, 0});
    }

    // How many meshes each model has (a drag places them, E2)
    for (BrowserItem& item : m_all) {
        if (item.kind != BrowserItemKind::Model) continue;
        for (const BrowserItem& other : m_all)
            if (other.kind == BrowserItemKind::Mesh && other.model == item.path) ++item.meshes;
    }

    // ── Keep the current folder (or its nearest surviving parent) ──────────
    while (!m_currentFolder.empty() && FindFolder(m_currentFolder) < 0) m_currentFolder = ParentOf(m_currentFolder);

    // ── Expanded models that are gone are forgotten ────────────────────────
    std::erase_if(m_expanded, [&](const std::string& path) {
        return std::none_of(m_all.begin(), m_all.end(), [&](const BrowserItem& item) {
            return item.kind == BrowserItemKind::Model && item.path == path;
        });
    });

    RebuildView();
    PruneSelection();
}

int32_t ContentBrowserModel::FindFolder(const std::string& path) const {
    const std::string wanted = Normalise(path);
    for (size_t i = 0; i < m_folders.size(); ++i)
        if (EqualNoCase(m_folders[i].path, wanted)) return static_cast<int32_t>(i);
    return -1;
}

bool ContentBrowserModel::SetCurrentFolder(const std::string& path) {
    const int32_t index = FindFolder(path);
    if (index < 0) return false;
    m_currentFolder = m_folders[static_cast<size_t>(index)].path; // the stored spelling
    m_search.clear();
    m_selection.clear();
    m_anchor.clear();
    RebuildView();
    return true;
}

bool ContentBrowserModel::GoUp() {
    if (m_currentFolder.empty()) return false;
    const std::string left = m_currentFolder;
    SetCurrentFolder(ParentOf(m_currentFolder));
    Select(left); // land on the folder we came out of, like Explorer
    return true;
}

std::vector<BreadcrumbEntry> ContentBrowserModel::Breadcrumb() const {
    std::vector<BreadcrumbEntry> crumbs;
    for (std::string path = m_currentFolder; !path.empty(); path = ParentOf(path))
        crumbs.push_back({FileNameOf(path), path});
    crumbs.push_back({m_rootName, ""});
    std::reverse(crumbs.begin(), crumbs.end());
    return crumbs;
}

void ContentBrowserModel::SetSearch(std::string text) {
    if (text == m_search) return;
    m_search = std::move(text);
    RebuildView();
    PruneSelection();
}

// ── Expanded models ────────────────────────────────────────────────────────

bool ContentBrowserModel::SetExpanded(const std::string& modelPath, const bool expanded) {
    const bool isModel = std::any_of(m_all.begin(), m_all.end(), [&](const BrowserItem& item) {
        return item.kind == BrowserItemKind::Model && item.path == modelPath;
    });
    if (!isModel) return false;

    const auto it = std::find(m_expanded.begin(), m_expanded.end(), modelPath);
    if (expanded == (it != m_expanded.end())) return true; // already so
    if (expanded) m_expanded.push_back(modelPath);
    else m_expanded.erase(it);
    RebuildView();
    PruneSelection();
    return true;
}

bool ContentBrowserModel::ToggleExpanded(const std::string& modelPath) {
    return SetExpanded(modelPath, !IsExpanded(modelPath));
}

bool ContentBrowserModel::IsExpanded(const std::string& modelPath) const {
    return std::find(m_expanded.begin(), m_expanded.end(), modelPath) != m_expanded.end();
}

std::vector<const BrowserItem*> ContentBrowserModel::MeshesOf(const std::string& modelPath) const {
    std::vector<const BrowserItem*> meshes;
    for (const BrowserItem& item : m_all)
        if (item.kind == BrowserItemKind::Mesh && item.model == modelPath) meshes.push_back(&item);
    std::sort(meshes.begin(), meshes.end(), SubAssetLess);
    return meshes;
}

std::vector<const BrowserItem*> ContentBrowserModel::PartsOf(const std::string& modelPath) const {
    std::vector<const BrowserItem*> parts;
    for (const BrowserItem& item : m_all)
        if (item.model == modelPath) parts.push_back(&item);
    std::sort(parts.begin(), parts.end(), SubAssetLess);
    return parts;
}

// ── View ───────────────────────────────────────────────────────────────────

void ContentBrowserModel::RebuildView() {
    m_items.clear();
    const std::string needle = Lowercase(m_search);

    for (const BrowserItem& item : m_all) {
        if (needle.empty()) {
            if (item.IsSubAsset()) continue; // only under an expanded model (below)
            if (!EqualNoCase(ParentOf(item.path), m_currentFolder)) continue;
        } else {
            // Below the current folder (not the folder itself) and matching;
            // a sub-asset is where its model is
            const std::string& place = item.IsSubAsset() ? item.model : item.path;
            if (EqualNoCase(place, m_currentFolder) || !IsAtOrUnder(place, m_currentFolder)) continue;
            if (Lowercase(item.name).find(needle) == std::string::npos) continue;
        }
        m_items.push_back(item);
    }
    std::sort(m_items.begin(), m_items.end(), TileLess);

    // An expanded model's sub-assets right after it. Not while searching:
    // matching sub-assets are already tiles then, and twice would be once too many.
    if (!needle.empty() || m_expanded.empty()) return;
    std::vector<BrowserItem> view;
    view.reserve(m_items.size());
    for (BrowserItem& item : m_items) {
        const bool expand = item.kind == BrowserItemKind::Model && IsExpanded(item.path);
        const std::string model = item.path;
        view.push_back(std::move(item));
        if (!expand) continue;

        std::vector<const BrowserItem*> parts;
        for (const BrowserItem& other : m_all)
            if (other.model == model) parts.push_back(&other);
        std::sort(parts.begin(), parts.end(), SubAssetLess);
        for (const BrowserItem* part : parts) view.push_back(*part);
    }
    m_items = std::move(view);
}

int32_t ContentBrowserModel::FindItem(const std::string& path) const {
    for (size_t i = 0; i < m_items.size(); ++i)
        if (m_items[i].path == path) return static_cast<int32_t>(i);
    return -1;
}

// ── Selection ──────────────────────────────────────────────────────────────

void ContentBrowserModel::Click(const uint32_t index, const ClickModifiers modifiers) {
    if (index >= m_items.size()) {
        ClearSelection();
        return;
    }
    const std::string& path = m_items[index].path;

    if (modifiers.shift) {
        const int32_t anchor = m_anchor.empty() ? -1 : FindItem(m_anchor);
        if (anchor >= 0) {
            if (!modifiers.ctrl) m_selection.clear();
            const uint32_t first = std::min(static_cast<uint32_t>(anchor), index);
            const uint32_t last  = std::max(static_cast<uint32_t>(anchor), index);
            for (uint32_t i = first; i <= last; ++i)
                if (std::find(m_selection.begin(), m_selection.end(), m_items[i].path) == m_selection.end())
                    m_selection.push_back(m_items[i].path);
            return; // the anchor stays, so the range can be re-dragged from it
        }
        // No anchor yet: behaves like a plain click
    }

    if (modifiers.ctrl) {
        const auto it = std::find(m_selection.begin(), m_selection.end(), path);
        if (it == m_selection.end()) m_selection.push_back(path);
        else m_selection.erase(it);
    } else {
        m_selection.assign(1, path);
    }
    m_anchor = path;
}

void ContentBrowserModel::Select(const std::string& path) {
    m_selection.clear();
    m_anchor.clear();
    if (FindItem(path) < 0) return;
    m_selection.push_back(path);
    m_anchor = path;
}

void ContentBrowserModel::SelectAll() {
    m_selection.clear();
    for (const BrowserItem& item : m_items) m_selection.push_back(item.path);
}

void ContentBrowserModel::ClearSelection() {
    m_selection.clear();
    m_anchor.clear();
}

bool ContentBrowserModel::IsSelected(const uint32_t index) const {
    return index < m_items.size() &&
           std::find(m_selection.begin(), m_selection.end(), m_items[index].path) != m_selection.end();
}

std::vector<const BrowserItem*> ContentBrowserModel::SelectedItems() const {
    std::vector<const BrowserItem*> items;
    for (uint32_t i = 0; i < m_items.size(); ++i)
        if (IsSelected(i)) items.push_back(&m_items[i]);
    return items;
}

std::vector<std::string> ContentBrowserModel::SelectedPaths() const {
    std::vector<std::string> paths;
    for (const BrowserItem* item : SelectedItems()) paths.push_back(item->path);
    return paths;
}

bool ContentBrowserModel::SelectionHasSubAssets() const {
    for (const BrowserItem* item : SelectedItems())
        if (item->IsSubAsset()) return true;
    return false;
}

void ContentBrowserModel::PruneSelection() {
    m_selection.erase(std::remove_if(m_selection.begin(), m_selection.end(),
                                     [&](const std::string& path) { return FindItem(path) < 0; }),
                      m_selection.end());
    if (!m_anchor.empty() && FindItem(m_anchor) < 0) m_anchor.clear();
}

// ── Queries ────────────────────────────────────────────────────────────────

std::vector<const AssetRecord*> ContentBrowserModel::AssetsUnder(const std::vector<std::string>& paths) const {
    std::vector<const AssetRecord*> found;
    for (const AssetRecord& record : m_assets)
        for (const std::string& path : paths)
            if (IsAssetAtOrUnder(record.sourcePath, Normalise(path))) {
                found.push_back(&record);
                break; // each asset once, even if two selected paths contain it
            }
    return found;
}

std::vector<std::string> ContentBrowserModel::ScenesUnder(const std::vector<std::string>& paths) const {
    std::vector<std::string> found;
    for (const BrowserItem& item : m_all) {
        if (item.kind != BrowserItemKind::Scene) continue;
        for (const std::string& path : paths)
            if (IsAtOrUnder(item.path, Normalise(path))) {
                found.push_back(item.path);
                break;
            }
    }
    return found;
}

std::string ContentBrowserModel::UniquePath(const std::string& folder, const std::string& stem,
                                            const std::string& extension) const {
    const std::string base = Normalise(folder);
    auto taken = [&](const std::string& path) {
        return std::any_of(m_all.begin(), m_all.end(),
                           [&](const BrowserItem& item) { return EqualNoCase(item.path, path); });
    };
    for (uint32_t n = 0;; ++n) {
        const std::string name = n == 0 ? stem + extension : stem + " (" + std::to_string(n) + ")" + extension;
        const std::string path = base.empty() ? name : base + "/" + name;
        if (!taken(path) || n >= 10000) return path; // the watcher refuses the (absurd) last case
    }
}

bool ContentBrowserModel::RenameTarget(const BrowserItem& item, const std::string& newName, std::string* target,
                                       std::string* error) const {
    auto refuse = [&](const std::string& why) {
        *error = why;
        return false;
    };

    // A sub-asset's name comes from its file (E3)
    if (item.IsSubAsset()) return refuse("Part of " + FileNameOf(item.model) + " - rename it in the file it comes from.");

    // Leading/trailing spaces are almost always accidental
    const size_t first = newName.find_first_not_of(' ');
    if (first == std::string::npos) return refuse("The name can't be empty.");
    const std::string name = newName.substr(first, newName.find_last_not_of(' ') - first + 1);

    if (name.find_first_of("\\/:*?\"<>|") != std::string::npos)
        return refuse("A name can't contain \\ / : * ? \" < > |");
    for (const char c : name)
        if (static_cast<unsigned char>(c) < 32) return refuse("A name can't contain control characters.");
    if (name == "." || name == "..") return refuse("That name is reserved.");
    if (name.back() == '.') return refuse("A name can't end with a dot.");

    const std::string fileName =
        item.kind == BrowserItemKind::Folder ? name : name + item.fileName.substr(StemOf(item.fileName).size());
    const std::string folder = ParentOf(item.path);
    const std::string path   = folder.empty() ? fileName : folder + "/" + fileName;
    *target = path;
    if (path == item.path) return true; // unchanged

    if (!EqualNoCase(path, item.path)) // a case-only rename names the same file
        for (const BrowserItem& other : m_all)
            if (EqualNoCase(other.path, path)) return refuse("Something with that name already exists here.");
    return true;
}

bool RelativeToRoot(const std::string& path, const std::string& root, std::string* relative) {
    std::error_code error;
    const std::string full = fs::absolute(path, error).lexically_normal().generic_string();
    if (error) return false;
    std::string base = fs::absolute(root, error).lexically_normal().generic_string();
    if (error) return false;
    if (base.empty() || base.back() != '/') base += '/';

    if (full.size() <= base.size() || !EqualNoCase(full.substr(0, base.size()), base)) return false;
    *relative = full.substr(base.size());
    return true;
}

bool RemapMovedPath(const std::string& path, const std::string& from, const std::string& to, std::string* result) {
    const std::string p = Normalise(path), f = Normalise(from), t = Normalise(to);
    if (f.empty() || !IsAtOrUnder(p, f)) return false;
    *result = t + p.substr(f.size());
    return true;
}

// ── Reference counting ─────────────────────────────────────────────────────

std::vector<uint32_t> CountEntityReferences(IScene* scene, const MaterialRegistry* materials,
                                            const std::vector<AssetID>& ids) {
    std::vector<uint32_t> counts(ids.size(), 0);
    if (!scene || ids.empty()) return counts;
    const ComponentRegistry* registry = scene->GetComponentRegistry();
    if (!registry) return counts;

    std::vector<EntityID> entities(scene->GetAllEntities(nullptr, 0)); // null buffer: total count
    const uint32_t entityCount = scene->GetAllEntities(entities.data(), static_cast<uint32_t>(entities.size()));

    std::vector<ComponentTypeID> types;
    std::vector<AssetID>         referenced; // this entity's IDs, each once

    for (uint32_t e = 0; e < entityCount; ++e) {
        const EntityID entity = entities[e];
        referenced.clear();
        auto note = [&](const AssetID id) {
            if (id.IsValid() && std::find(referenced.begin(), referenced.end(), id) == referenced.end())
                referenced.push_back(id);
        };

        types.resize(scene->GetComponentTypes(entity, nullptr, 0));
        const uint32_t typeCount = scene->GetComponentTypes(entity, types.data(), static_cast<uint32_t>(types.size()));

        for (uint32_t t = 0; t < typeCount; ++t) {
            const ComponentInfo* info = registry->Find(types[t]);
            if (!info) continue; // unresolved / unregistered: nothing to read safely
            const void* data = scene->GetComponentData(entity, types[t], info->size);
            if (!data) continue;

            for (uint32_t f = 0; f < info->fieldCount; ++f) {
                const FieldInfo& field = info->fields[f];
                if (field.type != FieldType::AssetID) continue;
                AssetID id;
                std::memcpy(&id, FieldPtr(field, data), sizeof(AssetID));
                note(id);
                // A material also brings its textures (when it is loaded): all
                // five slots, so deleting e.g. a normal map that's in use warns
                if (field.assetType == AssetType::Material && materials)
                    if (const MaterialData* material = materials->Get(id))
                        for (uint32_t s = 0; s < MaterialFields::kTextureSlotCount; ++s)
                            note(MaterialFields::Texture(*material, s));
            }
        }

        for (const AssetID id : referenced)
            for (size_t i = 0; i < ids.size(); ++i)
                if (ids[i] == id) ++counts[i];
    }
    return counts;
}