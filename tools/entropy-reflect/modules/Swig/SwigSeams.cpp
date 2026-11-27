/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#include "SwigSeams.h"

#include "bind/Report.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>

namespace Volary::Core::Bind {

namespace {

bool isStringArray(const Json& value) {
    return value.is_array() && std::ranges::all_of(value, [](const Json& item) {
        return item.is_string();
    });
}

std::string manifestFault(const Json& manifest) {
    if (!manifest.is_object()) {
        return "is not a JSON object";
    }

    if (manifest.value("format_version", 0) != 1) {
        return "has an unsupported format_version";
    }

    if (!manifest.contains("name") || !manifest.at("name").is_string() || !manifest.contains("split") ||
        !manifest.at("split").is_boolean()) {
        return "lacks a string name or a boolean split";
    }

    if (!manifest.contains("tool") || !isStringArray(manifest.at("tool"))) {
        return "lacks a tool list of file names";
    }

    if (!manifest.contains("seams") || !manifest.at("seams").is_array()) {
        return "lacks a seams array";
    }

    for (const Json& seam : manifest.at("seams")) {
        if (!seam.is_object() || !seam.contains("name") || !seam.at("name").is_string() || !seam.contains("headers") ||
            !isStringArray(seam.at("headers"))) {
            return "has a seam without a string name and a headers list";
        }
    }

    return {};
}

}  // namespace

SwigSeams::SwigSeams(const ModuleRun& run, const Description& description)
    : _run(run),
      _description(description) {
    std::string error;
    std::optional<Json> manifest;

    if (!run.manifest.empty()) {
        manifest = readManifest(run.manifest, error);
    }

    if (manifest && manifest->at("split").get<bool>() && manifest->at("seams").size() >= 2) {
        _split = true;

        for (const Json& seam : manifest->at("seams")) {
            for (const Json& header : seam.at("headers")) {
                _headerSeams.emplace(header.get<std::string>(), _seams.size());
            }

            _seams.push_back(seam.at("name").get<std::string>());
        }

        return;
    }

    _seams.push_back(run.name);
    _representatives.push_back(0);
    _dependencies.resize(1);
    _order.push_back(0);
}

std::optional<Json> SwigSeams::readManifest(const std::filesystem::path& path, std::string& error) {
    std::ifstream stream(path, std::ios::binary);

    if (!stream) {
        error = std::format("cannot read unit manifest '{}'", path.generic_string());
        return std::nullopt;
    }

    const std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    Json manifest = Json::parse(text, nullptr, false);

    if (manifest.is_discarded()) {
        error = std::format("unit manifest '{}' is not valid JSON", path.generic_string());
        return std::nullopt;
    }

    const std::string fault = manifestFault(manifest);

    if (!fault.empty()) {
        error = std::format("unit manifest '{}' {}", path.generic_string(), fault);
        return std::nullopt;
    }

    return manifest;
}

bool SwigSeams::split() const noexcept {
    return _split;
}

const std::vector<std::string>& SwigSeams::seams() const noexcept {
    return _seams;
}

std::string_view SwigSeams::runtime() const noexcept {
    return _seams.front();
}

std::string_view SwigSeams::functions() const noexcept {
    return _seams.back();
}

void SwigSeams::place(const DeclarationView& declaration) {
    if (!_split || _settled || !declaration) {
        return;
    }

    _placed.push_back(declaration);
}

void SwigSeams::use(const DeclarationView& user, const DeclarationView& used) {
    if (!_split || _settled || !user || !used) {
        return;
    }

    _uses.emplace_back(user, used);
    _placed.push_back(user);
    _placed.push_back(used);
}

void SwigSeams::colocate(const DeclarationView& first, const DeclarationView& second) {
    if (!_split || _settled) {
        return;
    }

    for (const DeclarationView* declaration : {&first, &second}) {
        const DeclarationView anchor = anchorOf(*declaration);

        if (anchor) {
            _pinned.emplace(anchor.id());
            _placed.push_back(anchor);
        }
    }
}

std::string_view SwigSeams::placeInstance(const DeclarationView& primary,
                                          const std::vector<DeclarationView>& components) {
    if (!_split) {
        return _seams.front();
    }

    const size_t seam = latestSeamOf(primary, components);

    if (_settled) {
        return _seams[settledSeamOf(seam)];
    }

    _instances.emplace_back(primary, components);
    return _seams[seam];
}

std::string_view SwigSeams::seamOf(const DeclarationView& declaration) const {
    if (!_split) {
        return _seams.front();
    }

    return _seams[settledSeamOf(rawSeamOf(declaration))];
}

void SwigSeams::settle() {
    if (_settled) {
        return;
    }

    _settled = true;

    if (!_split) {
        return;
    }

    const size_t count = _seams.size();
    const size_t functionsSeam = count - 1;
    SeamEdges edges;
    bool reachesFunctions = false;

    do {
        edges.assign(count, {});
        collectEdges(edges);

        for (size_t seam = 1; seam < count; ++seam) {
            edges[seam].insert(0);
        }

        for (size_t seam = 0; seam < functionsSeam; ++seam) {
            edges[functionsSeam].insert(seam);
        }

        reachesFunctions = mergeCycles(edges);
    } while (reachesFunctions && promoteRuntimeUsers());

    if (reachesFunctions) {
        _run.report->error(Json(), std::format("SWIG seam '{}' uses a declaration placed in '{}', which imports it",
                                               _seams.front(), _seams.back()));
    }

    condense(edges);
    orderSeams();
}

std::vector<std::string> SwigSeams::ordered() const {
    std::vector<std::string> names;

    for (const size_t seam : _order) {
        names.push_back(_seams[seam]);
    }

    return names;
}

std::vector<std::string> SwigSeams::importsOf(std::string_view seam) const {
    const auto found = std::find(_seams.begin(), _seams.end(), seam);

    if (!_split || !_settled || found == _seams.end()) {
        return {};
    }

    std::vector<bool> reached(_seams.size(), false);
    const SeamEdges::value_type& direct = _dependencies[static_cast<size_t>(found - _seams.begin())];
    std::vector<size_t> pending(direct.begin(), direct.end());

    while (!pending.empty()) {
        const size_t next = pending.back();
        pending.pop_back();

        if (reached[next]) {
            continue;
        }

        reached[next] = true;
        pending.insert(pending.end(), _dependencies[next].begin(), _dependencies[next].end());
    }

    std::vector<std::string> imports;

    for (const size_t candidate : _order) {
        if (reached[candidate]) {
            imports.push_back(_seams[candidate]);
        }
    }

    return imports;
}

DeclarationView SwigSeams::anchorOf(const DeclarationView& declaration) const {
    DeclarationView anchor = declaration;

    while (anchor) {
        DeclarationView next = anchor.owner();

        if (!next) {
            next = _description.declaration(Description::scopeRecordIdOf(anchor.json()));
        }

        if (!next) {
            break;
        }

        anchor = next;
    }

    return anchor;
}

size_t SwigSeams::rawSeamOf(const DeclarationView& declaration) const {
    const DeclarationView anchor = anchorOf(declaration);
    const size_t functionsSeam = _seams.size() - 1;

    if (!anchor) {
        return 0;
    }

    if (_pinned.contains(anchor.id()) || anchor.kind() == "function" || anchor.kind() == "variable") {
        return functionsSeam;
    }

    if (isSpecialization(anchor)) {
        return latestSeamOf(anchor.primaryTemplate(), argumentsOf(anchor));
    }

    return headerSeamOf(anchor);
}

size_t SwigSeams::headerSeamOf(const DeclarationView& anchor) const {
    const auto location = anchor.json().find("location");

    if (location == anchor.json().end() || !location->is_object()) {
        return 0;
    }

    const auto file = location->find("file");

    if (file == location->end() || !file->is_string()) {
        return 0;
    }

    const auto listed = _headerSeams.find(file->get_ref<const std::string&>());

    if (listed == _headerSeams.end()) {
        return 0;
    }

    return listed->second;
}

size_t SwigSeams::latestSeamOf(const DeclarationView& primary, const std::vector<DeclarationView>& components) const {
    size_t latest = 0;

    if (primary) {
        latest = rawSeamOf(primary);
    }

    for (const DeclarationView& component : components) {
        latest = std::max(latest, rawSeamOf(component));
    }

    return latest;
}

std::vector<DeclarationView> SwigSeams::argumentsOf(const DeclarationView& record) const {
    std::vector<DeclarationView> arguments;

    for (const Description::TypeEdge& edge : Description::typeEdges(record.json())) {
        if (edge.role != Description::TypeRole::TypeArgument && edge.role != Description::TypeRole::ValueArgument) {
            continue;
        }

        Description::visitTypes(*edge.node, [&](const Description::TypeEdge& child) {
            if (child.role == Description::TypeRole::TemplateArgument) {
                return true;
            }

            const DeclarationView declaration = TypeView(_description, child.node).declaration();

            if (declaration) {
                arguments.push_back(declaration);
            }

            return true;
        });
    }

    return arguments;
}

bool SwigSeams::isSpecialization(const DeclarationView& anchor) const {
    return anchor.kind() == "record" && static_cast<bool>(anchor.primaryTemplate());
}

size_t SwigSeams::settledSeamOf(size_t seam) const {
    if (!_settled) {
        return seam;
    }

    return _representatives[seam];
}

void SwigSeams::collectEdges(SeamEdges& edges) const {
    const auto connect = [&edges](size_t user, size_t used) {
        if (user != used) {
            edges[user].insert(used);
        }
    };

    for (const auto& [user, used] : _uses) {
        connect(rawSeamOf(user), rawSeamOf(used));
    }

    for (const DeclarationView& declaration : _placed) {
        const DeclarationView anchor = anchorOf(declaration);

        if (!anchor || !isSpecialization(anchor)) {
            continue;
        }

        const size_t seam = rawSeamOf(anchor);
        connect(seam, rawSeamOf(anchor.primaryTemplate()));

        for (const DeclarationView& argument : argumentsOf(anchor)) {
            connect(seam, rawSeamOf(argument));
        }
    }

    for (const auto& [primary, components] : _instances) {
        const size_t seam = latestSeamOf(primary, components);
        connect(seam, rawSeamOf(primary));

        for (const DeclarationView& component : components) {
            connect(seam, rawSeamOf(component));
        }
    }
}

bool SwigSeams::mergeCycles(const SeamEdges& edges) {
    const size_t count = edges.size();
    const size_t functionsSeam = count - 1;
    std::vector<std::vector<bool>> reach(count, std::vector<bool>(count, false));

    for (size_t seam = 0; seam < count; ++seam) {
        for (const size_t used : edges[seam]) {
            reach[seam][used] = true;
        }
    }

    for (size_t middle = 0; middle < count; ++middle) {
        for (size_t from = 0; from < count; ++from) {
            if (!reach[from][middle]) {
                continue;
            }

            for (size_t to = 0; to < count; ++to) {
                if (reach[middle][to]) {
                    reach[from][to] = true;
                }
            }
        }
    }

    _representatives.assign(count, 0);

    for (size_t seam = 0; seam < count; ++seam) {
        size_t representative = seam;

        for (size_t other = 0; other < seam; ++other) {
            if (reach[seam][other] && reach[other][seam]) {
                representative = other;
                break;
            }
        }

        if (seam != 0 && reach[seam][functionsSeam] && reach[functionsSeam][seam]) {
            representative = functionsSeam;
        }

        _representatives[seam] = representative;
    }

    return reach[0][functionsSeam];
}

bool SwigSeams::promoteRuntimeUsers() {
    const size_t functionsSeam = _seams.size() - 1;
    bool promoted = false;

    for (const auto& [user, used] : _uses) {
        const DeclarationView anchor = anchorOf(user);

        if (!anchor || rawSeamOf(anchor) != 0 || _representatives[rawSeamOf(used)] != functionsSeam) {
            continue;
        }

        if (_pinned.emplace(anchor.id()).second) {
            promoted = true;
        }
    }

    return promoted;
}

void SwigSeams::condense(const SeamEdges& edges) {
    const size_t count = edges.size();
    const size_t functionsSeam = count - 1;
    _dependencies.assign(count, {});

    for (size_t seam = 0; seam < count; ++seam) {
        const size_t representative = _representatives[seam];

        if (representative != seam) {
            _dependencies[seam].insert(0);
        }

        for (const size_t used : edges[seam]) {
            const size_t target = _representatives[used];

            if (target != representative) {
                _dependencies[representative].insert(target);
            }
        }
    }

    for (size_t seam = 0; seam < functionsSeam; ++seam) {
        _dependencies[functionsSeam].insert(seam);
    }
}

void SwigSeams::orderSeams() {
    const size_t count = _seams.size();
    std::vector<bool> emitted(count, false);
    const auto ready = [&emitted](size_t used) {
        return emitted[used];
    };

    _order.clear();

    while (_order.size() < count) {
        size_t next = count;

        for (size_t seam = 0; seam < count; ++seam) {
            if (!emitted[seam] && std::ranges::all_of(_dependencies[seam], ready)) {
                next = seam;
                break;
            }
        }

        if (next == count) {
            break;
        }

        emitted[next] = true;
        _order.push_back(next);
    }
}

}  // namespace Volary::Core::Bind
