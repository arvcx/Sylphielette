#include "UI/Render/AtlasTextures.hpp"

#include <algorithm>
#include <filesystem>
#include <utility>

#if defined(_WIN32)
// WINGDIAPI and APIENTRY come from windows.h; GL/gl.h does not define them.
#include <windows.h>
#endif
#include <GL/gl.h>
#if defined(_WIN32)
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#endif
#include <imgui.h>

#include "Core/Logger.hpp"
#include "Game/Render/SpriteAtlas.hpp"

namespace sylphie::ui {

namespace {
constexpr const char* kSubsystem = "ui.atlas";
/// Subdirectory the client puts downloaded atlases in, relative to the root.
constexpr const char* kCacheSubdir = "cache/game";
} // namespace

AtlasTextures::~AtlasTextures() { clear(); }

void AtlasTextures::setAssetRoot(std::string root) {
    if (root == assetRoot_) {
        return;
    }
    clear();
    assetRoot_ = std::move(root);
}

bool AtlasTextures::assetRootUsable() const {
    if (assetRoot_.empty()) {
        return false;
    }
    std::error_code error;
    return std::filesystem::is_directory(assetRoot_, error);
}

std::string AtlasTextures::resolvePath(const std::string& fileName) const {
    if (assetRoot_.empty() || fileName.empty()) {
        return {};
    }
    namespace fs = std::filesystem;
    const fs::path root(assetRoot_);
    // The client caches what it has downloaded under cache/game, and a full
    // install may also keep the sheets at the root of the asset tree.
    const fs::path cached = root / kCacheSubdir / fileName;
    std::error_code error;
    if (fs::exists(cached, error)) {
        return cached.string();
    }
    const fs::path direct = root / fileName;
    if (fs::exists(direct, error)) {
        return direct.string();
    }
    return {};
}

AtlasEntry* AtlasTextures::find(const std::string& key) {
    const auto it = entries_.find(key);
    if (it == entries_.end()) {
        return nullptr;
    }
    it->second.lastUsed = ++clock_;
    return &it->second;
}

void AtlasTextures::enqueue(Request request) {
    // A key that is already queued is not queued twice, so a world full of the
    // same block does not fill the queue with identical work.
    for (const Request& pending : queue_) {
        if (pending.key == request.key) {
            return;
        }
    }
    queue_.push_back(std::move(request));
}

AtlasRef AtlasTextures::refOf(const AtlasEntry& entry) {
    AtlasRef ref;
    ref.texture = entry.texture;
    ref.width = entry.image.width;
    ref.height = entry.image.height;
    if (entry.image.width > 0 && entry.image.height > 0) {
        ref.invWidth = 1.0f / static_cast<float>(entry.image.width);
        ref.invHeight = 1.0f / static_cast<float>(entry.image.height);
    }
    return ref;
}

AtlasRef AtlasTextures::acquire(const std::string& key, EntryState& state) {
    if (AtlasEntry* entry = find(key); entry != nullptr) {
        state = EntryState::Resident;
        return refOf(*entry);
    }
    for (const Request& pending : queue_) {
        if (pending.key == key) {
            state = EntryState::Pending;
            return {};
        }
    }
    Request request;
    request.key = key;
    request.source = AtlasSource::File;
    request.fileName = key;
    enqueue(std::move(request));
    state = EntryState::Pending;
    return {};
}

AtlasRef AtlasTextures::acquireTree(const game::ItemDefinition& seed,
                                      const game::SpriteRect& trunk, const game::SpriteRect& leaves,
                                      EntryState& state) {
    // The key has to cover every input, because two seeds can share a trunk
    // sprite and still be tinted differently.
    char key[160];
    std::snprintf(key, sizeof(key), "tree:%s:%d,%d:%d,%d:%08x:%08x", seed.textureFile.c_str(),
                  trunk.x, trunk.y, leaves.x, leaves.y, seed.baseColor.toRgb(),
                  seed.overlayColor.toRgb());
    if (AtlasEntry* entry = find(key); entry != nullptr) {
        state = EntryState::Resident;
        return refOf(*entry);
    }
    for (const Request& pending : queue_) {
        if (pending.key == key) {
            state = EntryState::Pending;
            return {};
        }
    }
    Request request;
    request.key = key;
    request.source = AtlasSource::Tree;
    request.fileName = game::kTreeAtlas;
    request.rect = trunk;
    request.second = leaves;
    request.tint = seed.baseColor;
    request.secondTint = seed.overlayColor;
    enqueue(std::move(request));
    state = EntryState::Pending;
    return {};
}

AtlasRef AtlasTextures::acquireSprite(const game::ItemDefinition& item, EntryState& state) {
    return acquireSprite(item.textureFile, game::spriteRect(item), state);
}

AtlasRef AtlasTextures::acquireSprite(const game::ItemDatabase& items, uint32_t itemId,
                                      EntryState& state) {
    const game::ItemDefinition* item = items.find(itemId);
    if (item == nullptr || item->textureFile.empty()) {
        state = EntryState::Missing;
        return {};
    }
    return acquireSprite(*item, state);
}

AtlasRef AtlasTextures::acquireSprite(const game::ItemDefinition& item, const game::SpriteRect& rect,
                                      EntryState& state) {
    return acquireSprite(item.textureFile, rect, state);
}

AtlasRef AtlasTextures::acquireSprite(const std::string& atlasKey, const game::SpriteRect& rect,
                                      EntryState& state) {
    char key[160];
    std::snprintf(key, sizeof(key), "sprite:%s:%d,%d", atlasKey.c_str(), rect.x, rect.y);
    if (AtlasEntry* entry = find(key); entry != nullptr) {
        state = EntryState::Resident;
        return refOf(*entry);
    }
    for (const Request& pending : queue_) {
        if (pending.key == key) {
            state = EntryState::Pending;
            return {};
        }
    }
    Request request;
    request.key = key;
    request.source = AtlasSource::Sprite;
    request.fileName = atlasKey;
    request.rect = rect;
    enqueue(std::move(request));
    state = EntryState::Pending;
    return {};
}

bool AtlasTextures::decode(Request& request, game::AtlasImage& out) {
    if (request.source != AtlasSource::File) {
        // Composites need their parent atlas decoded first; if it is not
        // resident yet the request goes back to the back of the queue.
        AtlasEntry* parent = find(request.fileName);
        if (parent == nullptr || parent->image.empty()) {
            for (const Request& pending : queue_) {
                if (pending.key == request.fileName) {
                    return false; // still queued upstream
                }
            }
            if (request.source == AtlasSource::Tree) {
                // Trees always come from the one fixed atlas, so a parent that
                // is not there will never appear: report it instead of
                // spinning.
                if (resolvePath(request.fileName).empty()) {
                    failures_.push_back(request.fileName);
                    return false;
                }
            }
            return false;
        }
        if (request.source == AtlasSource::Tree) {
            return game::compositeTree(parent->image, request.rect, request.second, request.tint,
                                       request.secondTint, out);
        }
        return game::copySprite(parent->image, request.rect, out);
    }

    const std::string path = resolvePath(request.fileName);
    if (path.empty()) {
        failures_.push_back(request.fileName);
        return false;
    }
    const core::Status status = game::rttex::loadFile(path, out);
    if (!status.isOk()) {
        LUM_WARN(kSubsystem, "atlas '%s' could not be decoded: %s", request.fileName.c_str(),
                 status.error().toString().c_str());
        failures_.push_back(request.fileName);
        return false;
    }
    return true;
}

void AtlasTextures::pump(size_t budget) {
    size_t attempts = 0;
    // A pass is allowed to be longer than the budget when a composite is
    // waiting on an atlas that is still queued, otherwise nothing would ever
    // resolve; the guard stops a pathological queue from spinning forever.
    const size_t maxAttempts = budget * 8 + queue_.size();
    while (!queue_.empty() && attempts < maxAttempts) {
        Request request = std::move(queue_.front());
        queue_.pop_front();
        ++attempts;

        if (entries_.find(request.key) != entries_.end()) {
            continue; // loaded by an earlier request in this same pass
        }
        game::AtlasImage image;
        if (!decode(request, image)) {
            const bool dependencyMissing =
                request.source != AtlasSource::File &&
                std::find(failures_.begin(), failures_.end(), request.fileName) != failures_.end();
            if (!dependencyMissing && !image.empty()) {
                queue_.push_back(std::move(request)); // retry once the parent lands
            }
            continue;
        }
        if (image.empty()) {
            continue;
        }

        evictIfNeeded();
        AtlasEntry entry;
        entry.image = std::move(image);
        entry.lastUsed = ++clock_;
        GLuint handle = 0;
        glGenTextures(1, &handle);
        if (handle != 0) {
            glBindTexture(GL_TEXTURE_2D, handle);
            // Nearest filtering keeps the pixel art crisp, and clamping stops a
            // sprite at the atlas edge from bleeding in its neighbour.
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, entry.image.width, entry.image.height, 0,
                         GL_RGBA, GL_UNSIGNED_BYTE, entry.image.rgba.data());
            glBindTexture(GL_TEXTURE_2D, 0);
            entry.texture = static_cast<ImTextureID>(handle);
        }
        entries_.emplace(std::move(request.key), std::move(entry));
        if (attempts >= budget) {
            break;
        }
    }
}

