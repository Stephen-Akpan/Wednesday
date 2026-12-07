#pragma once

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace Wesd::serialization::detail
{
    inline std::string read_text_file(const std::filesystem::path& p_path)
    {
        std::ifstream input(p_path, std::ios::binary | std::ios::ate);
        if (!input)
            throw std::runtime_error("cannot open file: " + p_path.string());

        const std::ifstream::pos_type end = input.tellg();
        if (end < 0 || static_cast<std::uintmax_t>(end) >
                static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max()))
        {
            throw std::runtime_error("file size is invalid or too large: " + p_path.string());
        }

        std::string contents(static_cast<std::size_t>(end), '\0');
        input.seekg(0, std::ios::beg);
        if (!contents.empty())
        {
            input.read(contents.data(), static_cast<std::streamsize>(contents.size()));
            if (!input || input.gcount() != static_cast<std::streamsize>(contents.size()))
                throw std::runtime_error("failed to read complete file: " + p_path.string());
        }
        return contents;
    }

    inline void write_text_file(
        const std::filesystem::path& p_path,
        std::string_view p_contents)
    {
        std::ofstream output(p_path, std::ios::binary | std::ios::trunc);
        if (!output)
            throw std::runtime_error("cannot open file for writing: " + p_path.string());
        output.write(p_contents.data(), static_cast<std::streamsize>(p_contents.size()));
        if (!output)
            throw std::runtime_error("failed to write file: " + p_path.string());
    }

    inline nlohmann::json parse_json(
        std::string_view p_source,
        const std::string& p_description)
    {
        try
        {
            return nlohmann::json::parse(p_source);
        }
        catch (const nlohmann::json::exception& exception)
        {
            throw std::invalid_argument(
                "invalid JSON in " + p_description + ": " + exception.what());
        }
    }
}
