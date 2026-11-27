/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#pragma once

#include "SwigContainers.h"
#include "SwigHostNames.h"
#include "SwigLifetimes.h"
#include "SwigPlan.h"
#include "SwigSeams.h"
#include "bind/CppTypeSpeller.h"
#include "bind/Description.h"
#include "bind/IGeneratorModule.h"

#include <array>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Volary::Core::Bind {

// Builds one SWIG interface from completed reflection; holds the per-run state the emission phases share.
class SwigInterface {
public:
    SwigInterface(const ModuleRun& run, const Description& description);
    [[nodiscard]] std::vector<OutputFile> build();
    [[nodiscard]] Json omissions() const;

private:
    using BlockedConstShared = std::set<std::string, std::less<>>;
    using SharedProxies = std::map<std::string, DeclarationView, std::less<>>;
    using BlockedEnums = std::set<std::string, std::less<>>;
    using CheckedMembers = std::vector<std::pair<DeclarationView, std::string>>;

    enum class NameScope { Module, Member, TemplateMember };

    struct CallableDeclaration {
        std::string prototype;
        std::vector<LifetimeEdge> edges;
        std::string resultDeclaration;
        bool copiedResult = false;
        std::string directives;
    };

    struct Assessment {
        std::optional<CallableDeclaration> callable;
        std::vector<Note> notes;
        std::array<bool, 3> hosts{};
    };

    struct ResultShape {
        std::string declaration;
        bool copied = false;
        Json valueObject;
        TypeView object;
    };

    struct ParameterText {
        std::string plain;
        std::string defaulted;
        std::vector<std::string> arguments;
        size_t arity = 0;
    };

    struct CrossingBase {
        DeclarationView declaration;
        std::string spelling;
    };

    struct Specialization {
        std::string name;
        DeclarationView declaration;
        std::string identity;
        Json location;
    };

    struct SeamText {
        std::string contents;
        std::string bindings;
        std::string containerHostMembers;
        std::string specializationTemplates;
        std::string lifetimeDirectives;
    };

    bool declarePrologue();
    void feedSeams();
    void colocateDirectors();
    void noteSeamUse(const Description::TypeEdge& edge);
    [[nodiscard]] std::vector<DeclarationView> typeComponents(const Json& node) const;
    [[nodiscard]] std::string_view instanceSeam(const std::string& identity);
    void route(std::string& buffer, size_t mark, std::string_view seam, std::string SeamText::*field);
    [[nodiscard]] std::vector<OutputFile> seamOutputs();
    [[nodiscard]] std::string seamHead(const std::string& seam) const;
    [[nodiscard]] std::string seamImports(const std::string& seam, const std::vector<std::string>& imports, bool owned);
    [[nodiscard]] std::string seamBody(const std::string& seam);
    [[nodiscard]] std::string umbrellaHeader() const;
    [[nodiscard]] static std::optional<std::string> namespaceOf(const DeclarationView& declaration);
    static void appendScoped(std::string& contents, const DeclarationView& declaration, const std::string& scope,
                             const std::string& body);
    [[nodiscard]] static std::string withoutNestedGlobalScope(std::string spelling);
    [[nodiscard]] static std::string cStringLiteral(std::string_view text);
    [[nodiscard]] static std::optional<std::string> defaultSpelling(const Json& parameter);
    [[nodiscard]] static std::string lifetimeCall(std::string_view object, std::string_view member);
    [[nodiscard]] static size_t baseDepth(const DeclarationView& declaration);
    [[nodiscard]] bool hasMarkedSurface(const DeclarationView& declaration) const;
    [[nodiscard]] static std::string docComment(const Json& doc, std::string_view indent);
    [[nodiscard]] std::string inheritedUsings(const DeclarationView& record, const std::vector<DeclarationView>& fields,
                                              const std::vector<DeclarationView>& methods) const;
    void declareTopLevel(const DeclarationView& declaration);
    void discover();
    void classify(const std::set<std::string>* admitted);
    [[nodiscard]] std::set<std::string> admittedMembers();
    void admitRecordMembers(const DeclarationView& record, std::set<std::string>& admitted);
    void collectUses(const std::set<std::string>* admitted);
    void declareCallbackSlots();
    void classifySharedProxies();
    bool declareSharedProxies();
    void classifyEnums();
    void classifyRecords();
    void classifyInterfaces();
    [[nodiscard]] std::vector<std::vector<DeclarationView>> groupedOverloads();
    void declareOverloads();
    void declareHostNames();
    void declareKeptSpellings();
    void declareReferencedAliases();
    void declareAdoptTemplates();
    void declareRecordsAndFunctions();
    void declareRecordMembers(const DeclarationView& record);
    void declareBaseConversions(const DeclarationView& record);
    void declareDirector(const DeclarationView& record);
    void declareCounted(const DeclarationView& record);
    [[nodiscard]] std::array<bool, 3> directorHosts(const DeclarationView& declaration);
    void declareEnums();
    void renameNestedNames();
    void instantiateTemplates();
    void checkSpecializationMembers(const std::string& type, const Specialization& item, std::set<std::string>& ignored,
                                    std::string& ignoreDirectives);
    void checkSpecializationFields(const std::string& type, const Specialization& item,
                                   const std::set<std::string>& emitted, CheckedMembers& checked,
                                   std::set<std::string>& ignored, std::string& ignoreDirectives);
    [[nodiscard]] LifetimeBinding bindSpecializationLifetimes(const std::string& type, const Specialization& item,
                                                              const std::set<std::string>& ignored);
    void declareLifetimeMembers();
    void declareSpecialization(const std::string& type, const Specialization& item, const LifetimeBinding& lifetime,
                               const std::string& ignoreDirectives, const std::set<std::string, std::less<>>& containerTargets);

