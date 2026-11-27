/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include "LineEdit.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <string_view>
#include <utility>

namespace EntropyEngine::Core::FileSystem {

namespace {

struct ParsedText {
    std::vector<std::string> lines;
    size_t crlfCount = 0;
    size_t lfCount = 0;
    bool finalNewline = false;
};

ParsedText parseLines(const std::vector<uint8_t>& content) {
    ParsedText parsed;

    if (content.empty()) {
        return parsed;
    }

    parsed.finalNewline = content.back() == '\n';
    size_t start = 0;

    for (size_t index = 0; index < content.size(); ++index) {
        if (content[index] != '\n') {
            continue;
        }

        size_t end = index;

        if (end > start && content[end - 1] == '\r') {
            --end;
            ++parsed.crlfCount;
        } else {
            ++parsed.lfCount;
        }

        parsed.lines.emplace_back(reinterpret_cast<const char*>(content.data()) + start, end - start);
        start = index + 1;
    }

    if (start < content.size()) {
        parsed.lines.emplace_back(reinterpret_cast<const char*>(content.data()) + start, content.size() - start);
    }

    return parsed;
}

/// Indices of the changes of one kind, ordered by line then list position, both descending.
std::vector<size_t> indicesOfKind(const std::vector<LineChange>& changes, LineChange::Kind kind) {
    std::vector<size_t> indices;

    for (size_t index = 0; index < changes.size(); ++index) {
        if (changes[index].kind == kind) {
            indices.push_back(index);
        }
    }

    std::sort(indices.begin(), indices.end(), [&changes](size_t left, size_t right) {
        if (changes[left].line != changes[right].line) {
            return changes[left].line > changes[right].line;
        }

        return left > right;
    });

    return indices;
}

}  // namespace

EditFunction makeLineEdit(std::vector<LineChange> changes) {
    return [changes = std::move(changes)](std::vector<uint8_t>& content) -> bool {
        ParsedText parsed = parseLines(content);
        std::vector<std::string>& lines = parsed.lines;

        for (const size_t index : indicesOfKind(changes, LineChange::Kind::Delete)) {
            const size_t line = changes[index].line;

            if (line < lines.size()) {
                lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(line));
            }
        }

        for (const size_t index : indicesOfKind(changes, LineChange::Kind::Insert)) {
            const size_t line = changes[index].line;

            if (line > lines.size()) {
                lines.resize(line);
            }

            lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(line), changes[index].text);
        }

        std::map<size_t, std::string_view> replacements;

        for (const LineChange& change : changes) {
            if (change.kind == LineChange::Kind::Replace) {
                replacements[change.line] = change.text;
            }
        }

        if (!replacements.empty() && replacements.rbegin()->first >= lines.size()) {
            lines.resize(replacements.rbegin()->first);
            lines.emplace_back();
        }

        for (const auto& [line, text] : replacements) {
            lines[line] = std::string(text);
        }

        for (const LineChange& change : changes) {
            if (change.kind == LineChange::Kind::Append) {
                lines.push_back(change.text);
            }
        }

        std::string_view eol = "\n";

        if (parsed.crlfCount > parsed.lfCount) {
            eol = "\r\n";
        }

        std::string output;

        for (size_t index = 0; index < lines.size(); ++index) {
            if (index > 0) {
                output.append(eol);
            }

            output.append(lines[index]);
        }

        if (!lines.empty() && parsed.finalNewline) {
            output.append(eol);
        }

        content.assign(output.begin(), output.end());
        return true;
    };
}

}  // namespace EntropyEngine::Core::FileSystem
