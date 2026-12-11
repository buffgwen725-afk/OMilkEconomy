// SPDX-License-Identifier: GPL-3.0-or-later
// Portrait support for the Magelight Management roster. User-supplied images
// win. Missing portraits are rendered from the NPC's actual head and body with
// the optional Mesh Rendering Framework, one per UI refresh, and cached as PNG
// files under portraits/generated. When rendering is disabled or unavailable,
// a packaged cartoon bust for the actor's race/sex is used.

#include "OME/Portraits.h"

#include "OME/Bloodline.h"
#include "OME/Config.h"
#include "OME/Factions.h"
#include "OME/PortraitRender.h"

#include <RE/A/Actor.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
    constexpr char kBase64[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    constexpr std::uintmax_t kMaxCustomBytes = 4 * 1024 * 1024;
    constexpr std::uintmax_t kMaxGeneratedBytes = 2 * 1024 * 1024;

    [[nodiscard]] std::string base64(const std::uint8_t* a_data,
        std::size_t a_size)
    {
        std::string out;
        out.reserve((a_size + 2) / 3 * 4);
        std::size_t i = 0;
        while (i + 2 < a_size) {
            const auto value = (static_cast<std::uint32_t>(a_data[i]) << 16) |
                               (static_cast<std::uint32_t>(a_data[i + 1]) << 8) |
                               static_cast<std::uint32_t>(a_data[i + 2]);
            out.push_back(kBase64[(value >> 18) & 0x3F]);
            out.push_back(kBase64[(value >> 12) & 0x3F]);
            out.push_back(kBase64[(value >> 6) & 0x3F]);
            out.push_back(kBase64[value & 0x3F]);
            i += 3;
        }
        const auto rest = a_size - i;
        if (rest == 1) {
            const auto value = static_cast<std::uint32_t>(a_data[i]) << 16;
            out.push_back(kBase64[(value >> 18) & 0x3F]);
            out.push_back(kBase64[(value >> 12) & 0x3F]);
            out += "==";
        } else if (rest == 2) {
            const auto value = (static_cast<std::uint32_t>(a_data[i]) << 16) |
                               (static_cast<std::uint32_t>(a_data[i + 1]) << 8);
            out.push_back(kBase64[(value >> 18) & 0x3F]);
            out.push_back(kBase64[(value >> 12) & 0x3F]);
            out.push_back(kBase64[(value >> 6) & 0x3F]);
            out.push_back('=');
        }
        return out;
    }

    [[nodiscard]] std::string base64(const std::vector<std::uint8_t>& a_data)
    {
        return base64(a_data.data(), a_data.size());
    }

    struct FileCache
    {
        std::filesystem::path path;
        std::filesystem::file_time_type mtime{};
        std::string uri;
    };

    std::mutex g_mutex;
    std::unordered_map<std::uint32_t, FileCache> g_external;
    std::unordered_map<std::uint32_t, FileCache> g_generated;
    std::unordered_map<std::string, FileCache> g_fallbacks;

    [[nodiscard]] std::string mimeFor(
        const std::filesystem::path& a_path)
    {
        auto ext = a_path.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext == ".jpg" || ext == ".jpeg") {
            return "image/jpeg";
        }
        if (ext == ".webp") {
            return "image/webp";
        }
        return "image/png";
    }

    [[nodiscard]] std::optional<std::filesystem::path> externalPath(
        std::uint32_t a_formID)
    {
        static constexpr std::array<const char*, 4> kExtensions{
            ".png", ".jpg", ".jpeg", ".webp"
        };
        const auto upper = std::format("{:08X}", a_formID);
        const auto lower = std::format("{:08x}", a_formID);
        std::error_code ec;
        const auto findIn = [&](const std::filesystem::path& a_dir)
            -> std::optional<std::filesystem::path> {
            for (const auto* ext : kExtensions) {
                for (const auto* stem : { upper.c_str(), lower.c_str() }) {
                    for (const auto prefix : { "", "portrait_" }) {
                        auto path = a_dir /
                            (std::string(prefix) + stem + ext);
                        if (std::filesystem::is_regular_file(path, ec) &&
                            !ec) {
                            return path;
                        }
                    }
                }
            }
            return std::nullopt;
        };

        // User-supplied portraits live beside the user settings so they do
        // not have to be written into the deployed mod folder. Packaged
        // portraits remain a read-only fallback.
        if (const auto user = OME::Config::Directory(); user) {
            if (auto path = findIn(*user / "portraits"); path) {
                return path;
            }
        }
        if (const auto data = OME::Config::DataDirectory(); data) {
            if (auto path = findIn(*data / "portraits"); path) {
                return path;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::pair<std::uint32_t, std::uint32_t>>
        pngSize(const std::filesystem::path& a_path)
    {
        std::ifstream input(a_path, std::ios::binary);
        if (!input) {
            return std::nullopt;
        }
        std::array<unsigned char, 24> header{};
        input.read(reinterpret_cast<char*>(header.data()),
            static_cast<std::streamsize>(header.size()));
        if (!input) {
            return std::nullopt;
        }
        static constexpr std::array<unsigned char, 8> kSignature{
            0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A
        };
        if (!std::equal(kSignature.begin(), kSignature.end(),
                header.begin())) {
            return std::nullopt;
        }
        const auto width = (static_cast<std::uint32_t>(header[16]) << 24) |
                           (static_cast<std::uint32_t>(header[17]) << 16) |
                           (static_cast<std::uint32_t>(header[18]) << 8) |
                           static_cast<std::uint32_t>(header[19]);
        const auto height = (static_cast<std::uint32_t>(header[20]) << 24) |
                            (static_cast<std::uint32_t>(header[21]) << 16) |
                            (static_cast<std::uint32_t>(header[22]) << 8) |
                            static_cast<std::uint32_t>(header[23]);
        return std::pair{ width, height };
    }

    [[nodiscard]] std::optional<std::filesystem::path> generatedPath(
        std::uint32_t a_formID)
    {
        const auto userDir = OME::Config::Directory();
        if (!userDir) {
            return std::nullopt;
        }
        const auto dir = *userDir / "portraits" / "generated";
        const auto wanted = OME::Config::Get().portraits.resolution >= 384 ?
                                512u :
                                256u;
        std::error_code ec;

        const auto current = dir /
            std::format("{:08X}_{}.png", a_formID, wanted);
        if (std::filesystem::is_regular_file(current, ec) && !ec) {
            return current;
        }

        // Legacy files used <FormID>.png before the resolution setting.
        for (const auto& legacy : {
                 dir / std::format("{:08X}.png", a_formID),
                 dir / std::format("{:08x}.png", a_formID) }) {
            if (!std::filesystem::is_regular_file(legacy, ec) || ec) {
                continue;
            }
            const auto size = pngSize(legacy);
            if (size && size->first == wanted && size->second == wanted) {
                return legacy;
            }
        }
        return std::nullopt;
    }

    template <class Key>
    [[nodiscard]] std::string loadCached(
        std::unordered_map<Key, FileCache>& a_cache,
        const Key& a_key,
        const std::filesystem::path& a_path,
        std::uintmax_t a_maxBytes)
    {
        std::error_code ec;
        const auto size = std::filesystem::file_size(a_path, ec);
        if (ec || size == 0 || size > a_maxBytes) {
            return {};
        }
        const auto mtime = std::filesystem::last_write_time(a_path, ec);
        if (ec) {
            return {};
        }
        {
            std::lock_guard lock(g_mutex);
            const auto it = a_cache.find(a_key);
            if (it != a_cache.end() && it->second.path == a_path &&
                it->second.mtime == mtime) {
                return it->second.uri;
            }
        }
        std::ifstream input(a_path, std::ios::binary);
        if (!input) {
            return {};
        }
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        input.read(reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        if (!input) {
            return {};
        }
        auto uri = "data:" + mimeFor(a_path) + ";base64," +
                   base64(bytes);
        {
            std::lock_guard lock(g_mutex);
            a_cache[a_key] = { a_path, mtime, uri };
        }
        return uri;
    }

    [[nodiscard]] std::string externalPortrait(std::uint32_t a_formID)
    {
        const auto path = externalPath(a_formID);
        return path ? loadCached(g_external, a_formID, *path,
                          kMaxCustomBytes) :
                      std::string{};
    }

    [[nodiscard]] std::string generatedPortrait(std::uint32_t a_formID)
    {
        const auto path = generatedPath(a_formID);
        return path ? loadCached(g_generated, a_formID, *path,
                          kMaxGeneratedBytes) :
                      std::string{};
    }

    [[nodiscard]] std::string fallbackKey(RE::Actor* a_actor)
    {
        const bool male = OME::Factions::IsMale(a_actor);
        if (OME::Bloodline::IsWerewolf(a_actor)) {
            return male ? "werewolf_male" : "werewolf_female";
        }
        if (OME::Bloodline::IsVampire(a_actor)) {
            return male ? "vampire_male" : "vampire_female";
        }
        using Race = OME::Bloodline::Race;
        switch (OME::Bloodline::DetectRace(a_actor)) {
        case Race::Nord:
            return male ? "nord_male" : "nord_female";
        case Race::Imperial:
            return male ? "imperial_male" : "imperial_female";
        case Race::Breton:
            return male ? "breton_male" : "breton_female";
        case Race::Redguard:
            return male ? "redguard_male" : "redguard_female";
        case Race::Altmer:
            return male ? "altmer_male" : "altmer_female";
        case Race::Bosmer:
            return male ? "bosmer_male" : "bosmer_female";
        case Race::Dunmer:
            return male ? "dunmer_male" : "dunmer_female";
        case Race::Orsimer:
            return male ? "orsimer_male" : "orsimer_female";
        case Race::Khajiit:
            return male ? "khajiit_male" : "khajiit_female";
        case Race::Argonian:
            return male ? "argonian_male" : "argonian_female";
        default:
            return male ? "default_male" : "default_female";
        }
    }

    [[nodiscard]] std::string fallbackPortrait(RE::Actor* a_actor)
    {
        const auto data = OME::Config::DataDirectory();
        if (!data) {
            return {};
        }
        const auto dir = *data / "portraits" / "fallbacks";
        const auto key = fallbackKey(a_actor);
        const auto exists = [](const std::filesystem::path& a_path) {
            std::error_code error;
            return std::filesystem::is_regular_file(a_path, error) && !error;
        };
        auto path = dir / (key + ".png");
        if (!exists(path)) {
            path = dir /
                (OME::Factions::IsMale(a_actor) ? "default_male.png" :
                                                  "default_female.png");
        }
        if (!exists(path)) {
            path = dir / "placeholder.png";
        }
        if (!exists(path)) {
            return {};
        }
        return loadCached(g_fallbacks, key, path, kMaxCustomBytes);
    }
}

namespace OME::Portraits
{
    std::string DataUri(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return {};
        }
        const auto id = a_actor->GetFormID();
        if (auto external = externalPortrait(id); !external.empty()) {
            return external;
        }
        const auto& settings = OME::Config::Get();
        if (settings.portraits.renderWithMrf) {
            if (auto generated = generatedPortrait(id); !generated.empty()) {
                // Keep showing the existing PNG. Queue() only enqueues when the
                // appearance signature changed, and the worker replaces the
                // file atomically once the new render is ready.
                if (PortraitRender::Available()) {
                    (void)PortraitRender::Queue(a_actor);
                }
                return generated;
            }
            if (PortraitRender::Available()) {
                if (PortraitRender::IsPending(id)) {
                    return {};
                }
                if (PortraitRender::Queue(a_actor)) {
                    return {};
                }
            }
        }
        return fallbackPortrait(a_actor);
    }

    bool ProcessPending(std::size_t a_max)
    {
        if (a_max == 0) {
            return false;
        }
        return PortraitRender::Poll();
    }

    bool IsPending(std::uint32_t a_formID)
    {
        return PortraitRender::IsPending(a_formID);
    }

    bool HasPending()
    {
        return PortraitRender::HasPending();
    }

    void CancelPending()
    {
        PortraitRender::Cancel();
    }

    void Clear()
    {
        PortraitRender::Clear();
        std::lock_guard lock(g_mutex);
        g_external.clear();
        g_generated.clear();
        g_fallbacks.clear();
    }
}