    void add(const DeclarationView& target);
    void note(const TypeView& use, const Json& location);
    void noteCallable(const DeclarationView& callable, bool receiver);
    void noteEnum(const TypeView& type);
    [[nodiscard]] DeclarationView outermostRecordOf(const DeclarationView& scopeOwner) const;
    void reserveName(std::string_view name, const Json& location);
    void renameHostKeywords(std::string_view name, std::string_view qualified, NameScope scope, bool csharp);
    void warnOmitted(const DeclarationView& declaration, std::string_view reason,
                     std::vector<std::string> targets = {"c", "csharp", "python"});
    [[nodiscard]] bool csharpBaseChainHas(std::string_view identity, bool HostMembers::*member) const;
    [[nodiscard]] Assessment assess(const DeclarationView& declaration, std::string_view indent = {});
    [[nodiscard]] std::set<std::string> excludedHosts(const DeclarationView& declaration, const SwigBinding& binding,
                                                      std::vector<Note>* notes) const;
    [[nodiscard]] std::array<bool, 3> boundHosts(const DeclarationView& declaration, std::vector<Note>* notes = nullptr);
    [[nodiscard]] std::optional<std::string> assessResult(const DeclarationView& declaration, const SwigBinding& binding,
                                                          ResultShape& shape) const;
    [[nodiscard]] std::optional<std::string> assessParameters(const DeclarationView& declaration,
                                                              const SwigBinding& binding, ParameterText& text) const;
    static void emitNonNull(const SwigCrossing& crossing, bool constReference, std::string_view target,
                            std::string& before, std::string& after);
    void bracketNonNull(const DeclarationView& declaration, const SwigBinding& binding, const ParameterText& text,
                        std::string& before, std::string& after) const;
    std::optional<CallableDeclaration> declareCallable(const DeclarationView& declaration, std::string_view indent);
    [[nodiscard]] bool constructible(const DeclarationView& record, const DeclarationView& constructor,
                                     std::array<bool, 3>& directorConstructor);
    [[nodiscard]] bool emitsImplicitConstructor(const DeclarationView& record) const;
    std::optional<std::string> enumOf(const DeclarationView& declaration, bool marked);
    [[nodiscard]] std::optional<std::vector<CrossingBase>> crossingBasesOf(const DeclarationView& declaration,
                                                                           std::vector<Note>* notes);
    [[nodiscard]] bool interfaceEligible(const DeclarationView& base);
    [[nodiscard]] std::optional<std::string> lifetimeOmission(const DeclarationView& record, const DeclarationView& callable,
                                                              const std::vector<LifetimeEdge>& edges);
    std::optional<LifetimeBinding> lifetimeBinding(const DeclarationView& record, const DeclarationView& callable,
                                                   const std::vector<LifetimeEdge>& edges,
                                                   std::string_view resultDeclaration = {});
    std::optional<std::string> declareRecordHead(const DeclarationView& declaration, const std::string& head);
    void declareNested(const DeclarationView& declaration, std::string& body);
    void declareConstructors(const DeclarationView& declaration, std::string& body);
    void declareArrayField(const DeclarationView& declaration, const DeclarationView& field, const SwigBinding& binding,
                           std::string& setterNonNull);
    std::vector<DeclarationView> declareFields(const DeclarationView& declaration, std::string& body,
                                               std::string& setterNonNull, bool parameterized);
    std::vector<DeclarationView> declareMethods(const DeclarationView& declaration, std::string& body, bool parameterized);
    void registerRecordNames(const DeclarationView& declaration, const std::vector<DeclarationView>& emittedFields,
                             const std::vector<DeclarationView>& emittedMethods);
    std::optional<std::string> recordOf(const DeclarationView& declaration);

