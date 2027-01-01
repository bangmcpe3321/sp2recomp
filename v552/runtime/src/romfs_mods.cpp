#include "romfs_mods.h"
#include "recomp_paths.h"
#include "nvn/nvn_shaders.h"
#include <nx/runtime.h>
#include <fstream>

namespace nx {
const RomfsMods& romfs_mods() {
    static const RomfsMods mods = [] {
        RomfsMods result;
        try { result.load(plat::mods_root()); }
        catch (const std::exception& e) { log("mods: initialization failed: %s", e.what()); throw; }
        for (const auto& root : result.roots()) log("mods: RomFS override (highest priority first): %s", root.string().c_str());
        return result;
    }();
    return mods;
}
const std::string& romfs_mods_identity() {
    static const std::string identity = [] {
        const auto roots = romfs_mods().roots();
        if (roots.empty()) return std::string{};
        nvn::Sha1 hash;
        const auto field = [&](const std::string& text) {
            const auto size = std::to_string(text.size()) + ":";
            hash.update(size.data(), size.size()); hash.update(text.data(), text.size());
        };
        field("romfs-mods-v1");
        for (const auto& root : roots) {
            const auto u8 = root.generic_u8string();
            field(std::string(u8.begin(), u8.end()));
            MountedContentPath bound;
            if (!bound.bind(root)) throw std::runtime_error("Cannot bind mod for cache identity");
            std::vector<std::filesystem::path> files;
            for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
                // No linked directories: recursive_directory_iterator would omit their contents.
                if (entry.is_symlink()) throw std::runtime_error("Linked mod content is unsupported for cache identity");
                auto rel = entry.path().lexically_relative(root).generic_u8string();
                auto safe = bound.resolve(std::string(rel.begin(), rel.end()));
                if (safe.empty() || safe != entry.path().lexically_normal())
                    throw std::runtime_error("Linked or escaping mod content is unsupported");
                if (entry.is_directory()) continue;
                if (!entry.is_regular_file()) throw std::runtime_error("Mod content must be regular files");
                files.push_back(entry.path());
            }
            std::sort(files.begin(), files.end());
            field(std::to_string(files.size()));
            for (const auto& file : files) {
                const auto rel = file.lexically_relative(root).generic_u8string();
                field(std::string(rel.begin(), rel.end()));
                const auto size = std::filesystem::file_size(file);
                field(std::to_string(size));
                std::ifstream stream(file, std::ios::binary);
                if (!stream) throw std::runtime_error("Cannot read mod for cache identity");
                char buffer[65536]; uint64_t read = 0;
                while (stream.read(buffer, sizeof buffer) || stream.gcount()) {
                    hash.update(buffer, size_t(stream.gcount())); read += uint64_t(stream.gcount());
                }
                if (!stream.eof() || read != size) throw std::runtime_error("Mod changed or failed while reading cache identity");
            }
        }
        uint8_t digest[20]; hash.finish(digest);
        static const char hex[] = "0123456789abcdef";
        std::string result;
        for (auto byte : digest) { result += hex[byte >> 4]; result += hex[byte & 15]; }
        log("mods: graphics cache identity %s; restart after changing mods", result.c_str());
        return result;
    }();
    return identity;
}
}
