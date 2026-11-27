/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#pragma once

#include "bind/IGeneratorModule.h"

#include <vector>

namespace Volary::Core::Bind {

class SwigLanguageModule final : public IGeneratorModule {
public:
    [[nodiscard]] std::string_view name() const noexcept override;
    [[nodiscard]] std::string_view parentName() const noexcept override;
    [[nodiscard]] Json buildView(ModuleRun& run) override;
    [[nodiscard]] std::vector<OutputFile> emit(const ModuleRun& run, const Json& view) const override;
    void contributeCompat(const ModuleRun& run, Json& compat) const override;

private:
    std::vector<OutputFile> _outputs;
    Json _omissions = Json::array();
};

}  // namespace Volary::Core::Bind