    const ModuleRun& _run;
    const Description& _description;
    const CppTypeSpeller _speller;
    SwigSeams _seams;
    SwigPlan _plan;
    SwigHostNames _names;
    SwigLifetimes _lifetimes;
    std::optional<SwigContainers> _containers;
    bool _quiet = false;
    std::vector<DeclarationView> _declarations;
    std::vector<DeclarationView> _pending;
    std::set<std::string> _needed;
    std::map<size_t, std::vector<DeclarationView>> _callbackSlots;
    std::map<std::string, Specialization> _specializations;
    std::map<std::string, std::pair<DeclarationView, std::string>> _referencedAliases;
    std::map<std::string, DeclarationView, std::less<>> _adoptTemplates;
    std::vector<std::pair<TypeView, Json>> _containerUses;
    SharedProxies _mutableShared;
    SharedProxies _constShared;
    BlockedConstShared _mutableUses;
    BlockedConstShared _blockedConstShared;
    BlockedConstShared _constProxies;
    SharedProxies _sharedProxies;
    std::set<std::string> _usedEnums;
    std::map<std::string, std::string> _enumDeclarations;
    BlockedEnums _blockedEnums;
    std::string _lifetimeDirectives;
    std::string _containerHostMembers;
    std::map<std::string, std::vector<std::string>, std::less<>> _csharpBases;
    std::map<std::string, std::set<std::string>> _templateLifetimeMembers;
    std::map<std::string, std::set<std::string>> _templateMembers;
    std::map<std::string, std::set<std::string, std::less<>>, std::less<>> _crossingBases;
    std::set<std::string, std::less<>> _proxies;
    std::set<std::string, std::less<>> _counted;
    std::set<std::string, std::less<>> _interfaces;
    std::set<std::string, std::less<>> _admittedContainers;
    std::set<std::string> _directorReturns;
    std::map<std::pair<std::string, std::string>, Json> _omissions;
    std::set<std::string> _emittedTemplates;
    std::set<std::string> _emittedRecords;
    std::string _recordBefore;
    std::string _recordAfter;
    std::string _contents;
    std::string _bindings;
    std::string _specializationTemplates;
    DeclarationView _noteUser;
    std::vector<std::pair<DeclarationView, DeclarationView>> _noteUses;
    std::map<std::string, std::string> _instanceSeams;
    std::map<std::string, std::vector<std::string>, std::less<>> _emittedMembers;
    std::map<std::string, SeamText, std::less<>> _seamTexts;
};

}  // namespace Volary::Core::Bind
