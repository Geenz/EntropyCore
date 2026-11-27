/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file Renderer.cpp
 * @brief Renders template sets and partials with normalized line endings
 */

#include "Renderer.h"

#include "Report.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <inja/inja.hpp>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <sstream>
#include <string_view>
#include <system_error>
#include <utility>

namespace Volary::Core::Bind
{

void Renderer::noteDependency(const std::filesystem::path& path) const {
    if (_dependencies != nullptr) {
        _dependencies->insert(std::filesystem::absolute(path));
    }
}

// Engine settings every template is parsed and rendered with.
void Renderer::configureEnvironment(inja::LexerConfig& configuration) {
    configuration.trim_blocks = true;
    configuration.lstrip_blocks = true;
}

// Callbacks every template in the set may call; warnings go to the run's Report when one is attached.
void Renderer::configureFunctions(inja::FunctionStorage& functions, const std::filesystem::path& setDirectory) const {
    const auto path = setDirectory.generic_u8string();
    const std::string setText(path.begin(), path.end());

    functions.add_callback("warning", 1, [this, setText](inja::Arguments& arguments) {
        const std::string message = arguments.at(0)->get<std::string>();

        if (_report != nullptr) {
            _report->warning(Json(), std::format("{}: {}", setText, message));
        }

        return inja::json();
    });

    functions.add_callback("warning", 2, [this, setText](inja::Arguments& arguments) {
        const Json location = *arguments.at(0);
        const std::string message = arguments.at(1)->get<std::string>();

        if (_report != nullptr) {
            _report->warning(location, std::format("{}: {}", setText, message));
        }

        return inja::json();
    });
}

// Every *.inja file under setDirectory, relative to it, in path order.
std::vector<std::filesystem::path> Renderer::templateFiles(const std::filesystem::path& setDirectory) {
    std::vector<std::filesystem::path> files;

    for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator(setDirectory)) {
        if (entry.is_regular_file() && entry.path().extension() == ".inja") {
            files.push_back(std::filesystem::relative(entry.path(), setDirectory));
        }
    }

    std::sort(files.begin(), files.end());
    return files;
}

// text with every CRLF turned into LF.
std::string Renderer::withLineFeeds(std::string_view text) {
    std::string result;
    result.reserve(text.size());

    for (size_t index = 0; index < text.size(); ++index) {
        const bool isCarriageReturnLineFeed = text[index] == '\r' && index + 1 < text.size() && text[index + 1] == '\n';

        if (!isCarriageReturnLineFeed) {
            result.push_back(text[index]);
        }
    }

    return result;
}

// relative rendered with data, CRLF turned into LF; throws a runtime_error naming templatePath.
std::string Renderer::renderTemplate(std::map<std::string, inja::Template>& templates,
                                     const std::filesystem::path& templatePath, const nlohmann::json& data,
                                     const inja::FunctionStorage& functions) const {
    const auto path = templatePath.generic_u8string();
    const std::string pathText(path.begin(), path.end());

    try {
        inja::LexerConfig lexerConfiguration;
        configureEnvironment(lexerConfiguration);
        const inja::ParserConfig parserConfiguration;
        inja::Parser parser(parserConfiguration, lexerConfiguration, templates, functions);
        inja::Template parsed(inja::Parser::load_file(templatePath));
        parser.parse_into_template(parsed, templatePath);

        noteDependency(templatePath);

        if (_dependencies != nullptr) {
            for (const auto& [filename, included] : templates) {
                noteDependency(std::filesystem::u8path(filename));
            }
        }

        std::ostringstream output;
        inja::Renderer(inja::RenderConfig(), templates, functions).render_to(output, parsed, data);
        return withLineFeeds(output.str());
    } catch (const inja::InjaError& error) {
        std::string locationNote;

        if (error.location.line != 0) {
            locationNote =
                std::format(" (at {}:{} in it or a partial it includes)", error.location.line, error.location.column);
        }

        throw Error(
            std::format("{}: error: {}{}", pathText, error.message, locationNote));
    } catch (const nlohmann::json::exception& exception) {
        throw Error(std::format("{}: error: {}", pathText, exception.what()));
    }
}

std::vector<OutputFile> Renderer::renderSet(const std::filesystem::path& setDirectory, const Json& data,
                                            const std::string& name) const {
    const std::vector<std::filesystem::path> templates = templateFiles(setDirectory);

    // Each file alone, its includes unresolved, so a syntax error names the file it is in.
    inja::LexerConfig lexerConfiguration;
    configureEnvironment(lexerConfiguration);
    inja::ParserConfig checkerConfiguration;
    checkerConfiguration.search_included_templates_in_files = false;
    inja::FunctionStorage functions;
    configureFunctions(functions, setDirectory);
    inja::TemplateStorage checkedTemplates;
    inja::Parser checker(checkerConfiguration, lexerConfiguration, checkedTemplates, functions);

    for (const std::filesystem::path& relative : templates) {
        try {
            const auto templatePath = setDirectory / relative;
            inja::Template parsed(inja::Parser::load_file(templatePath));
            checker.parse_into_template(parsed, templatePath);

            noteDependency(templatePath);
        } catch (const inja::InjaError& error) {
            const auto path = (setDirectory / relative).generic_u8string();
            const std::string pathText(path.begin(), path.end());
            throw Error(std::format("{}:{}:{}: error: {}", pathText,
                                                 error.location.line, error.location.column, error.message));
        }
    }

    inja::TemplateStorage includedTemplates;
    const inja::json converted = data;
    std::vector<OutputFile> files;

    for (const std::filesystem::path& relative : templates) {
        if (relative.has_parent_path()) {
            continue;
        }

        std::string text = renderTemplate(includedTemplates, setDirectory / relative, converted, functions);
        const auto stemText = relative.stem().generic_u8string();
        files.push_back(OutputFile{std::format("{}.{}", name, std::string(stemText.begin(), stemText.end())),
            std::move(text)});
    }

    if (files.empty()) {
        const auto path = setDirectory.generic_u8string();
        const std::string pathText(path.begin(), path.end());
        throw Error(
            std::format("{}: error: no top-level template (*.inja) to render", pathText));
    }

    return files;
}

}  // namespace Volary::Core::Bind
