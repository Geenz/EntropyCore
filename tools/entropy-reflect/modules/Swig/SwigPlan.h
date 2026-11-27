/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */
#pragma once

#include "SwigPolicy.h"

#include "bind/CppTypeSpeller.h"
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
#include <utility>
#include <vector>

namespace Volary::Core::Bind {

enum class SwigSite { Parameter, Result, Field, Element, Base, DirectorResult };
enum class SwigStorage { Omitted, Copy, View, Counted, Shared, Opaque };
enum class SwigForm { Builtin, Enum, ByteEnum, StringAlias, BorrowedString, Duration, TimePoint, Record,
                      CountedRecord, SharedPointer, AdoptReference, Callback, Vector, Array, Span, Optional,
                      TemplateParameter, Void };
enum class SwigDirectorReturn { Unsupported, Void, Scalar, Value };
enum class LifetimeMode { Hold, Append, Replace, Clear };

struct LifetimeEdge {
    bool fromResult = false;
    DeclarationView kept;
    std::string parameter;
    std::string retain;
    std::string release;
    LifetimeMode mode = LifetimeMode::Hold;
    std::string group;
};

struct Omission {
    size_t operand = 0;
    std::string reason;
};

struct Note {
    std::string reason;
    std::vector<std::string> targets{"c", "csharp", "python"};
};

struct SwigHostCrossing {
    SwigStorage storage = SwigStorage::Omitted;
    std::string reason;
};

struct SwigCrossing {
    SwigForm form = SwigForm::Void;
    std::array<SwigHostCrossing, 3> hosts;
    bool handle = false;
    std::string spelling;
    std::string elementSpelling;
    std::string csharpElement;
    TypeView element;
};

struct SwigBinding {
    std::array<bool, 3> hosts{};
    std::vector<SwigCrossing> operands;
    SwigCrossing result;
    bool copiedResult = false;
    std::vector<std::string> nonNull;
    std::vector<LifetimeEdge> edges;
    std::vector<Note> notes;
};

// One crossing per (type, site) and one binding per declaration, decided from the Types.json crossings table.
class SwigPlan {
public:
    using RecordSet = std::set<std::string, std::less<>>;
    using RecordMap = std::map<std::string, DeclarationView, std::less<>>;

    SwigPlan(const ModuleRun& run, const Description& description, const CppTypeSpeller& speller);
    // Borrows SwigInterface's classification sets, which must outlive every later query; clears memoized bindings.
    void classify(const RecordSet& proxies, const RecordSet& counted, const RecordMap& sharedProxies,
                  const RecordSet& blockedConstShared, const RecordSet& blockedEnums, const RecordMap& adoptTemplates);
    [[nodiscard]] SwigCrossing cross(const TypeView& type, SwigSite site) const;
    [[nodiscard]] const SwigBinding& bind(const DeclarationView& declaration);
    [[nodiscard]] bool copyable(const DeclarationView& record, SwigSite site) const;
    [[nodiscard]] std::vector<DeclarationView> convertibleBases(const DeclarationView& record) const;
    [[nodiscard]] const std::pair<std::string, std::string>& lifetimeMethods(const DeclarationView& record) const;
    [[nodiscard]] bool wantsDirector(const DeclarationView& record) const;
    [[nodiscard]] bool hasLifetimePurpose(const DeclarationView& method, std::string_view purpose) const;
    [[nodiscard]] bool isAdoptTemplate(const DeclarationView& declaration) const;
    [[nodiscard]] TypeView sharedPointee(const TypeView& type) const;
    [[nodiscard]] bool hasMutableSurface(const DeclarationView& record) const;
    [[nodiscard]] std::string_view recordOmission(const DeclarationView& declaration) const;
    [[nodiscard]] std::optional<std::string> typeDeclaration(const TypeView& type, const std::string& declarator,
                                                             bool strings = false, bool callbackInput = false) const;
    [[nodiscard]] std::optional<std::string> specializationSpelling(const TypeView& type) const;
    [[nodiscard]] SwigDirectorReturn directorReturnKind(const SwigCrossing& crossing) const;

private:
    struct Row {
        std::string id;
        std::array<SwigStorage, 3> storage{};
    };

    struct Shape {
        SwigForm form = SwigForm::Void;
        std::string family;
        std::string reason;
        bool handle = false;
        SwigSite lookup = SwigSite::Parameter;
        TypeView object;
        TypeView element;
    };

    struct LifetimeEdges {
        std::vector<LifetimeEdge> edges;
        std::optional<Omission> omission;
        std::map<std::string, Json> nullable;
    };

    struct GroupDirective {
        LifetimeMode mode = LifetimeMode::Hold;
        std::string group;
        std::string parameter;
        size_t operand = 0;
    };

