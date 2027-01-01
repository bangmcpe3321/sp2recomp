// Read-only RomFS overlays. Bind once at startup; restart after changing mods.
#pragma once
#include <algorithm>
#include <filesystem>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
#include "mounted_content_path.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace nx {
class RomfsMods {
    struct NameLess {
        bool operator()(const std::filesystem::path& a, const std::filesystem::path& b) const {
#ifdef _WIN32
            return CompareStringOrdinal(a.c_str(), int(a.native().size()), b.c_str(), int(b.native().size()), TRUE) == CSTR_LESS_THAN;
#else
            return a < b;
#endif
        }
    };
    struct Layer { std::filesystem::path root; MountedContentPath bound; };
    std::vector<Layer> layers_; // Highest priority first.
    static bool missing(const std::error_code& ec) {
        return ec == std::errc::no_such_file_or_directory;
    }
public:
    void load(const std::filesystem::path& root) {
        namespace fs = std::filesystem;
        layers_.clear();
        std::error_code ec;
        if (!fs::exists(root, ec) && !ec) return;
        if (ec) throw fs::filesystem_error("Read mods root", root, ec);
        MountedContentPath sandbox;
        if (!sandbox.bind(root)) throw std::runtime_error("Invalid mods root");
        std::vector<fs::path> names;
        for (const auto& entry : fs::directory_iterator(root)) {
            const auto name = entry.path().filename();
            if (name.native().front() != '.' && entry.is_directory()) names.push_back(name);
        }
        std::sort(names.begin(), names.end());
        for (auto it = names.rbegin(); it != names.rend(); ++it) {
            // Also accepts an unmodified Atmosphere USA-title directory layout.
            for (const auto& suffix : {fs::path("romfs"), fs::path("atmosphere/contents/01003BC0000A0000/romfs")}) {
                auto relative = (*it / suffix).generic_u8string();
                auto path = sandbox.resolve(std::string(relative.begin(), relative.end()));
                if (path.empty()) throw std::runtime_error("Mod RomFS escapes mods root");
                ec.clear();
                const bool directory = fs::is_directory(path, ec);
                if (ec && !missing(ec)) throw fs::filesystem_error("Read mod RomFS", path, ec);
                if (!directory) {
                    if (!ec && fs::exists(path)) throw std::runtime_error("Mod RomFS is not a directory");
                    continue;
                }
                MountedContentPath bound;
                if (!bound.bind(path)) throw std::runtime_error("Invalid mod RomFS");
                layers_.push_back({path, std::move(bound)});
                break;
            }
        }
    }
    std::vector<std::filesystem::path> roots() const {
        std::vector<std::filesystem::path> result;
        for (const auto& layer : layers_) result.push_back(layer.root);
        return result;
    }
    bool empty() const { return layers_.empty(); }
    std::filesystem::path resolve(const MountedContentPath& base, const std::string& relative) const {
        namespace fs = std::filesystem;
        auto fallback = base.resolve(relative);
        if (fallback.empty()) return {};
        for (const auto& layer : layers_) {
            auto path = layer.bound.resolve(relative);
            if (path.empty()) return {}; // Invalid or escaping override: never fall back.
            std::error_code ec;
            auto status = fs::status(path, ec);
            if (ec && !missing(ec)) return {};
            if (fs::exists(status)) return path;
        }
        return fallback;
    }
    bool list(const MountedContentPath& base, const std::string& relative,
              std::vector<std::filesystem::directory_entry>& output) const {
        namespace fs = std::filesystem;
        auto selected = resolve(base, relative);
        std::error_code ec;
        if (selected.empty() || !fs::is_directory(selected, ec) || ec) return false;
        std::vector<fs::path> directories;
        for (const auto& layer : layers_) directories.push_back(layer.bound.resolve(relative));
        directories.push_back(base.resolve(relative));
        std::map<fs::path, fs::directory_entry, NameLess> merged;
        for (const auto& path : directories) {
            if (path.empty()) return false;
            ec.clear();
            const auto status = fs::status(path, ec);
            if (ec && !missing(ec)) return false;
            if (!fs::exists(status)) continue;
            if (!fs::is_directory(status)) break;
            fs::directory_iterator it(path, ec), end;
            if (ec) return false;
            for (; it != end; it.increment(ec)) {
                if (ec) return false;
                const auto name = it->path().filename();
                if (merged.count(name)) continue;
                const auto u8 = (fs::u8path(relative) / name).generic_u8string();
                auto target = resolve(base, std::string(u8.begin(), u8.end()));
                if (target.empty()) return false;
                // Keep the guest name even when an in-root symlink resolves elsewhere.
                fs::directory_entry entry(it->path(), ec);
                if (ec) return false;
                merged.emplace(name, std::move(entry));
            }
            if (ec) return false;
        }
        output.clear();
        for (auto& [name, entry] : merged) output.push_back(std::move(entry));
        return true;
    }
};
const RomfsMods& romfs_mods();
const std::string& romfs_mods_identity();
}
