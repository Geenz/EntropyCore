/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#include "SwigLanguageModule.h"

#include "SwigInterface.h"
#include "SwigSeams.h"
#include "bind/CodeText.h"
#include "bind/Report.h"

#include <format>
#include <optional>
#include <set>

namespace Volary::Core::Bind {

namespace {

void checkWrittenSet(const ModuleRun& run, const Json& manifest, const std::vector<OutputFile>& outputs) {
    std::set<std::string> listed;

    for (const Json& file : manifest.at("tool")) {
        listed.insert(file.get<std::string>());
    }

    for (const OutputFile& output : outputs) {
        if (!listed.contains(output.relativePath)) {
            run.report->error(Json(), std::format("SWIG wrote '{}', which unit manifest '{}' does not list",
                                                  output.relativePath, run.manifest.generic_string()));
        }
    }
}

}  // namespace

std::string_view SwigLanguageModule::name() const noexcept {
    return "Swig";
}

std::string_view SwigLanguageModule::parentName() const noexcept {
    return "Reflect";
}

Json SwigLanguageModule::buildView(ModuleRun& run) {
    _outputs.clear();
    _omissions = Json::array();
    const Description* description = run.completed<Description>("Reflect");

    if (description == nullptr) {
        return Json::object();
    }

    if (!CodeText::isCIdentifier(run.name)) {
        run.report->error(Json(), std::format("SWIG module name '{}' is not an identifier", run.name));
        return Json::object();
    }

    std::optional<Json> manifest;

    if (!run.manifest.empty()) {
        std::string error;
        manifest = SwigSeams::readManifest(run.manifest, error);

        if (!manifest) {
            run.report->error(Json(), error);
            return Json::object();
        }
    }

    SwigInterface swigInterface(run, *description);
    _outputs = swigInterface.build();
    _omissions = swigInterface.omissions();

    if (manifest && !run.report->failed()) {
        checkWrittenSet(run, *manifest, _outputs);
    }

    return Json::object();
}

std::vector<OutputFile> SwigLanguageModule::emit(const ModuleRun&, const Json&) const {
    return _outputs;
}

void SwigLanguageModule::contributeCompat(const ModuleRun& run, Json& compat) const {
    if (!run.published()) {
        return;
    }

    compat["omissions"] = _omissions;
}

}  // namespace Volary::Core::Bind