    [[nodiscard]] const Row* row(SwigForm form, std::string_view family, SwigSite site) const;
    [[nodiscard]] const Row* elementRow(SwigForm form, std::string_view family) const;
    [[nodiscard]] Shape shapeOf(const TypeView& type, SwigSite site) const;
    [[nodiscard]] Shape builtinShape(const TypeView& type, SwigSite site) const;
    [[nodiscard]] Shape recordShape(const TypeView& type, SwigSite site) const;
    [[nodiscard]] Shape containerShape(const TypeView& semantic, SwigForm form) const;
    [[nodiscard]] Shape templateShape(const TypeView& type, SwigSite site) const;
    [[nodiscard]] Shape indirectionShape(const TypeView& semantic, SwigSite site) const;
    [[nodiscard]] Shape recordTargetShape(const TypeView& semantic, const TypeView& object, SwigSite site) const;
    [[nodiscard]] Shape arrayShape(const TypeView& semantic, SwigSite site) const;
    [[nodiscard]] bool elementCopyable(const TypeView& element, SwigForm elementForm, SwigForm container) const;
    [[nodiscard]] bool admitsElement(const Shape& element, SwigForm container) const;
    [[nodiscard]] static const std::set<std::string>& supportedBuiltins();
    [[nodiscard]] static std::optional<std::string> dependentSpelling(const TypeView& type);
    [[nodiscard]] static bool qualifiedAlongPath(const TypeView& type);
    [[nodiscard]] static bool usableSpecialMember(const DeclarationView& record, const char* member);
    [[nodiscard]] static std::string_view annotationString(const Json& operand);
    [[nodiscard]] static DeclarationView borrowedObjectArgument(const DeclarationView& callable,
                                                                std::string_view site);
    [[nodiscard]] static bool resolvesConstructor(const Json& entry, size_t arity);
    void spell(SwigCrossing& crossing, const TypeView& type, const Shape& shape) const;
    void describeElement(SwigCrossing& crossing, const Shape& shape) const;
    [[nodiscard]] std::string recordSpelling(const Json& record) const;
    [[nodiscard]] std::string annotationRole(const Json& operand) const;
    [[nodiscard]] std::optional<Omission> ownershipOmission(const DeclarationView& callable) const;
    [[nodiscard]] std::optional<GroupDirective> groupedLifetimeDirective(const DeclarationView& callable,
                                                                          const Json& operands, size_t index,
                                                                          size_t operand, LifetimeEdges& lifetime) const;
    void appendLifetimeEdge(const DeclarationView& callable, const Json& operands, size_t index, size_t operand,
                            LifetimeEdges& lifetime) const;
    void applyGroupedLifetime(const DeclarationView& callable, const GroupDirective& grouped,
                              LifetimeEdges& lifetime) const;
    [[nodiscard]] LifetimeEdges lifetimeEdges(const DeclarationView& callable) const;
    [[nodiscard]] bool hasLifetimeStoreGroup(const DeclarationView& receiver, std::string_view group) const;
    void inheritLifetimeEdges(const DeclarationView& callable, size_t operand, LifetimeEdges& lifetime) const;
    [[nodiscard]] std::optional<std::string> retainOfResult(const TypeView& result) const;
    [[nodiscard]] std::optional<std::string> declarationOmission(const DeclarationView& declaration,
                                                                 LifetimeEdges& lifetime) const;
    void checkNullable(const DeclarationView& declaration, const LifetimeEdges& lifetime) const;
    void bindResult(const DeclarationView& declaration, SwigBinding& binding) const;
    void bindParameters(const DeclarationView& declaration, const std::map<std::string, Json>& nullable,
                        SwigBinding& binding) const;
    void bindField(const DeclarationView& field, SwigBinding& binding) const;
    [[nodiscard]] std::optional<std::string> fieldOmission(const DeclarationView& field,
                                                           const SwigCrossing& crossing) const;
    void omit(SwigBinding& binding, std::string reason) const;
    void report(const Json& location, const std::string& message, bool error) const;

    const ModuleRun& _run;
    const Description& _description;
    const CppTypeSpeller& _speller;
    std::map<std::tuple<SwigForm, std::string, SwigSite>, Row> _rows;
    size_t _longSize = 8;
    const RecordSet* _proxies = nullptr;
    const RecordSet* _counted = nullptr;
    const RecordMap* _sharedProxies = nullptr;
    const RecordSet* _blockedConstShared = nullptr;
    const RecordSet* _blockedEnums = nullptr;
    const RecordMap* _adoptTemplates = nullptr;
    std::map<std::string, SwigBinding> _bindings;
    mutable std::map<std::string, std::pair<std::string, std::string>> _lifetimeMethods;
    mutable std::set<std::pair<std::string, std::string>> _reported;
};

}  // namespace Volary::Core::Bind
