/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */
#pragma once

#include "SwigPlan.h"

#include "bind/Description.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Volary::Core::Bind {

// Instantiate only container types reached through the selected public API.
class SwigContainers {
public:
    enum class Form { Template, Optional, Span };

    struct Instance {
        std::string name;
        std::string spelling;
        Form form;
        std::string element;
        std::string csharpType;
        bool bulk;
        Json location;
        TypeView type;
        TypeView elementType;
        SwigForm elementForm;
        std::string arrayIdentity;
    };

    SwigContainers(const Description& description, const SwigPlan& plan)
        : _description(description), _plan(plan) {}
    void note(const TypeView& type, const Json& location);
    [[nodiscard]] std::string noteArray(const TypeView& element, std::string_view spelling, size_t extent,
                                        const Json& location, Report& report);
    [[nodiscard]] const std::map<std::string, Instance>& instanceTable() const;
    [[nodiscard]] std::string typemapInstances(const std::set<std::string, std::less<>>& admitted,
                                               std::string_view module) const;
    [[nodiscard]] std::string templateInstances(const std::set<std::string, std::less<>>& admitted) const;

private:
    std::optional<size_t> packedNumericSize(const TypeView& type) const;
    void describeElement(Instance& instance, const SwigCrossing& container, const SwigCrossing& element) const;
    std::string optionalDirective(const Instance& instance, std::string_view module) const;
    static std::string spanDirective(const Instance& instance);
    const Description& _description;
    const SwigPlan& _plan;
    std::map<std::string, Instance> _instances;
};

}  // namespace Volary::Core::Bind
