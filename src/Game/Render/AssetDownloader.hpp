#pragma once

// First-run asset download.
//
// The renderer needs the game's `.rttex` sprite atlases, but this repository
// does not ship them (they are Ubisoft's copyrighted content and re-distributing
// the game's art is not ours to do). Instead the operator hosts them, and the
// client fetches the set once into its own storage on first run, then never
// again unless a file is deleted.
//
// This is deliberately a plain engine component — no ImGui, no threads of its
// own — so the UI can drive it on the task pool and show whatever progress screen
// it wants while it runs. The UI's job is to not show the app until the set is
// complete; this file's job is only to say what is missing and fetch it.

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "Core/Error.hpp"
#include "Network/HttpClient.hpp"

namespace sylphie::game {

/// One file the client wants in its cache.
struct AssetFile {
    /// File name only, e.g. "tiles_page1.rttex". No path separators.
    std::string name;
    /// Absolute URL to fetch it from.
    std::string url;
    /// Expected SHA-256, lowercase hex. Empty skips the check; a non-empty value
    /// that does not match rejects the download rather than caching a bad file.
    std::string sha256;
    /// Bytes to expect, 0 when unknown. Used only for the progress total.
    size_t bytes = 0;
};

/// How far a run has got. `total` is the number of files that had to be fetched
/// (0 when everything was already present, which is the normal second-run case).
struct AssetProgress {
    size_t completed = 0;
    size_t total = 0;
    /// The file currently being fetched, for the status line. Empty when idle.
    std::string current;
};

/// The default set: the tile atlases the renderer draws common blocks from.
/// Names follow the client's own `tiles_pageN.rttex` scheme.
[[nodiscard]] std::vector<std::string> defaultTileAtlasNames();

/// Returns the files from `wanted` that are not already present in `cacheDir`.
/// A present file of non-zero size is trusted; the set is content-addressed by
/// name and the operator controls both ends, so re-hashing every atlas on every
/// launch would cost seconds for no security benefit the signature layer does not
/// already give.
[[nodiscard]] std::vector<AssetFile> missingAssets(const std::string& cacheDir,
                                                   const std::vector<AssetFile>& wanted);

/// Downloads every file in `files` into `cacheDir`, calling `progress` after each
/// file. Blocking; run it on the task pool. Stops at the first hard failure and
/// returns it, because a half-downloaded atlas set is worse than none: it would
/// render some tiles and leave others as id blocks with no explanation.
[[nodiscard]] core::Status downloadAssets(const std::vector<AssetFile>& files,
                                          const std::string& cacheDir, net::HttpClient& http,
                                          const std::function<void(const AssetProgress&)>& progress);

/// Builds the wanted list from a base URL: `{base}/{name}` for each name. The
/// base must not end in a slash.
[[nodiscard]] std::vector<AssetFile> buildAssetList(const std::string& baseUrl,
                                                    const std::vector<std::string>& names);

} // namespace sylphie::game
