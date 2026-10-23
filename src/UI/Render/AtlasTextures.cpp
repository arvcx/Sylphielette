#include "UI/Render/AtlasTextures.hpp"

#include <d3d11.h>

#include <algorithm>
#include <filesystem>
#include <span>
#include <utility>

#include "Core/Logger.hpp"
#include "Game/Render/SpriteAtlas.hpp"
#include "UI/Render/EmbeddedAtlases.hpp"

namespace sylphie::ui {

namespace {
constexpr const char* kSubsystem = "ui.atlas";
/// Subdirectory the client puts downloaded atlases in, relative to the root.
constexpr const char* kCacheSubdir = "cache/game";

/// Uploads one decoded atlas and returns its shader resource view, or nullptr.
///
/// Immutable rather than dynamic: an atlas is written once when it is decoded and
/// only read afterwards, so this needs no staging copy and no map/unmap
/// machinery. `DXGI_FORMAT_R8G8B8A8_UNORM` is byte-order RGBA, which is what the
/// decoder produces (the OpenGL path passed GL_RGBA/GL_UNSIGNED_BYTE for the
/// same bytes).
///
/// Nearest filtering and edge clamping are deliberately absent: they are sampler
/// state in D3D11, not texture state, so they belong to the caller's draw --
/// WorldCanvas asks the backend for the nearest sampler around its sprite draw.
ID3D11ShaderResourceView* uploadAtlas(ID3D11Device* device, const game::AtlasImage& image) {
    if (device == nullptr || image.empty() || image.width <= 0 || image.height <= 0) {
        return nullptr;
    }
    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = static_cast<UINT>(image.width);
    desc.Height = static_cast<UINT>(image.height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initial = {};
    initial.pSysMem = image.rgba.data();
    initial.SysMemPitch = static_cast<UINT>(image.width) * 4u;

    ID3D11Texture2D* texture = nullptr;
    if (FAILED(device->CreateTexture2D(&desc, &initial, &texture)) || texture == nullptr) {
        return nullptr;
    }
    ID3D11ShaderResourceView* view = nullptr;
    const HRESULT created = device->CreateShaderResourceView(texture, nullptr, &view);
    texture->Release();
    return SUCCEEDED(created) ? view : nullptr;
}

/// Releases the view an entry holds. The entry owns it; ImGui only borrows the
/// identifier while drawing, so nothing else may free it.
void releaseEntry(AtlasEntry& entry) {
    if (entry.texture == ImTextureID_Invalid) {
        return;
    }
    auto* view = reinterpret_cast<ID3D11ShaderResourceView*>(
        static_cast<uintptr_t>(entry.texture));
    entry.texture = ImTextureID_Invalid;
    if (view != nullptr) {
        view->Release();
    }
}

} // namespace

AtlasTextures::~AtlasTextures() { clear(); }

void AtlasTextures::setDevice(ID3D11Device* device) {
    if (device == device_) {
        return;
    }
    // Every resident texture belongs to the old device.
    clear();
    device_ = device;
}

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
    // A sprite or a tree composite is a cut-out of a decoded file, so the file
    // request has to sit ahead of it in the queue. Nothing used to put it there:
    // `acquire()` was the only caller that ever queued an AtlasSource::File
    // request, and it has no callers, so every sprite found no parent, failed to
    // decode and was dropped -- which is why every tile in every world drew as a
    // flat block carrying its item id, no matter how good the atlases on disk
    // were. It is queued here, once per distinct file, rather than at each call
    // site, because every caller of acquireSprite/acquireTree needs it and none
    // of them should have to remember.
    if (request.source != AtlasSource::File &&
        entries_.find(request.fileName) == entries_.end()) {
        bool fileQueued = false;
        for (const Request& pending : queue_) {
            if (pending.key == request.fileName) {
                fileQueued = true;
                break;
            }
        }
        if (!fileQueued) {
            Request file;
            file.key = request.fileName;
            file.fileName = request.fileName;
            file.source = AtlasSource::File;
            queue_.push_back(std::move(file));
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
                // spinning. "Not there" means neither on disk nor compiled in,
                // because the embedded copy is a real parent too.
                if (resolvePath(request.fileName).empty() && !isEmbeddedAtlas(request.fileName)) {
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
        // Nothing on disk. Fall back to an atlas compiled into the executable,
        // which is what lets a lone Sylphie.exe -- no assets folder, no network
        // -- draw real tile art instead of id blocks. `resolvePath` stays
        // disk-only on purpose: it is what tells a user *where* a file was
        // sought, and a resource has no path. A name that is not one of the
        // embedded pages still lands in `failures_`, so a genuinely missing
        // atlas is reported rather than silently blank.
        std::span<const uint8_t> bytes;
        if (loadEmbeddedAtlas(request.fileName, bytes)) {
            const core::Status embedded = game::rttex::decode(bytes, out);
            if (!embedded.isOk()) {
                LUM_WARN(kSubsystem, "embedded atlas '%s' could not be decoded: %s",
                         request.fileName.c_str(), embedded.error().toString().c_str());
                failures_.push_back(request.fileName);
                return false;
            }
            return true;
        }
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
            // The parent file may simply not have decoded yet -- composites are
            // queued behind it -- so put the request back and try it again on a
            // later pass. The condition used to also require `!image.empty()`,
            // which a failed decode never fills, so the retry was dead code and
            // every composite was dropped on its first attempt. Only a parent
            // that has already been recorded as failed is given up on, which is
            // what stops an unresolvable name from spinning forever.
            const bool dependencyFailed =
                request.source != AtlasSource::File &&
                std::find(failures_.begin(), failures_.end(), request.fileName) != failures_.end();
            if (!dependencyFailed) {
                queue_.push_back(std::move(request));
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
        if (ID3D11ShaderResourceView* view = uploadAtlas(device_, entry.image); view != nullptr) {
            entry.texture = static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(view));
        } else {
            // No view means no pixels to draw. The entry is still recorded, so the
            // caller sees a Resident atlas with an invalid texture and reports it
            // as a missing tile rather than queueing the same work forever.
            LUM_WARN(kSubsystem, "atlas '%s' could not be uploaded to the device",
                     request.key.c_str());
            failures_.push_back(request.fileName);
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
        releaseEntry(it->second);
        entries_.erase(it);
    }
}

void AtlasTextures::clear() {
    for (auto& [key, entry] : entries_) {
        releaseEntry(entry);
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
