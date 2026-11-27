/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */
#pragma once

#include "SwigHostNames.h"
#include "SwigPlan.h"

#include "bind/CppTypeSpeller.h"
#include "bind/Description.h"

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace Volary::Core::Bind {

struct LifetimeBinding {
    std::string before;
    std::string after;
};

// The C# members a proxy declares to keep its lifetime edges: a counted owner, a held owner, kept and held arguments.
struct HostMembers {
    std::string target;
    bool owner = false;
    bool heldOwner = false;
    bool kept = false;
    bool held = false;
    bool grouped = false;
    bool deferredOwner = false;
    bool inheritedDeferredOwner = false;
};

// The one emitter of lifetime holds: a counted owner is retained by native pointer, any other owner is held by proxy.
class SwigLifetimes {
public:
    SwigLifetimes(const Description& description, const CppTypeSpeller& speller, const SwigPlan& plan)
        : _description(description), _speller(speller), _plan(plan) {}
    // resultHosts are the hosts whose result is a proxy that can hold its owner.
    [[nodiscard]] LifetimeBinding bind(const DeclarationView& record, const DeclarationView& callable,
                                       const std::vector<LifetimeEdge>& edges, const std::array<bool, 3>& resultHosts,
                                       std::string_view resultDeclaration, SwigHostNames& names);
    [[nodiscard]] std::string hostMembers(std::string_view target, bool derived) const;
    [[nodiscard]] static std::string hostMembers(const HostMembers& members, bool derived);
    [[nodiscard]] const std::map<std::string, HostMembers, std::less<>>& members() const noexcept;
    [[nodiscard]] const std::map<std::string, DeclarationView, std::less<>>& retainOwners() const noexcept;
    // The C `Lifetime:` comment blocks accumulated by bind(), as cheader inserts.
    [[nodiscard]] const std::string& cDirectives() const noexcept;

private:
    struct Result {
        std::string key;
        std::string target;
        bool reference = false;
        bool pointer = false;
    };

    struct Hold {
        bool counted = false;
        bool director = false;
        std::string proxy;
        std::string csharpKeep;
        std::string csharpPost;
        std::string pythonBlock;
    };

    [[nodiscard]] Result resultOf(const DeclarationView& callable) const;
    [[nodiscard]] Hold holdOf(const LifetimeEdge& edge, bool argument) const;
    void keepOwner(const LifetimeEdge& edge);
    void bindResult(const DeclarationView& callable, const LifetimeEdge& edge, const std::array<bool, 3>& hosts,
                    std::string_view declaredResult, LifetimeBinding& binding, std::string& cLines,
                    SwigHostNames& names);
    void bindArguments(const DeclarationView& record, const DeclarationView& callable,
                       const std::vector<LifetimeEdge>& edges, LifetimeBinding& binding, std::string& cLines,
                       SwigHostNames& names);
    void bindGrouped(const DeclarationView& record, const DeclarationView& callable,
                     const std::vector<LifetimeEdge>& edges, LifetimeBinding& binding, std::string& cLines,
                     SwigHostNames& names);
    void reserveOnce(SwigHostNames& names, const std::vector<std::string_view>& spellings, std::string_view scope,
                     SwigHost host, const DeclarationView& callable);
    [[nodiscard]] static std::string note(std::string_view dependent, std::string_view kept, const Hold& hold);

    const Description& _description;
    const CppTypeSpeller& _speller;
    const SwigPlan& _plan;
    std::map<std::string, HostMembers, std::less<>> _members;
    std::map<std::string, DeclarationView, std::less<>> _retainOwners;
    std::set<std::tuple<std::string, int, std::string>> _reserved;
    std::string _cDirectives;
};

}  // namespace Volary::Core::Bind
