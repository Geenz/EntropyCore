/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/**
 * @file MockTool.cpp
 * @brief Deterministic host generator for CMake scheduling and freshness tests
 */

#include <filesystem>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <sstream>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace
{

std::string read(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void write(const std::filesystem::path& path, const std::string& text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string dependency(const std::filesystem::path& path)
{
    std::string result;

    for (char8_t character : path.generic_u8string())
    {
        if (character == ' ' || character == '#' || character == ':')
        {
            result += '\\';
        }

        if (character == '$')
        {
            result += '$';
        }

        result += static_cast<char>(character);
    }

    return result;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** wideArguments) {
    std::vector<std::string> argumentStorage(static_cast<std::size_t>(argc));

    for (int index = 0; index < argc; ++index) {
        const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wideArguments[index], -1,
            nullptr, 0, nullptr, nullptr);

        if (length <= 0) {
            return 2;
        }

        std::string& argument = argumentStorage[index];
        argument.resize(static_cast<std::size_t>(length));

        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wideArguments[index], -1,
            argument.data(), length, nullptr, nullptr) != length) {
            return 2;
        }

        argument.pop_back();
    }

    std::vector<char*> argumentPointers;
    argumentPointers.reserve(argumentStorage.size() + 1);

    for (std::string& argument : argumentStorage) {
        argumentPointers.push_back(argument.data());
    }

    argumentPointers.push_back(nullptr);
    char** argv = argumentPointers.data();
#else
int main(int argc, char** argv) {
#endif
    // Model the selected parser host's private enumeration request. Registered
    // neutral producers are not required to implement this request themselves.
    if (argc == 3 && std::string(argv[1]) == "--entropy-internal-directory-entries")
    {
#ifdef MOCK_NEUTRAL_GENERATOR
        std::cerr << "The registered neutral producer is not the parser host.\n";
        return 2;
#else
        try
        {
            std::ostringstream entries;
            entries << '[';
            std::string separator;
            std::set<std::filesystem::path> ancestors;
            const auto visit = [&](const auto& self, const std::filesystem::path& path,
                                   const std::filesystem::path& relative) -> void
            {
                const auto canonical = std::filesystem::canonical(path);
                if (!ancestors.insert(canonical).second)
                {
                    return;
                }
                for (const auto& entry : std::filesystem::directory_iterator(path))
                {
                    const auto name = relative / entry.path().filename();
                    entries << separator << '"';
                    for (const unsigned char character : name.generic_u8string())
                    {
                        if (character == '\\' || character == '"')
                        {
                            entries << '\\' << character;
                        }
                        else if (character < 32)
                        {
                            entries << "\\u00" << std::hex << std::setw(2) << std::setfill('0')
                                    << static_cast<unsigned int>(character) << std::dec;
                        }
                        else
                        {
                            entries << character;
                        }
                    }
                    entries << '"';
                    separator = ",";
                    if (entry.is_directory())
                    {
                        self(self, entry.path(), name);
                    }
                }
                ancestors.erase(canonical);
            };
            visit(visit, std::filesystem::u8path(argv[2]), {});
            std::cout << entries.str() << "]\n";
            return 0;
        }
        catch (const std::exception& exception)
        {
            std::cerr << exception.what() << '\n';
            return 1;
        }
#endif
    }
    if (argc == 4 && (std::string(argv[1]) == "--rewrite-preserving-time" ||
                     std::string(argv[1]) == "--append-preserving-time"))
    {
        const std::filesystem::path path = std::filesystem::u8path(argv[2]);
        const auto previous = std::filesystem::last_write_time(path);
        write(path, (std::string(argv[1]) == "--append-preserving-time" ? read(path) : std::string()) + argv[3]);
        std::filesystem::last_write_time(path, previous);
        return 0;
    }
    std::map<std::string, std::string> arguments;
    std::vector<std::string> modules;

    for (int index = 1; index < argc; ++index)
    {
        const std::string key = argv[index];

        if (key == "--describe-only")
        {
            arguments[key] = "true";
            continue;
        }

        if (++index == argc)
        {
            return 2;
        }

        arguments[key] = argv[index];

        if (key == "--generate")
        {
            modules.emplace_back(argv[index]);
        }
    }

    const std::filesystem::path output = std::filesystem::u8path(arguments["--output-dir"]);
    const std::string name = arguments["--name"];
    std::filesystem::create_directories(output);
    const auto publish = [&](const std::filesystem::path& relative, const std::string& text)
    {
        write(output / relative, text);
    };
    const auto publishInventory = [&]()
    {
        std::vector<std::string> products;

        for (const auto& entry : std::filesystem::recursive_directory_iterator(output))
        {
            const auto relativeBytes = std::filesystem::relative(entry.path(), output).generic_u8string();
            const std::string relative(relativeBytes.begin(), relativeBytes.end());

            if (entry.is_regular_file() && relative != "parse.log" && relative != "render.log" &&
                relative != "." + name + ".outputs.json")
            {
                products.push_back(relative);
            }
        }

        std::sort(products.begin(), products.end());
        std::ostringstream inventory;
        inventory << "{\"format_version\":1,\"outputs\":{";
        const char* separator = "";

        for (const auto& product : products)
        {
            inventory << separator << std::quoted(product) << ":\"fixture\"";
            separator = ",";
        }

        inventory << "}}\n";
        write(output / ("." + name + ".outputs.json"), inventory.str());
    };

    if (arguments.contains("--describe-only"))
    {
        std::ifstream headers(std::filesystem::u8path(arguments["--header-list"]));
        std::string first;
        std::getline(headers, first);

        if (!first.empty() && first.back() == '\r')
        {
            first.pop_back();
        }

        const std::filesystem::path header = std::filesystem::u8path(first);
        const std::filesystem::path detail = header.parent_path() / "Detail.h";
        std::string listed;

        while (std::getline(headers, listed))
        {
            if (!listed.empty() && listed.back() == '\r')
            {
                listed.pop_back();
            }

            if (!listed.empty() && !std::filesystem::is_regular_file(std::filesystem::u8path(listed)))
            {
                std::cerr << "invalid declared header: " << listed;
                return 6;
            }
        }

        if (std::filesystem::exists(header.parent_path() / "Fail"))
        {
            std::cerr << "intentional description failure\n";
            return 3;
        }

        const std::string flags = read(std::filesystem::u8path(arguments["--response-file"]));

        if (read(header).find("REQUIRE_STANDARD_23") != std::string::npos &&
            flags.find("std=c++23") == std::string::npos && flags.find("std=gnu++23") == std::string::npos)
        {
            std::cerr << "missing effective C++23 requirement: " << flags;
            return 4;
        }

        const std::string contents = read(detail);
        const auto position = contents.find("FIXTURE_VALUE ");
        const int value = position == std::string::npos ? 7 : std::stoi(contents.substr(position + 14));
        const std::filesystem::path description = output / (name + ".description.json");
        publish(name + ".description.json", std::to_string(value));
        std::string dependencies = dependency(description) + ": " + dependency(header);
        std::ostringstream structured;
        const auto headerBytes = header.generic_u8string();
        structured << "[" << std::quoted(std::string(headerBytes.begin(), headerBytes.end()));

        if (std::filesystem::exists(detail))
        {
            dependencies += " " + dependency(detail);
            const auto detailBytes = detail.generic_u8string();
            structured << "," << std::quoted(std::string(detailBytes.begin(), detailBytes.end()));
        }
        structured << "]";
        publish(name + ".d", dependencies + "\n# entropy-reflect-dependencies " + structured.str() + "\n");
        publishInventory();
        std::ofstream(output / "parse.log", std::ios::app) << "parse\n";
        const std::filesystem::path change = header.parent_path() / "ChangeDuringParse";

        if (std::filesystem::exists(change))
        {
            write(detail, read(change));
            std::filesystem::remove(change);
        }

        return 0;
    }

    const std::string value = read(std::filesystem::u8path(arguments["--description"]));

    if (value.empty())
    {
        std::cerr << "description was not generated before its consumer\n";
        return 5;
    }
    if (modules.empty())
    {
        const std::filesystem::path profile = std::filesystem::u8path(arguments["--profile"]);
        std::string includedText;
        std::ostringstream renderDependencies;
        renderDependencies << "# entropy-reflect-dependencies [";
        const char* separator = "";

        for (const char* filename : {"render-a.txt", "render;dependency.txt", "render-a.txt"}) {
            const auto included = profile.parent_path() / filename;

            if (std::filesystem::is_regular_file(included)) {
                includedText += read(included);
                const auto encoded = included.generic_u8string();
                renderDependencies << separator << std::quoted(std::string(encoded.begin(), encoded.end()));
                separator = ",";
            }
        }

        renderDependencies << "]\n";
        publish("schema.usda", "schema " + name + " " + value + "\n" + read(profile) + includedText);
        const auto profileBytes = profile.generic_u8string();
        publish("details/component.metadata.json", "component " + value + "\nprofile " +
            std::string(profileBytes.begin(), profileBytes.end()));
        for (const char* extension : {"exports.json", "compat.json", "bound.json"})
        {
            publish(name + "." + extension, "{}\n");
        }

        publish(name + ".render.d", renderDependencies.str());
        publishInventory();
        std::ofstream(output / "render.log", std::ios::app) << "schema\n";
        return 0;
    }

    bool swig = false;
    bool reflect = false;

    for (const std::string& module : modules)
    {
        swig |= module == "Swig";
        reflect |= module == "Reflect";
    }

    if (reflect)
    {
        publish(name + ".reflect.h", "#pragma once\ninline constexpr int " + name + "_reflected = " + value + ";\n");
        publish(name + ".reflect.cpp", "#include \"" + name + ".reflect.h\"\n");
    }

    if (swig)
    {
        publish(name + ".i", "%module " + name + "\n#pragma SWIG nowarn=524\n");
    }

    for (const char* extension : {"exports.json", "compat.json", "bound.json"})
    {
        publish(name + "." + extension, "{}\n");
    }
    publish("details/binding.metadata.json", "bindings " + value);
    publish(name + ".render.d", "# entropy-reflect-dependencies []\n");
    publishInventory();

    std::ofstream(output / "render.log", std::ios::app) << "render\n";
    return 0;
}
