/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */
#pragma once

#include "bind/Description.h"
#include "bind/IGeneratorModule.h"

#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace Volary::Core::Bind {

enum class SwigHost { C, CSharp, Python };

class SwigPlan;
struct SwigCrossing;

// One overload omission found by classifyOverloads, for the caller's compat record.
struct OverloadNote {
    DeclarationView callable;
    std::string reason;
    std::vector<std::string> targets;
};

// A declaration whose C# spelling stays native because its PascalCase form would read as a type.
struct KeptSpelling {
    DeclarationView declaration;
    std::string spelling;
};

// The one host-name table: every bound and generated name, spelled per host and compared under that host's rule.
class SwigHostNames {
public:
    explicit SwigHostNames(const ModuleRun& run);
    [[nodiscard]] static std::string hostSpelling(const std::string& name, SwigHost host, bool moduleScope);
    [[nodiscard]] static std::string parameterName(const std::string& parameter, SwigHost host);
    [[nodiscard]] static std::string instanceSpelling(const std::string& name);
    [[nodiscard]] static std::string pascalCase(std::string_view name);
    [[nodiscard]] static std::string nameFragment(std::string_view spelling);
    [[nodiscard]] static std::string csharpModuleName(std::string_view module);
    [[nodiscard]] static std::optional<std::string_view> csharpBuiltin(std::string_view name, size_t longSize);
    [[nodiscard]] static std::string proxyName(const Description& description, const DeclarationView& record);
    // Registers a native declaration's spelling for every host it binds on; false and an error on a clash.
    // parameterTypes names the record types the scope's emitted methods take, which a C# method spelling must not equal.
    bool declare(const DeclarationView& declaration, const std::array<bool, 3>& hosts, std::string_view scope,
                 const std::set<std::string>& parameterTypes = {});
    // Registers a generator-emitted member or type (lifetime holders, container instances, module classes).
    bool reserve(std::string_view name, std::string_view scope, SwigHost host, const Json& location,
                 bool enclosingType = false);
    // Runs once over plan-bound callables; fills per-host exclusions and dropped-default sets.
    void classifyOverloads(const std::vector<std::vector<DeclarationView>>& overloadSets, size_t longSize,
                           SwigPlan& plan);
    [[nodiscard]] const std::map<std::string, std::set<std::string>>& hostExclusions() const;
    [[nodiscard]] const std::set<std::string>& defaultExclusions() const;
    [[nodiscard]] const std::vector<OverloadNote>& overloadNotes() const;
    // Qualified native name -> the C# spelling it keeps; the caller emits one rename per entry after the table settles.
    [[nodiscard]] const std::map<std::string, KeptSpelling>& csharpKeptSpellings() const;

private:
    enum class Category { Type, Callable, Field, Constant, Generated, EnclosingType };

    struct Entry {
        std::string spelling;
        std::string native;
        std::string identity;
        std::string described;
        std::map<std::string, DeclarationView> declarations;
        Json location;
        Category category = Category::Constant;
        bool member = false;
    };

    struct Candidate {
        DeclarationView callable;
        std::vector<std::string> full;
        std::vector<std::vector<std::string>> expanded;
    };

    using Key = std::tuple<SwigHost, std::string, std::string>;
    using Recorded = std::map<std::tuple<std::string, bool, std::string>, std::set<std::string>>;

    [[nodiscard]] static Category categoryOf(const DeclarationView& declaration);
    [[nodiscard]] static std::string spellingOf(std::string_view native, SwigHost host, Category category,
                                                bool moduleScope);
    [[nodiscard]] static bool compatible(const Entry& existing, const Entry& entry, std::string_view scope);
    [[nodiscard]] static bool yields(const Entry& entry, const Entry& other, SwigHost host, std::string_view scope);
    void keepNative(Entry& entry, SwigHost host);
    bool enter(SwigHost host, std::string_view scope, const Entry& entry);
    bool claim(const Key& key, SwigHost host, std::string_view scope, const Entry& entry);
    [[nodiscard]] std::vector<std::vector<DeclarationView>> hostGroups(
        const std::vector<std::vector<DeclarationView>>& overloadSets, SwigHost host, SwigPlan& plan) const;
    [[nodiscard]] static Candidate candidateOf(const DeclarationView& callable, SwigHost host, size_t longSize,
                                               const SwigPlan& plan);
    [[nodiscard]] static std::string overloadKey(const TypeView& type, const SwigCrossing& crossing, SwigHost host,
                                                 size_t longSize, const SwigPlan& plan);
    void classifyGroup(const std::vector<DeclarationView>& overloads, SwigHost host, size_t longSize,
                       const SwigPlan& plan, Recorded& recorded);
    void recordHost(const DeclarationView& callable, bool excluded, const DeclarationView& other, SwigHost host,
                    Recorded& recorded);
    void noteOverloads(const Recorded& recorded);

    const ModuleRun& _run;
    std::set<std::string, std::less<>> _stockMembers;
    std::map<Key, Entry> _names;
    std::map<std::string, KeptSpelling> _keptSpellings;
    std::map<std::string, DeclarationView> _recordedCallables;
    std::map<std::string, std::set<std::string>> _hostExclusions;
    std::set<std::string> _defaultExclusions;
    std::vector<OverloadNote> _overloadNotes;
};

}  // namespace Volary::Core::Bind