void AtlasTextures::evictIfNeeded() {
    if (entries_.size() < capacity_) {
        return;
    }
    // Drop the least recently used third in one go, so eviction is amortised
    // rather than happening on every single insert once the cache is full.
    const size_t victims = std::max<size_t>(1, capacity_ / 3);
    std::vector<std::pair<uint64_t, std::string>> ages;
    ages.reserve(entries_.size());
    for (const auto& [key, entry] : entries_) {
        ages.emplace_back(entry.lastUsed, key);
    }
    std::sort(ages.begin(), ages.end());
    for (size_t i = 0; i < victims && i < ages.size(); ++i) {
        const auto it = entries_.find(ages[i].second);
        if (it == entries_.end()) {
            continue;
        }
        if (it->second.texture != ImTextureID_Invalid) {
            const GLuint handle = static_cast<GLuint>(it->second.texture);
            glDeleteTextures(1, &handle);
        }
        entries_.erase(it);
    }
}

void AtlasTextures::clear() {
    for (auto& [key, entry] : entries_) {
        if (entry.texture != ImTextureID_Invalid) {
            const GLuint handle = static_cast<GLuint>(entry.texture);
            glDeleteTextures(1, &handle);
        }
    }
    entries_.clear();
    queue_.clear();
    failures_.clear();
    clock_ = 0;
}

void AtlasTextures::setCapacity(size_t entries) {
    capacity_ = std::max<size_t>(4, entries);
    evictIfNeeded();
}

size_t AtlasTextures::failedCount() const {
    std::vector<std::string> unique = failures_;
    std::sort(unique.begin(), unique.end());
    unique.erase(std::unique(unique.begin(), unique.end()), unique.end());
    return unique.size();
}

std::vector<std::string> AtlasTextures::failures() const {
    std::vector<std::string> unique = failures_;
    std::sort(unique.begin(), unique.end());
    unique.erase(std::unique(unique.begin(), unique.end()), unique.end());
    return unique;
}

} // namespace sylphie::ui
