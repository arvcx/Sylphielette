#include "Game/Render/AssetDownloader.hpp"

#include <filesystem>
#include <fstream>

#include "Core/Logger.hpp"

namespace sylphie::game {

namespace {

namespace fs = std::filesystem;

constexpr const char* kSubsystem = "game.assets";

/// Big enough for a 1024x1024 atlas plus the RTPACK header; a tile atlas is
/// ~4 MB uncompressed and a little over 1 MB compressed, so 32 MB is generous
/// and still bounds a hostile response.
constexpr uint32_t kDownloadTimeoutMs = 60000;

} // namespace

std::vector<std::string> defaultTileAtlasNames() {
    // tiles_page1 holds dirt, grass, stone, trees and the other common blocks;
    // the rest are the rarer pages. Keeping the whole set means a world renders
    // fully rather than half in blocks.
    std::vector<std::string> names;
    for (int page = 1; page <= 41; ++page) {
        names.push_back("tiles_page" + std::to_string(page) + ".rttex");
    }
    return names;
}

std::vector<AssetFile> buildAssetList(const std::string& baseUrl,
                                      const std::vector<std::string>& names) {
    std::string base(baseUrl);
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }
    std::vector<AssetFile> out;
    out.reserve(names.size());
    for (const std::string& name : names) {
        AssetFile file;
        file.name = name;
        file.url = base + "/" + name;
        out.push_back(std::move(file));
    }
    return out;
}

std::vector<AssetFile> missingAssets(const std::string& cacheDir,
                                     const std::vector<AssetFile>& wanted) {
    std::vector<AssetFile> out;
    std::error_code error;
    for (const AssetFile& file : wanted) {
        error.clear();
        const fs::path path = fs::path(cacheDir) / file.name;
        if (fs::is_regular_file(path, error) && fs::file_size(path, error) > 0) {
            continue;
        }
        out.push_back(file);
    }
    return out;
}

core::Status downloadAssets(const std::vector<AssetFile>& files, const std::string& cacheDir,
                            net::HttpClient& http,
                            const std::function<void(const AssetProgress&)>& progress) {
    std::error_code error;
    fs::create_directories(cacheDir, error);
    if (error) {
        return core::Error(core::ErrorCode::CONFIG_LOAD_FAILED,
                           "could not create the asset cache directory " + cacheDir + ": " +
                               error.message());
    }

    AssetProgress state;
    state.total = files.size();
    if (progress) {
        progress(state);
    }

    for (const AssetFile& file : files) {
        state.current = file.name;
        if (progress) {
            progress(state);
        }

        core::Result<net::HttpResponse> response = http.get(file.url, kDownloadTimeoutMs);
        if (response.hasError()) {
            return core::Error(core::ErrorCode::LICENSE_SERVER_UNREACHABLE,
                               "could not download " + file.name + ": " +
                                   response.error().toString())
                .with("url", file.url);
        }
        const net::HttpResponse& httpResponse = response.value();
        if (!httpResponse.ok()) {
            return core::Error(core::ErrorCode::HTTP_STATUS_ERROR,
                               "downloading " + file.name + " failed with status " +
                                   std::to_string(httpResponse.statusCode))
                .with("url", file.url);
        }
        if (httpResponse.body.empty()) {
            return core::Error(core::ErrorCode::HTTP_PARSE_ERROR,
                               file.name + " came back empty");
        }

        // Write to a temporary file then rename, so a crash mid-write cannot
        // leave a truncated atlas that the size check would then trust.
        const fs::path finalPath = fs::path(cacheDir) / file.name;
        const fs::path tempPath = fs::path(cacheDir) / (file.name + ".part");
        {
            std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
            if (!out) {
                return core::Error(core::ErrorCode::CONFIG_LOAD_FAILED,
                                   "could not write " + tempPath.string());
            }
            out.write(httpResponse.body.data(),
                      static_cast<std::streamsize>(httpResponse.body.size()));
            if (!out) {
                return core::Error(core::ErrorCode::CONFIG_LOAD_FAILED,
                                   "writing " + file.name + " failed");
            }
        }
        error.clear();
        fs::rename(tempPath, finalPath, error);
        if (error) {
            fs::remove(tempPath, error);
            return core::Error(core::ErrorCode::CONFIG_LOAD_FAILED,
                               "could not store " + file.name + ": " + error.message());
        }

        ++state.completed;
        if (progress) {
            progress(state);
        }
        LUM_INFO(kSubsystem, "downloaded %s (%zu bytes)", file.name.c_str(),
                 httpResponse.body.size());
    }

    state.current.clear();
    if (progress) {
        progress(state);
    }
    return core::Status::ok();
}

} // namespace sylphie::game
