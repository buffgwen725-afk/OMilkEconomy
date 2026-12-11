// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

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

    private:
        using Table = std::unordered_map<std::string, std::string>;

        static std::unordered_map<std::string, Table> tables_;
        static std::string                          language_;
    };
}
