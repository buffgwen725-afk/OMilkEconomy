// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>

namespace OME
{
    class Locale
    {
    public:
        // Reads locale.ini and selects a language. Unknown languages and keys
        // fall back to English, then to the key itself.
        static void Load(const std::filesystem::path& a_path, std::string_view a_language);

        [[nodiscard]] static std::string Get(std::string_view a_key);

        // Lower-case language code selected from settings ("en", "es", "zh-cn").
        [[nodiscard]] static std::string_view Language() noexcept { return language_; }

        // Monotonic revision incremented on every Load(); UI caches can use it
        // to invalidate localized text without polling strings.
        [[nodiscard]] static std::uint32_t Revision() noexcept;

    private:
        using Table = std::unordered_map<std::string, std::string>;

        static std::unordered_map<std::string, Table> tables_;
        static std::string                          language_;
        static std::uint32_t                        revision_;
    };
}
