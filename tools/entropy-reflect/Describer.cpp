/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Describer.cpp
 * @brief Extracts declaration, type and semantic facts from a parsed Clang translation unit
 *
 * Discovery follows references through the existing request queue. Record completion and overload decisions
 * come from Sema; this stage records those facts without applying language-binding policies.
 */

#include "Describer.h"
#include "bind/Annotations.h"
#include "bind/Description.h"
#include "bind/Report.h"

#include <clang/AST/APValue.h>
#include <clang/AST/ASTConcept.h>
#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/CXXInheritance.h>
#include <clang/AST/Comment.h>
#include <clang/AST/CommentCommandTraits.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclFriend.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/EvaluatedExprVisitor.h>
#include <clang/AST/ExprConcepts.h>
#include <clang/AST/NestedNameSpecifier.h>
#include <clang/AST/PrettyPrinter.h>
#include <clang/AST/RecordLayout.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/TemplateBase.h>
#include <clang/AST/TemplateName.h>
#include <clang/AST/Type.h>
#include <clang/Basic/ExceptionSpecificationType.h>
#include <clang/Basic/Builtins.h>
#include <clang/Basic/OperatorKinds.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Basic/Specifiers.h>
#include <clang/Basic/TargetInfo.h>
#include <clang/Basic/Version.h>
#include <clang/Lex/HeaderSearch.h>
#include <clang/Lex/Lexer.h>
#include <clang/Sema/Overload.h>
#include <clang/Sema/TemplateDeduction.h>
#include <clang/Sema/Lookup.h>
#include <clang/Sema/Sema.h>
#include <clang/Sema/Template.h>
#include <clang/Sema/TemplateInstCallback.h>
#include <llvm/ADT/APFloat.h>
#include <llvm/ADT/APFixedPoint.h>
#include <llvm/ADT/APSInt.h>
#include <llvm/ADT/ArrayRef.h>
#include <llvm/ADT/STLForwardCompat.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringExtras.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Casting.h>
#include <llvm/Support/ConvertUTF.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Support/SaveAndRestore.h>
#include <llvm/Support/SHA256.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numeric>
#include <optional>
#include <string_view>
#include <utility>

namespace Volary::Core::Reflect
{

/**
 * @brief Isolates optional compiler completion after source parsing has succeeded
 *
 * Failed compiler work can poison caches which have no public rollback API. The remaining
 * independent requests collect failures, but no facts from that attempt are published. A fresh
 * frontend skips failed requests and supplies the only product consumers may observe.
 */
class Describer::CompletionDiagnostics
{
public:
    explicit CompletionDiagnostics(Describer& describer, std::string key)
        : _describer(describer), _diagnostics(describer._context->getDiagnostics()), _errors(_diagnostics),
          _wasSuppressed(_diagnostics.getSuppressAllDiagnostics()), _key(std::move(key))
    {
        if (_describer._completionState != nullptr)
        {
            _skipped = _describer._completionState->unavailable.contains(_key);
        }
        _describer._completionRequests.push_back(_key);
        _diagnostics.setSuppressAllDiagnostics(true);
    }

    ~CompletionDiagnostics()
    {
        if (!_finished && _errors.hasErrorOccurred())
        {
            recordFailure();
        }
        finish();
    }

    /** @brief Whether this request may execute in the current clean compiler attempt. */
    [[nodiscard]] bool available() const { return !_skipped; }

    /** @brief Reports whether this completion emitted an error, including a suppressed error. */
    [[nodiscard]] bool hasErrorOccurred(bool invalidResult = false, bool diagnosedResult = false) const
    {
        if (_finished)
        {
            return _failed || _skipped;
        }
        const bool compilerError = !_finished && _errors.hasErrorOccurred();
        const bool failedDependency = _describer._failedCompletionRequests.contains(_key);
        if (compilerError || failedDependency || (invalidResult && !_skipped))
        {
            _failed = true;
            // Generic recovery invalidity is not evidence of another failed request. Clang's
            // structured deduction/constraint errors do identify failed queries even when their
            // shared root was diagnosed earlier and the cached failure emits no new diagnostic.
            if (compilerError || diagnosedResult || failedDependency || _describer._completionState == nullptr ||
                !_describer._completionState->retry)
            {
                recordFailure();
            }
            finish();
            return true;
        }
        finish();
        return _skipped;
    }

private:
    Describer& _describer;
    clang::DiagnosticsEngine& _diagnostics;
    clang::DiagnosticErrorTrap _errors;
    bool _wasSuppressed;
    std::string _key;
    bool _skipped = false;
    mutable bool _failed = false;
    mutable bool _finished = false;

    void finish() const
    {
        if (!_finished)
        {
            _diagnostics.setSuppressAllDiagnostics(_wasSuppressed);
            const auto request = std::find(_describer._completionRequests.rbegin(),
                                           _describer._completionRequests.rend(), _key);
            if (request != _describer._completionRequests.rend())
            {
                _describer._completionRequests.erase(std::next(request).base());
            }
            _finished = true;
        }
    }

    void recordFailure() const
    {
        if (_describer._completionState != nullptr)
        {
            _describer._completionState->unavailable.try_emplace(_key);
            for (const std::string& request : _describer._completionRequests)
            {
                _describer._completionState->unavailable.try_emplace(request);
            }
            _describer._completionState->retry = true;
        }
    }
};

/**
 * @brief Observes nested compiler synthesis during optional completion
 *
 * Synthesis events identify actual failed declarations and compiler-selected dependencies.
 * They do not expose every cache read: recovery therefore discards the frontend attempt.
 * Publication and lexical indexing wait until the enclosing operation has returned.
 */
class Describer::CompilerCompletion final : public clang::TemplateInstantiationCallback
{
public:
    explicit CompilerCompletion(Describer& describer) : _describer(describer) {}

    void initialize(const clang::Sema&) override {}
    void finalize(const clang::Sema&) override {}

    void atTemplateBegin(const clang::Sema& sema, const clang::Sema::CodeSynthesisContext& context) override
    {
        if (!_describer._descriptionStarted)
        {
            return;
        }
        std::string constraint;
        if (context.Kind == clang::Sema::CodeSynthesisContext::ConstraintsCheck &&
            context.Entity != nullptr && context.TemplateArgs != nullptr)
        {
            const auto* function = llvm::dyn_cast<clang::FunctionDecl>(context.Entity);
            if (const auto* family = llvm::dyn_cast<clang::FunctionTemplateDecl>(context.Entity))
            {
                function = family->getTemplatedDecl();
            }
            if (function != nullptr && !function->getDeclContext()->isDependentContext())
            {
                // A member constraint can depend on every enclosing template level,
                // not just the innermost arguments supplied by this synthesis event.
                const auto arguments = _describer._sema->getTemplateInstantiationArgs(
                    function, nullptr, false, context.template_arguments(), false, nullptr, true);
                if (arguments.getNumRetainedOuterLevels() == 0 && !arguments.isAnyArgInstantiationDependent())
                {
                    const llvm::SaveAndRestore identity(_describer._identityTypes, true);
                    nlohmann::ordered_json levels = nlohmann::ordered_json::array();
                    bool complete = true;
                    for (unsigned depth = 0; depth != arguments.getNumLevels(); ++depth)
                    {
                        llvm::SmallVector<clang::TemplateArgument, 4> level;
                        for (unsigned index = 0; index != arguments.getNumSubsitutedArgs(depth); ++index)
                        {
                            complete = complete && arguments.hasTemplateArgument(depth, index);
                            level.push_back(arguments(depth, index));
                        }
                        levels.push_back(_describer.templateArgumentsIdentity(level));
                    }
                    if (complete)
                    {
                        constraint = nlohmann::ordered_json::array({"constraint_check",
                            _describer.constraintExpressionsOf(function, true), std::move(levels)}).dump();
                    }
                }
            }
        }
        _queries.push_back({std::make_unique<clang::DiagnosticErrorTrap>(sema.getDiagnostics()), constraint});
        if (!constraint.empty() && _describer._failedConstraintRoots.contains(constraint))
        {
            // Cached constant evaluation can omit both the failed variable's synthesis
            // event and its diagnostic. Clang still identifies the exact constraint and
            // concrete bindings being checked; only an earlier emitted error marks it failed.
            _describer._failedCompletionRequests.insert(_describer._completionRequests.begin(),
                                                        _describer._completionRequests.end());
        }
        if (context.Entity != nullptr)
        {
            _describer.semanticFacts(context.Entity);
            _describer.exceptionDependency(context.Entity);
            if (context.Kind == clang::Sema::CodeSynthesisContext::Memoization &&
                _describer._failedCompletionRoots.contains(context.Entity->getCanonicalDecl()))
            {
                // Clang identifies the cached synthesis it is reusing. Carry that root's
                // proven failure to each enclosing request even when reuse emits no error.
                _describer._failedCompletionRequests.insert(_describer._completionRequests.begin(),
                                                            _describer._completionRequests.end());
            }
        }
    }

    void atTemplateEnd(const clang::Sema&, const clang::Sema::CodeSynthesisContext& context) override
    {
        if (!_describer._descriptionStarted || _queries.empty())
        {
            return;
        }
        const bool failed = _queries.back().errors->hasErrorOccurred();
        if (failed && !_queries.back().constraint.empty())
        {
            _describer._failedConstraintRoots.insert(_queries.back().constraint);
        }
        _queries.pop_back();
        if (failed && context.Entity != nullptr)
        {
            const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(context.Entity);
            const auto* function = llvm::dyn_cast<clang::FunctionDecl>(context.Entity);
            const auto* variable = llvm::dyn_cast<clang::VarDecl>(context.Entity);
            if ((record != nullptr && !record->isDependentContext()) ||
                (function != nullptr && !function->isDependentContext() &&
                 !function->getType()->isDependentType() && describedTemplateOf(function) == nullptr) ||
                (variable != nullptr && !llvm::isa<clang::ParmVarDecl>(variable) &&
                 !variable->getDeclContext()->isDependentContext() && variable->getDescribedVarTemplate() == nullptr))
            {
                // A template pattern's entity can serve several argument lists. Only a
                // concrete entity identifies the exact failed synthesis reused by Clang.
                _describer._failedCompletionRoots.insert(context.Entity->getCanonicalDecl());
            }
            const bool exception = context.Kind == clang::Sema::CodeSynthesisContext::ExceptionSpecEvaluation ||
                                   context.Kind == clang::Sema::CodeSynthesisContext::ExceptionSpecInstantiation;
            if (function != nullptr && exception)
            {
                _describer._failedCompilerDeclarations.push_back(function);
                _describer.exceptionUnavailable(function);
            }
            else if (context.Entity->isInvalidDecl())
            {
                _describer.semanticFacts(context.Entity).completion = FactState::Unavailable;
                if (llvm::isa<clang::TagDecl>(context.Entity))
                {
                    _describer._failedCompilerDeclarations.push_back(context.Entity);
                }
            }
        }
    }

private:
    struct Query
    {
        std::unique_ptr<clang::DiagnosticErrorTrap> errors;
        std::string constraint;
    };

    Describer& _describer;
    std::vector<Query> _queries;
};

/**
 * @brief Reads declaration and substitution ownership through Clang's complete type traversal.
 *
 * Type sugar retains the actual parameter bindings of an alias use. Desugaring is a compiler
 * operation on existing types, and this visitor never enters declarations or expression bodies.
 */
class Describer::TypeDeclarations final : public clang::RecursiveASTVisitor<TypeDeclarations>
{
public:
    explicit TypeDeclarations(clang::ASTContext& context) : _context(context) {}

    bool TraverseType(clang::QualType type, bool traverseQualifier = true)
    {
        if (type.isNull() || !_visited.insert(type.getTypePtr()).second)
        {
            return true;
        }
        if (!clang::RecursiveASTVisitor<TypeDeclarations>::TraverseType(type, traverseQualifier))
        {
            return false;
        }
        const clang::QualType desugared = type.getSingleStepDesugaredType(_context);
        if (desugared != type && !TraverseType(desugared, traverseQualifier))
        {
            return false;
        }
        // A dependent specialization's written arguments can omit defaults which exist only in
        // its canonical type. Preserve sugar for substitutions, and visit the completed arguments.
        const clang::QualType canonical = type.getCanonicalType();
        return canonical == type || TraverseType(canonical, traverseQualifier);
    }

    bool TraverseDecl(clang::Decl*)
    {
        return true;
    }

    bool TraverseStmt(clang::Stmt* statement, DataRecursionQueue* = nullptr)
    {
        const auto* expression = llvm::dyn_cast_or_null<clang::Expr>(statement);
        return expression == nullptr || TraverseType(expression->getType());
    }

    bool TraverseTemplateArgument(const clang::TemplateArgument& argument)
    {
        switch (argument.getKind())
        {
            case clang::TemplateArgument::Declaration:
            {
                if (!traverseEnclosingLambdas(argument.getAsDecl()->getDeclContext()))
                {
                    return false;
                }
                return TraverseType(argument.getNonTypeTemplateArgumentType());
            }
            case clang::TemplateArgument::StructuralValue:
            case clang::TemplateArgument::Expression:
            case clang::TemplateArgument::Integral:
            case clang::TemplateArgument::NullPtr:
                return TraverseType(argument.getNonTypeTemplateArgumentType());
            default:
                return clang::RecursiveASTVisitor<TypeDeclarations>::TraverseTemplateArgument(argument);
        }
    }

    bool VisitTagType(clang::TagType* type)
    {
        return traverseEnclosingLambdas(type->getDecl()->getDeclContext());
    }

    bool VisitRecordType(clang::RecordType* type)
    {
        const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(type->getDecl());
        if (record != nullptr)
        {
            _records.push_back(record);
        }
        const auto* specialization = llvm::dyn_cast_or_null<clang::ClassTemplateSpecializationDecl>(record);
        return specialization == nullptr || TraverseTemplateArguments(specialization->getTemplateArgs().asArray());
    }

    bool VisitSubstTemplateTypeParmType(clang::SubstTemplateTypeParmType* type)
    {
        const clang::TemplateTypeParmDecl* parameter = type->getReplacedParameter();
        auto [binding, inserted] = _substitutions.try_emplace(parameter, type->getReplacementType());
        if (!inserted && !binding->second.isNull() &&
            !_context.hasSameType(binding->second, type->getReplacementType()))
        {
            binding->second = {};
        }
        return true;
    }

    [[nodiscard]] const std::vector<const clang::CXXRecordDecl*>& records() const
    {
        return _records;
    }

    [[nodiscard]] clang::QualType substitution(const clang::TemplateTypeParmDecl* parameter) const
    {
        const auto found = _substitutions.find(parameter);
        return found != _substitutions.end() ? found->second : clang::QualType();
    }

private:
    /** @brief Includes lexical closure owners of local tags and referenced declarations without entering bodies. */
    bool traverseEnclosingLambdas(const clang::DeclContext* context)
    {
        for (; context != nullptr; context = context->getParent())
        {
            const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(context);
            if (record != nullptr && record->isLambda() && !TraverseType(_context.getCanonicalTagType(record)))
            {
                return false;
            }
        }
        return true;
    }

    clang::ASTContext& _context;
    std::unordered_set<const clang::Type*> _visited;
    std::vector<const clang::CXXRecordDecl*> _records;
    std::unordered_map<const clang::TemplateTypeParmDecl*, clang::QualType> _substitutions;
};

// Producer name written into the description.
static constexpr std::string_view TOOL_NAME = "entropy-reflect";

// Selection marker of a root named by Config::describe.
static constexpr std::string_view DESCRIBE_SELECTOR = "describe";

const clang::Type* Describer::qualifierTypeOf(clang::NestedNameSpecifier qualifier)
{
    return qualifier.getKind() == clang::NestedNameSpecifier::Kind::Type ? qualifier.getAsType() : nullptr;
}

std::string Describer::builtinTemplateIdentity(const clang::BuiltinTemplateDecl* declaration)
{
    switch (declaration->getBuiltinTemplateKind())
    {
#define BuiltinTemplate(Name) case clang::BTK##Name: return #Name;
#include <clang/Basic/BuiltinTemplates.inc>
    }
    return {};
}

// first and second joined by "::", or second alone when first is empty.
std::string Describer::joinScope(const std::string& first, const std::string& second) {
    if (first.empty()) {
        return second;
    }

    return first + "::" + second;
}

// path relative to root when it lies under it, so written locations carry no machine paths.
std::optional<std::string> Describer::relativeUnderRoot(const std::string& path, const std::filesystem::path& root) {
    if (root.empty()) {
        return std::nullopt;
    }

    const std::filesystem::path relative = std::filesystem::u8path(path).lexically_relative(root);

    if (relative.empty() || *relative.begin() == "..") {
        return std::nullopt;
    }

    const auto text = relative.generic_u8string();
    return std::string(text.begin(), text.end());
}

// text with every CRLF turned into LF, so descriptions do not depend on how headers were checked out.
std::string Describer::withLineFeeds(std::string_view text) {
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

// text with every whitespace run turned into one space and both ends trimmed.
std::string Describer::collapsedWhitespace(std::string_view text) {
    std::string result;
    bool pendingSpace = false;

    for (const char character : text) {
        const bool isSpace = character == ' ' || character == '\t' || character == '\n' || character == '\r' ||
                             character == '\f' || character == '\v';

        if (isSpace) {
            pendingSpace = !result.empty();
            continue;
        }

        if (pendingSpace) {
            result.push_back(' ');
            pendingSpace = false;
        }

        result.push_back(character);
    }

    return result;
}

// Name of a described level as the description writes it.
std::string Describer::levelName(DescribedLevel level) {
    if (level == DescribedLevel::Full) {
        return "full";
    }

    if (level == DescribedLevel::Reference) {
        return "reference";
    }

    return "name";
}

// Clang's attribute class name for kind.
std::string Describer::attributeKindName(clang::attr::Kind kind) {
    switch (kind) {
#define ATTR(NAME)          \
    case clang::attr::NAME: \
        return #NAME;
#include <clang/Basic/AttrList.inc>
    }

    return "Unknown";
}

// Name of the syntax an attribute was written in.
std::string Describer::syntaxName(clang::AttributeCommonInfo::Syntax syntax) {
    switch (syntax) {
        case clang::AttributeCommonInfo::AS_GNU:
            return "gnu";
        case clang::AttributeCommonInfo::AS_CXX11:
            return "cxx11";
        case clang::AttributeCommonInfo::AS_C23:
            return "c23";
        case clang::AttributeCommonInfo::AS_Declspec:
            return "declspec";
        case clang::AttributeCommonInfo::AS_Microsoft:
            return "microsoft";
        case clang::AttributeCommonInfo::AS_Keyword:
            return "keyword";
        case clang::AttributeCommonInfo::AS_Pragma:
            return "pragma";
        case clang::AttributeCommonInfo::AS_ContextSensitiveKeyword:
            return "context_sensitive_keyword";
        case clang::AttributeCommonInfo::AS_HLSLAnnotation:
            return "hlsl_annotation";
        case clang::AttributeCommonInfo::AS_Implicit:
            return "implicit";
    }

    return "unknown";
}

// "public", "protected" or "private"; null for a declaration outside a class.
nlohmann::ordered_json Describer::accessValue(clang::AccessSpecifier access) {
    if (access == clang::AS_public) {
        return "public";
    }

    if (access == clang::AS_protected) {
        return "protected";
    }

    if (access == clang::AS_private) {
        return "private";
    }

    return nullptr;
}

// Name of an exception specification kind.
std::string Describer::exceptionSpecName(clang::ExceptionSpecificationType kind) {
    switch (kind) {
        case clang::EST_None:
            return "none";
        case clang::EST_DynamicNone:
            return "dynamic_none";
        case clang::EST_Dynamic:
            return "dynamic";
        case clang::EST_MSAny:
            return "ms_any";
        case clang::EST_NoThrow:
            return "nothrow";
        case clang::EST_BasicNoexcept:
            return "noexcept";
        case clang::EST_DependentNoexcept:
            return "dependent_noexcept";
        case clang::EST_NoexceptFalse:
            return "noexcept_false";
        case clang::EST_NoexceptTrue:
            return "noexcept_true";
        case clang::EST_Unevaluated:
            return "unevaluated";
        case clang::EST_Uninstantiated:
            return "uninstantiated";
        case clang::EST_Unparsed:
            return "unparsed";
    }

    return "unknown";
}

// Name of a template specialization kind.
std::string Describer::specializationKindName(clang::TemplateSpecializationKind kind) {
    switch (kind) {
        case clang::TSK_Undeclared:
            return "undeclared";
        case clang::TSK_ImplicitInstantiation:
            return "implicit_instantiation";
        case clang::TSK_ExplicitSpecialization:
            return "explicit_specialization";
        case clang::TSK_ExplicitInstantiationDeclaration:
            return "explicit_instantiation_declaration";
        case clang::TSK_ExplicitInstantiationDefinition:
            return "explicit_instantiation_definition";
    }

    return "unknown";
}

// Name of a storage class.
std::string Describer::storageName(clang::StorageClass storage) {
    switch (storage) {
        case clang::SC_None:
            return "none";
        case clang::SC_Extern:
            return "extern";
        case clang::SC_Static:
            return "static";
        case clang::SC_PrivateExtern:
            return "private_extern";
        case clang::SC_Auto:
            return "auto";
        case clang::SC_Register:
            return "register";
    }

    return "unknown";
}

// Name of a reference qualifier.
std::string Describer::refQualifierName(clang::RefQualifierKind qualifier) {
    if (qualifier == clang::RQ_LValue) {
        return "lvalue";
    }

    if (qualifier == clang::RQ_RValue) {
        return "rvalue";
    }

    return "none";
}

// The declaration's name, or null when it has none.
nlohmann::ordered_json Describer::nameOrNull(const clang::NamedDecl* declaration) {
    if (declaration->getDeclName().isEmpty()) {
        return nullptr;
    }

    return declaration->getNameAsString();
}

// The name a function is declared with: the class name for a constructor, "~" and it for a destructor.
std::string Describer::functionNameOf(const clang::FunctionDecl* function) {
    if (const auto* constructor = llvm::dyn_cast<clang::CXXConstructorDecl>(function)) {
        return constructor->getParent()->getNameAsString();
    }

    if (const auto* destructor = llvm::dyn_cast<clang::CXXDestructorDecl>(function)) {
        return "~" + destructor->getParent()->getNameAsString();
    }

    return function->getNameAsString();
}

// "function", "method", "constructor", "destructor" or "conversion".
std::string Describer::functionKindName(const clang::FunctionDecl* function) {
    if (llvm::isa<clang::CXXConstructorDecl>(function)) {
        return "constructor";
    }

    if (llvm::isa<clang::CXXDestructorDecl>(function)) {
        return "destructor";
    }

    if (llvm::isa<clang::CXXConversionDecl>(function)) {
        return "conversion";
    }

    if (llvm::isa<clang::CXXMethodDecl>(function)) {
        return "method";
    }

    return "function";
}

// The declaration an entry is keyed on: the template for a templated pattern, the canonical declaration otherwise.
const clang::Decl* Describer::entryKeyOf(const clang::Decl* declaration) {
    if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(declaration)) {
        if (const clang::ClassTemplateDecl* described = record->getDescribedClassTemplate()) {
            return entryKeyOf(described);
        }
    }

    if (const auto* classTemplate = llvm::dyn_cast<clang::ClassTemplateDecl>(declaration))
    {
        const clang::ClassTemplateDecl* canonical = classTemplate->getCanonicalDecl();
        // Clang retains an unbound dependent friend occurrence outside the namespace template's redeclaration
        // chain, even when it inherited that template's attributes. Resolve the entity through semantic lookup
        // and Clang's redeclaration comparison; equal display spellings are not evidence of identity.
        if (_sema != nullptr && canonical->getFriendObjectKind() == clang::Decl::FOK_Undeclared)
        {
            for (const clang::NamedDecl* found : classTemplate->getDeclContext()->lookup(classTemplate->getDeclName()))
            {
                const auto* candidate = llvm::dyn_cast<clang::ClassTemplateDecl>(found);
                if (candidate == nullptr || candidate->getCanonicalDecl() == canonical ||
                    candidate->getFriendObjectKind() == clang::Decl::FOK_Undeclared)
                {
                    continue;
                }
                const CompletionDiagnostics errors(*this, completionKey("template_equivalence", classTemplate,
                                                                         computeId(candidate)));
                const bool equal = errors.available() &&
                    _sema->TemplateParameterListsAreEqual(classTemplate, classTemplate->getTemplateParameters(),
                                                          candidate, candidate->getTemplateParameters(), false,
                                                          clang::Sema::TPL_TemplateMatch);
                if (!errors.hasErrorOccurred() && equal)
                {
                    return candidate->getCanonicalDecl();
                }
            }
        }
        return canonical;
    }

    if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(declaration)) {
        if (const clang::FunctionTemplateDecl* described = function->getDescribedFunctionTemplate()) {
            return described->getCanonicalDecl();
        }
    }

    if (const auto* alias = llvm::dyn_cast<clang::TypeAliasDecl>(declaration)) {
        if (const clang::TypeAliasTemplateDecl* described = alias->getDescribedAliasTemplate()) {
            return described->getCanonicalDecl();
        }
    }

    if (const auto* variable = llvm::dyn_cast<clang::VarDecl>(declaration)) {
        if (const clang::VarTemplateDecl* described = variable->getDescribedVarTemplate()) {
            return described->getCanonicalDecl();
        }
    }

    return declaration->getCanonicalDecl();
}

// True for the declarations an entry can be keyed on.
bool Describer::isEntryKind(const clang::Decl* declaration) {
    return llvm::isa<clang::ClassTemplateDecl>(declaration) || llvm::isa<clang::RecordDecl>(declaration) ||
           llvm::isa<clang::EnumDecl>(declaration) || llvm::isa<clang::TypedefNameDecl>(declaration) ||
           llvm::isa<clang::TypeAliasTemplateDecl>(declaration) || llvm::isa<clang::FunctionDecl>(declaration) ||
           llvm::isa<clang::FunctionTemplateDecl>(declaration) || llvm::isa<clang::VarDecl>(declaration) ||
           llvm::isa<clang::VarTemplateDecl>(declaration) || llvm::isa<clang::NamespaceDecl>(declaration);
}

// True for members described inside their record rather than as entries of their own.
bool Describer::isRecordMember(const clang::Decl* declaration) {
    if (!declaration->getDeclContext()->isRecord()) {
        return false;
    }

    return llvm::isa<clang::FieldDecl>(declaration) || llvm::isa<clang::IndirectFieldDecl>(declaration) ||
           llvm::isa<clang::FunctionDecl>(declaration) || llvm::isa<clang::FunctionTemplateDecl>(declaration) ||
           llvm::isa<clang::VarDecl>(declaration) || llvm::isa<clang::VarTemplateDecl>(declaration);
}

// expression without implicit nodes, parentheses, functional casts and copy or move constructions.
const clang::Expr* Describer::strippedExpression(const clang::Expr* expression) {
    const clang::Expr* current = expression;

    while (current != nullptr) {
        const clang::Expr* next = current->IgnoreImplicit()->IgnoreParens();

        if (const auto* cast = llvm::dyn_cast<clang::CXXFunctionalCastExpr>(next)) {
            next = cast->getSubExpr();
        } else if (const auto* construction = llvm::dyn_cast<clang::CXXConstructExpr>(next)) {
            bool isSingleArgument = construction->getNumArgs() > 0;

            for (unsigned index = 1; index < construction->getNumArgs(); ++index) {
                if (!llvm::isa<clang::CXXDefaultArgExpr>(construction->getArg(index))) {
                    isSingleArgument = false;
                }
            }

            if (isSingleArgument) {
                const clang::Expr* argument = construction->getArg(0);
                const clang::QualType constructed = construction->getType().getCanonicalType().getUnqualifiedType();
                const clang::QualType argumentType =
                    argument->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();

                if (constructed == argumentType) {
                    next = argument;
                }
            }
        }

        if (next == current) {
            return current;
        }

        current = next;
    }

    return current;
}

// {kind: int|uint|bool, value} for an evaluated integer.
nlohmann::ordered_json Describer::integralValue(const llvm::APSInt& integer, bool isBool) {
    nlohmann::ordered_json value;

    if (isBool) {
        value["kind"] = "bool";
        value["value"] = integer.getBoolValue();
        return value;
    }

    llvm::SmallString<40> digits;
    integer.toString(digits, 10);
    value["kind"] = "uint";

    if (integer.isSigned()) {
        value["kind"] = "int";
    }

    value["value"] = std::string(digits.str());
    return value;
}

// {kind: float, value} with the shortest round-trip spelling for float and double.
nlohmann::ordered_json Describer::floatValue(const llvm::APFloat& floating) {
    std::string text;

    if (floating.isNaN()) {
        const unsigned significandWidth = llvm::APFloat::semanticsPrecision(floating.getSemantics()) - 1;
        llvm::APInt bits = floating.bitcastToAPInt();
        bits = bits.zextOrTrunc(significandWidth);
        llvm::SmallString<40> payload;
        bits.toString(payload, 16, false, false);
        text = std::format("nan(0x{})", std::string(payload.str().lower()));

        if (floating.isNegative()) {
            text = "-" + text;
        }
    } else if (&floating.getSemantics() == &llvm::APFloat::IEEEsingle()) {
        text = std::format("{}", floating.convertToFloat());
    } else if (&floating.getSemantics() == &llvm::APFloat::IEEEdouble()) {
        text = std::format("{}", floating.convertToDouble());
    } else {
        llvm::SmallString<40> digits;
        floating.toString(digits);
        text = std::string(digits.str());
    }

    nlohmann::ordered_json value;
    value["kind"] = "float";
    value["value"] = text;
    return value;
}

// Literal code units are authoritative; value is present only when those units decode as Unicode.
nlohmann::ordered_json Describer::stringValue(const clang::StringLiteral* literal, unsigned first)
{
    std::string text;
    const unsigned width = literal->getCharByteWidth();
    bool decoded = true;

    if (width == 1)
    {
        text = literal->getBytes().substr(first).str();
        const auto* begin = reinterpret_cast<const llvm::UTF8*>(text.data());
        decoded = llvm::isLegalUTF8String(&begin, begin + text.size());
    }
    else if (width == 2)
    {
        std::vector<llvm::UTF16> units;

        for (unsigned index = first; index < literal->getLength(); ++index) {
            units.push_back(static_cast<llvm::UTF16>(literal->getCodeUnit(index)));
        }

        decoded = llvm::convertUTF16ToUTF8String(units, text);
    }
    else
    {
        std::vector<llvm::UTF32> units;

        for (unsigned index = first; index < literal->getLength(); ++index) {
            units.push_back(static_cast<llvm::UTF32>(literal->getCodeUnit(index)));
        }

        decoded = llvm::convertUTF32ToUTF8String(units, text);
    }

    const clang::SourceLocation begin = literal->getBeginLoc();

    if (decoded && begin.isMacroID()) {
        const clang::SourceManager& sources = _context->getSourceManager();
        const clang::PresumedLoc presumed = sources.getPresumedLoc(sources.getExpansionLoc(begin));

        if (presumed.isValid() && text == presumed.getFilename() &&
            std::filesystem::u8path(text).has_root_path()) {
            diagnose("note", "constant value spells the host path of a source file, so its value is null", begin);
            return nullptr;
        }
    }

    nlohmann::ordered_json value;
    value["kind"] = "string";
    value["value"] = decoded ? nlohmann::ordered_json(text) : nlohmann::ordered_json(nullptr);
    value["encoding"] = literal->isUTF8() ? "utf8" : literal->isUTF16() ? "utf16" :
                        literal->isUTF32() ? "utf32" : literal->isWide() ? "wide" : "ordinary";
    value["code_unit_width"] = width * 8;
    value["code_units"] = nlohmann::ordered_json::array();
    for (unsigned index = first; index < literal->getLength(); ++index)
    {
        value["code_units"].push_back(literal->getCodeUnit(index));
    }
    return value;
}

// The string literal stripped is constructed from when its later arguments are all defaulted and it contains no
// embedded NUL; nullptr otherwise, so construction semantics are left to the evaluator.
const clang::StringLiteral* Describer::constructedStringLiteral(const clang::Expr* stripped) {
    const auto* construction = llvm::dyn_cast<clang::CXXConstructExpr>(stripped);

    if (construction == nullptr || construction->getNumArgs() == 0) {
        return nullptr;
    }

    for (unsigned index = 1; index < construction->getNumArgs(); ++index) {
        if (!llvm::isa<clang::CXXDefaultArgExpr>(construction->getArg(index))) {
            return nullptr;
        }
    }

    const auto* literal = llvm::dyn_cast<clang::StringLiteral>(strippedExpression(construction->getArg(0)));

    if (literal != nullptr) {
        for (unsigned index = 0; index < literal->getLength(); ++index) {
            if (literal->getCodeUnit(index) == 0) {
                return nullptr;
            }
        }
    }

    return literal;
}

// {kind: null}.
nlohmann::ordered_json Describer::nullValue() {
    nlohmann::ordered_json value;
    value["kind"] = "null";
    return value;
}

// {kind: aggregate, values} over the already converted values.
nlohmann::ordered_json Describer::aggregateValue(nlohmann::ordered_json values) {
    nlohmann::ordered_json value;
    value["kind"] = "aggregate";
    value["values"] = std::move(values);
    return value;
}

// {kind: union, member, value} over the active member id and its converted value.
nlohmann::ordered_json Describer::unionValue(std::string member, nlohmann::ordered_json activeValue) {
    nlohmann::ordered_json value;
    value["kind"] = "union";
    value["member"] = std::move(member);
    value["value"] = std::move(activeValue);
    return value;
}

// Text of a doc paragraph with its whitespace collapsed.
std::string Describer::paragraphText(const clang::comments::ParagraphComment* paragraph) {
    std::string text;

    if (paragraph == nullptr) {
        return text;
    }

    for (auto child = paragraph->child_begin(); child != paragraph->child_end(); ++child) {
        if (const auto* piece = llvm::dyn_cast<clang::comments::TextComment>(*child)) {
            text += piece->getText().str();
        } else if (const auto* command = llvm::dyn_cast<clang::comments::InlineCommandComment>(*child)) {
            for (unsigned index = 0; index < command->getNumArgs(); ++index) {
                text += " ";
                text += command->getArgText(index).str();
            }
        }

        const auto* inlineContent = llvm::dyn_cast<clang::comments::InlineContentComment>(*child);

        if (inlineContent != nullptr && inlineContent->hasTrailingNewline()) {
            text += " ";
        }
    }

    return collapsedWhitespace(text);
}

Describer::Describer(clang::ASTContext* context, clang::Sema* sema, const clang::HeaderSearch* headerSearch,
                     Config config)
    : _context(context),
      _sema(sema),
      _headerSearch(headerSearch),
      _config(std::move(config)),
      _policy(std::make_unique<clang::PrintingPolicy>(context->getPrintingPolicy())),
      _diagnostics(nlohmann::ordered_json::array()) {
    _policy->AnonymousTagNameStyle = llvm::to_underlying(clang::PrintingPolicy::AnonymousTagMode::Plain);
    _policy->UsePreferredNames = false;
    _policy->SuppressInlineNamespace = llvm::to_underlying(clang::PrintingPolicy::SuppressInlineNamespaceMode::All);
    _identityPolicy = std::make_unique<clang::PrintingPolicy>(*_policy);
    _identityPolicy->SuppressInlineNamespace = llvm::to_underlying(clang::PrintingPolicy::SuppressInlineNamespaceMode::None);

    for (const std::filesystem::path& header : _config.headers) {
        const auto text = header.lexically_normal().generic_u8string();
        _listedFiles.insert(std::string(text.begin(), text.end()));
    }

    for (const std::string& name : _config.describe) {
        std::string lastComponent = name;
        const size_t separator = name.rfind("::");

        if (separator != std::string::npos) {
            lastComponent = name.substr(separator + 2);
        }

        _describeByName[lastComponent].push_back(name);
    }
    if (_sema != nullptr)
    {
        auto observer = std::make_unique<CompilerCompletion>(*this);
        _compilerCompletion = observer.get();
        _sema->TemplateInstCallbacks.push_back(std::move(observer));
    }
}

Describer::~Describer()
{
    if (_compilerCompletion != nullptr)
    {
        std::erase_if(_sema->TemplateInstCallbacks, [this](const auto& observer)
        {
            return observer.get() == _compilerCompletion;
        });
    }
}

DescribeResult Describer::describe() {
    _descriptionStarted = true;
    std::unordered_set<std::string> extensionNames;
    for (const auto& extension : _config.extensions)
    {
        if (extension == nullptr || extension->name().empty() ||
            !extensionNames.emplace(extension->name()).second)
        {
            diagnose("error", "reflection extensions require unique, nonempty names and non-null instances",
                     clang::SourceLocation());
        }
    }
    if (_failed)
    {
        return {DescribeStatus::Failed, {{"diagnostics", _diagnostics}}, {}};
    }
    if (_sema == nullptr) {
        diagnose("error", "Sema is unavailable, so records cannot be completed", clang::SourceLocation());
    }

    indexDeclarationFacts(_context->getTranslationUnitDecl());
    findRoots(_context->getTranslationUnitDecl());

    for (const std::string& name : _config.describe) {
        if (!_matchedDescribe.contains(name)) {
            diagnose("error", std::format("'{}' named by --describe matches no declaration", name),
                     clang::SourceLocation());
        }
    }

    do {
        while (!_pending.empty()) {
            const size_t index = _pending.front();
            _pending.pop_front();
            const DescribedLevel level = _entries[index].level;
            const size_t factRevision = _entries[index].factRevision;
            size_t referenceCount = 0;
            const auto referenced = _referencedMembers.find(_entries[index].declaration);

            if (referenced != _referencedMembers.end()) {
                referenceCount = referenced->second.size();
            }

            const bool isCurrent = _entries[index].built && _entries[index].builtLevel >= level &&
                                   _entries[index].builtReferences == referenceCount &&
                                   _entries[index].builtFactRevision == _entries[index].factRevision;

            if (isCurrent) {
                continue;
            }

            _describing = _entries[index].declaration;
            nlohmann::ordered_json object = buildEntry(_describing, level, _entries[index].namedByDescribe);
            _describing = nullptr;
            _entries[index].object = std::move(object);
            _entries[index].builtLevel = level;
            _entries[index].builtReferences = referenceCount;
            _entries[index].builtFactRevision = factRevision;
            _entries[index].built = true;
            refreshCompilerFacts();
        }

        finalizeSpecializations();
        refreshCompilerFacts();

        if (_pending.empty()) {
            for (const clang::AnnotateAttr* attribute : _definitionVehicles) {
                const nlohmann::ordered_json annotation = annotationObject(
                    attribute->getAnnotation(), llvm::ArrayRef(attribute->args_begin(), attribute->args_size()),
                    llvm::ArrayRef(attribute->delayedArgs_begin(), attribute->delayedArgs_size()),
                    attribute->getLocation());

                if (const auto message = Volary::Core::Bind::Annotations::malformedSourceDefinition(annotation.at("args"))) {
                    diagnose("error", *message, attribute->getLocation());
                }
            }
        }
    } while (!_pending.empty());

    if (_context->getDiagnostics().hasErrorOccurred()) {
        diagnose("error", "Clang reported errors while completing the described declarations", clang::SourceLocation());
    }

    std::vector<size_t> order(_entries.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::sort(order.begin(), order.end(), [this](size_t left, size_t right) {
        return _entries[left].object["id"].get<std::string>() < _entries[right].object["id"].get<std::string>();
    });

    nlohmann::ordered_json declarations = nlohmann::ordered_json::array();

    for (const size_t index : order) {
        declarations.push_back(_entries[index].object);
    }


    // Lowerings can introduce scalar types absent from the selected declarations. Record their compiler facts
    // through the same builtin path, rather than derive native typedef widths from the pointer data layout.
    const clang::QualType loweringTypes[] = {
        _context->BoolTy, _context->CharTy, _context->SignedCharTy, _context->UnsignedCharTy,
        _context->ShortTy, _context->UnsignedShortTy, _context->IntTy, _context->UnsignedIntTy,
        _context->LongTy, _context->UnsignedLongTy, _context->LongLongTy, _context->UnsignedLongLongTy,
        _context->WCharTy, _context->Char8Ty, _context->Char16Ty, _context->Char32Ty,
        _context->FloatTy, _context->DoubleTy, _context->LongDoubleTy};

    for (const clang::QualType type : loweringTypes)
    {
        typeNode(type, false, clang::SourceLocation());
    }

    const std::pair<const char*, clang::QualType> nativeTypes[] = {
        {"size_t", _context->getSizeType()},
        {"ptrdiff_t", _context->getPointerDiffType()},
        {"intptr_t", _context->getIntPtrType()},
        {"uintptr_t", _context->getUIntPtrType()},
        {"intmax_t", _context->getIntMaxType()},
        {"uintmax_t", _context->getUIntMaxType()},
        {"wint_t", _context->getWIntType()}};

    for (const auto& [name, type] : nativeTypes)
    {
        const nlohmann::ordered_json node = typeNode(type, false, clang::SourceLocation());
        _builtins[name] = _builtins.at(node.at("name").get<std::string>());
    }

    nlohmann::ordered_json builtins = nlohmann::ordered_json::object();

    for (const auto& [name, facts] : _builtins) {
        builtins[name] = facts;
    }

    // Language modules compare listed headers with location files by exact string, so both share one spelling.
    nlohmann::ordered_json headers = nlohmann::ordered_json::array();
    const clang::SourceManager& sources = _context->getSourceManager();

    for (const std::filesystem::path& header : _config.headers) {
        const auto text = header.lexically_normal().generic_u8string();
        const std::string normalized(text.begin(), text.end());
        const clang::OptionalFileEntryRef entry = sources.getFileManager().getOptionalFileRef(normalized);
        nlohmann::ordered_json written;

        if (entry) {
            written = locationOf(sources.getLocForStartOfFile(sources.translateFile(*entry)));
        }

        if (written.is_object()) {
            headers.push_back(written.at("file"));
        } else {
            headers.push_back(normalized);
        }
    }

    nlohmann::ordered_json producer;
    producer["tool"] = std::string(TOOL_NAME);
    producer["clang"] = CLANG_VERSION_STRING;

    nlohmann::ordered_json target;
    target["triple"] = _context->getTargetInfo().getTriple().str();
    target["data_layout"] = std::string(_context->getTargetInfo().getDataLayoutString());
    target["builtins"] = std::move(builtins);

    nlohmann::ordered_json inputs;
    inputs["headers"] = std::move(headers);
    inputs["select"] = _config.select;
    inputs["describe"] = _config.describe;

    DescribeResult result;
    result.description["format_version"] = Volary::Core::Bind::Description::FORMAT_VERSION;
    result.description["producer"] = std::move(producer);
    result.description["target"] = std::move(target);
    result.description["inputs"] = std::move(inputs);
    result.description["declarations"] = std::move(declarations);
    result.description["diagnostics"] = _diagnostics;
    // JSON text has one encoding contract. Byte literals have their own lossless code-unit facts;
    // invalid presentation/documentation text cannot silently change during description replay.
    const auto checkText = [this](const auto& self, const nlohmann::ordered_json& value, const std::string& path) -> void
    {
        if (value.is_string())
        {
            const auto& text = value.template get_ref<const std::string&>();
            const auto* begin = reinterpret_cast<const llvm::UTF8*>(text.data());
            if (!llvm::isLegalUTF8String(&begin, begin + text.size()))
            {
                diagnose("error", std::format("description text at '{}' is not valid UTF-8", path), {});
            }
        }
        else if (value.is_structured())
        {
            for (const auto& item : value.items())
            {
                const auto* key = reinterpret_cast<const llvm::UTF8*>(item.key().data());
                if (!llvm::isLegalUTF8String(&key, key + item.key().size()))
                {
                    diagnose("error", std::format("description member name at '{}' is not valid UTF-8", path), {});
                    continue;
                }
                self(self, item.value(), path + "/" + item.key());
            }
        }
    };
    if (_completionState != nullptr && _completionState->retry)
    {
        throw RetryCompletion();
    }
    if (_completionState != nullptr)
    {
        for (const auto& [request, diagnostic] : _completionState->unavailable)
        {
            if (diagnostic.is_object())
            {
                _diagnostics.push_back(diagnostic);
            }
        }
    }
    const Volary::Core::Bind::Description description(result.description);
    description.visitDeclarations([this](const nlohmann::ordered_json& facts)
    {
        const auto owner = _idOwners.find(facts.at("id").get<std::string>());
        if (owner != _idOwners.end())
        {
            const clang::Decl* declaration = owner->second;
            if (const auto* tag = llvm::dyn_cast<clang::TagDecl>(declaration))
            {
                if (const clang::TagDecl* definition = tag->getDefinition())
                {
                    declaration = definition;
                }
            }
            else if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(declaration))
            {
                declaration = function->getMostRecentDecl();
            }
            else if (const auto* variable = llvm::dyn_cast<clang::VarDecl>(declaration))
            {
                declaration = variable->getMostRecentDecl();
            }
            extractFacts(declaration, facts);
        }
    });
    if (!_extensionFacts.empty())
    {
        result.description["format_version"] = Volary::Core::Bind::Description::FORMAT_VERSION;
        result.description["extensions"] = {{"facts", _extensionFacts}, {"annotations", nlohmann::ordered_json::array()}};
    }
    checkText(checkText, result.description, "");
    if (_failed)
    {
        return {DescribeStatus::Failed, {{"diagnostics", _diagnostics}}, {}};
    }
    Volary::Core::Bind::Report integrity;
    if (!Volary::Core::Bind::Description::validate(result.description, integrity))
    {
        for (const Volary::Core::Bind::Diagnostic& diagnostic : integrity.diagnostics())
        {
            diagnose("error", diagnostic.message, clang::SourceLocation());
        }
    }
    result.description["diagnostics"] = _diagnostics;
    result.status = DescribeStatus::Described;

    if (_failed) {
        result.status = DescribeStatus::Failed;
    }

    return result;
}

void Describer::extractFacts(const clang::Decl* declaration, const nlohmann::ordered_json& described)
{
    for (const auto& extension : _config.extensions)
    {
        try
        {
            nlohmann::ordered_json facts = extension->extract(*declaration, described);
            if (!facts.is_object())
            {
                diagnose("error", std::format("reflection extension '{}' must return an object", extension->name()),
                         declaration->getLocation());
                continue;
            }
            const std::string name(extension->name());
            const std::string identity = described.at("id").get<std::string>();
            if (facts.empty())
            {
                if (_extensionFacts.contains(name))
                {
                    _extensionFacts[name]["declarations"].erase(identity);
                    if (_extensionFacts[name]["declarations"].empty())
                    {
                        _extensionFacts.erase(name);
                    }
                }
                continue;
            }
            if (!_extensionFacts.contains(name))
            {
                _extensionFacts[name] = {{"provenance", "clang"}, {"declarations", nlohmann::ordered_json::object()}};
            }
            _extensionFacts[name]["declarations"][identity] = std::move(facts);
        }
        catch (const std::exception& exception)
        {
            diagnose("error", std::format("reflection extension '{}' failed: {}", extension->name(), exception.what()),
                     declaration->getLocation());
        }
        catch (...)
        {
            diagnose("error", std::format("reflection extension '{}' failed with an unknown exception", extension->name()),
                     declaration->getLocation());
        }
    }
}

void Describer::indexDeclarationFacts(const clang::Decl* declaration)
{
    class Index final : public clang::RecursiveASTVisitor<Index>
    {
    public:
        explicit Index(Describer& describer) : _describer(describer) {}

        bool shouldVisitTemplateInstantiations() const
        {
            return true;
        }

        bool shouldVisitImplicitCode() const
        {
            return true;
        }

        bool TraverseDecl(clang::Decl* declaration)
        {
            if (declaration != nullptr)
            {
                for (const clang::AnnotateAttr* attribute : declaration->specific_attrs<clang::AnnotateAttr>())
                {
                    if (_describer._listedFiles.contains(_describer.fileOf(attribute->getLocation())))
                    {
                        _describer.recordDefinitionVehicle(attribute);
                    }
                }
            }

            if (const auto* record = llvm::dyn_cast_or_null<clang::CXXRecordDecl>(declaration);
                record != nullptr && record->isCompleteDefinition() &&
                !_describer._indexedDefinitions.insert(record->getCanonicalDecl()).second)
            {
                return true;
            }
            llvm::SaveAndRestore owner(_owner);
            if (declaration != nullptr && llvm::isa<clang::FunctionDecl, clang::VarDecl, clang::FieldDecl,
                                                     clang::TemplateDecl, clang::TypedefNameDecl,
                                                     clang::CXXRecordDecl>(declaration))
            {
                _owner = declaration;
            }
            return clang::RecursiveASTVisitor<Index>::TraverseDecl(declaration);
        }

        bool TraverseLambdaExpr(clang::LambdaExpr* expression)
        {
            const clang::CXXRecordDecl* record = expression->getLambdaClass();
            if (!_describer._lambdaInstantiationSites.contains(record->getCanonicalDecl()))
            {
                ownLambda(record, record->getLambdaContextDecl() != nullptr ? record->getLambdaContextDecl() : _owner);
            }
            llvm::SaveAndRestore<const clang::Decl*> owner(_owner, record->getLambdaCallOperator());
            return clang::RecursiveASTVisitor<Index>::TraverseLambdaExpr(expression);
        }

        bool TraverseTypeLoc(clang::TypeLoc location, bool traverseQualifier = true)
        {
            if (!location.isNull())
            {
                indexType(location);
            }
            return clang::RecursiveASTVisitor<Index>::TraverseTypeLoc(location, traverseQualifier);
        }

        bool VisitRequiresExpr(clang::RequiresExpr* expression)
        {
            _describer._requirementPatterns.try_emplace(expression->getBeginLoc().getRawEncoding(), expression);
            return true;
        }

        bool VisitFunctionDecl(clang::FunctionDecl* function)
        {
            _describer.semanticFacts(function);
            return true;
        }

    private:
        void ownLambda(const clang::CXXRecordDecl* record, const clang::Decl* owner)
        {
            if (owner != nullptr && _describer._lambdaOwners.emplace(record->getCanonicalDecl(), owner).second)
            {
                _describer._lambdaOccurrences[owner->getCanonicalDecl()].push_back(record);
            }
        }

        void indexType(clang::TypeLoc location)
        {
            TypeDeclarations types(*_describer._context);
            types.TraverseType(location.getType());
            for (const clang::CXXRecordDecl* record : types.records())
            {
                if (!record->isLambda())
                {
                    continue;
                }
                // Fresh substitution can create a closure without a LambdaExpr at the use. Its
                // observed creation site identifies the owning declaration equally for class and
                // alias templates. Later type references cannot acquire ownership by visiting first.
                const clang::SourceManager& sources = _describer._context->getSourceManager();
                const auto creation = _describer._lambdaInstantiationSites.find(record->getCanonicalDecl());
                if (_owner != nullptr && creation != _describer._lambdaInstantiationSites.end() &&
                    sources.isPointWithin(creation->second, _owner->getBeginLoc(), _owner->getEndLoc()))
                {
                    ownLambda(record, _owner);
                }
                else if (creation == _describer._lambdaInstantiationSites.end())
                {
                    if (const clang::Decl* owner = record->getLambdaContextDecl())
                    {
                        ownLambda(record, owner);
                    }
                }
            }
        }

        Describer& _describer;
        const clang::Decl* _owner = nullptr;
    } index(*this);
    index.TraverseDecl(const_cast<clang::Decl*>(declaration));
}

void Describer::captureLambda(const clang::CXXRecordDecl* record)
{
    const auto freshSubstitution = [](clang::Sema::CodeSynthesisContext::SynthesisKind kind)
    {
        return kind == clang::Sema::CodeSynthesisContext::DefaultTemplateArgumentInstantiation ||
               kind == clang::Sema::CodeSynthesisContext::TypeAliasTemplateInstantiation;
    };
    const auto templateOf = [](const clang::Sema::CodeSynthesisContext& context) -> const clang::NamedDecl*
    {
        return context.Template != nullptr ? context.Template : llvm::dyn_cast_or_null<clang::TemplateDecl>(context.Entity);
    };
    for (auto context = _sema->CodeSynthesisContexts.rbegin(); context != _sema->CodeSynthesisContexts.rend(); ++context)
    {
        if (freshSubstitution(context->Kind))
        {
            clang::SourceLocation site = context->PointOfInstantiation;
            const clang::SourceManager& sources = _context->getSourceManager();
            const clang::NamedDecl* pattern = templateOf(*context);
            // Defaults and alias bodies can create fresh types even for identical arguments.
            // Follow nested substitution/deduction frames to their defining use. Ordinary class
            // and function instantiations retain a declaration and LambdaExpr, whose owner is
            // indexed normally instead of borrowing the caller's identity.
            for (auto caller = context; caller != _sema->CodeSynthesisContexts.rend(); ++caller)
            {
                const clang::NamedDecl* callerPattern = templateOf(*caller);
                const bool withinPattern = pattern != nullptr &&
                    sources.isPointWithin(site, pattern->getBeginLoc(), pattern->getEndLoc());
                const bool withinCaller = freshSubstitution(caller->Kind) && callerPattern != nullptr &&
                    sources.isPointWithin(site, callerPattern->getBeginLoc(), callerPattern->getEndLoc());
                if ((withinPattern || withinCaller) && caller->PointOfInstantiation.isValid())
                {
                    site = caller->PointOfInstantiation;
                    if (freshSubstitution(caller->Kind))
                    {
                        pattern = callerPattern;
                    }
                }
            }
            _lambdaInstantiationSites.emplace(record->getCanonicalDecl(), site);
            break;
        }
    }
}

void Describer::ensureDeclarationFacts(const clang::Decl* declaration)
{
    const clang::Decl* owner = declaration != nullptr ? declaration : _context->getTranslationUnitDecl();
    while (owner != nullptr)
    {
        if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(owner))
        {
            if (const clang::CXXRecordDecl* definition = record->getDefinition();
                definition != nullptr && !_indexedDefinitions.contains(definition->getCanonicalDecl()))
            {
                // A Sema request can define a nested specialization as a side effect. The existence
                // of its definition is not evidence that its lexical facts have been captured.
                indexDeclarationFacts(definition);
            }
            return;
        }
        const clang::DeclContext* context = owner->getLexicalDeclContext();
        owner = context != nullptr ? clang::Decl::castFromDeclContext(context) : nullptr;
    }
}

void Describer::findRoots(const clang::DeclContext* context) {
    for (const clang::Decl* declaration : context->decls()) {
        // A hidden friend's semantic context is the namespace, but its declaration is stored in the class.
        if (const auto* friendship = llvm::dyn_cast<clang::FriendDecl>(declaration))
        {
            if (const clang::NamedDecl* target = friendship->getFriendDecl())
            {
                declaration = target;
            }
        }

        considerRoot(declaration);

        if (const auto* functionTemplate = llvm::dyn_cast<clang::FunctionTemplateDecl>(declaration)) {
            declaration = functionTemplate->getTemplatedDecl();
            considerRoot(declaration);
        }

        if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(declaration)) {
            for (const clang::ParmVarDecl* parameter : function->parameters()) {
                considerRoot(parameter);
            }

            continue;
        }

        if (const auto* aliasTemplate = llvm::dyn_cast<clang::TypeAliasTemplateDecl>(declaration)) {
            considerRoot(aliasTemplate->getTemplatedDecl());
            continue;
        }

        if (const auto* variableTemplate = llvm::dyn_cast<clang::VarTemplateDecl>(declaration)) {
            considerRoot(variableTemplate->getTemplatedDecl());
            continue;
        }

        if (const auto* classTemplate = llvm::dyn_cast<clang::ClassTemplateDecl>(declaration)) {
            declaration = classTemplate->getTemplatedDecl();
            considerRoot(declaration);
        }

        if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(declaration)) {
            if (record->isThisDeclarationADefinition() && !record->isInjectedClassName()) {
                findRoots(record);
            }

            continue;
        }

        const bool isNestingContext =
            llvm::isa<clang::NamespaceDecl>(declaration) || llvm::isa<clang::LinkageSpecDecl>(declaration) ||
            llvm::isa<clang::ExportDecl>(declaration) || llvm::isa<clang::EnumDecl>(declaration);

        if (isNestingContext) {
            findRoots(llvm::cast<clang::DeclContext>(declaration));
        }
    }
}

void Describer::considerRoot(const clang::Decl* declaration) {
    for (const clang::AnnotateAttr* attribute : declaration->specific_attrs<clang::AnnotateAttr>()) {
        if (_listedFiles.contains(fileOf(attribute->getLocation()))) {
            recordDefinitionVehicle(attribute);
        }
    }

    for (const clang::AnnotateAttr* attribute : declaration->specific_attrs<clang::AnnotateAttr>()) {
        const std::string annotation = attribute->getAnnotation().str();

        if (std::find(_config.select.begin(), _config.select.end(), annotation) != _config.select.end()) {
            if (!request(declaration, DescribedLevel::Full)) {
                diagnose("warning",
                         std::format("declaration of kind {} carries the selected annotation '{}' but is not described",
                                     declaration->getDeclKindName(), annotation),
                         declaration->getLocation());
            }

            break;
        }
    }

    const auto* named = llvm::dyn_cast<clang::NamedDecl>(declaration);

    if (named == nullptr || _describeByName.empty() || named->getIdentifier() == nullptr) {
        return;
    }

    const auto candidates = _describeByName.find(named->getName().str());

    if (candidates == _describeByName.end()) {
        return;
    }

    const std::string qualified = qualifiedOf(named);

    for (const std::string& name : candidates->second) {
        if (name != qualified) {
            continue;
        }

        _matchedDescribe.insert(name);

        if (!request(declaration, DescribedLevel::Full)) {
            diagnose("warning",
                     std::format("'{}' named by --describe is a declaration of kind {}, which is not described", name,
                                 declaration->getDeclKindName()),
                     declaration->getLocation());
            continue;
        }

        const auto entry = _entryIndices.find(entryKeyOf(declaration));

        if (entry != _entryIndices.end()) {
            _entries[entry->second].namedByDescribe = true;
        }
    }
}

bool Describer::request(const clang::Decl* declaration, DescribedLevel level) {
    if (_identityTypes)
    {
        return declaration != nullptr;
    }
    if (declaration == nullptr) {
        return false;
    }

    if (llvm::isa<clang::ParmVarDecl>(declaration)) {
        return request(clang::Decl::castFromDeclContext(declaration->getDeclContext()), level);
    }

    if (llvm::isa<clang::EnumConstantDecl>(declaration)) {
        return request(clang::Decl::castFromDeclContext(declaration->getDeclContext()), DescribedLevel::Full);
    }

    if (isRecordMember(declaration)) {
        return request(clang::Decl::castFromDeclContext(declaration->getDeclContext()), DescribedLevel::Full);
    }

    const clang::Decl* key = entryKeyOf(declaration);

    if (!isEntryKind(key)) {
        return false;
    }

    const bool isAlwaysFull = llvm::isa<clang::NamespaceDecl>(key);
    const bool isFunctionOrVariable = llvm::isa<clang::FunctionDecl>(key) ||
                                      llvm::isa<clang::FunctionTemplateDecl>(key) || llvm::isa<clang::VarDecl>(key) ||
                                      llvm::isa<clang::VarTemplateDecl>(key);

    if (isAlwaysFull) {
        level = DescribedLevel::Full;
    } else if (isFunctionOrVariable && level == DescribedLevel::Name) {
        level = DescribedLevel::Reference;
    }

    const auto existing = _entryIndices.find(key);

    // Keep the reverse of the existing reach relation as it is discovered. A fact change
    // then visits only transitive dependents, rather than rescanning every declaration.
    const size_t requestedIndex = existing == _entryIndices.end() ? _entries.size() : existing->second;
    if (_describing != nullptr)
    {
        const auto source = _entryIndices.find(entryKeyOf(_describing));
        if (source != _entryIndices.end())
        {
            auto& dependents = _entries[source->second].dependents;
            if (std::find(dependents.begin(), dependents.end(), requestedIndex) == dependents.end())
            {
                dependents.push_back(requestedIndex);
            }
        }
    }

    if (existing == _entryIndices.end()) {
        Entry entry;
        entry.declaration = key;
        entry.reaches.emplace_back(_describing, level);
        entry.level = level;
        _entryIndices[key] = _entries.size();
        _pending.push_back(_entries.size());
        _entries.push_back(std::move(entry));
        return true;
    }

    Entry& entry = _entries[existing->second];
    const auto reach = std::make_pair(_describing, level);
    if (std::find(entry.reaches.begin(), entry.reaches.end(), reach) == entry.reaches.end())
    {
        entry.reaches.push_back(reach);
        if (entry.built && level == DescribedLevel::Full)
        {
            factsChanged(key, true);
        }
    }
    if (level > _entries[existing->second].level) {
        _entries[existing->second].level = level;
        _pending.push_back(existing->second);
    }

    return true;
}

bool Describer::requestReference(const clang::Decl* declaration, bool reached) {
    if (_identityTypes)
    {
        return declaration != nullptr;
    }
    if (declaration == nullptr) {
        return false;
    }

    if (!isRecordMember(declaration)) {
        return request(declaration, levelFor(declaration, reached));
    }

    const clang::Decl* owner = clang::Decl::castFromDeclContext(declaration->getDeclContext());
    const clang::Decl* ownerKey = entryKeyOf(owner);
    const DescribedLevel ownerLevel = levelFor(owner, reached);

    if (llvm::isa<clang::ClassTemplateDecl>(ownerKey) && ownerLevel != DescribedLevel::Full) {
        return false;
    }

    if (!request(owner, ownerLevel)) {
        return false;
    }

    std::vector<const clang::Decl*>& referenced = _referencedMembers[ownerKey];
    const clang::Decl* member = declaration->getCanonicalDecl();

    if (std::find(referenced.begin(), referenced.end(), member) == referenced.end()) {
        referenced.push_back(member);
        _pending.push_back(_entryIndices.at(ownerKey));
    }

    return true;
}

void Describer::finalizeSpecializations() {
    const auto refreshFunction = [this](nlohmann::ordered_json& object) {
        if (!object.is_object() || !object.contains("template") || !object["template"].is_object() ||
            !object["template"].contains("specializations") || !object["template"]["specializations"].is_array()) {
            return;
        }

        const auto owner = _idOwners.find(object["id"].get<std::string>());

        if (owner == _idOwners.end()) {
            return;
        }

        const auto* functionTemplate = llvm::dyn_cast<clang::FunctionTemplateDecl>(owner->second);

        if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(owner->second)) {
            functionTemplate = function->getDescribedFunctionTemplate();
        }

        if (functionTemplate == nullptr) {
            return;
        }

        std::vector<std::string> specializations;

        for (const clang::FunctionDecl* specialization : functionTemplate->specializations()) {
            // Member specializations live in their owner's surface rather than in the top-level demand map.
            if (_ids.contains(entryKeyOf(specialization)) ||
                        (specialization->getTemplateSpecializationKind() == clang::TSK_ExplicitSpecialization &&
                         requestReference(specialization))) {
                specializations.push_back(idOf(specialization));
            }
        }

        std::sort(specializations.begin(), specializations.end());
        specializations.erase(std::unique(specializations.begin(), specializations.end()), specializations.end());
        object["template"]["specializations"] = std::move(specializations);
    };

    // Completion can instantiate a specialization after its primary was described. Close those relationships only
    // after the queue drains, and send any newly discovered declaration through that same bounded queue.
    const size_t count = _entries.size();

    for (size_t index = 0; index < count; ++index) {
        if (!_entries[index].built || _entries[index].level != DescribedLevel::Full) {
            continue;
        }

        nlohmann::ordered_json object = _entries[index].object;

        if (const auto* classTemplate = llvm::dyn_cast<clang::ClassTemplateDecl>(_entries[index].declaration)) {
            std::vector<std::string> specializations;

            for (const clang::ClassTemplateSpecializationDecl* specialization : classTemplate->specializations()) {
                if (_entryIndices.contains(entryKeyOf(specialization)) ||
                    (specialization->getSpecializationKind() == clang::TSK_ExplicitSpecialization &&
                     request(specialization, levelFor(specialization, true)))) {
                    specializations.push_back(idOf(specialization));
                }
            }

            llvm::SmallVector<clang::ClassTemplatePartialSpecializationDecl*, 4> partials;
            classTemplate->getPartialSpecializations(partials);

            for (const clang::ClassTemplatePartialSpecializationDecl* partial : partials) {
                if (request(partial, levelFor(partial, true))) {
                    specializations.push_back(idOf(partial));
                }
            }

            std::sort(specializations.begin(), specializations.end());
            specializations.erase(std::unique(specializations.begin(), specializations.end()), specializations.end());
            object["specializations"] = std::move(specializations);
        }

        if (const auto* variableTemplate = llvm::dyn_cast<clang::VarTemplateDecl>(_entries[index].declaration))
        {
            std::vector<std::string> specializations;
            for (const Entry& entry : _entries)
            {
                const auto* specialization = llvm::dyn_cast<clang::VarTemplateSpecializationDecl>(entry.declaration);
                if (specialization != nullptr && specialization->getSpecializedTemplate()->getCanonicalDecl() ==
                                                     variableTemplate->getCanonicalDecl())
                {
                    specializations.push_back(idOf(specialization));
                }
            }
            std::sort(specializations.begin(), specializations.end());
            object["template"]["specializations"] = std::move(specializations);
        }
        refreshFunction(object);

        for (const char* key : {"constructors", "methods"}) {
            if (object.contains(key) && object[key].is_array()) {
                for (nlohmann::ordered_json& member : object[key]) {
                    refreshFunction(member);
                }
            }
        }

        _entries[index].object = std::move(object);
    }
}

DescribedLevel Describer::levelFor(const clang::Decl* declaration, bool reached) {
    if (!reached) {
        return DescribedLevel::Name;
    }

    const clang::Decl* located = declaration;

    if (const auto* specialization = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(declaration)) {
        if (specialization->getSpecializationKind() != clang::TSK_ExplicitSpecialization) {
            located = specialization->getSpecializedTemplate();
        }
    }

    if (const auto* classTemplate = llvm::dyn_cast<clang::ClassTemplateDecl>(located)) {
        const clang::CXXRecordDecl* pattern = classTemplate->getTemplatedDecl();

        if (pattern->getDefinition() != nullptr) {
            located = pattern->getDefinition();
        }
    } else if (const auto* tag = llvm::dyn_cast<clang::TagDecl>(located)) {
        if (tag->getDefinition() != nullptr) {
            located = tag->getDefinition();
        }
    }

    if (_listedFiles.contains(fileOf(located->getLocation()))) {
        return DescribedLevel::Full;
    }

    return DescribedLevel::Reference;
}

bool Describer::canDescribeIndirect(const clang::CXXRecordDecl* record)
{
    const auto* specialization = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(record);
    if (specialization == nullptr)
    {
        const clang::CXXRecordDecl* definition = record->getDefinition();
        return definition != nullptr && definition->isCompleteDefinition();
    }

    const clang::ClassTemplateDecl* family = specialization->getSpecializedTemplate()->getCanonicalDecl();
    const clang::CXXRecordDecl* definition = record->getDefinition();
    const bool selectedSurface = _callableSurface && !selectedByOf(family->getTemplatedDecl()).empty();
    if (!selectedSurface && (definition == nullptr || !definition->isCompleteDefinition()))
    {
        return false;
    }

    // A pointer does not justify expanding the same specialization family indefinitely. An independent
    // root or another unbounded reach can still request that destination through the normal demand union.
    std::unordered_set<const clang::Decl*> visiting;
    const auto permits = [&](const auto& self, const clang::Decl* source) -> bool
    {
        if (source == nullptr)
        {
            return true;
        }
        source = entryKeyOf(source);
        if (const auto* ancestor = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(source);
            ancestor != nullptr && ancestor->getSpecializedTemplate()->getCanonicalDecl() == family)
        {
            return false;
        }
        if (!visiting.insert(source).second)
        {
            return false;
        }
        const auto entry = _entryIndices.find(source);
        bool allowed = entry == _entryIndices.end();
        if (entry != _entryIndices.end())
        {
            for (const auto& reach : _entries[entry->second].reaches)
            {
                if (reach.second == DescribedLevel::Full && self(self, reach.first))
                {
                    allowed = true;
                    break;
                }
            }
        }
        visiting.erase(source);
        return allowed;
    };
    return permits(permits, _describing);
}

nlohmann::ordered_json Describer::buildEntry(const clang::Decl* declaration, DescribedLevel level,
                                             bool namedByDescribe) {
    nlohmann::ordered_json object;

    if (llvm::isa<clang::ClassTemplateDecl>(declaration)) {
        object = buildClassTemplate(declaration, level);
    } else if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(declaration)) {
        object = buildRecord(record, level);
    } else if (llvm::isa<clang::EnumDecl>(declaration)) {
        object = buildEnum(declaration, level);
    } else if (llvm::isa<clang::TypedefNameDecl>(declaration) || llvm::isa<clang::TypeAliasTemplateDecl>(declaration)) {
        object = buildAlias(declaration, level);
    } else if (const auto* functionTemplate = llvm::dyn_cast<clang::FunctionTemplateDecl>(declaration)) {
        object = functionObject(functionTemplate->getMostRecentDecl()->getTemplatedDecl(), level,
                                level == DescribedLevel::Full);
    } else if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(declaration)) {
        object = functionObject(function->getMostRecentDecl(), level, level == DescribedLevel::Full);
    } else if (llvm::isa<clang::VarDecl>(declaration) || llvm::isa<clang::VarTemplateDecl>(declaration)) {
        object = buildVariable(declaration, level);
    } else {
        object = buildNamespace(declaration);
    }

    if (namedByDescribe) {
        object["selected_by"].push_back(std::string(DESCRIBE_SELECTOR));
    }

    return object;
}

nlohmann::ordered_json Describer::entryPrefix(const char* kind, const clang::Decl* identity,
                                              const clang::NamedDecl* named, DescribedLevel level,
                                              const clang::Decl* selected) {
    nlohmann::ordered_json object;
    object["kind"] = kind;
    object["id"] = idOf(identity);
    object["name"] = nameOrNull(named);
    object["qualified"] = qualifiedOf(named);
    object["scopes"] = scopesOf(named);
    object["described"] = levelName(level);
    object["selected_by"] = selectedByOf(selected);
    return object;
}

nlohmann::ordered_json Describer::buildRecord(const clang::CXXRecordDecl* declared, DescribedLevel level) {
    if (level != DescribedLevel::Name) {
        instantiate(declared);
    }

    const clang::CXXRecordDecl* record = declared;

    if (declared->getDefinition() != nullptr) {
        record = declared->getDefinition();
    }

    const bool isComplete = hasAvailableDefinition(record);
    const bool isDependent = record->isDependentContext();
    const bool hasFacts =
        level != DescribedLevel::Name && isComplete && !isDependent && !record->isInvalidDecl() && _sema != nullptr;

    if (hasFacts) {
        complete(record);

        // Instantiation creates declarations, including hidden friends, after the translation-unit scan.
        // Feed their annotations through the same discovery queue before describing the concrete members.
        if (level == DescribedLevel::Full)
        {
            findRoots(record);
        }
    }

    if (level != DescribedLevel::Name && (!isComplete || record->isInvalidDecl())) {
        diagnose("note",
                 std::format("record '{}' is incomplete or invalid, so its facts, layout and members are missing",
                             idOf(record)),
                 record->getLocation());
    }

    const clang::Decl* accessed = record;

    if (const auto* specialization = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(record)) {
        accessed = specialization->getSpecializedTemplate();
    }

    nlohmann::ordered_json object = entryPrefix("record", record, record, level, record);
    if (record->getMemberSpecializationInfo() != nullptr)
    {
        object["specialization_kind"] = specializationKindName(record->getTemplateSpecializationKind());
    }
    object["access"] = accessValue(accessed->getAccess());
    object["tag"] = clang::TypeWithKeyword::getTagTypeKindName(record->getTagKind()).str();
    object["name_hidden"] = hasHiddenName(record);
    object["complete"] = isComplete;
    object["semantic_state"] = record->isInvalidDecl() ||
        semanticFacts(record).completion == FactState::Unavailable ? "unavailable" : "known";
    object["template"] = nullptr;
    object["args"] = nullptr;
    object["bases"] = nullptr;
    object["base_conversions"] = nullptr;
    object["facts"] = nullptr;
    object["layout"] = nullptr;
    object["fields"] = nullptr;
    object["constructors"] = nullptr;
    object["destructors"] = nullptr;
    object["methods"] = nullptr;
    object["destructor"] = nullptr;
    object["nested"] = nullptr;
    object["referenced_members"] = nullptr;
    object["annotations"] = nullptr;
    object["attributes"] = nullptr;
    object["doc"] = nullptr;
    object["location"] = locationOf(record->getLocation());

    if (const auto* specialization = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(record)) {
        const clang::ClassTemplateDecl* primary = specialization->getSpecializedTemplate();
        // Written base arguments need their dependent pattern even when an intermediate template has no marker.
        // Reference detail preserves those bases without expanding the primary's members or other specializations.
        const bool needsBasePattern = level != DescribedLevel::Name && isComplete && record->getNumBases() != 0;
        request(primary, needsBasePattern ? DescribedLevel::Reference : DescribedLevel::Name);

        nlohmann::ordered_json templateObject;
        templateObject["id"] = idOf(primary);
        templateObject["specialization_kind"] = specializationKindName(specialization->getSpecializationKind());
        templateObject["params"] = nullptr;
        templateObject["partial"] = nullptr;

        if (const auto* partial = llvm::dyn_cast<clang::ClassTemplatePartialSpecializationDecl>(record)) {
            templateObject["specialization_kind"] = "partial_specialization";
            templateObject["params"] = templateParameters(partial->getTemplateParameters());
        }
        else if (const auto* selectedPartial = specialization->getSpecializedTemplateOrPartial()
                                          .dyn_cast<clang::ClassTemplatePartialSpecializationDecl*>())
        {
            requestReference(selectedPartial, false);
            templateObject["partial"] = idOf(selectedPartial);
        }

        object["template"] = std::move(templateObject);
        object["args"] = specializationArguments(record, nullptr, false, record->getLocation());
    }

    if (level == DescribedLevel::Name) {
        object["referenced_members"] = referencedMembersOf(record);
        return object;
    }

    const clang::ASTRecordLayout* layout = nullptr;

    if (hasFacts) {
        layout = &_context->getASTRecordLayout(record);
    }

    if (isComplete) {
        nlohmann::ordered_json bases = nlohmann::ordered_json::array();

        for (const clang::CXXBaseSpecifier& base : record->bases()) {
            nlohmann::ordered_json baseObject;
            baseObject["type"] = typeNode(base.getType(), true, base.getBaseTypeLoc());
            baseObject["access"] = accessValue(base.getAccessSpecifier());
            baseObject["virtual"] = base.isVirtual();
            baseObject["offset"] = nullptr;
            const clang::CXXRecordDecl* baseRecord = base.getType()->getAsCXXRecordDecl();

            if (layout != nullptr && baseRecord != nullptr && base.isVirtual()) {
                baseObject["offset"] = layout->getVBaseClassOffset(baseRecord).getQuantity();
            } else if (layout != nullptr && baseRecord != nullptr) {
                baseObject["offset"] = layout->getBaseClassOffset(baseRecord).getQuantity();
            }

            bases.push_back(std::move(baseObject));
        }

        object["bases"] = std::move(bases);
    }

    if (hasFacts) {
        nlohmann::ordered_json layoutObject;
        layoutObject["size"] = layout->getSize().getQuantity();
        layoutObject["align"] = layout->getAlignment().getQuantity();
        object["facts"] = factsOf(record);
        object["semantic_state"] = semanticFacts(record).completion == FactState::Unavailable
            ? "unavailable" : "known";
        object["base_conversions"] = baseConversionsOf(record);
        if (level == DescribedLevel::Full && record->getNumBases() != 0)
        {
            object["member_lookup"] = memberLookupOf(record);
        }
        object["layout"] = std::move(layoutObject);
    }

    object["annotations"] = annotationsOf(record);
    object["attributes"] = attributesOf(record);
    object["doc"] = docOf(record);

    if (level != DescribedLevel::Full || !isComplete) {
        object["referenced_members"] = referencedMembersOf(record);
        return object;
    }

    nlohmann::ordered_json fields = nlohmann::ordered_json::array();
    nlohmann::ordered_json constructors = nlohmann::ordered_json::array();
    nlohmann::ordered_json destructors = nlohmann::ordered_json::array();
    nlohmann::ordered_json methods = nlohmann::ordered_json::array();
    nlohmann::ordered_json destructor = nullptr;
    nlohmann::ordered_json nested = nlohmann::ordered_json::array();
    std::unordered_set<std::string> nestedIds;
    std::unordered_set<std::string> destructorIds;
    // A dependent pattern has candidates but no compiler-selected destructor yet.
    const clang::CXXDestructorDecl* selectedDestructor =
        hasFacts && !record->isInvalidDecl() ? record->getDestructor() : nullptr;
    std::vector<const clang::Decl*> members(record->decls_begin(), record->decls_end());
    const auto referenced = _referencedMembers.find(entryKeyOf(record));

    if (referenced != _referencedMembers.end()) {
        for (const clang::Decl* extra : referenced->second) {
            if (std::find(members.begin(), members.end(), extra) == members.end()) {
                members.push_back(extra);
            }
        }
    }

    std::unordered_set<const clang::Decl*> describedMembers;

    for (const clang::Decl* member : members) {
        if (const auto* shadow = llvm::dyn_cast<clang::ConstructorUsingShadowDecl>(member))
        {
            const clang::NamedDecl* target = shadow->getTargetDecl();

            if (const auto* constructorTemplate = llvm::dyn_cast<clang::FunctionTemplateDecl>(target))
            {
                target = constructorTemplate->getTemplatedDecl();
            }

            const auto* baseConstructor = llvm::dyn_cast<clang::CXXConstructorDecl>(target);

            // Using declarations do not inherit the base's copy and move constructors.
            if (baseConstructor != nullptr && baseConstructor->isCopyOrMoveConstructor())
            {
                continue;
            }

            if (baseConstructor != nullptr && hasFacts)
            {
                auto [completed, inserted] = _inheritedConstructors.try_emplace(shadow->getCanonicalDecl(), nullptr);
                if (inserted)
                {
                    const CompletionDiagnostics errors(*this, completionKey("inherited_constructor", shadow));
                    const clang::CXXConstructorDecl* inherited = errors.available() ? _sema->findInheritingConstructor(
                        shadow->getLocation(), const_cast<clang::CXXConstructorDecl*>(baseConstructor),
                        const_cast<clang::ConstructorUsingShadowDecl*>(shadow)) : nullptr;
                    if (!errors.hasErrorOccurred())
                    {
                        completed->second = inherited;
                        if (inherited != nullptr)
                        {
                            // Sema supplies the source constructor of this candidate. Preserve the
                            // relationship even when its exception specification is already cached.
                            semanticFacts(inherited).exceptionDependencies.push_back(baseConstructor->getCanonicalDecl());
                        }
                    }
                }
                if (completed->second != nullptr)
                {
                    member = completed->second;
                }
            }
        }

        // A referenced function-template pattern and its FunctionTemplateDecl define one member.
        if (!describedMembers.insert(entryKeyOf(member)).second)
        {
            continue;
        }

        const bool reachesMember = member->getAccess() != clang::AS_private;

        if (const auto* field = llvm::dyn_cast<clang::FieldDecl>(member)) {
            fields.push_back(fieldObject(field, layout));
            continue;
        }

        if (const auto* variable = llvm::dyn_cast<clang::VarDecl>(member)) {
            fields.push_back(staticMemberObject(variable));
            continue;
        }

        const clang::FunctionDecl* function = llvm::dyn_cast<clang::FunctionDecl>(member);

        if (const auto* functionTemplate = llvm::dyn_cast<clang::FunctionTemplateDecl>(member)) {
            function = functionTemplate->getTemplatedDecl();
        }

        if (function != nullptr) {
            const bool isDestructor = llvm::isa<clang::CXXDestructorDecl>(function);
            nlohmann::ordered_json described =
                functionObject(function, DescribedLevel::Full, reachesMember || isDestructor);

            if (llvm::isa<clang::CXXConstructorDecl>(function)) {
                constructors.push_back(std::move(described));
            } else if (isDestructor) {
                if (selectedDestructor != nullptr &&
                    selectedDestructor->getCanonicalDecl() == function->getCanonicalDecl()) {
                    destructor = described;
                }

                if (destructorIds.insert(idOf(function)).second) {
                    destructors.push_back(std::move(described));
                }
            } else {
                methods.push_back(std::move(described));
            }

            continue;
        }

        if (const auto* nestedRecord = llvm::dyn_cast<clang::CXXRecordDecl>(member)) {
            if (nestedRecord->isInjectedClassName()) {
                continue;
            }
        }

        const bool isNestedDeclaration =
            llvm::isa<clang::TagDecl>(member) || llvm::isa<clang::TypedefNameDecl>(member) ||
            llvm::isa<clang::ClassTemplateDecl>(member) || llvm::isa<clang::TypeAliasTemplateDecl>(member);

        if (isNestedDeclaration) {
            if (!request(member, levelFor(member, reachesMember))) {
                continue;
            }

            const std::string nestedId = idOf(member);

            if (nestedIds.insert(nestedId).second) {
                nested.push_back(nestedId);
            }

            continue;
        }

        const bool isUnnamedEntity = llvm::isa<clang::AccessSpecDecl>(member) || llvm::isa<clang::FriendDecl>(member) ||
                                     llvm::isa<clang::FriendTemplateDecl>(member) ||
                                     llvm::isa<clang::StaticAssertDecl>(member) ||
                                     llvm::isa<clang::EmptyDecl>(member) || llvm::isa<clang::IndirectFieldDecl>(member);

        if (!isUnnamedEntity) {
            diagnose("note",
                     std::format("member of kind {} in '{}' is not described", member->getDeclKindName(), idOf(record)),
                     member->getLocation());
        }
    }

    object["fields"] = std::move(fields);
    object["constructors"] = std::move(constructors);
    object["destructors"] = std::move(destructors);
    object["methods"] = std::move(methods);
    object["destructor"] = std::move(destructor);
    object["nested"] = std::move(nested);
    return object;
}

nlohmann::ordered_json Describer::referencedMembersOf(const clang::CXXRecordDecl* record) {
    std::vector<std::string> identifiers;
    const auto referenced = _referencedMembers.find(entryKeyOf(record));

    if (referenced != _referencedMembers.end()) {
        for (const clang::Decl* member : referenced->second) {
            identifiers.push_back(idOf(member));
        }
    }

    std::sort(identifiers.begin(), identifiers.end());
    identifiers.erase(std::unique(identifiers.begin(), identifiers.end()), identifiers.end());
    return identifiers;
}

void Describer::instantiate(const clang::CXXRecordDecl* record)
{
    ensureDeclarationFacts(record);
    if (_sema == nullptr || record->getDefinition() != nullptr || record->isDependentContext() ||
        record->isInvalidDecl() || !_instantiated.insert(record->getCanonicalDecl()).second)
    {
        return;
    }
    // Parsing has already accepted the source. Completing an otherwise unused specialization
    // is an introspection request: its failure must not invalidate unrelated declarations.
    // The trap still observes suppressed errors, and Clang retains the invalid declaration.
    const CompletionDiagnostics errors(*this, completionKey("record_definition", record));
    if (!errors.available())
    {
        semanticFacts(record).completion = FactState::Unavailable;
        return;
    }
    if (const clang::CXXRecordDecl* pattern = record->getInstantiatedFromMemberClass())
    {
        const clang::MemberSpecializationInfo* information = record->getMemberSpecializationInfo();
        if (!pattern->hasDefinition() ||
            (information != nullptr && information->getTemplateSpecializationKind() == clang::TSK_ExplicitSpecialization))
        {
            return;
        }
        const auto arguments = _sema->getTemplateInstantiationArgs(record);
        _sema->InstantiateClass(record->getLocation(), const_cast<clang::CXXRecordDecl*>(record),
                                const_cast<clang::CXXRecordDecl*>(pattern->getDefinition()), arguments,
                                clang::TSK_ImplicitInstantiation);
    }
    else if (llvm::isa<clang::ClassTemplateSpecializationDecl>(record))
    {
        _sema->isCompleteType(record->getLocation(), _context->getCanonicalTagType(record));
    }
    if (errors.hasErrorOccurred())
    {
        semanticFacts(record).completion = FactState::Unavailable;
        const_cast<clang::CXXRecordDecl*>(record)->setInvalidDecl();
    }
    if (record->hasDefinition() || record->isInvalidDecl())
    {
        if (!record->isInvalidDecl())
        {
            indexDeclarationFacts(record);
        }
        factsChanged(record);
    }
}

void Describer::instantiate(const clang::EnumDecl* enumeration)
{
    if (_sema == nullptr || enumeration->getDefinition() != nullptr || enumeration->isDependentContext() ||
        enumeration->isInvalidDecl() ||
        enumeration->getTemplateSpecializationKind() == clang::TSK_ExplicitSpecialization ||
        !_instantiated.insert(enumeration->getCanonicalDecl()).second)
    {
        return;
    }
    clang::EnumDecl* pattern = enumeration->getTemplateInstantiationPattern();
    if (pattern == nullptr || pattern->getDefinition() == nullptr)
    {
        return;
    }
    const CompletionDiagnostics errors(*this, completionKey("enum_definition", enumeration));
    if (!errors.available())
    {
        semanticFacts(enumeration).completion = FactState::Unavailable;
        return;
    }
    const auto arguments = _sema->getTemplateInstantiationArgs(enumeration);
    _sema->InstantiateEnum(enumeration->getLocation(), const_cast<clang::EnumDecl*>(enumeration),
                           pattern->getDefinition(), arguments, clang::TSK_ImplicitInstantiation);
    if (errors.hasErrorOccurred())
    {
        const_cast<clang::EnumDecl*>(enumeration)->setInvalidDecl();
    }
    if (enumeration->getDefinition() != nullptr || enumeration->isInvalidDecl())
    {
        factsChanged(enumeration);
    }
}

bool Describer::hasAvailableDefinition(const clang::TagDecl* declaration)
{
    const char* operation = llvm::isa<clang::EnumDecl>(declaration) ? "enum_definition" : "record_definition";
    if (_completionState != nullptr &&
        _completionState->unavailable.contains(completionKey(operation, declaration)))
    {
        semanticFacts(declaration).completion = FactState::Unavailable;
        return false;
    }
    const clang::TagDecl* definition = declaration->getDefinition();
    return definition != nullptr && definition->isCompleteDefinition() &&
           !declaration->isInvalidDecl() && !definition->isInvalidDecl();
}

bool Describer::hasHiddenName(const clang::TagDecl* declaration) {
    if (!declaration->getDeclName()) {
        return false;
    }

    const clang::DeclContext* scope = declaration->getDeclContext()->getRedeclContext();

    for (const clang::NamedDecl* found : scope->lookup(declaration->getDeclName())) {
        const clang::NamedDecl* underlying = found->getUnderlyingDecl();

        if (!llvm::isa<clang::TypeDecl>(underlying) && !llvm::isa<clang::ClassTemplateDecl>(underlying) &&
            !llvm::isa<clang::TypeAliasTemplateDecl>(underlying)) {
            return true;
        }
    }

    return false;
}

void Describer::factsChanged(const clang::Decl* declaration, bool dependents)
{
    if (isRecordMember(declaration))
    {
        declaration = clang::Decl::castFromDeclContext(declaration->getDeclContext());
    }
    const auto entry = _entryIndices.find(entryKeyOf(declaration));
    if (entry != _entryIndices.end())
    {
        std::vector<size_t> changed{entry->second};
        std::unordered_set<size_t> queued{entry->second};
        for (size_t next = 0; next < changed.size(); ++next)
        {
            const size_t index = changed[next];
            ++_entries[index].factRevision;
            _pending.push_back(index);
            if (!dependents)
            {
                continue;
            }
            for (const size_t candidate : _entries[index].dependents)
            {
                if (queued.insert(candidate).second)
                {
                    changed.push_back(candidate);
                }
            }
        }
    }
}

const clang::FieldDecl* Describer::fieldPatternOf(const clang::FieldDecl* field) const
{
    if (field->getDeclName().isEmpty())
    {
        return _context->getInstantiatedFromUnnamedFieldDecl(const_cast<clang::FieldDecl*>(field));
    }
    const auto* owner = llvm::dyn_cast<clang::CXXRecordDecl>(field->getParent());
    const clang::CXXRecordDecl* pattern = owner != nullptr ? owner->getTemplateInstantiationPattern() : nullptr;
    if (pattern == nullptr || pattern->getCanonicalDecl() == owner->getCanonicalDecl())
    {
        return nullptr;
    }
    // A named field cannot be overloaded. Look up its declaration in Clang's selected pattern,
    // rather than comparing source locations or matching a primary that was not selected.
    for (const clang::NamedDecl* candidate : pattern->lookup(field->getDeclName()))
    {
        if (const auto* original = llvm::dyn_cast<clang::FieldDecl>(candidate))
        {
            return original;
        }
    }
    return nullptr;
}

nlohmann::ordered_json Describer::fieldObject(const clang::FieldDecl* field, const clang::ASTRecordLayout* layout) {
    nlohmann::ordered_json object;
    object["kind"] = "field";
    object["id"] = idOf(field);
    if (const clang::FieldDecl* pattern = fieldPatternOf(field); pattern != nullptr && requestReference(pattern, true))
    {
        object["instantiated_from"] = idOf(pattern);
    }
    object["name"] = nameOrNull(field);
    object["type"] = typeNode(field->getType(), true, field->getLocation());
    object["access"] = accessValue(field->getAccess());
    object["static"] = false;
    object["mutable"] = field->isMutable();
    object["constexpr"] = false;
    object["bit_width"] = nullptr;
    object["offset_bits"] = nullptr;
    object["default"] = nullptr;

    if (field->isBitField() && !field->getBitWidth()->isValueDependent()) {
        object["bit_width"] = field->getBitWidthValue();
    }

    if (layout != nullptr && !field->isInvalidDecl()) {
        object["offset_bits"] = layout->getFieldOffset(field->getFieldIndex());
    }

    completeDefaultInitializer(field);
    if (field->hasNonNullInClassInitializer()) {
        object["default"] = constantOf(field->getInClassInitializer(), true, field);
    } else if (field->hasInClassInitializer()) {
        nlohmann::ordered_json uninstantiated;
        uninstantiated["text"] = "";
        uninstantiated["value"] = nullptr;

        // Preserve written syntax when the initializer is dependent or its optional completion is unavailable.
        const clang::FieldDecl* patternField = fieldPatternOf(field);

        if (patternField != nullptr && patternField->hasNonNullInClassInitializer())
        {
            uninstantiated = constantOf(patternField->getInClassInitializer(), false, field);
        }

        object["default"] = std::move(uninstantiated);
    }

    object["selected_by"] = selectedByOf(field);
    object["annotations"] = annotationsOf(field);
    object["attributes"] = attributesOf(field);
    object["doc"] = docOf(field);
    object["location"] = locationOf(field->getLocation());
    return object;
}

nlohmann::ordered_json Describer::staticMemberObject(const clang::VarDecl* variable) {
    nlohmann::ordered_json object;
    object["kind"] = "field";
    object["id"] = idOf(variable);
    object["name"] = nameOrNull(variable);
    object["type"] = typeNode(variable->getType(), true, variable->getLocation());
    object["access"] = accessValue(variable->getAccess());
    object["static"] = true;
    object["mutable"] = false;
    object["constexpr"] = variable->isConstexpr();
    object["bit_width"] = nullptr;
    object["offset_bits"] = nullptr;
    object["default"] = nullptr;

    if (const clang::Expr* initializer = variable->getAnyInitializer()) {
        object["default"] = constantOf(initializer);
    }

    object["selected_by"] = selectedByOf(variable);
    object["annotations"] = annotationsOf(variable);
    object["attributes"] = attributesOf(variable);
    object["doc"] = docOf(variable);
    object["location"] = locationOf(variable->getLocation());
    return object;
}

nlohmann::ordered_json Describer::buildClassTemplate(const clang::Decl* declaration, DescribedLevel level) {
    const auto* classTemplate = llvm::cast<clang::ClassTemplateDecl>(declaration)->getMostRecentDecl();
    const clang::CXXRecordDecl* pattern = classTemplate->getTemplatedDecl();

    if (pattern->getDefinition() != nullptr) {
        pattern = pattern->getDefinition();
    }

    nlohmann::ordered_json object = entryPrefix("class_template", classTemplate, classTemplate, level, pattern);
    object["tag"] = clang::TypeWithKeyword::getTagTypeKindName(pattern->getTagKind()).str();
    object["params"] = nullptr;
    object["specializations"] = nullptr;
    object["bases"] = nullptr;
    object["fields"] = nullptr;
    object["constructors"] = nullptr;
    object["destructors"] = nullptr;
    object["methods"] = nullptr;
    object["destructor"] = nullptr;
    object["nested"] = nullptr;
    object["annotations"] = nullptr;
    object["attributes"] = nullptr;
    object["doc"] = nullptr;
    object["location"] = locationOf(pattern->getLocation());

    if (level == DescribedLevel::Name) {
        return object;
    }

    object["params"] = templateParameters(classTemplate->getTemplateParameters());
    object["annotations"] = annotationsOf(pattern);
    object["attributes"] = attributesOf(pattern);
    object["doc"] = docOf(pattern);

    if (level != DescribedLevel::Full) {
        nlohmann::ordered_json patternObject = buildRecord(pattern, DescribedLevel::Reference);
        object["bases"] = std::move(patternObject["bases"]);
        return object;
    }

    std::vector<std::string> specializations;

    for (const clang::ClassTemplateSpecializationDecl* specialization : classTemplate->specializations()) {
        if (_entryIndices.contains(entryKeyOf(specialization)) ||
                    (specialization->getSpecializationKind() == clang::TSK_ExplicitSpecialization &&
                     request(specialization, levelFor(specialization, true)))) {
            specializations.push_back(idOf(specialization));
        }
    }

    llvm::SmallVector<clang::ClassTemplatePartialSpecializationDecl*, 4> partials;
    classTemplate->getPartialSpecializations(partials);

    for (const clang::ClassTemplatePartialSpecializationDecl* partial : partials) {
        if (request(partial, levelFor(partial, true))) {
            specializations.push_back(idOf(partial));
        }
    }

    std::sort(specializations.begin(), specializations.end());
    object["specializations"] = specializations;

    nlohmann::ordered_json patternObject = buildRecord(pattern, DescribedLevel::Full);

    for (const char* key : {"bases", "fields", "constructors", "destructors", "methods", "destructor", "nested"}) {
        object[key] = std::move(patternObject[key]);
    }

    return object;
}

nlohmann::ordered_json Describer::buildEnum(const clang::Decl* declaration, DescribedLevel level) {
    const auto* declared = llvm::cast<clang::EnumDecl>(declaration);
    if (level != DescribedLevel::Name)
    {
        instantiate(declared);
    }
    const clang::EnumDecl* enumeration = declared;

    if (declared->getDefinition() != nullptr) {
        enumeration = declared->getDefinition();
    }
    const bool isComplete = hasAvailableDefinition(enumeration);

    nlohmann::ordered_json object = entryPrefix("enum", enumeration, enumeration, level, enumeration);
    object["access"] = accessValue(enumeration->getAccess());
    object["scoped"] = enumeration->isScoped();
    object["name_hidden"] = hasHiddenName(enumeration);
    object["fixed_underlying"] = enumeration->isFixed();
    object["complete"] = isComplete;
    object["underlying"] = nullptr;
    object["conversion_range"] = nullptr;

    if (isComplete && !enumeration->isDependentContext() &&
        !enumeration->getIntegerType().isNull())
    {
        const clang::QualType integer = enumeration->getIntegerType();
        const bool isSigned = integer->isSignedIntegerType();
        const unsigned width = _context->getIntWidth(integer);
        llvm::APInt minimum(width, 0);
        llvm::APInt maximum = llvm::APInt::getMaxValue(width);
        if (enumeration->isFixed())
        {
            if (isSigned)
            {
                minimum = llvm::APInt::getSignedMinValue(width);
                maximum = llvm::APInt::getSignedMaxValue(width);
            }
        }
        else
        {
            // Clang's enumeration range has an exclusive upper bound. Keep its compiler-resolved
            // conversion domain separate from both storage width and the named enumerator values.
            enumeration->getValueRange(maximum, minimum);
            --maximum;
        }
        llvm::SmallString<40> minimumText;
        llvm::SmallString<40> maximumText;
        minimum.toString(minimumText, 10, isSigned);
        maximum.toString(maximumText, 10, isSigned);
        object["conversion_range"] = {{"min", std::string(minimumText.str())},
                                      {"max", std::string(maximumText.str())}};
    }

    if (const clang::TypeSourceInfo* written = enumeration->getIntegerTypeSourceInfo()) {
        object["underlying"] = typeNode(written->getType(), false, enumeration->getLocation());
    } else if (!enumeration->getIntegerType().isNull()) {
        object["underlying"] = typeNode(enumeration->getIntegerType(), false, enumeration->getLocation());
    }

    if (level == DescribedLevel::Name || !isComplete)
    {
        object["enumerators"] = nullptr;
        object["annotations"] = annotationsOf(enumeration);
        object["attributes"] = attributesOf(enumeration);
        object["doc"] = docOf(enumeration);
        object["location"] = locationOf(enumeration->getLocation());
        return object;
    }
    nlohmann::ordered_json enumerators = nlohmann::ordered_json::array();
    std::optional<llvm::APSInt> patternValue = llvm::APSInt(llvm::APInt(64, 0), false);
    bool firstEnumerator = true;

    for (const clang::EnumConstantDecl* enumerator : enumeration->enumerators()) {
        nlohmann::ordered_json constant;
        constant["text"] = "";
        constant["value"] = nullptr;

        if (!enumeration->isDependentContext())
        {
            constant["value"] = integralValue(enumerator->getInitVal(), false);
        }
        else
        {
            // Clang leaves even independent enumerators' getInitVal() at zero in a dependent enum.
            // Use its expression evaluator, preserving unknown successors until an explicit value resets them.
            if (const clang::Expr* initializer = enumerator->getInitExpr())
            {
                patternValue = initializer->isValueDependent() || initializer->isTypeDependent()
                                   ? std::nullopt
                                   : initializer->getIntegerConstantExpr(*_context);
            }
            else if (!firstEnumerator && patternValue)
            {
                *patternValue = patternValue->extend(patternValue->getBitWidth() + 1);
                ++*patternValue;
            }

            if (patternValue)
            {
                constant["value"] = integralValue(*patternValue, false);
            }
        }

        firstEnumerator = false;

        if (enumerator->getInitExpr() != nullptr) {
            constant["text"] = expressionText(enumerator->getInitExpr());
        } else if (constant["value"].is_object()) {
            constant["text"] = constant["value"]["value"];
        }

        nlohmann::ordered_json enumeratorObject;
        enumeratorObject["id"] = idOf(enumerator);
        enumeratorObject["name"] = enumerator->getNameAsString();
        enumeratorObject["value"] = std::move(constant);
        enumeratorObject["selected_by"] = selectedByOf(enumerator);
        enumeratorObject["annotations"] = annotationsOf(enumerator);
        enumeratorObject["attributes"] = attributesOf(enumerator);
        enumeratorObject["doc"] = docOf(enumerator);
        enumeratorObject["location"] = locationOf(enumerator->getLocation());
        enumerators.push_back(std::move(enumeratorObject));
    }

    object["enumerators"] = std::move(enumerators);
    object["annotations"] = annotationsOf(enumeration);
    object["attributes"] = attributesOf(enumeration);
    object["doc"] = docOf(enumeration);
    object["location"] = locationOf(enumeration->getLocation());
    return object;
}

nlohmann::ordered_json Describer::buildAlias(const clang::Decl* declaration, DescribedLevel level) {
    const clang::TypedefNameDecl* alias = nullptr;
    const clang::TemplateParameterList* parameters = nullptr;

    if (const auto* aliasTemplate = llvm::dyn_cast<clang::TypeAliasTemplateDecl>(declaration)) {
        alias = aliasTemplate->getTemplatedDecl();
        parameters = aliasTemplate->getTemplateParameters();
    } else {
        alias = llvm::cast<clang::TypedefNameDecl>(declaration);
    }

    nlohmann::ordered_json object = entryPrefix("alias", declaration, alias, level, alias);
    object["access"] = accessValue(declaration->getAccess());
    object["using"] = llvm::isa<clang::TypeAliasDecl>(alias);
    object["target"] = nullptr;
    object["template_params"] = nullptr;
    object["annotations"] = nullptr;
    object["attributes"] = nullptr;
    object["doc"] = nullptr;
    object["location"] = locationOf(alias->getLocation());

    if (level == DescribedLevel::Name) {
        return object;
    }

    // Aliases reached through a callable expose their declaration without requiring the aliased
    // definition. An explicitly selected alias still requests the concrete specialization's facts.
    const auto entry = _entryIndices.find(entryKeyOf(declaration));
    const bool selected = !selectedByOf(alias).empty() ||
        (entry != _entryIndices.end() && _entries[entry->second].namedByDescribe);
    object["target"] = typeNode(alias->getUnderlyingType(), selected, alias->getLocation(), true);

    if (parameters != nullptr) {
        object["template_params"] = templateParameters(parameters);
    }

    object["annotations"] = annotationsOf(alias);
    object["attributes"] = attributesOf(alias);
    object["doc"] = docOf(alias);
    return object;
}

nlohmann::ordered_json Describer::buildVariable(const clang::Decl* declaration, DescribedLevel level) {
    const clang::VarDecl* variable = nullptr;

    if (const auto* variableTemplate = llvm::dyn_cast<clang::VarTemplateDecl>(declaration)) {
        variable = variableTemplate->getMostRecentDecl()->getTemplatedDecl();
    } else {
        variable = llvm::cast<clang::VarDecl>(declaration)->getMostRecentDecl();
    }

    nlohmann::ordered_json object = entryPrefix("variable", declaration, variable, level, variable);
    object["type"] = typeNode(variable->getType(), level == DescribedLevel::Full, variable->getLocation());
    object["storage"] = storageName(variable->getStorageClass());
    object["constexpr"] = variable->isConstexpr();
    object["inline"] = variable->isInline();
    object["thread_local"] = variable->getTLSKind() != clang::VarDecl::TLS_None;
    object["template"] = nullptr;
    if (const clang::VarTemplateDecl* primary = variable->getDescribedVarTemplate())
    {
        object["template"] = {{"params", templateParameters(primary->getTemplateParameters())},
                              {"primary", nullptr}, {"partial", nullptr}, {"specialization_kind", nullptr},
                              {"args", nullptr}, {"specializations", nlohmann::ordered_json::array()}};
        llvm::SmallVector<clang::VarTemplatePartialSpecializationDecl*, 4> partials;
        primary->getPartialSpecializations(partials);
        for (const clang::VarTemplatePartialSpecializationDecl* partial : partials)
        {
            request(partial, levelFor(partial, level == DescribedLevel::Full));
        }
    }
    else if (const auto* specialization = llvm::dyn_cast<clang::VarTemplateSpecializationDecl>(variable))
    {
        const clang::VarTemplateDecl* specializationPrimary = specialization->getSpecializedTemplate();
        requestReference(specializationPrimary, false);
        nlohmann::ordered_json arguments = nlohmann::ordered_json::array();
        for (const clang::TemplateArgument& argument : specialization->getTemplateArgs().asArray())
        {
            arguments.push_back(templateArgument(argument, argument.getIsDefaulted(), false, false, variable->getLocation()));
        }
        object["template"] = {{"params", nullptr}, {"primary", idOf(specializationPrimary)}, {"args", std::move(arguments)},
                              {"partial", nullptr},
                              {"specialization_kind", specializationKindName(specialization->getSpecializationKind())},
                              {"specializations", nullptr}};
        if (const auto* partial = llvm::dyn_cast<clang::VarTemplatePartialSpecializationDecl>(variable))
        {
            object["template"]["params"] = templateParameters(partial->getTemplateParameters());
            object["template"]["specialization_kind"] = "partial_specialization";
        }
        else if (const auto* selectedPartial = specialization->getSpecializedTemplateOrPartial()
                                          .dyn_cast<clang::VarTemplatePartialSpecializationDecl*>())
        {
            requestReference(selectedPartial, false);
            object["template"]["partial"] = idOf(selectedPartial);
        }
    }
    object["value"] = nullptr;

    const clang::Expr* initializer = variable->getAnyInitializer();

    if (initializer != nullptr && level == DescribedLevel::Full) {
        object["value"] = constantOf(initializer);
    }

    object["annotations"] = annotationsOf(variable);
    object["attributes"] = attributesOf(variable);
    object["doc"] = docOf(variable);
    object["location"] = locationOf(variable->getLocation());
    return object;
}

nlohmann::ordered_json Describer::buildNamespace(const clang::Decl* declaration) {
    const auto* namespaceDecl = llvm::cast<clang::NamespaceDecl>(declaration);
    nlohmann::ordered_json object =
        entryPrefix("namespace", namespaceDecl, namespaceDecl, DescribedLevel::Full, namespaceDecl);
    object["inline"] = namespaceDecl->isInline();
    object["annotations"] = annotationsOf(namespaceDecl);
    object["attributes"] = attributesOf(namespaceDecl);
    object["doc"] = docOf(namespaceDecl);
    object["location"] = locationOf(namespaceDecl->getLocation());
    return object;
}

bool Describer::overloadUnavailable(clang::OverloadCandidateSet& candidates, clang::SourceLocation location)
{
    const CompletionDiagnostics errors(*this, completionKey("overload_constraints", _describing,
        _completionRequests.empty() ? locationOf(location).dump() : _completionRequests.back()));
    if (!errors.available())
    {
        return true;
    }
    bool invalid = false;
    bool diagnosed = false;
    for (clang::OverloadCandidate& candidate : candidates)
    {
        if (!candidate.Viable && candidate.NotValidBecauseConstraintExprHasError())
        {
            invalid = true;
            diagnosed = true;
        }
        else if (!candidate.Viable && candidate.FailureKind == clang::ovl_fail_constraints_not_satisfied &&
                 candidate.Function != nullptr)
        {
            clang::ConstraintSatisfaction satisfaction;
            const bool failed = _sema->CheckFunctionConstraints(candidate.Function, satisfaction, location, true) ||
                                satisfaction.ContainsErrors;
            invalid |= failed;
            diagnosed |= failed;
        }
        else if (!candidate.Viable && candidate.FailureKind == clang::ovl_fail_bad_deduction &&
                 (candidate.DeductionFailure.getResult() == clang::TemplateDeductionResult::AlreadyDiagnosed ||
                  candidate.DeductionFailure.getResult() == clang::TemplateDeductionResult::Invalid ||
                  candidate.DeductionFailure.getResult() == clang::TemplateDeductionResult::InstantiationDepth))
        {
            invalid = true;
            diagnosed = true;
        }
        else if (!candidate.Viable && candidate.FailureKind == clang::ovl_fail_bad_deduction &&
                 candidate.DeductionFailure.getResult() == clang::TemplateDeductionResult::ConstraintsNotSatisfied)
        {
            const auto* functionTemplate = llvm::dyn_cast<clang::FunctionTemplateDecl>(
                candidate.FoundDecl.getDecl()->getUnderlyingDecl());
            const clang::TemplateArgumentList* arguments = candidate.DeductionFailure.getTemplateArgumentList();
            if (functionTemplate == nullptr || arguments == nullptr)
            {
                invalid = true;
                continue;
            }
            clang::ConstraintSatisfaction satisfaction;
            // A failed substitution makes a candidate nonviable. It does not invalidate the
            // enclosing query: Clang records actual constraint errors separately.
            const bool failed = _sema->CheckFunctionTemplateConstraints(location,
                                    functionTemplate->getTemplatedDecl(), arguments->asArray(), satisfaction) ||
                                satisfaction.ContainsErrors;
            invalid |= failed;
            diagnosed |= failed;
        }
    }
    return errors.hasErrorOccurred(invalid, diagnosed);
}

nlohmann::ordered_json Describer::callsOf(const clang::FunctionDecl* function,
                                          const clang::CXXRecordDecl* receiver,
                                          const clang::LookupResult* lookup)
{
    const auto* method = llvm::dyn_cast<clang::CXXMethodDecl>(function);
    const bool constructor = llvm::isa<clang::CXXConstructorDecl>(function);
    const bool adlOnly = function->getFriendObjectKind() == clang::Decl::FOK_Undeclared;
    if (receiver == nullptr && method != nullptr)
    {
        receiver = method->getParent();
    }
    const clang::Decl* receiverKey = receiver != nullptr ? receiver->getCanonicalDecl() : nullptr;
    auto& completedCalls = _callFacts[function->getCanonicalDecl()];
    if (const auto completed = completedCalls.find(receiverKey); completed != completedCalls.end())
    {
        return completed->second;
    }
    nlohmann::ordered_json calls = nlohmann::ordered_json::array();
    llvm::SmallVector<clang::Expr*, 8> arguments;

    for (const clang::ParmVarDecl* parameter : function->parameters())
    {
        const clang::QualType type = parameter->getType();
        const clang::ExprValueKind category = type->isLValueReferenceType() ? clang::VK_LValue
                                              : type->isRValueReferenceType() ? clang::VK_XValue
                                                                             : clang::VK_PRValue;
        const clang::QualType expressionType = category == clang::VK_PRValue
                                                  ? type.getNonLValueExprType(*_context)
                                                  : type.getNonReferenceType();
        arguments.push_back(new (*_context) clang::OpaqueValueExpr(
            parameter->getLocation(), expressionType, category));
    }

    clang::Sema::ContextRAII context(*_sema, _context->getTranslationUnitDecl());
    clang::OpaqueValueExpr* object = nullptr;
    if (receiver != nullptr && !constructor)
    {
        const clang::QualType type = _context->getQualifiedType(_context->getCanonicalTagType(receiver),
                                                               method->getMethodQualifiers());
        object = new (*_context) clang::OpaqueValueExpr(function->getLocation(), type,
            method->getRefQualifier() == clang::RQ_RValue ? clang::VK_XValue : clang::VK_LValue);
    }

    for (unsigned arity = function->getMinRequiredArguments(); arity <= arguments.size(); ++arity)
    {
        const CompletionDiagnostics errors(*this, completionKey("call_lookup", function,
            std::format("{}|{}", receiver != nullptr ? computeId(receiver) : "", arity)));
        if (!errors.available())
        {
            calls.push_back({{"arity", arity}, {"state", "error"}});
            continue;
        }
        clang::Sema::SFINAETrap trap(*_sema, true);
        clang::OverloadCandidateSet candidates(function->getLocation(), constructor
            ? clang::OverloadCandidateSet::CSK_InitByConstructor : clang::OverloadCandidateSet::CSK_Normal);
        clang::LookupResult qualified(*_sema, function->getDeclName(), function->getLocation(),
            receiver != nullptr ? clang::Sema::LookupMemberName : clang::Sema::LookupOrdinaryName);
        qualified.suppressDiagnostics();
        const clang::LookupResult* foundNames = lookup;
        if (!constructor && !adlOnly && foundNames == nullptr)
        {
            clang::DeclContext* scope = receiver != nullptr
                ? const_cast<clang::CXXRecordDecl*>(receiver)
                : const_cast<clang::DeclContext*>(function->getDeclContext());
            _sema->LookupQualifiedName(qualified, scope);
            foundNames = &qualified;
        }
        if (foundNames != nullptr && (foundNames->isAmbiguous() || foundNames->isUnresolvableResult()))
        {
            const char* state = foundNames->isAmbiguous() ? "ambiguous" : "error";
            calls.push_back({{"arity", arity}, {"state", errors.hasErrorOccurred() ? "error" : state}});
            continue;
        }
        if (object != nullptr && foundNames != nullptr)
        {
            for (auto found = foundNames->begin(); found != foundNames->end(); ++found)
            {
                const clang::NamedDecl* target = found.getDecl()->getUnderlyingDecl();
                if (llvm::isa<clang::CXXMethodDecl>(target) || llvm::isa<clang::FunctionTemplateDecl>(target))
                {
                    _sema->AddMethodCandidate(found.getPair(), object->getType(), object->Classify(*_context),
                        llvm::ArrayRef<clang::Expr*>(arguments).take_front(arity), candidates);
                }
            }
        }
        else if (adlOnly)
        {
            _sema->AddArgumentDependentLookupCandidates(function->getDeclName(), function->getLocation(),
                llvm::ArrayRef<clang::Expr*>(arguments).take_front(arity), nullptr, candidates);
        }
        else if (constructor)
        {
            const auto declarations = _sema->LookupConstructors(const_cast<clang::CXXRecordDecl*>(receiver));
            const llvm::SmallVector<clang::NamedDecl*, 8> snapshot(declarations.begin(), declarations.end());
            for (clang::NamedDecl* candidate : snapshot)
            {
                const clang::ConstructorInfo information = clang::getConstructorInfo(candidate);
                if (!information)
                {
                    continue;
                }
                if (information.ConstructorTmpl != nullptr)
                {
                    _sema->AddTemplateOverloadCandidate(information.ConstructorTmpl, information.FoundDecl, nullptr,
                        llvm::ArrayRef<clang::Expr*>(arguments).take_front(arity), candidates);
                }
                else
                {
                    _sema->AddOverloadCandidate(information.Constructor, information.FoundDecl,
                        llvm::ArrayRef<clang::Expr*>(arguments).take_front(arity), candidates);
                }
            }
        }
        else if (foundNames != nullptr)
        {
            clang::UnresolvedSet<8> overloads;
            for (auto found = foundNames->begin(); found != foundNames->end(); ++found)
            {
                const clang::NamedDecl* target = found.getDecl()->getUnderlyingDecl();
                if (llvm::isa<clang::FunctionDecl>(target) || llvm::isa<clang::FunctionTemplateDecl>(target))
                {
                    overloads.addDecl(found.getDecl(), found.getAccess());
                }
            }
            _sema->AddFunctionCandidates(overloads, llvm::ArrayRef<clang::Expr*>(arguments).take_front(arity),
                candidates);
        }
        clang::OverloadCandidateSet::iterator best;
        const clang::OverloadingResult result = candidates.BestViableFunction(*_sema, function->getLocation(), best);
        const char* state = "error";
        const bool unavailable = result == clang::OR_No_Viable_Function &&
                                 overloadUnavailable(candidates, function->getLocation());

        if (!errors.hasErrorOccurred() && !unavailable)
        {
            switch (result)
            {
                case clang::OR_Success:
                    state = best->Function != nullptr &&
                            best->Function->getCanonicalDecl() == function->getCanonicalDecl()
                                ? "resolved" : "wrong_target";
                    break;
                case clang::OR_No_Viable_Function:
                    state = "no_viable";
                    break;
                case clang::OR_Ambiguous:
                    state = "ambiguous";
                    break;
                case clang::OR_Deleted:
                    state = "deleted";
                    break;
            }
        }

        calls.push_back({{"arity", arity}, {"state", state}});
    }

    completedCalls.emplace(receiverKey, calls);
    return calls;
}

nlohmann::ordered_json Describer::functionObject(const clang::FunctionDecl* function, DescribedLevel level,
                                                 bool reached) {
    function = function->getMostRecentDecl();
    const llvm::SaveAndRestore callableSurface(_callableSurface, reached && !selectedByOf(function).empty());
    std::string constraints = "none";
    const clang::FunctionTemplateDecl* describedTemplate = describedTemplateOf(function);
    const clang::FunctionTemplateDecl* constraintTemplate =
        describedTemplate != nullptr ? describedTemplate : function->getPrimaryTemplate();
    const bool hasTemplateConstraints = constraintTemplate != nullptr && constraintTemplate->hasAssociatedConstraints();
    const auto* friendOwner = llvm::dyn_cast<clang::CXXRecordDecl>(function->getLexicalDeclContext());
    SemanticFacts& completedFacts = semanticFacts(function);
    const bool isDependent = completedFacts.dependent;

    if (function->getTrailingRequiresClause() || hasTemplateConstraints) {
        if (isDependent) {
            constraints = "dependent";
        } else if ((!reached && selectedByOf(function).empty()) || _sema == nullptr) {
            constraints = "not_queried";
        } else {
            if (!completedFacts.constraints.has_value())
            {
                completedFacts.constraints = "error";
                clang::ConstraintSatisfaction satisfaction;
                const CompletionDiagnostics errors(*this, completionKey("function_constraints", function));
                const bool failed = !errors.available() ||
                    _sema->CheckFunctionConstraints(function, satisfaction, function->getLocation(), true);
                if (!errors.hasErrorOccurred(failed || satisfaction.ContainsErrors) && !failed)
                {
                    completedFacts.constraints = satisfaction.IsSatisfied ? "satisfied" : "unsatisfied";
                }
            }
            constraints = *completedFacts.constraints;
        }
    }

    const auto* method = llvm::dyn_cast<clang::CXXMethodDecl>(function);
    const clang::FunctionProtoType* prototype = constraints == "unsatisfied" || isDependent
                                                    ? completedFacts.prototype : resolvedPrototype(function);
    const bool isFull = level == DescribedLevel::Full;

    nlohmann::ordered_json object;
    object["kind"] = functionKindName(function);
    object["id"] = idOf(function);
    if (function->getTemplateSpecializationKind() != clang::TSK_Undeclared)
    {
        object["specialization_kind"] = specializationKindName(function->getTemplateSpecializationKind());
    }
    if (const clang::FunctionDecl* pattern = function->getTemplateInstantiationPattern(false);
        pattern != nullptr && pattern->getCanonicalDecl() != function->getCanonicalDecl() && requestReference(pattern, true))
    {
        object["instantiated_from"] = idOf(pattern);
    }
    object["name"] = functionNameOf(function);
    object["qualified"] = qualifiedOf(function);
    const clang::Linkage linkage = function->getLinkageInternal();
    switch (linkage)
    {
        case clang::Linkage::None: object["linkage"] = "none"; break;
        case clang::Linkage::Internal: object["linkage"] = "internal"; break;
        case clang::Linkage::UniqueExternal: object["linkage"] = "unique_external"; break;
        case clang::Linkage::VisibleNone: object["linkage"] = "visible_none"; break;
        case clang::Linkage::Module: object["linkage"] = "module"; break;
        case clang::Linkage::External: object["linkage"] = "external"; break;
        case clang::Linkage::Invalid: object["linkage"] = "unavailable"; break;
    }
    bool nameable = linkage == clang::Linkage::External && function->getFriendObjectKind() != clang::Decl::FOK_Undeclared;
    for (const clang::DeclContext* owner = function->getDeclContext(); owner != nullptr; owner = owner->getParent())
    {
        if (const auto* space = llvm::dyn_cast<clang::NamespaceDecl>(owner); space != nullptr && space->isAnonymousNamespace())
        {
            nameable = false;
        }
        if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(owner);
            record != nullptr && (record->isLambda() || record->getDeclName().isEmpty() || record->isLocalClass()))
        {
            nameable = false;
        }
    }
    object["cpp_name"] = nameable ? nlohmann::ordered_json("::" + qualifiedOf(function)) : nlohmann::ordered_json(nullptr);
    object["signature_key"] = signatureKeyOf(function);
    object["dependent"] = isDependent;
    const bool adlOnly = function->getFriendObjectKind() == clang::Decl::FOK_Undeclared;
    object["adl_only"] = adlOnly;
    object["adl_calls"] = nullptr;
    if (adlOnly && !isDependent && _sema != nullptr &&
        (reached || !selectedByOf(function).empty()))
    {
        object["adl_calls"] = callsOf(function);
    }
    else if (!adlOnly && !isDependent && _sema != nullptr &&
             (llvm::isa<clang::CXXConstructorDecl>(function) ||
              function->getMinRequiredArguments() < function->getNumParams())) {
        object["direct_calls"] = callsOf(function);
    }
    object["friend_owner"] = nullptr;
    if (function->getFriendObjectKind() != clang::Decl::FOK_None)
    {
        if (const auto* owner = llvm::dyn_cast<clang::CXXRecordDecl>(function->getLexicalDeclContext()))
        {
            request(owner, DescribedLevel::Name);
            object["friend_owner"] = idOf(owner);
        }
    }
    object["scopes"] = scopesOf(function);
    object["described"] = levelName(level);
    object["selected_by"] = selectedByOf(function);
    object["access"] = accessValue(function->getAccess());
    object["operator"] = nullptr;

    if (function->getOverloadedOperator() != clang::OO_None) {
        object["operator"] = clang::getOperatorSpelling(function->getOverloadedOperator());
    }

    object["return"] = typeNode(function->getReturnType(), reached, function->getLocation());
    nlohmann::ordered_json parameters = nlohmann::ordered_json::array();

    for (const clang::ParmVarDecl* parameter : function->parameters()) {
        if (isFull && !isDependent)
        {
            completeDefaultArgument(function, parameter);
        }
        nlohmann::ordered_json parameterObject;
        parameterObject["name"] = nameOrNull(parameter);
        parameterObject["type"] = typeNode(parameter->getType(), reached, parameter->getLocation());
        parameterObject["original_type"] = typeNode(parameter->getOriginalType(), reached, parameter->getLocation());
        parameterObject["signature_type"] =
            typeNode(_context->getSignatureParameterType(parameter->getType()), reached, parameter->getLocation());
        parameterObject["default"] = nullptr;
        parameterObject["adl_friend_owner"] = nullptr;
        if (!adlOnly)
        {
            parameterObject["adl_friend_owner"] = false;
        }
        else if (friendOwner != nullptr && _sema != nullptr && !parameter->getType()->isDependentType())
        {
            // Ask the compiler which classes this exact argument type associates;
            // inheritance, enclosing classes and template arguments are language rules.
            clang::OpaqueValueExpr argument(parameter->getLocation(), parameter->getType().getNonReferenceType(),
                                            clang::VK_PRValue);
            clang::Expr* arguments[] = {&argument};
            clang::Sema::AssociatedNamespaceSet namespaces;
            clang::Sema::AssociatedClassSet classes;
            const CompletionDiagnostics errors(*this, completionKey("associated_classes", parameter));
            if (errors.available())
            {
                _sema->FindAssociatedClassesAndNamespaces(parameter->getLocation(), arguments, namespaces, classes);
            }
            if (!errors.hasErrorOccurred())
            {
                parameterObject["adl_friend_owner"] = std::any_of(classes.begin(), classes.end(),
                    [friendOwner](const clang::CXXRecordDecl* associated)
                    {
                        return associated->getCanonicalDecl() == friendOwner->getCanonicalDecl();
                    });
            }
        }

        if (parameter->hasUnparsedDefaultArg()) {
            nlohmann::ordered_json unparsed;
            unparsed["text"] = "";
            unparsed["value"] = nullptr;
            parameterObject["default"] = std::move(unparsed);
        } else if (parameter->hasUninstantiatedDefaultArg()) {
            parameterObject["default"] = constantOf(parameter->getUninstantiatedDefaultArg(), isFull, parameter);
        } else if (parameter->hasDefaultArg() && parameter->getDefaultArg() != nullptr) {
            parameterObject["default"] = constantOf(parameter->getDefaultArg(), isFull, parameter);
        }
        if (parameter->hasDefaultArg())
        {
            parameterObject["default_nothrow"] = nullptr;
            if (isFull && (reached || !selectedByOf(function).empty()) && _sema != nullptr &&
                !parameter->hasUnparsedDefaultArg() &&
                !parameter->hasUninstantiatedDefaultArg() && parameter->getDefaultArg() != nullptr &&
                !parameter->getDefaultArg()->containsErrors())
            {
                auto [completed, inserted] = _defaultEffectFacts.try_emplace(parameter->getCanonicalDecl());
                if (inserted)
                {
                    const CompletionDiagnostics errors(*this, completionKey("default_effect", parameter));
                    const clang::CanThrowResult effect = errors.available() ? _sema->canThrow(parameter->getDefaultArg())
                                                                           : clang::CT_Dependent;
                    if (!errors.hasErrorOccurred() && effect != clang::CT_Dependent &&
                        expressionExceptionsAvailable(parameter->getDefaultArg()))
                    {
                        completed->second = effect == clang::CT_Cannot;
                    }
                }
                if (completed->second.has_value())
                {
                    parameterObject["default_nothrow"] = *completed->second;
                }
            }
        }

        parameterObject["annotations"] = annotationsOf(parameter);
        parameterObject["attributes"] = attributesOf(parameter);
        parameters.push_back(std::move(parameterObject));
    }

    object["params"] = std::move(parameters);
    object["static"] = function->getStorageClass() == clang::SC_Static;
    object["const"] = false;
    object["volatile"] = false;
    object["ref_qualifier"] = refQualifierName(clang::RQ_None);
    object["virtual"] = false;
    object["pure"] = function->isPureVirtual();
    object["override"] = function->hasAttr<clang::OverrideAttr>();
    object["final"] = function->hasAttr<clang::FinalAttr>();
    nlohmann::ordered_json overrides = nlohmann::ordered_json::array();

    if (method != nullptr) {
        object["static"] = method->isStatic();
        object["const"] = method->isConst();
        object["volatile"] = method->isVolatile();
        object["ref_qualifier"] = refQualifierName(method->getRefQualifier());
        object["virtual"] = method->isVirtual();

        for (const clang::CXXMethodDecl* overridden : method->overridden_methods()) {
            if (requestReference(overridden)) {
                overrides.push_back(idOf(overridden));
            }
        }
    }

    object["overrides"] = std::move(overrides);
    object["explicit_specifier"] = explicitSpecifierOf(function);

    object["constexpr"] = completedFacts.constexprValue;
    object["consteval"] = function->isConsteval();
    object["inline"] = function->isInlined();
    object["semantic_state"] = completedFacts.completion == FactState::Unavailable ||
                                completedFacts.exception == FactState::Unavailable ||
                                completedFacts.constraints == "error" ? "unavailable" : "known";
    object["deleted"] = completedFacts.deleted;
    object["defaulted"] = function->isDefaulted();
    object["implicit"] = function->isImplicit();
    object["variadic"] = function->isVariadic();
    object["constraints"] = constraints;
    object["constraint_expressions"] = constraintExpressionsOf(function);
    object["inherited_from"] = nullptr;

    if (const auto* constructor = llvm::dyn_cast<clang::CXXConstructorDecl>(function))
    {
        if (const clang::InheritedConstructor inherited = constructor->getInheritedConstructor())
        {
            const clang::CXXConstructorDecl* baseConstructor = inherited.getConstructor();

            if (requestReference(baseConstructor))
            {
                object["inherited_from"] = idOf(baseConstructor);
            }
        }
    }

    object["noexcept"] = completedFacts.exception != FactState::Unrequested
                             ? completedFacts.noexceptValue : noexceptOf(prototype);
    object["calling_convention"] = nullptr;

    if (const auto* functionType = function->getType()->getAs<clang::FunctionType>()) {
        object["calling_convention"] = clang::FunctionType::getNameForCallConv(functionType->getCallConv()).str();
    }

    object["template"] = nullptr;

    if (const clang::FunctionTemplateDecl* described = describedTemplate) {
        nlohmann::ordered_json templateObject;
        templateObject["params"] = templateParameters(described->getTemplateParameters());
        templateObject["primary"] = nullptr;
        templateObject["args"] = nullptr;
        templateObject["specializations"] = nullptr;

        if (isFull) {
            std::vector<std::string> specializations;

            // An inherited constructor template has its own candidates; base specializations belong to the base.
            if (described == function->getDescribedFunctionTemplate())
            {
                for (const clang::FunctionDecl* specialization : described->specializations()) {
                    if (_ids.contains(entryKeyOf(specialization)) ||
                        (specialization->getTemplateSpecializationKind() == clang::TSK_ExplicitSpecialization &&
                         requestReference(specialization))) {
                        specializations.push_back(idOf(specialization));
                    }
                }
            }

            std::sort(specializations.begin(), specializations.end());
            templateObject["specializations"] = specializations;
        }

        object["template"] = std::move(templateObject);
    } else if (const clang::FunctionTemplateDecl* primary = function->getPrimaryTemplate()) {
        nlohmann::ordered_json arguments = nlohmann::ordered_json::array();

        if (const clang::TemplateArgumentList* list = function->getTemplateSpecializationArgs()) {
            const llvm::ArrayRef<clang::TemplateArgument> convertedArguments = list->asArray();

            for (size_t index = 0; index < convertedArguments.size(); ++index) {
                const bool deduced = clang::TemplateParameterList::shouldIncludeTypeForArgument(
                    *_policy, primary->getTemplateParameters(), static_cast<unsigned>(index));
                arguments.push_back(
                    templateArgument(convertedArguments[index], false, deduced, false, function->getLocation()));
            }
        }

        nlohmann::ordered_json templateObject;
        templateObject["params"] = nullptr;
        templateObject["primary"] = nullptr;
        templateObject["specializations"] = nullptr;

        if (requestReference(primary)) {
            templateObject["primary"] = idOf(primary);
        }

        templateObject["args"] = std::move(arguments);
        object["template"] = std::move(templateObject);
    }

    object["annotations"] = annotationsOf(function);
    object["attributes"] = attributesOf(function);
    object["doc"] = docOf(function);
    object["location"] = locationOf(function->getLocation());
    return object;
}

nlohmann::ordered_json Describer::baseConversionsOf(const clang::CXXRecordDecl* record) {
    std::vector<std::pair<std::string, const clang::CXXRecordDecl*>> bases;
    std::unordered_set<const clang::CXXRecordDecl*> visited;
    std::deque<const clang::CXXRecordDecl*> pending{record};

    // Preserve declaration order breadth first; Sema, not this enumeration, determines conversion validity.
    while (!pending.empty()) {
        const clang::CXXRecordDecl* current = pending.front();
        pending.pop_front();

        for (const clang::CXXBaseSpecifier& specifier : current->bases()) {
            const clang::CXXRecordDecl* base = specifier.getType()->getAsCXXRecordDecl();

            if (base == nullptr || base->getDefinition() == nullptr) {
                return nullptr;
            }

            base = base->getDefinition();

            if (visited.insert(base->getCanonicalDecl()).second) {
                request(base, levelFor(base, true));
                bases.emplace_back(idOf(base), base);
                pending.push_back(base);
            }
        }
    }

    nlohmann::ordered_json conversions = nlohmann::ordered_json::array();

    for (const auto& [id, base] : bases) {
        clang::CXXBasePaths paths(true, true, false);

        if (!record->isDerivedFrom(base, paths)) {
            continue;
        }

        const clang::QualType baseType = _context->getCanonicalTagType(base);
        const clang::QualType derivedType = _context->getCanonicalTagType(record);
        bool accessible = false;
        bool unknown = false;

        size_t pathIndex = 0;
        for (const clang::CXXBasePath& path : paths) {
            const CompletionDiagnostics errors(*this, completionKey("base_access", record,
                std::format("{}|{}", id, pathIndex++)));
            const clang::Sema::AccessResult access =
                errors.available() ? _sema->CheckBaseClassAccess(record->getLocation(), baseType, derivedType, path, 0, true, true)
                                   : clang::Sema::AR_dependent;
            accessible |= !errors.hasErrorOccurred() && access == clang::Sema::AR_accessible;
            unknown |= errors.hasErrorOccurred() || access == clang::Sema::AR_dependent || access == clang::Sema::AR_delayed;
        }

        nlohmann::ordered_json conversion;
        conversion["id"] = id;
        conversion["ambiguous"] = paths.isAmbiguous(_context->getCanonicalType(baseType));
        conversion["accessible"] = accessible;

        if (!accessible && unknown) {
            conversion["accessible"] = nullptr;
        }

        conversions.push_back(std::move(conversion));
    }

    return conversions;
}

nlohmann::ordered_json Describer::memberLookupOf(const clang::CXXRecordDecl* record)
{
    const clang::Decl* key = record->getCanonicalDecl();
    if (const auto completed = _memberLookupFacts.find(key); completed != _memberLookupFacts.end())
    {
        return completed->second;
    }
    std::map<std::string, clang::DeclarationName> names;
    std::unordered_set<const clang::CXXRecordDecl*> visited;
    std::deque<const clang::CXXRecordDecl*> pending{record};
    while (!pending.empty())
    {
        const clang::CXXRecordDecl* current = pending.front();
        pending.pop_front();
        if (!visited.insert(current->getCanonicalDecl()).second)
        {
            continue;
        }
        if (current != record)
        {
            for (const clang::Decl* declaration : current->decls())
            {
                if (const auto* enumeration = llvm::dyn_cast<clang::EnumDecl>(declaration);
                    enumeration != nullptr && !enumeration->isScoped())
                {
                    for (const clang::EnumConstantDecl* enumerator : enumeration->enumerators())
                    {
                        names.try_emplace(enumerator->getNameAsString(), enumerator->getDeclName());
                    }
                }
                const auto* named = llvm::dyn_cast<clang::NamedDecl>(declaration);
                if (named == nullptr || named->getDeclName().isEmpty() ||
                    llvm::isa<clang::CXXConstructorDecl>(named) || llvm::isa<clang::CXXDestructorDecl>(named))
                {
                    continue;
                }
                if (const auto* nested = llvm::dyn_cast<clang::CXXRecordDecl>(named);
                    nested != nullptr && nested->isInjectedClassName())
                {
                    continue;
                }
                names.try_emplace(named->getNameAsString(), named->getDeclName());
            }
        }
        for (const clang::CXXBaseSpecifier& base : current->bases())
        {
            if (const clang::CXXRecordDecl* declaration = base.getType()->getAsCXXRecordDecl();
                declaration != nullptr && declaration->getDefinition() != nullptr)
            {
                pending.push_back(declaration->getDefinition());
            }
        }
    }

    nlohmann::ordered_json lookups = nlohmann::ordered_json::array();
    for (const auto& [name, declarationName] : names)
    {
        clang::LookupResult lookup(*_sema, declarationName, record->getLocation(), clang::Sema::LookupMemberName);
        lookup.suppressDiagnostics();
        const CompletionDiagnostics errors(*this, completionKey("member_lookup", record, name));
        if (errors.available())
        {
            _sema->LookupQualifiedName(lookup, const_cast<clang::CXXRecordDecl*>(record));
        }
        nlohmann::ordered_json row;
        row["name"] = name;
        row["state"] = errors.hasErrorOccurred() ? "failed" : lookup.isAmbiguous() ? "ambiguous" :
                       lookup.isUnresolvableResult() ? "dependent" : lookup.empty() ? "missing" : "resolved";
        row["members"] = nlohmann::ordered_json::array();
        if (errors.hasErrorOccurred())
        {
            lookups.push_back(std::move(row));
            continue;
        }
        for (auto found = lookup.begin(); found != lookup.end(); ++found)
        {
            const clang::NamedDecl* declaration = *found;
            const auto* shadow = llvm::dyn_cast<clang::UsingShadowDecl>(declaration);
            if (shadow != nullptr)
            {
                declaration = shadow->getTargetDecl();
            }
            const clang::DeclContext* declaringContext = declaration->getDeclContext();
            bool represented = false;
            if (const auto* enumerator = llvm::dyn_cast<clang::EnumConstantDecl>(declaration))
            {
                const auto* enumeration = llvm::cast<clang::EnumDecl>(declaringContext);
                represented = request(enumeration, DescribedLevel::Full);
                declaringContext = enumeration->getDeclContext();
            }
            else
            {
                if (const auto* indirect = llvm::dyn_cast<clang::IndirectFieldDecl>(declaration))
                {
                    declaration = indirect->getAnonField();
                }
                represented = requestReference(declaration, false);
            }
            const auto* owner = llvm::dyn_cast<clang::CXXRecordDecl>(declaringContext);
            if (owner == nullptr || !represented)
            {
                continue;
            }
            nlohmann::ordered_json member;
            member["id"] = idOf(declaration);
            member["declaring_record"] = idOf(owner);
            member["access"] = accessValue(found.getAccess());
            member["using"] = shadow != nullptr;
            if (const auto* method = llvm::dyn_cast<clang::CXXMethodDecl>(declaration);
                shadow != nullptr && found.getAccess() == clang::AS_public && !lookup.isAmbiguous() &&
                method != nullptr && !method->isDependentContext() && !method->getType()->isDependentType() &&
                describedTemplateOf(method) == nullptr) {
                member["direct_calls"] = callsOf(method, record, &lookup);
            }
            row["members"].push_back(std::move(member));
        }
        lookups.push_back(std::move(row));
    }
    _memberLookupFacts.emplace(key, lookups);
    return lookups;
}

bool Describer::specialMemberUnavailable(const clang::CXXRecordDecl* record, clang::CXXSpecialMemberKind kind,
                                       bool constArgument)
{
    if (kind == clang::CXXSpecialMemberKind::Destructor)
    {
        return false;
    }

    const bool assignment = kind == clang::CXXSpecialMemberKind::CopyAssignment ||
                            kind == clang::CXXSpecialMemberKind::MoveAssignment;
    const bool copy = kind == clang::CXXSpecialMemberKind::CopyConstructor ||
                      kind == clang::CXXSpecialMemberKind::CopyAssignment;
    const clang::CanQualType recordType = _context->getCanonicalTagType(record);
    clang::QualType argumentType = recordType;
    if (constArgument)
    {
        argumentType.addConst();
    }
    clang::OpaqueValueExpr argument(record->getLocation(), argumentType, copy ? clang::VK_LValue : clang::VK_PRValue);
    clang::Expr* argumentPointer = &argument;
    const llvm::ArrayRef<clang::Expr*> arguments(&argumentPointer,
        kind == clang::CXXSpecialMemberKind::DefaultConstructor ? 0 : 1);
    clang::OpaqueValueExpr object(record->getLocation(), recordType, clang::VK_LValue);
    const clang::DeclarationName name = assignment
        ? _context->DeclarationNames.getCXXOperatorName(clang::OO_Equal)
        : _context->DeclarationNames.getCXXConstructorName(recordType);
    const auto declarations = record->lookup(name);
    const llvm::SmallVector<clang::NamedDecl*, 8> snapshot(declarations.begin(), declarations.end());
    const CompletionDiagnostics errors(*this, completionKey("special_member_candidates", record,
        std::format("{}|{}", static_cast<int>(kind), constArgument)));
    if (!errors.available())
    {
        return true;
    }
    clang::OverloadCandidateSet candidates(record->getLocation(), clang::OverloadCandidateSet::CSK_Normal);
    bool invalid = false;
    for (clang::NamedDecl* declaration : snapshot)
    {
        if (declaration->isInvalidDecl())
        {
            invalid = true;
            continue;
        }
        const clang::DeclAccessPair found = clang::DeclAccessPair::make(declaration, clang::AS_public);
        if (assignment)
        {
            _sema->AddMethodCandidate(found, recordType, object.Classify(*_context), arguments, candidates, true);
        }
        else if (const clang::ConstructorInfo constructor = clang::getConstructorInfo(declaration); constructor)
        {
            if (constructor.ConstructorTmpl != nullptr)
            {
                _sema->AddTemplateOverloadCandidate(constructor.ConstructorTmpl, constructor.FoundDecl, nullptr,
                    arguments, candidates, true);
            }
            else
            {
                _sema->AddOverloadCandidate(constructor.Constructor, constructor.FoundDecl, arguments, candidates, true);
            }
        }
    }

    // Materialize deferred template candidates before inspecting their structured failures.
    clang::OverloadCandidateSet::iterator best;
    candidates.BestViableFunction(*_sema, record->getLocation(), best);
    invalid |= overloadUnavailable(candidates, record->getLocation());
    return errors.hasErrorOccurred(invalid);
}

nlohmann::ordered_json Describer::factsOf(const clang::CXXRecordDecl* record) {
    SemanticFacts& completed = semanticFacts(record);
    const auto lookup = [this, record, &completed](clang::CXXSpecialMemberKind kind, bool constArgument = false) {
        if (completed.completion == FactState::Unavailable)
        {
            return specialMember(nullptr);
        }
        const CompletionDiagnostics errors(*this, completionKey("special_member_lookup", record,
            std::format("{}|{}", static_cast<int>(kind), constArgument)));
        clang::Sema::SpecialMemberOverloadResult selected;
        if (errors.available())
        {
            selected = _sema->LookupSpecialMember(
                const_cast<clang::CXXRecordDecl*>(record), kind, constArgument, false, false, false, false);
        }
        if (errors.hasErrorOccurred() ||
            (selected.getKind() == clang::Sema::SpecialMemberOverloadResult::NoMemberOrDeleted &&
             selected.getMethod() == nullptr && specialMemberUnavailable(record, kind, constArgument)))
        {
            // A failed overload query says nothing about the record's structural completion
            // or its other special members. The driver discards this frontend and the clean
            // retry skips this exact query, preserving independently completed operations.
            nlohmann::ordered_json member = specialMember(nullptr);
            member["exists"] = nullptr;
            member["resolution"] = "failed";
            return member;
        }
        finalizeMemberFacts(record, FactState::Complete);
        nlohmann::ordered_json member = specialMember(selected.getMethod());

        switch (selected.getKind()) {
            case clang::Sema::SpecialMemberOverloadResult::Success:
                member["resolution"] = semanticFacts(selected.getMethod()).exception == FactState::Unavailable
                    ? "failed" : "success";
                break;
            case clang::Sema::SpecialMemberOverloadResult::Ambiguous:
                member["resolution"] = "ambiguous";
                break;
            case clang::Sema::SpecialMemberOverloadResult::NoMemberOrDeleted:
                member["resolution"] = "missing_or_deleted";
                break;
        }

        return member;
    };

    const size_t revision = completed.specialMemberRevision;
    nlohmann::ordered_json specialMembers = completed.specialMembers;
    if (specialMembers.is_null())
    {
        if (completed.completion != FactState::Unavailable)
        {
            specialMembers["default_constructor"] = lookup(clang::CXXSpecialMemberKind::DefaultConstructor);
            specialMembers["copy_constructor"] = lookup(clang::CXXSpecialMemberKind::CopyConstructor, true);
            specialMembers["move_constructor"] = lookup(clang::CXXSpecialMemberKind::MoveConstructor);
            specialMembers["copy_assignment"] = lookup(clang::CXXSpecialMemberKind::CopyAssignment, true);
            specialMembers["move_assignment"] = lookup(clang::CXXSpecialMemberKind::MoveAssignment);
            specialMembers["destructor"] = lookup(clang::CXXSpecialMemberKind::Destructor);
        }
        if (completed.completion == FactState::Unavailable)
        {
            // ForceDeclarationOfImplicitMembers can poison several overload/deletion caches at once.
            // Without a successful completion there is no sound narrower attribution of that failure.
            for (const char* name : {"default_constructor", "copy_constructor", "move_constructor",
                                     "copy_assignment", "move_assignment", "destructor"})
            {
                specialMembers[name] = specialMember(nullptr);
                specialMembers[name]["exists"] = nullptr;
                specialMembers[name]["resolution"] = "failed";
            }
        }
        // A nested compiler query may invalidate a member already projected above. The queued
        // record refresh will rebuild it from stable facts; do not overwrite that invalidation.
        if (revision == completed.specialMemberRevision)
        {
            completed.specialMembers = specialMembers;
        }
    }

    nlohmann::ordered_json facts;
    facts["abstract"] = record->isAbstract();
    facts["polymorphic"] = record->isPolymorphic();
    facts["final"] = record->isEffectivelyFinal();
    facts["aggregate"] = record->isAggregate();
    facts["standard_layout"] = record->isStandardLayout();
    const bool unavailable = completed.completion == FactState::Unavailable;
    facts["trivially_copyable"] = unavailable ? nlohmann::ordered_json(nullptr)
                                             : nlohmann::ordered_json(record->isTriviallyCopyable());
    facts["trivial"] = unavailable ? nlohmann::ordered_json(nullptr) : nlohmann::ordered_json(record->isTrivial());
    facts["empty"] = record->isEmpty();
    facts["literal"] = unavailable ? nlohmann::ordered_json(nullptr) : nlohmann::ordered_json(record->isLiteral());
    facts["special_members"] = specialMembers;
    return facts;
}

nlohmann::ordered_json Describer::specialMember(const clang::CXXMethodDecl* method) {
    nlohmann::ordered_json member;
    member["exists"] = method != nullptr;
    member["implicit"] = nullptr;
    member["deleted"] = nullptr;
    member["defaulted"] = nullptr;
    member["trivial"] = nullptr;
    member["virtual"] = nullptr;
    member["access"] = nullptr;
    member["noexcept"] = nullptr;

    if (method == nullptr) {
        return member;
    }

    member["implicit"] = method->isImplicit();
    SemanticFacts& completed = semanticFacts(method);
    member["deleted"] = completed.deleted;
    member["defaulted"] = method->isDefaulted();
    member["trivial"] = completed.trivial;
    member["virtual"] = method->isVirtual();
    member["access"] = accessValue(method->getAccess());
    resolvedPrototype(method);
    member["noexcept"] = completed.noexceptValue["nothrow"];
    return member;
}

nlohmann::ordered_json Describer::typeNode(clang::QualType type, bool reached, clang::SourceLocation location,
                                         bool surface, bool exposedArguments) {
    if (type.isNull()) {
        return nullptr;
    }

    const clang::Type* typePointer = type.getTypePtr();
    const bool isTransparent =
        llvm::isa<clang::ParenType>(typePointer) || llvm::isa<clang::MacroQualifiedType>(typePointer) ||
        llvm::isa<clang::SubstTemplateTypeParmType>(typePointer) ||
        llvm::isa<clang::PredefinedSugarType>(typePointer) || llvm::isa<clang::AdjustedType>(typePointer);

    if (isTransparent) {
        return typeNode(type.getSingleStepDesugaredType(*_context), reached, location, surface, exposedArguments);
    }

    const clang::Qualifiers qualifiers = type.getLocalQualifiers();
    nlohmann::ordered_json node;
    node["kind"] = "other";
    node["spelling"] = printType(type);
    node["canonical"] = printType(type.getCanonicalType());
    node["unqualified_canonical"] = printType(type.getCanonicalType().getUnqualifiedType());
    node["canonical_identity"] = "";
    node["unqualified_identity"] = "";
    node["const"] = qualifiers.hasConst();
    node["volatile"] = qualifiers.hasVolatile();
    node["restrict"] = qualifiers.hasRestrict();
    node["effective_const"] = type.getQualifiers().hasConst();
    node["effective_volatile"] = type.getQualifiers().hasVolatile();
    node["effective_restrict"] = type.getQualifiers().hasRestrict();

    const auto finish = [&](const nlohmann::ordered_json& facts, std::string identity)
    {
        if (_identityTypes)
        {
            if (qualifiers.hasQualifiers())
            {
                identity = "qualified(" + qualifiers.getAsString(*_identityPolicy) + "," + identity + ")";
            }
            return nlohmann::ordered_json{{"identity", std::move(identity)}};
        }
        nlohmann::ordered_json result = facts;
        result["canonical_identity"] = typeIdentity(type);
        result["unqualified_identity"] = typeIdentity(type.getCanonicalType().getUnqualifiedType());
        return result;
    };
    const auto childIdentity = [&](const nlohmann::ordered_json& child) -> std::string
    {
        return _identityTypes && child.is_object() ? child.value("identity", "") : "";
    };

    if (const auto* builtin = llvm::dyn_cast<clang::BuiltinType>(typePointer)) {
        const std::string name = builtin->getName(*_policy).str();
        node["kind"] = "builtin";
        node["name"] = name;

        if (!_builtins.contains(name)) {
            const clang::QualType builtinType(builtin, 0);
            nlohmann::ordered_json facts;
            facts["size"] = nullptr;
            facts["align"] = nullptr;
            facts["signed"] = nullptr;

            const bool hasSize = !builtin->isDependentType() && !builtin->isPlaceholderType() &&
                                 !builtin->isIncompleteType() && !builtin->isSizelessType();

            if (hasSize) {
                facts["size"] = _context->getTypeSizeInChars(builtinType).getQuantity();
                facts["align"] = _context->getTypeAlignInChars(builtinType).getQuantity();
            }

            if (builtin->isSignedIntegerType()) {
                facts["signed"] = true;
            } else if (builtin->isUnsignedIntegerType()) {
                facts["signed"] = false;
            }

            _builtins[name] = std::move(facts);
        }

        return finish(node, name);
    }

    if (const auto* pointer = llvm::dyn_cast<clang::PointerType>(typePointer)) {
        node["kind"] = "pointer";
        node["pointee"] = typeNode(pointer->getPointeeType(), false, location, reached || surface);
        return finish(node, "pointer(" + childIdentity(node["pointee"]) + ")");
    }

    if (const auto* blockPointer = llvm::dyn_cast<clang::BlockPointerType>(typePointer)) {
        node["kind"] = "block_pointer";
        node["pointee"] = typeNode(blockPointer->getPointeeType(), false, location, reached || surface);
        return finish(node, "block_pointer(" + childIdentity(node["pointee"]) + ")");
    }

    if (const auto* reference = llvm::dyn_cast<clang::LValueReferenceType>(typePointer)) {
        node["kind"] = "lvalue_reference";
        node["referee"] = typeNode(reference->getPointeeType(), false, location, reached || surface, reached || surface);

        if (reference->getPointeeTypeAsWritten() != reference->getPointeeType()) {
            node["written_referee"] = typeNode(reference->getPointeeTypeAsWritten(), false, location, reached || surface,
                                               reached || surface);
        }

        return finish(node, "lvalue_reference(" + childIdentity(node["referee"]) + ")");
    }

    if (const auto* reference = llvm::dyn_cast<clang::RValueReferenceType>(typePointer)) {
        node["kind"] = "rvalue_reference";
        node["referee"] = typeNode(reference->getPointeeType(), false, location, reached || surface, reached || surface);

        if (reference->getPointeeTypeAsWritten() != reference->getPointeeType()) {
            node["written_referee"] = typeNode(reference->getPointeeTypeAsWritten(), false, location, reached || surface,
                                               reached || surface);
        }

        return finish(node, "rvalue_reference(" + childIdentity(node["referee"]) + ")");
    }

    if (const auto* memberPointer = llvm::dyn_cast<clang::MemberPointerType>(typePointer)) {
        node["kind"] = "member_pointer";
        node["class"] = nullptr;

        if (const clang::Type* owner = qualifierTypeOf(memberPointer->getQualifier()))
        {
            node["class"] = typeNode(clang::QualType(owner, 0), false, location);
        }

        node["pointee"] = typeNode(memberPointer->getPointeeType(), false, location, reached || surface);
        return finish(node, "member_pointer(" + childIdentity(node["class"]) + "," + childIdentity(node["pointee"]) + ")");
    }

    if (const auto* array = llvm::dyn_cast<clang::ArrayType>(typePointer)) {
        if (!llvm::isa<clang::ArrayParameterType>(typePointer)) {
            node["kind"] = "array";
            node["element"] = typeNode(array->getElementType(), reached, location, surface, exposedArguments);
            node["extent"] = nullptr;

            if (const auto* constant = llvm::dyn_cast<clang::ConstantArrayType>(typePointer)) {
                node["extent"] = constant->getZExtSize();
            }
            else if (const auto* dependent = llvm::dyn_cast<clang::DependentSizedArrayType>(typePointer))
            {
                node["extent_expression"] = constantOf(dependent->getSizeExpr(), false);
            }
            else if (const auto* variable = llvm::dyn_cast<clang::VariableArrayType>(typePointer))
            {
                if (const clang::Expr* expression = variable->getSizeExpr())
                {
                    node["extent_expression"] = constantOf(expression, false);
                }
            }

            return finish(node, "array(" + childIdentity(node["element"]) + "," + (node["extent"].is_null() ? node.value("extent_expression", nlohmann::ordered_json::object()).value("identity", "") : node["extent"].dump()) + ")");
        }
    }

    if (const auto* vector = llvm::dyn_cast<clang::VectorType>(typePointer)) {
        node["kind"] = "vector";
        node["element"] = typeNode(vector->getElementType(), reached, location, surface, exposedArguments);
        node["count"] = vector->getNumElements();
        node["vector_kind"] = std::format("kind_{}", static_cast<int>(vector->getVectorKind()));

        if (llvm::isa<clang::ExtVectorType>(typePointer)) {
            node["vector_kind"] = "ext";
        } else if (vector->getVectorKind() == clang::VectorKind::Generic) {
            node["vector_kind"] = "generic";
        }

        return finish(node, "vector(" + childIdentity(node["element"]) + "," + std::to_string(vector->getNumElements()) + "," + std::to_string(static_cast<int>(vector->getVectorKind())) + ")");
    }

    if (const auto* vector = llvm::dyn_cast<clang::DependentSizedExtVectorType>(typePointer))
    {
        node["kind"] = "vector";
        node["element"] = typeNode(vector->getElementType(), reached, location, surface, exposedArguments);
        node["count_expression"] = constantOf(vector->getSizeExpr(), false);
        node["vector_kind"] = "ext";
        return finish(node, "ext_vector(" + childIdentity(node["element"]) + "," +
                      node["count_expression"]["identity"].get<std::string>() + ")");
    }
    if (const auto* vector = llvm::dyn_cast<clang::DependentVectorType>(typePointer))
    {
        node["kind"] = "vector";
        node["element"] = typeNode(vector->getElementType(), reached, location, surface, exposedArguments);
        node["count_expression"] = constantOf(vector->getSizeExpr(), false);
        node["vector_kind"] = std::format("kind_{}", static_cast<int>(vector->getVectorKind()));
        return finish(node, std::format("vector({},{},{})", static_cast<int>(vector->getVectorKind()),
                      childIdentity(node["element"]), node["count_expression"]["identity"].get<std::string>()));
    }
    if (const auto* matrix = llvm::dyn_cast<clang::MatrixType>(typePointer))
    {
        node["kind"] = "matrix";
        node["element"] = typeNode(matrix->getElementType(), reached, location, surface, exposedArguments);
        if (const auto* constant = llvm::dyn_cast<clang::ConstantMatrixType>(matrix))
        {
            node["rows"] = constant->getNumRows();
            node["columns"] = constant->getNumColumns();
            return finish(node, std::format("matrix({},{},{})", childIdentity(node["element"]),
                          constant->getNumRows(), constant->getNumColumns()));
        }
        const auto* dependent = llvm::cast<clang::DependentSizedMatrixType>(matrix);
        node["row_expression"] = constantOf(dependent->getRowExpr(), false);
        node["column_expression"] = constantOf(dependent->getColumnExpr(), false);
        return finish(node, "matrix(" + childIdentity(node["element"]) + "," +
                      node["row_expression"]["identity"].get<std::string>() + "," +
                      node["column_expression"]["identity"].get<std::string>() + ")");
    }
    if (const auto* address = llvm::dyn_cast<clang::DependentAddressSpaceType>(typePointer))
    {
        node["kind"] = "address_space";
        node["pointee"] = typeNode(address->getPointeeType(), reached, location, surface, exposedArguments);
        node["address_expression"] = constantOf(address->getAddrSpaceExpr(), false);
        return finish(node, "address_space(" + childIdentity(node["pointee"]) + "," +
                      node["address_expression"]["identity"].get<std::string>() + ")");
    }

    if (const auto* function = llvm::dyn_cast<clang::FunctionProtoType>(typePointer)) {
        const llvm::SaveAndRestore callableSurface(_callableSurface, _callableSurface || reached || surface);
        nlohmann::ordered_json parameters = nlohmann::ordered_json::array();

        for (const clang::QualType parameter : function->getParamTypes()) {
            parameters.push_back(typeNode(parameter, reached || surface, location));
        }

        node["kind"] = "function";
        node["return"] = typeNode(function->getReturnType(), reached || surface, location);
        node["params"] = std::move(parameters);
        node["variadic"] = function->isVariadic();
        node["noexcept"] = noexceptOf(function);
        node["method_const"] = function->getMethodQuals().hasConst();
        node["method_volatile"] = function->getMethodQuals().hasVolatile();
        node["ref_qualifier"] = refQualifierName(function->getRefQualifier());
        node["calling_convention"] = clang::FunctionType::getNameForCallConv(function->getCallConv()).str();
        std::string identity = "function(" + childIdentity(node["return"]);
        for (const auto& parameter : node["params"])
        {
            identity += "," + childIdentity(parameter);
        }
        identity += std::format(";cc={};variadic={};qualifiers={};ref={};exception={})",
                                static_cast<int>(function->getCallConv()), function->isVariadic(),
                                function->getMethodQuals().getAsString(*_identityPolicy),
                                static_cast<int>(function->getRefQualifier()),
                                static_cast<int>(function->getExceptionSpecType()));
        if (const clang::Expr* expression = function->getNoexceptExpr())
        {
            identity += "noexcept(" + expressionIdentity(expression) + ")";
        }
        return finish(node, identity);
    }

    if (const auto* typedefType = llvm::dyn_cast<clang::TypedefType>(typePointer)) {
        const clang::TypedefNameDecl* alias = typedefType->getDecl();
        request(alias, levelFor(alias, reached || surface));
        node["kind"] = "alias";
        node["id"] = idOf(alias);
        node["qualified"] = qualifiedOf(alias);
        node["using"] = llvm::isa<clang::TypeAliasDecl>(alias);
        node["args"] = nullptr;
        node["target"] = typeNode(typedefType->desugar(), reached, location, surface, exposedArguments);

        // Least/fast-width typedefs depend on the target C library. Only its actual system
        // declarations establish their native representation; similarly named project aliases do not.
        const std::string name = alias->getNameAsString();
        static const std::unordered_set<std::string> nativeAliases = {
            "int_least8_t", "int_least16_t", "int_least32_t", "int_least64_t",
            "uint_least8_t", "uint_least16_t", "uint_least32_t", "uint_least64_t",
            "int_fast8_t", "int_fast16_t", "int_fast32_t", "int_fast64_t",
            "uint_fast8_t", "uint_fast16_t", "uint_fast32_t", "uint_fast64_t"};

        if (nativeAliases.contains(name) &&
            (alias->getDeclContext()->isTranslationUnit() || alias->isInStdNamespace()) &&
            _context->getSourceManager().isInSystemHeader(alias->getLocation()))
        {
            const clang::QualType canonical = alias->getUnderlyingType().getCanonicalType();

            if (const auto* builtin = llvm::dyn_cast<clang::BuiltinType>(canonical.getTypePtr()))
            {
                const std::string builtinName = builtin->getName(*_policy).str();
                const auto facts = _builtins.find(builtinName);

                if (facts != _builtins.end())
                {
                    _builtins[name] = facts->second;
                }
            }
        }

        return finish(node, childIdentity(node["target"]));
    }

    if (const auto* usingType = llvm::dyn_cast<clang::UsingType>(typePointer)) {
        node["kind"] = "using";
        node["qualified"] = qualifiedOf(usingType->getDecl());
        node["access"] = accessValue(usingType->getDecl()->getAccess());
        node["scopes"] = scopesOf(usingType->getDecl());
        node["target"] = typeNode(usingType->desugar(), reached, location, surface, exposedArguments);
        return finish(node, childIdentity(node["target"]));
    }

    if (const auto* specialization = llvm::dyn_cast<clang::TemplateSpecializationType>(typePointer)) {
        const std::vector<clang::TemplateArgument> written(specialization->template_arguments().begin(),
                                                           specialization->template_arguments().end());

        if (specialization->isTypeAlias()) {
            const clang::TemplateDecl* aliasTemplate = specialization->getTemplateName().getAsTemplateDecl();
            const clang::TemplateParameterList* aliasParameters = nullptr;
            llvm::SmallVector<clang::TemplateArgument, 4> converted;
            unsigned lastParameter = 0;
            bool endsInPack = false;
            nlohmann::ordered_json arguments = nlohmann::ordered_json::array();

            if (aliasTemplate != nullptr) {
                aliasParameters = aliasTemplate->getTemplateParameters();
            }

            // Unlike class specializations, alias uses have no specialization declaration carrying converted
            // arguments. Ask Sema only for concrete uses whose expression arguments still need conversion.
            const bool needsConversion = (aliasParameters != nullptr && written.size() < aliasParameters->size()) ||
                                         std::any_of(written.begin(), written.end(), [](const auto& argument) {
                                             return argument.getKind() == clang::TemplateArgument::Expression;
                                         });

            if (needsConversion && !type->isDependentType() && aliasTemplate != nullptr && _sema != nullptr) {
                auto [facts, inserted] = _aliasArgumentFacts.try_emplace(typePointer);
                if (inserted)
                {
                    clang::TemplateArgumentListInfo sourceArguments(location, location);
                    for (const clang::TemplateArgument& argument : written)
                    {
                        sourceArguments.addArgument(_sema->getTrivialTemplateArgumentLoc(
                            argument, argument.getNonTypeTemplateArgumentType(), location));
                    }
                    clang::Sema::CheckTemplateArgumentInfo checked;
                    const CompletionDiagnostics errors(*this, completionKey("alias_arguments", aliasTemplate,
                        templateArgumentsIdentity(written)));
                    const bool failed = !errors.available() ||
                        _sema->CheckTemplateArgumentList(const_cast<clang::TemplateDecl*>(aliasTemplate), location,
                                                         sourceArguments, {}, false, checked);
                    if (!errors.hasErrorOccurred(failed))
                    {
                        std::vector<clang::TemplateArgument> semantic(checked.SugaredConverted.begin(),
                                                                       checked.SugaredConverted.end());
                        TypeDeclarations original(*_context);
                        original.TraverseType(specialization->getAliasedType());
                        bool available = true;
                        for (size_t index = 0; index < semantic.size(); ++index)
                        {
                            // Checking omitted defaults can instantiate a fresh closure. The alias's
                            // actual substituted target, not a repeated query, owns its type binding.
                            if (semantic[index].getKind() == clang::TemplateArgument::Type &&
                                index < aliasParameters->size())
                            {
                                const auto* parameter = llvm::dyn_cast<clang::TemplateTypeParmDecl>(
                                    aliasParameters->getParam(static_cast<unsigned>(index)));
                                const clang::QualType replacement = original.substitution(parameter);
                                if (!replacement.isNull())
                                {
                                    semantic[index] = clang::TemplateArgument(replacement, /*IsNullPtr=*/false,
                                        /*IsDefaulted=*/semantic[index].getIsDefaulted());
                                }
                            }
                            TypeDeclarations declarations(*_context);
                            declarations.TraverseTemplateArgument(semantic[index]);
                            for (const clang::CXXRecordDecl* record : declarations.records())
                            {
                                available &= !record->isLambda() || _lambdaOwners.contains(record->getCanonicalDecl());
                            }
                        }
                        if (available)
                        {
                            facts->second = std::move(semantic);
                        }
                        else
                        {
                            diagnose("note", "optional alias argument completion created an unrelated closure; converted arguments are unavailable",
                                     location);
                        }
                    }
                }
                node["argument_state"] = facts->second.has_value() ? "known" : "unavailable";
                if (facts->second.has_value())
                {
                    converted.assign(facts->second->begin(), facts->second->end());
                }
            }

            if (aliasParameters != nullptr && aliasParameters->size() > 0) {
                lastParameter = aliasParameters->size() - 1;
                endsInPack = aliasParameters->getParam(lastParameter)->isParameterPack();
            }

            const llvm::ArrayRef<clang::TemplateArgument> semantic =
                converted.empty() ? llvm::ArrayRef<clang::TemplateArgument>(written)
                                  : llvm::ArrayRef<clang::TemplateArgument>(converted);

            for (size_t index = 0; index < semantic.size(); ++index) {
                unsigned parameterIndex = static_cast<unsigned>(index);

                if (endsInPack && parameterIndex >= lastParameter) {
                    parameterIndex = lastParameter;
                }

                const bool deduced = clang::TemplateParameterList::shouldIncludeTypeForArgument(
                    *_policy, aliasParameters, parameterIndex);
                const clang::TemplateArgument* source = index < written.size() ? &written[index] : nullptr;
                arguments.push_back(templateArgument(semantic[index], semantic[index].getIsDefaulted(), deduced,
                                                     reached || exposedArguments, location, source));
            }

            node["kind"] = "alias";
            node["id"] = nullptr;
            node["qualified"] = nullptr;

            if (aliasTemplate != nullptr && request(aliasTemplate, levelFor(aliasTemplate, reached || surface))) {
                node["id"] = idOf(aliasTemplate);
                node["qualified"] = qualifiedOf(aliasTemplate);
            }

            node["using"] = true;
            node["args"] = std::move(arguments);
            node["target"] = typeNode(specialization->getAliasedType(), reached, location, surface, exposedArguments);
            return finish(node, childIdentity(node["target"]));
        }

        const clang::CXXRecordDecl* record = specialization->getAsCXXRecordDecl();

        if (record != nullptr && !type->isDependentType()) {
            addRecordKeys(node, record, &written, reached, location, surface, exposedArguments);
            return finish(node, "record(" + identitySpellingOf(record) + ")");
        }
        if (type->isDependentType())
        {
            node["kind"] = "dependent_specialization";
            std::string name;
            llvm::raw_string_ostream stream(name);
            specialization->getTemplateName().print(stream, *_policy);
            stream.flush();
            node["name"] = name;
            node["head"] = templateHeadOf(specialization->getTemplateName(), location);
            node["args"] = nlohmann::ordered_json::array();
            for (const clang::TemplateArgument& argument : written)
            {
                node["args"].push_back(templateArgument(argument, argument.getIsDefaulted(), false, false, location));
            }
            return finish(node, templateNameIdentity(specialization->getTemplateName()) +
                          templateArgumentsIdentity(specialization->template_arguments()));
        }
    }

    if (const auto* dependent = llvm::dyn_cast<clang::DependentNameType>(typePointer))
    {
        node["kind"] = "dependent_name";
        node["name"] = dependent->getIdentifier()->getName().str();
        std::string qualifier;
        llvm::raw_string_ostream stream(qualifier);
        dependent->getQualifier().print(stream, *_policy);
        stream.flush();
        node["qualifier"] = qualifier;
        node["qualifier_type"] = nullptr;
        if (const clang::Type* qualifierType = qualifierTypeOf(dependent->getQualifier()))
        {
            node["qualifier_type"] = typeNode(clang::QualType(qualifierType, 0), false, location);
        }
        return finish(node, "dependent_name(" + childIdentity(node["qualifier_type"]) + "," + dependent->getIdentifier()->getName().str() + ")");
    }

    if (const auto* injected = llvm::dyn_cast<clang::InjectedClassNameType>(typePointer))
    {
        addRecordKeys(node, injected->getDecl(), nullptr, reached, location, surface, exposedArguments);
        return finish(node, "record(" + identitySpellingOf(injected->getDecl()) + ")");
    }

    if (const auto* recordType = llvm::dyn_cast<clang::RecordType>(typePointer)) {
        if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(recordType->getDecl())) {
            if (_identityLambdaContent && record->isLambda())
            {
                return finish(node, lambdaStructure(record));
            }
            addRecordKeys(node, record, nullptr, reached, location, surface, exposedArguments);
            return finish(node, "record(" + identitySpellingOf(record) + ")");
        }
    }

    if (const auto* enumType = llvm::dyn_cast<clang::EnumType>(typePointer)) {
        const clang::EnumDecl* enumeration = enumType->getDecl();
        request(enumeration, levelFor(enumeration, reached || (surface && enumeration->getDefinition() != nullptr)));
        node["kind"] = "enum";
        node["id"] = _identityTypes ? computeId(enumeration) : idOf(enumeration);
        node["qualified"] = qualifiedOf(enumeration);
        return finish(node, "enum(" + identitySpellingOf(enumeration) + ")");
    }

    if (const auto* attributed = llvm::dyn_cast<clang::AttributedType>(typePointer)) {
        nlohmann::ordered_json annotations = nlohmann::ordered_json::array();

        if (const auto* annotation = llvm::dyn_cast_or_null<clang::AnnotateTypeAttr>(attributed->getAttr())) {
            annotations.push_back(annotationObject(
                annotation->getAnnotation(), llvm::ArrayRef(annotation->args_begin(), annotation->args_size()),
                llvm::ArrayRef(annotation->delayedArgs_begin(), annotation->delayedArgs_size()),
                annotation->getLocation()));
        }

        node["kind"] = "attributed";
        node["attribute"] = attributeKindName(attributed->getAttrKind());
        node["modified"] = typeNode(attributed->getModifiedType(), reached, location, surface, exposedArguments);
        node["equivalent"] = typeNode(attributed->getEquivalentType(), reached, location, surface, exposedArguments);
        node["annotations"] = std::move(annotations);
        return finish(node, childIdentity(node["equivalent"]));
    }

    if (const auto* decltypeType = llvm::dyn_cast<clang::DecltypeType>(typePointer)) {
        node["kind"] = "decltype";
        node["expression"] = expressionText(decltypeType->getUnderlyingExpr());
        node["underlying"] = nullptr;

        if (decltypeType->isSugared()) {
            node["underlying"] = typeNode(decltypeType->getUnderlyingType(), reached, location, surface, exposedArguments);
        }

        return finish(node, "decltype(" + expressionIdentity(decltypeType->getUnderlyingExpr()) + ")");
    }

    if (const auto* deduced = llvm::dyn_cast<clang::DeducedType>(typePointer)) {
        node["kind"] = "deduced";
        node["deduced"] = nullptr;

        if (!deduced->getDeducedType().isNull()) {
            node["deduced"] = typeNode(deduced->getDeducedType(), reached, location, surface, exposedArguments);
        }

        std::string identity = "deduced(" + childIdentity(node["deduced"]) + ")";
        if (const auto* automatic = llvm::dyn_cast<clang::AutoType>(deduced))
        {
            node["keyword"] = automatic->isDecltypeAuto() ? "decltype(auto)" : "auto";
            identity = node["keyword"].get<std::string>();
            if (const clang::TemplateDecl* conceptDecl = automatic->getTypeConstraintConcept())
            {
                node["constraint"] = {{"declaration", computeId(conceptDecl)},
                                      {"args", nlohmann::ordered_json::array()}};
                requestReference(conceptDecl, false);
                for (const clang::TemplateArgument& argument : automatic->getTypeConstraintArguments())
                {
                    node["constraint"]["args"].push_back(templateArgument(argument, false, false, false, location));
                }
                identity += "(" + computeId(conceptDecl) +
                            templateArgumentsIdentity(automatic->getTypeConstraintArguments()) + ")";
            }
        }
        else if (const auto* specialization = llvm::dyn_cast<clang::DeducedTemplateSpecializationType>(deduced))
        {
            node["head"] = templateHeadOf(specialization->getTemplateName(), location);
            identity = "deduced(" + templateNameIdentity(specialization->getTemplateName()) + ")";
        }
        return finish(node, identity);
    }

    if (const auto* expansion = llvm::dyn_cast<clang::PackExpansionType>(typePointer)) {
        node["kind"] = "pack_expansion";
        node["pattern"] = typeNode(expansion->getPattern(), reached, location, surface, exposedArguments);
        return finish(node, "pack_expansion(" + childIdentity(node["pattern"]) + ")");
    }

    if (const auto* atomic = llvm::dyn_cast<clang::AtomicType>(typePointer)) {
        node["kind"] = "atomic";
        node["value"] = typeNode(atomic->getValueType(), reached, location, surface, exposedArguments);
        return finish(node, "atomic(" + childIdentity(node["value"]) + ")");
    }

    if (const auto* bitInt = llvm::dyn_cast<clang::BitIntType>(typePointer)) {
        node["kind"] = "bit_int";
        node["bits"] = bitInt->getNumBits();
        node["signed"] = bitInt->isSigned();
        return finish(node, std::format("bit_integer({},{})", bitInt->isUnsigned(), bitInt->getNumBits()));
    }

    if (const auto* integer = llvm::dyn_cast<clang::DependentBitIntType>(typePointer))
    {
        node["kind"] = "bit_int";
        node["signed"] = integer->isSigned();
        node["bits_expression"] = constantOf(integer->getNumBitsExpr(), false);
        return finish(node, std::format("bit_integer({},{})", integer->isUnsigned(),
                      node["bits_expression"]["identity"].get<std::string>()));
    }
    if (const auto* typeofType = llvm::dyn_cast<clang::TypeOfExprType>(typePointer))
    {
        node["kind"] = "typeof";
        node["expression"] = expressionText(typeofType->getUnderlyingExpr());
        node["operand"] = constantOf(typeofType->getUnderlyingExpr(), false);
        node["unqualified"] = typeofType->getKind() == clang::TypeOfKind::Unqualified;
        node["underlying"] = nullptr;
        if (typeofType->isSugared())
        {
            node["underlying"] = typeNode(typeofType->getUnderlyingExpr()->getType(), reached, location, surface,
                                          exposedArguments);
        }
        return finish(node, std::format("typeof({},{})", static_cast<int>(typeofType->getKind()),
                      node["operand"]["identity"].get<std::string>()));
    }
    if (const auto* transform = llvm::dyn_cast<clang::UnaryTransformType>(typePointer))
    {
        node["kind"] = "transform";
        node["operation"] = static_cast<int>(transform->getUTTKind());
        node["target"] = typeNode(transform->getBaseType(), false, location, surface);
        node["underlying"] = nullptr;

        if (transform->isSugared()) {
            node["underlying"] = typeNode(transform->getUnderlyingType(), reached, location, surface,
                                          exposedArguments);
        }

        return finish(node, std::format("transform({},{})", static_cast<int>(transform->getUTTKind()),
                      childIdentity(node["target"])));
    }
    if (const auto* indexed = llvm::dyn_cast<clang::PackIndexingType>(typePointer))
    {
        node["kind"] = "pack_index";
        node["pattern"] = typeNode(indexed->getPattern(), false, location, surface);
        node["index_expression"] = constantOf(indexed->getIndexExpr(), false);
        node["params"] = nlohmann::ordered_json::array();
        std::string identity = "pack_index(" + childIdentity(node["pattern"]) + "," +
                               node["index_expression"]["identity"].get<std::string>();
        for (clang::QualType expansion : indexed->getExpansions())
        {
            node["params"].push_back(typeNode(expansion, false, location, surface));
            identity += "," + childIdentity(node["params"].back());
        }
        return finish(node, identity + ")");
    }
    if (const auto* substituted = llvm::dyn_cast<clang::SubstPackType>(typePointer))
    {
        node["kind"] = "substituted_pack";
        node["args"] = nlohmann::ordered_json::array();
        for (const clang::TemplateArgument& argument : substituted->getArgumentPack().pack_elements())
        {
            node["args"].push_back(templateArgument(argument, false, false, false, location));
        }
        return finish(node, "substituted_pack(" + templateArgumentIdentity(substituted->getArgumentPack()) + ")");
    }
    if (const auto* complex = llvm::dyn_cast<clang::ComplexType>(typePointer))
    {
        node["kind"] = "complex";
        node["element"] = typeNode(complex->getElementType(), reached, location, surface, exposedArguments);
        return finish(node, "complex(" + childIdentity(node["element"]) + ")");
    }

    if (const auto* parameter = llvm::dyn_cast<clang::TemplateTypeParmType>(typePointer)) {
        node["kind"] = "template_parameter";
        node["name"] = nullptr;

        if (parameter->getIdentifier() != nullptr) {
            node["name"] = parameter->getIdentifier()->getName().str();
        }

        node["depth"] = parameter->getDepth();
        node["index"] = parameter->getIndex();
        node["pack"] = parameter->isParameterPack();
        return finish(node, std::format("parameter(type,{},{})", parameter->getDepth(), parameter->getIndex()));
    }

    if (llvm::isa<clang::ObjCObjectPointerType>(typePointer)) {
        node["kind"] = "objc_object_pointer";
        diagnose("error", "Objective-C object pointer identity is not supported in C++ reflection", location);
        return finish(node, "unavailable");
    }

    node["clang_class"] = typePointer->getTypeClassName();
    const clang::QualType desugared = type.getSingleStepDesugaredType(*_context);
    if (desugared != type)
    {
        node["kind"] = "sugar";
        node["target"] = typeNode(desugared, reached, location, surface, exposedArguments);
        return finish(node, childIdentity(node["target"]));
    }
    node["dependent"] = type->isDependentType();
    diagnose("error",
             std::format("type '{}' of class {} has no structural reflection representation", node["spelling"].get<std::string>(),
                         typePointer->getTypeClassName()),
             location);
    return finish(node, "unavailable");
}

void Describer::addRecordKeys(nlohmann::ordered_json& node, const clang::CXXRecordDecl* record,
                              const std::vector<clang::TemplateArgument>* written, bool reached,
                              clang::SourceLocation location, bool surface, bool exposedArguments) {
    request(record, levelFor(record, reached || (surface && canDescribeIndirect(record))));
    if (surface)
    {
        if (const auto* specialization = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(record))
        {
            const clang::ClassTemplateDecl* family = specialization->getSpecializedTemplate();
            request(family, levelFor(family, true));
        }
    }
    node["kind"] = "record";
    node["id"] = _identityTypes ? computeId(record) : idOf(record);
    node["qualified"] = qualifiedOf(record);
    node["args"] = specializationArguments(record, written, reached || exposedArguments, location);
}

nlohmann::ordered_json Describer::specializationArguments(const clang::CXXRecordDecl* record,
                                                          const std::vector<clang::TemplateArgument>* written,
                                                          bool reached, clang::SourceLocation location) {
    const auto* specialization = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(record);

    if (specialization == nullptr) {
        return nullptr;
    }

    const llvm::ArrayRef<clang::TemplateArgument> converted = specialization->getTemplateArgs().asArray();
    const clang::TemplateParameterList* parameters = specialization->getSpecializedTemplate()->getTemplateParameters();
    nlohmann::ordered_json arguments = nlohmann::ordered_json::array();

    size_t firstDefaulted = converted.size();

    while (firstDefaulted > 0) {
        const size_t index = firstDefaulted - 1;

        if (index >= parameters->size()) {
            break;
        }

        const clang::TemplateArgument& argument = converted[index];
        const bool isDefault =
            argument.getIsDefaulted() ||
            clang::isSubstitutedDefaultArgument(*_context, argument, parameters->getParam(static_cast<unsigned>(index)),
                                                converted, parameters->getDepth());

        if (!isDefault) {
            break;
        }

        firstDefaulted = index;
    }

    size_t writtenIndex = 0;

    for (size_t index = 0; index < converted.size(); ++index) {
        const clang::TemplateArgument& argument = converted[index];
        const bool deduced = clang::TemplateParameterList::shouldIncludeTypeForArgument(*_policy, parameters,
                                                                                        static_cast<unsigned>(index));
        const bool defaulted = written == nullptr ? index >= firstDefaulted : writtenIndex >= written->size();
        const clang::TemplateArgument* source =
            written != nullptr && writtenIndex < written->size() ? &(*written)[writtenIndex] : nullptr;

        if (argument.getKind() == clang::TemplateArgument::Pack && written != nullptr) {
            nlohmann::ordered_json elements = nlohmann::ordered_json::array();
            const bool sourcePack = source != nullptr && source->getKind() == clang::TemplateArgument::Pack;
            const llvm::ArrayRef<clang::TemplateArgument> writtenPack =
                sourcePack ? source->pack_elements() : llvm::ArrayRef<clang::TemplateArgument>();
            size_t packIndex = 0;

            for (const clang::TemplateArgument& element : argument.pack_elements()) {
                const clang::TemplateArgument* writtenElement = nullptr;

                if (sourcePack && packIndex < writtenPack.size()) {
                    writtenElement = &writtenPack[packIndex];
                } else if (!sourcePack && writtenIndex < written->size()) {
                    writtenElement = &(*written)[writtenIndex++];
                }

                elements.push_back(templateArgument(element, false, deduced, reached, location, writtenElement));
                ++packIndex;
            }

            if (sourcePack) {
                ++writtenIndex;
            }

            nlohmann::ordered_json pack;
            pack["kind"] = "pack";
            pack["defaulted"] = defaulted;
            pack["args"] = std::move(elements);
            arguments.push_back(std::move(pack));
        } else {
            arguments.push_back(templateArgument(argument, defaulted, deduced, reached, location, source));
            ++writtenIndex;
        }
    }

    return arguments;
}

nlohmann::ordered_json Describer::templateArgument(const clang::TemplateArgument& argument, bool defaulted,
                                                   bool deduced, bool reached, clang::SourceLocation location,
                                                   const clang::TemplateArgument* written) {
    nlohmann::ordered_json object;
    std::string printed;
    llvm::raw_string_ostream stream(printed);
    argument.print(*_policy, stream, false);
    stream.flush();

    nlohmann::ordered_json constant;
    constant["text"] = printed;
    constant["value"] = nullptr;
    bool isAddress = false;
    bool requiresCast = false;
    clang::QualType valueType;
    std::optional<llvm::APSInt> integer;
    const clang::Expr* expression = nullptr;

    switch (argument.getKind()) {
        case clang::TemplateArgument::Type:
        {
            const llvm::SaveAndRestore callableSurface(_callableSurface, _callableSurface && reached);
            object["kind"] = "type";
            object["defaulted"] = defaulted;
            // Keep already available argument facts without requiring a definition. A selected
            // callable can additionally expose a selected argument through a by-value container.
            // Preserve the written alias only when it denotes Clang's converted type argument.
            object["type"] = typeNode(written != nullptr && written->getKind() == clang::TemplateArgument::Type &&
                                              _context->hasSameType(argument.getAsType(), written->getAsType())
                                          ? written->getAsType()
                                          : argument.getAsType(),
                                      false, location, reached);
            return object;
        }
        case clang::TemplateArgument::Integral:
            constant["value"] = integralValue(argument.getAsIntegral(), argument.getIntegralType()->isBooleanType());
            valueType = argument.getIntegralType();
            integer = argument.getAsIntegral();
            break;
        case clang::TemplateArgument::StructuralValue:
        case clang::TemplateArgument::Declaration: {
            if (const clang::APValue* structural = structuralTemplateValue(argument, valueType))
            {
                constant["value"] = valueOfApValue(*structural, valueType, location);
                break;
            }
            const clang::ValueDecl* declaration = argument.getAsDecl();
            const clang::QualType parameterType = argument.getParamTypeForDecl();
            const bool isDecayed = declaration->getType()->isArrayType() || llvm::isa<clang::FunctionDecl>(declaration);
            constant["value"] = declarationValue(declaration, location, reached);
            isAddress = parameterType->isMemberPointerType() || (parameterType->isPointerType() && !isDecayed);
            valueType = parameterType;

            // Some declaration arguments carry the referee; others already carry the reference type.
            if (!parameterType->isPointerType() && !parameterType->isMemberPointerType() &&
                !parameterType->isReferenceType()) {
                valueType = _context->getLValueReferenceType(parameterType);
            }

            clang::QualType expressionType = declaration->getType();

            if (parameterType->isMemberPointerType()) {
                const auto* owner = llvm::cast<clang::CXXRecordDecl>(declaration->getDeclContext());
                expressionType = _context->getMemberPointerType(
                    expressionType, clang::NestedNameSpecifier(_context->getCanonicalTagType(owner).getTypePtr()),
                    owner);
            } else if (parameterType->isPointerType()) {
                expressionType = expressionType->isArrayType() ? _context->getArrayDecayedType(expressionType)
                                                               : _context->getPointerType(expressionType);
            } else {
                expressionType = _context->getLValueReferenceType(expressionType);
            }

            requiresCast =
                llvm::isa<clang::FunctionDecl>(declaration) || !_context->hasSameType(valueType, expressionType);

            break;
        }
        case clang::TemplateArgument::NullPtr:
            constant["value"] = nullValue();
            valueType = argument.getNullPtrType();
            break;
        case clang::TemplateArgument::Expression: {
            expression = argument.getAsExpr();
            constant = constantOf(expression);
            valueType = expression->getType();

            // A parenthesized lvalue has the reference type decltype((expression)) gives.
            if (llvm::isa<clang::ParenExpr>(expression->IgnoreImplicit()) && expression->isLValue()) {
                valueType = _context->getLValueReferenceType(valueType);
            }

            const auto* unary = llvm::dyn_cast<clang::UnaryOperator>(strippedExpression(expression));

            if (unary != nullptr && unary->getOpcode() == clang::UO_AddrOf) {
                isAddress = llvm::isa<clang::DeclRefExpr>(strippedExpression(unary->getSubExpr()));
            }

            break;
        }
        case clang::TemplateArgument::Template:
        case clang::TemplateArgument::TemplateExpansion: {
            object["kind"] = "template";
            object["defaulted"] = defaulted;
            object["qualified"] = printed;
            object["head"] = templateHeadOf(argument.getAsTemplateOrTemplatePattern(), location);
            object["access"] = nullptr;
            object["scopes"] = nlohmann::ordered_json::array();

            if (const clang::TemplateDecl* named = argument.getAsTemplateOrTemplatePattern().getAsTemplateDecl()) {
                object["qualified"] = qualifiedOf(named);
                object["scopes"] = scopesOf(named);

                // A template template parameter has no access, and asking for it asserts in a checked Clang.
                if (!llvm::isa<clang::TemplateTemplateParmDecl>(named)) {
                    object["access"] = accessValue(named->getAccess());
                }
            }

            return object;
        }
        case clang::TemplateArgument::Pack: {
            nlohmann::ordered_json elements = nlohmann::ordered_json::array();

            for (const clang::TemplateArgument& element : argument.pack_elements()) {
                elements.push_back(templateArgument(element, false, deduced, reached, location));
            }

            object["kind"] = "pack";
            object["defaulted"] = defaulted;
            object["args"] = std::move(elements);
            return object;
        }
        case clang::TemplateArgument::Null:
            break;
    }

    if (written != nullptr && !valueType.isNull()) {
        const clang::QualType writtenType = written->getNonTypeTemplateArgumentType();

        // Preserve a written alias for the value's type only after checking its semantic identity.
        if (!writtenType.isNull() && _context->hasSameType(valueType, writtenType)) {
            valueType = writtenType;
        }
    }

    nlohmann::ordered_json typeObject = typeNode(valueType, reached, location);
    const clang::EnumType* enumType = nullptr;

    if (!valueType.isNull()) {
        enumType = llvm::dyn_cast<clang::EnumType>(valueType.getCanonicalType().getTypePtr());
    }

    const bool isInteger = constant["value"].is_object() && constant["value"].contains("kind") &&
                           (constant["value"]["kind"] == "int" || constant["value"]["kind"] == "uint");

    if (enumType != nullptr && isInteger) {
        clang::Expr::EvalResult evaluated;

        // getIntegerConstantExpr refuses scoped enums, so the value is evaluated as valueOf evaluates it.
        if (expression != nullptr && expression->EvaluateAsRValue(evaluated, *_context) && !evaluated.HasSideEffects &&
            evaluated.Val.isInt()) {
            integer = evaluated.Val.getInt();
        }

        if (integer) {
            for (const clang::EnumConstantDecl* enumerator : enumType->getDecl()->enumerators()) {
                if (llvm::APSInt::isSameValue(enumerator->getInitVal(), *integer)) {
                    const std::string digits = constant["value"]["value"].get<std::string>();
                    constant["value"] = declarationValue(enumerator, location, reached);

                    if (constant["value"].is_object()) {
                        constant["value"]["integer"] = digits;
                    }

                    break;
                }
            }
        }
    }

    const nlohmann::ordered_json& value = constant["value"];
    const clang::Decl* named = nullptr;

    if (value.is_object() && value.contains("kind") && value["kind"] == "decl") {
        const auto owner = _idOwners.find(value["id"].get<std::string>());

        if (owner != _idOwners.end()) {
            named = owner->second;
        }
    }

    object["kind"] = "value";
    object["defaulted"] = defaulted;
    object["value_state"] = argument.isDependent() ? "dependent" : value.is_null() ? "unavailable" : "known";
    object["value"] = std::move(constant);
    object["type"] = std::move(typeObject);
    object["deduced"] = deduced;

    if (named != nullptr) {
        object["access"] = accessValue(named->getAccess());
        object["scopes"] = scopesOf(named);
        object["address"] = isAddress;
        object["cast"] = requiresCast;
    }

    if (written != nullptr && argument.getKind() == clang::TemplateArgument::Integral &&
        written->getKind() == clang::TemplateArgument::Expression) {
        const clang::Expr* writtenExpression = written->getAsExpr();
        const auto* reference = llvm::dyn_cast<clang::DeclRefExpr>(strippedExpression(writtenExpression));
        clang::Expr::EvalResult evaluated;

        // A named constant is useful written spelling, provided Clang confirms the same converted value.
        if (reference != nullptr && writtenExpression->EvaluateAsRValue(evaluated, *_context) &&
            !evaluated.HasSideEffects && evaluated.Val.isInt() &&
            llvm::APSInt::isSameValue(evaluated.Val.getInt(), argument.getAsIntegral())) {
            nlohmann::ordered_json writtenValue = declarationValue(reference->getDecl(), location, reached);

            if (writtenValue.is_object()) {
                if (llvm::isa<clang::EnumConstantDecl>(reference->getDecl())) {
                    writtenValue["integer"] = integralValue(argument.getAsIntegral(), false)["value"];
                }

                object["value"]["text"] = expressionText(writtenExpression);
                object["value"]["value"] = std::move(writtenValue);
                object["access"] = accessValue(reference->getDecl()->getAccess());
                object["scopes"] = scopesOf(reference->getDecl());
                object["address"] = false;
                object["cast"] = !_context->hasSameType(argument.getIntegralType().getUnqualifiedType(),
                                                        reference->getDecl()->getType().getUnqualifiedType());
            }
        }
    }

    return object;
}

nlohmann::ordered_json Describer::templateHeadOf(const clang::TemplateName& name, clang::SourceLocation location)
{
    if (const auto* builtin = llvm::dyn_cast_or_null<clang::BuiltinTemplateDecl>(name.getAsTemplateDecl()))
    {
        return {{"kind", "builtin"}, {"name", builtinTemplateIdentity(builtin)}};
    }
    if (const auto* parameter = llvm::dyn_cast_or_null<clang::TemplateTemplateParmDecl>(name.getAsTemplateDecl()))
    {
        return {{"kind", "parameter"}, {"parameter_kind", "template"}, {"depth", parameter->getDepth()},
                {"index", parameter->getIndex()}};
    }
    if (const clang::TemplateDecl* declaration = name.getAsTemplateDecl())
    {
        if (requestReference(declaration, false))
        {
            return {{"kind", "declaration"}, {"id", idOf(declaration)}};
        }
        diagnose("error", "template head declaration cannot be represented", location);
        return {{"kind", "unavailable"}};
    }
    if (const auto* substituted = name.getAsSubstTemplateTemplateParm())
    {
        return templateHeadOf(substituted->getReplacement(), location);
    }
    if (const auto* substituted = name.getAsSubstTemplateTemplateParmPack())
    {
        const clang::TemplateTemplateParmDecl* parameter = substituted->getParameterPack();
        nlohmann::ordered_json head{{"kind", "parameter_pack"}, {"depth", parameter->getDepth()},
                                   {"index", parameter->getIndex()}, {"args", nlohmann::ordered_json::array()}};
        for (const clang::TemplateArgument& argument : substituted->getArgumentPack().pack_elements())
        {
            head["args"].push_back(templateArgument(argument, false, false, false, location));
        }
        head["identity"] = computeId(parameter) + templateArgumentIdentity(substituted->getArgumentPack());
        return head;
    }
    if (const auto* overloads = name.getAsOverloadedTemplate())
    {
        nlohmann::ordered_json candidates = nlohmann::ordered_json::array();
        for (const clang::NamedDecl* candidate : overloads->decls())
        {
            requestReference(candidate, false);
            candidates.push_back(idOf(candidate));
        }
        std::sort(candidates.begin(), candidates.end());
        return {{"kind", "overload"}, {"candidates", std::move(candidates)}};
    }
    if (const auto* assumed = name.getAsAssumedTemplateName())
    {
        return {{"kind", "assumed"}, {"name", assumed->getDeclName().getAsString()}};
    }
    nlohmann::ordered_json head{{"kind", "dependent"}};
    if (const clang::DependentTemplateName* dependent = name.getAsDependentTemplateName())
    {
        if (const clang::Type* qualifier = qualifierTypeOf(dependent->getQualifier()))
        {
            head["qualifier_type"] = typeNode(clang::QualType(qualifier, 0), false, location);
        }
        const clang::IdentifierOrOverloadedOperator member = dependent->getName();
        head["name"] = member.getIdentifier() != nullptr ? member.getIdentifier()->getName().str()
                           : std::format("operator:{}", static_cast<int>(member.getOperator()));
    }
    else
    {
        diagnose("error", "template head has no structural reflection representation", location);
        head["kind"] = "unavailable";
    }
    return head;
}

nlohmann::ordered_json Describer::templateParameters(const clang::TemplateParameterList* parameters) {
    nlohmann::ordered_json list = nlohmann::ordered_json::array();

    for (const clang::NamedDecl* parameter : *parameters) {
        nlohmann::ordered_json object;
        object["kind"] = "type";
        object["name"] = nameOrNull(parameter);
        object["depth"] = parameters->getDepth();
        object["index"] = 0;
        object["pack"] = parameter->isParameterPack();
        object["type"] = nullptr;
        object["default"] = nullptr;

        if (const auto* typeParameter = llvm::dyn_cast<clang::TemplateTypeParmDecl>(parameter)) {
            object["index"] = typeParameter->getIndex();

            if (typeParameter->hasDefaultArgument()) {
                const bool deduced = clang::TemplateParameterList::shouldIncludeTypeForArgument(
                    *_policy, parameters, typeParameter->getIndex());
                object["default"] = templateArgument(typeParameter->getDefaultArgument().getArgument(), false, deduced,
                                                     false, typeParameter->getLocation());
            }
        } else if (const auto* valueParameter = llvm::dyn_cast<clang::NonTypeTemplateParmDecl>(parameter)) {
            object["kind"] = "value";
            object["index"] = valueParameter->getIndex();
            object["type"] = typeNode(valueParameter->getType(), false, valueParameter->getLocation());

            if (valueParameter->hasDefaultArgument()) {
                const bool deduced = clang::TemplateParameterList::shouldIncludeTypeForArgument(
                    *_policy, parameters, valueParameter->getIndex());
                object["default"] = templateArgument(valueParameter->getDefaultArgument().getArgument(), false, deduced,
                                                     false, valueParameter->getLocation());
            }
        } else if (const auto* templateParameter = llvm::dyn_cast<clang::TemplateTemplateParmDecl>(parameter)) {
            object["kind"] = "template";
            object["index"] = templateParameter->getIndex();
            object["params"] = templateParameters(templateParameter->getTemplateParameters());

            if (templateParameter->hasDefaultArgument()) {
                const bool deduced = clang::TemplateParameterList::shouldIncludeTypeForArgument(
                    *_policy, parameters, templateParameter->getIndex());
                object["default"] = templateArgument(templateParameter->getDefaultArgument().getArgument(), false,
                                                     deduced, false, templateParameter->getLocation());
            }
        }

        list.push_back(std::move(object));
    }

    return list;
}

nlohmann::ordered_json Describer::noexceptOf(const clang::FunctionProtoType* prototype) {
    if (prototype == nullptr) {
        return nullptr;
    }

    const clang::ExceptionSpecificationType kind = prototype->getExceptionSpecType();
    nlohmann::ordered_json specification;
    specification["kind"] = exceptionSpecName(kind);
    specification["nothrow"] = nullptr;
    specification["expression"] = nullptr;

    const bool isResolved =
        !clang::isUnresolvedExceptionSpec(kind) && kind != clang::EST_Unparsed && kind != clang::EST_DependentNoexcept;

    if (isResolved) {
        specification["nothrow"] = prototype->isNothrow();
    }

    if (clang::isComputedNoexcept(kind) && prototype->getNoexceptExpr() != nullptr)
    {
        const clang::Expr* expression = prototype->getNoexceptExpr();
        specification["expression"] = expressionText(expression);
        if (!expressionExceptionsAvailable(expression))
        {
            specification["nothrow"] = nullptr;
        }
        else
        {
            specification["identity"] = expressionIdentity(expression);
        }
    }

    return specification;
}

nlohmann::ordered_json Describer::explicitSpecifierOf(const clang::FunctionDecl* function)
{
    const clang::ExplicitSpecifier specifier = clang::ExplicitSpecifier::getFromDecl(function);
    nlohmann::ordered_json object;
    object["state"] = "known";
    object["value"] = specifier.isExplicit();
    object["specified"] = specifier.isSpecified();
    object["expression"] = nullptr;
    if (const clang::Expr* expression = specifier.getExpr())
    {
        object["expression"] = expressionText(expression);
        if (!expressionExceptionsAvailable(expression))
        {
            object["state"] = "failed";
            object["value"] = nullptr;
            return object;
        }
        object["identity"] = expressionIdentity(expression);
    }
    if (specifier.getKind() == clang::ExplicitSpecKind::Unresolved)
    {
        object["state"] = specifier.isInvalid() ? "failed" : "dependent";
        object["value"] = nullptr;
    }
    return object;
}

nlohmann::ordered_json Describer::constantOf(const clang::Expr* expression, bool evaluate,
                                             const clang::Decl* defaultOwner) {
    nlohmann::ordered_json constant;
    constant["text"] = expressionText(expression);
    constant["value"] = nullptr;
    if (defaultOwner != nullptr && _completionState != nullptr &&
        _completionState->unavailable.contains(completionKey(
            llvm::isa<clang::FieldDecl>(defaultOwner) ? "default_initializer" : "default_argument", defaultOwner)))
    {
        return constant;
    }
    if (!expressionExceptionsAvailable(expression))
    {
        return constant;
    }
    constant["identity"] = expressionIdentity(expression);

    if (evaluate) {
        constant["value"] = valueOf(expression);
    }

    return constant;
}

std::string Describer::expressionText(const clang::Expr* expression) {
    std::string text = sourceText(expression->getSourceRange());

    if (text.empty()) {
        llvm::raw_string_ostream stream(text);
        expression->printPretty(stream, nullptr, *_policy);
        stream.flush();
    }

    return displayText(text, expression->getExprLoc());
}

nlohmann::ordered_json Describer::valueOf(const clang::Expr* expression) {
    if (expression == nullptr || expression->isValueDependent() || expression->isTypeDependent()) {
        return nullptr;
    }

    class LocationDependence final : public clang::RecursiveASTVisitor<LocationDependence> {
    public:
        bool shouldVisitImplicitCode() const {
            return true;
        }

        bool VisitSourceLocExpr(clang::SourceLocExpr*) {
            found = true;
            return false;
        }

        bool VisitPredefinedExpr(clang::PredefinedExpr*) {
            found = true;
            return false;
        }

        bool found = false;
    };

    LocationDependence dependence;
    dependence.TraverseStmt(const_cast<clang::Expr*>(expression));

    if (dependence.found) {
        diagnose("note", "constant value depends on where it is evaluated, so its value is null",
                 expression->getExprLoc());
        return nullptr;
    }

    const clang::Expr* stripped = strippedExpression(expression);

    if (const clang::StringLiteral* constructed = constructedStringLiteral(stripped)) {
        return stringValue(constructed);
    }

    if (const auto* reference = llvm::dyn_cast<clang::DeclRefExpr>(stripped))
    {
        nlohmann::ordered_json value = declarationValue(reference->getDecl(), reference->getLocation());
        nlohmann::ordered_json evaluated = evaluatedValue(expression);
        if (!value.is_null() && evaluated.is_object() && evaluated["kind"] != "decl")
        {
            value["evaluated"] = std::move(evaluated);
        }
        return value;
    }

    if (const auto* unary = llvm::dyn_cast<clang::UnaryOperator>(stripped)) {
        const auto* operand = llvm::dyn_cast<clang::DeclRefExpr>(strippedExpression(unary->getSubExpr()));

        if (unary->getOpcode() == clang::UO_AddrOf && operand != nullptr) {
            return declarationValue(operand->getDecl(), operand->getLocation());
        }
    }

    if (const auto* literal = llvm::dyn_cast<clang::StringLiteral>(stripped)) {
        return stringValue(literal);
    }

    if (llvm::isa<clang::CXXNullPtrLiteralExpr>(stripped) || llvm::isa<clang::GNUNullExpr>(stripped)) {
        return nullValue();
    }

    return evaluatedValue(expression);
}

nlohmann::ordered_json Describer::evaluatedValue(const clang::Expr* expression) {
    clang::Expr::EvalResult evaluated;

    if (!expression->EvaluateAsRValue(evaluated, *_context) || evaluated.HasSideEffects) {
        return nullptr;
    }

    if (evaluated.HasUndefinedBehavior) {
        diagnose("note", "constant expression has undefined behavior, so its value is null",
                 expression->getExprLoc());
        return nullptr;
    }

    return valueOfApValue(evaluated.Val, expression->getType(), expression->getExprLoc());
}

nlohmann::ordered_json Describer::valueOfApValue(const clang::APValue& value, clang::QualType type,
                                                 clang::SourceLocation location) {
    if (value.isInt()) {
        bool isBool = false;

        if (!type.isNull()) {
            isBool = type->isBooleanType();
        }

        return integralValue(value.getInt(), isBool);
    }

    if (value.isFloat()) {
        return floatValue(value.getFloat());
    }

    if (value.isStruct()) {
        const clang::RecordDecl* record = nullptr;

        if (!type.isNull()) {
            record = type->getAsRecordDecl();
        }

        if (record == nullptr) {
            return nullptr;
        }

        std::vector<clang::QualType> baseTypes;

        if (const auto* classRecord = llvm::dyn_cast<clang::CXXRecordDecl>(record)) {
            for (const clang::CXXBaseSpecifier& base : classRecord->bases()) {
                baseTypes.push_back(base.getType());
            }
        }

        std::vector<const clang::FieldDecl*> fields;

        for (const clang::FieldDecl* field : record->fields()) {
            if (field->getFieldIndex() >= value.getStructNumFields())
            {
                return nullptr;
            }
            fields.push_back(field);
        }

        if (baseTypes.size() != value.getStructNumBases() || fields.size() != value.getStructNumFields()) {
            return nullptr;
        }

        nlohmann::ordered_json values = nlohmann::ordered_json::array();

        for (unsigned index = 0; index < value.getStructNumBases(); ++index) {
            values.push_back(valueOfApValue(value.getStructBase(index), baseTypes[index], location));
        }

        for (const clang::FieldDecl* field : fields) {
            values.push_back(field->isUnnamedBitField() ? nlohmann::ordered_json(nullptr)
                                                       : valueOfApValue(value.getStructField(field->getFieldIndex()),
                                                                        field->getType(), location));
        }

        return aggregateValue(std::move(values));
    }

    if (value.isUnion()) {
        const clang::FieldDecl* activeMember = value.getUnionField();

        if (activeMember == nullptr) {
            return nullptr;
        }

        return unionValue(computeId(entryKeyOf(activeMember)),
                          valueOfApValue(value.getUnionValue(), activeMember->getType(), location));
    }

    if (value.isArray()) {
        const clang::ConstantArrayType* arrayType = nullptr;

        if (!type.isNull()) {
            arrayType = _context->getAsConstantArrayType(type);
        }

        if (arrayType == nullptr) {
            return nullptr;
        }

        const clang::QualType elementType = arrayType->getElementType();
        nlohmann::ordered_json filler = nullptr;

        if (value.hasArrayFiller()) {
            filler = valueOfApValue(value.getArrayFiller(), elementType, location);
        }

        nlohmann::ordered_json values = nlohmann::ordered_json::array();

        for (unsigned index = 0; index < value.getArraySize(); ++index) {
            if (index < value.getArrayInitializedElts()) {
                values.push_back(valueOfApValue(value.getArrayInitializedElt(index), elementType, location));
            } else {
                values.push_back(filler);
            }
        }

        return aggregateValue(std::move(values));
    }

    if (value.isLValue()) {
        if (value.isNullPointer()) {
            return nullValue();
        }

        const clang::APValue::LValueBase base = value.getLValueBase();
        const clang::CharUnits offset = value.getLValueOffset();

        if (const auto* declaration = base.dyn_cast<const clang::ValueDecl*>()) {
            if (!offset.isZero()) {
                diagnose("note",
                         "constant value of kind lvalue with a nonzero offset has no description representation, so "
                         "its value is null",
                         location);
                return nullptr;
            }

            return declarationValue(declaration, location);
        }

        if (const auto* baseExpression = base.dyn_cast<const clang::Expr*>()) {
            if (const auto* literal = llvm::dyn_cast<clang::StringLiteral>(baseExpression)) {
                const clang::CharUnits width = clang::CharUnits::fromQuantity(literal->getCharByteWidth());
                const bool inLiteral =
                    !offset.isNegative() && offset.isMultipleOf(width) &&
                    offset / width <= static_cast<clang::CharUnits::QuantityType>(literal->getLength());

                if (!inLiteral) {
                    diagnose("note",
                             "constant value of kind lvalue outside its string literal has no description "
                             "representation, so its value is null",
                             location);
                    return nullptr;
                }

                return stringValue(literal, static_cast<unsigned>(offset / width));
            }
        }

        diagnose("note",
                 "constant value of kind lvalue with a non-literal base has no description representation, so its "
                 "value is null",
                 location);
        return nullptr;
    }

    if (value.isMemberPointer()) {
        if (const clang::ValueDecl* member = value.getMemberPointerDecl()) {
            return declarationValue(member, location);
        }

        return nullValue();
    }

    std::string kind;

    if (value.isComplexInt() || value.isComplexFloat()) {
        kind = "complex";
    } else if (value.isVector()) {
        kind = "vector";
    } else if (value.isFixedPoint()) {
        kind = "fixed-point";
    }

    if (!kind.empty()) {
        diagnose("note",
                 std::format("constant value of kind {} has no description representation, so its value is null", kind),
                 location);
    }

    return nullptr;
}

nlohmann::ordered_json Describer::declarationValue(const clang::ValueDecl* declaration, clang::SourceLocation location,
                                                   bool reached) {
    const bool isNameable = (llvm::isa<clang::VarDecl>(declaration) && !llvm::isa<clang::ParmVarDecl>(declaration)) ||
                            llvm::isa<clang::FunctionDecl>(declaration) ||
                            llvm::isa<clang::EnumConstantDecl>(declaration) || llvm::isa<clang::FieldDecl>(declaration);

    if (!isNameable || !requestReference(declaration, reached)) {
        diagnose("note",
                 std::format("constant names a declaration of kind {}, which has no entry in the description, so its "
                             "value is null",
                             declaration->getDeclKindName()),
                 location);
        return nullptr;
    }

    nlohmann::ordered_json value;
    value["kind"] = "decl";
    value["id"] = idOf(declaration);
    value["qualified"] = qualifiedOf(declaration);
    const auto* function = llvm::dyn_cast<clang::FunctionDecl>(declaration);
    value["specialization"] = llvm::isa<clang::VarTemplateSpecializationDecl>(declaration) ||
                              (function != nullptr && function->getTemplateSpecializationArgs() != nullptr);
    return value;
}

nlohmann::ordered_json Describer::annotationObject(llvm::StringRef name, llvm::ArrayRef<clang::Expr*> arguments,
                                                   llvm::ArrayRef<clang::Expr*> delayedArguments,
                                                   clang::SourceLocation location) {
    nlohmann::ordered_json values = nlohmann::ordered_json::array();

    for (const clang::Expr* argument : arguments) {
        values.push_back(constantOf(argument));
    }

    for (const clang::Expr* argument : delayedArguments) {
        values.push_back(constantOf(argument));
    }

    nlohmann::ordered_json annotation;
    annotation["name"] = name.str();
    annotation["args"] = std::move(values);
    annotation["location"] = locationOf(location);
    return annotation;
}

void Describer::recordDefinitionVehicle(const clang::AnnotateAttr* attribute) {
    if (attribute->isInherited() || !Volary::Core::Bind::Annotations::isDefinitionVehicle(attribute->getAnnotation()) ||
        std::find(_definitionVehicles.begin(), _definitionVehicles.end(), attribute) != _definitionVehicles.end()) {
        return;
    }

    _definitionVehicles.push_back(attribute);
}

nlohmann::ordered_json Describer::annotationsOf(const clang::Decl* declaration) {
    nlohmann::ordered_json annotations = nlohmann::ordered_json::array();

    for (const clang::Decl* redeclaration : declaration->redecls()) {
        for (const clang::AnnotateAttr* attribute : redeclaration->specific_attrs<clang::AnnotateAttr>()) {
            recordDefinitionVehicle(attribute);

            const clang::Decl* written = redeclaration;
            if (attribute->isInherited())
            {
                // Clang copies an earlier occurrence onto later redeclarations. Its
                // string operands still belong to the declaration that wrote them.
                for (const clang::Decl* candidate : declaration->redecls())
                {
                    const auto attributes = candidate->specific_attrs<clang::AnnotateAttr>();
                    const auto original = std::find_if(attributes.begin(), attributes.end(),
                        [&](const clang::AnnotateAttr* other)
                        {
                            return !other->isInherited() && other->getLocation() == attribute->getLocation();
                        });
                    if (original != attributes.end())
                    {
                        written = candidate;
                        break;
                    }
                }
            }
            nlohmann::ordered_json annotation = annotationObject(
                attribute->getAnnotation(), llvm::ArrayRef(attribute->args_begin(), attribute->args_size()),
                llvm::ArrayRef(attribute->delayedArgs_begin(), attribute->delayedArgs_size()),
                attribute->getLocation());
            if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(written))
            {
                annotation["parameters"] = nlohmann::ordered_json::array();
                for (const clang::ParmVarDecl* parameter : function->parameters())
                {
                    annotation["parameters"].push_back(nameOrNull(parameter));
                }
            }

            if (std::find(annotations.begin(), annotations.end(), annotation) == annotations.end()) {
                annotations.push_back(std::move(annotation));
            }
        }
    }

    return annotations;
}

nlohmann::ordered_json Describer::attributesOf(const clang::Decl* declaration) {
    nlohmann::ordered_json attributes = nlohmann::ordered_json::array();

    if (!declaration->hasAttrs()) {
        return attributes;
    }

    for (const clang::Attr* attribute : declaration->attrs()) {
        const bool isNamed = attribute->getAttrName() != nullptr;
        nlohmann::ordered_json object;
        object["kind"] = attributeKindName(attribute->getKind());
        object["name"] = nullptr;

        if (isNamed) {
            object["name"] = attribute->getNormalizedFullName();
        }

        object["syntax"] = syntaxName(attribute->getSyntax());
        object["implicit"] = attribute->isImplicit();
        object["inherited"] = attribute->isInherited();
        object["text"] = nullptr;

        // Implicit attributes have no spelling to print, and Clang prints annotate arguments as addresses
        // (annotations carries them evaluated).
        const bool isPrinted = isNamed && !attribute->isImplicit() && !llvm::isa<clang::AnnotateAttr>(attribute);

        if (isPrinted) {
            std::string text;
            llvm::raw_string_ostream stream(text);
            attribute->printPretty(stream, *_policy);
            stream.flush();
            object["text"] = collapsedWhitespace(text);
        }

        attributes.push_back(std::move(object));
    }

    return attributes;
}

nlohmann::ordered_json Describer::selectedByOf(const clang::Decl* declaration) {
    nlohmann::ordered_json selected = nlohmann::ordered_json::array();

    for (const clang::Decl* redeclaration : declaration->redecls()) {
        for (const clang::AnnotateAttr* attribute : redeclaration->specific_attrs<clang::AnnotateAttr>()) {
            const std::string annotation = attribute->getAnnotation().str();
            const bool isSelected =
                std::find(_config.select.begin(), _config.select.end(), annotation) != _config.select.end();

            if (isSelected && std::find(selected.begin(), selected.end(), annotation) == selected.end()) {
                selected.push_back(annotation);
            }
        }
    }

    return selected;
}

nlohmann::ordered_json Describer::docOf(const clang::Decl* declaration) {
    const clang::comments::FullComment* comment = _context->getCommentForDecl(declaration, nullptr);

    if (comment == nullptr) {
        return nullptr;
    }

    const clang::comments::CommandTraits& traits = _context->getCommentCommandTraits();
    nlohmann::ordered_json parameters = nlohmann::ordered_json::object();
    std::vector<std::string> details;
    std::optional<size_t> firstParagraph;
    std::string brief;
    std::string returns;
    bool hasBriefCommand = false;

    for (const clang::comments::BlockContentComment* block : comment->getBlocks()) {
        if (const auto* parameter = llvm::dyn_cast<clang::comments::ParamCommandComment>(block)) {
            if (parameter->hasParamName()) {
                parameters[parameter->getParamNameAsWritten().str()] = paragraphText(parameter->getParagraph());
            }

            continue;
        }

        if (const auto* parameter = llvm::dyn_cast<clang::comments::TParamCommandComment>(block)) {
            if (parameter->hasParamName()) {
                parameters[parameter->getParamNameAsWritten().str()] = paragraphText(parameter->getParagraph());
            }

            continue;
        }

        if (const auto* verbatim = llvm::dyn_cast<clang::comments::VerbatimBlockComment>(block)) {
            std::string text;

            for (unsigned line = 0; line < verbatim->getNumLines(); ++line) {
                if (line > 0) {
                    text += "\n";
                }

                text += verbatim->getText(line).str();
            }

            details.push_back(withLineFeeds(text));
            continue;
        }

        if (const auto* line = llvm::dyn_cast<clang::comments::VerbatimLineComment>(block)) {
            details.push_back(collapsedWhitespace(line->getText()));
            continue;
        }

        if (const auto* command = llvm::dyn_cast<clang::comments::BlockCommandComment>(block)) {
            const std::string name = command->getCommandName(traits).str();
            const std::string text = paragraphText(command->getParagraph());

            if ((name == "brief" || name == "short") && !hasBriefCommand) {
                brief = text;
                hasBriefCommand = true;
            } else if (name == "return" || name == "returns" || name == "result") {
                returns = text;
            } else {
                details.push_back(std::format("@{} {}", name, text));
            }

            continue;
        }

        const auto* paragraph = llvm::dyn_cast<clang::comments::ParagraphComment>(block);

        if (paragraph == nullptr || paragraph->isWhitespace()) {
            continue;
        }

        if (!firstParagraph) {
            firstParagraph = details.size();
        }

        details.push_back(paragraphText(paragraph));
    }

    if (!hasBriefCommand && firstParagraph) {
        brief = details[*firstParagraph];
        details.erase(details.begin() + static_cast<std::ptrdiff_t>(*firstParagraph));
    }

    std::string detail;

    for (const std::string& text : details) {
        if (!detail.empty()) {
            detail += "\n\n";
        }

        detail += text;
    }

    nlohmann::ordered_json doc;
    doc["brief"] = nullptr;
    doc["detail"] = nullptr;
    doc["params"] = std::move(parameters);
    doc["returns"] = nullptr;

    if (!brief.empty()) {
        doc["brief"] = brief;
    }

    if (!detail.empty()) {
        doc["detail"] = detail;
    }

    if (!returns.empty()) {
        doc["returns"] = returns;
    }

    const auto presentation = [this, declaration](const auto& self, nlohmann::ordered_json& value) -> void
    {
        if (value.is_string())
        {
            value = displayText(value.get_ref<const std::string&>(), declaration->getLocation());
        }
        else if (value.is_structured())
        {
            for (auto& item : value.items())
            {
                self(self, item.value());
            }
        }
    };
    presentation(presentation, doc);
    return doc;
}

nlohmann::ordered_json Describer::scopesOf(const clang::Decl* declaration) {
    std::vector<nlohmann::ordered_json> scopes;
    const clang::DeclContext* context = declaration->getDeclContext();

    while (context != nullptr && !context->isTranslationUnit()) {
        nlohmann::ordered_json scope;

        if (const auto* space = llvm::dyn_cast<clang::NamespaceDecl>(context)) {
            scope["kind"] = "namespace";
            scope["name"] = nameOrNull(space);
            scope["inline"] = space->isInline();
            scope["id"] = nullptr;
            scope["qualified"] = space->isAnonymousNamespace() ? nlohmann::ordered_json(nullptr)
                                                               : nlohmann::ordered_json(contextQualified(context));
            scopes.push_back(std::move(scope));
        } else if (const auto* record = llvm::dyn_cast<clang::RecordDecl>(context)) {
            request(record, DescribedLevel::Name);
            scope["kind"] = "record";
            scope["name"] = nameOrNull(record);
            scope["inline"] = false;
            scope["id"] = idOf(record);
            scope["qualified"] = record->getDeclName().isEmpty() ? nlohmann::ordered_json(nullptr)
                                                                : nlohmann::ordered_json(contextQualified(context));
            scopes.push_back(std::move(scope));
        } else if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(context)) {
            scope["kind"] = "function";
            scope["name"] = functionNameOf(function);
            scope["inline"] = false;
            scope["id"] = nullptr;
            scope["qualified"] = contextQualified(context);
            scopes.push_back(std::move(scope));
        }

        context = context->getParent();
    }

    std::reverse(scopes.begin(), scopes.end());
    nlohmann::ordered_json list = nlohmann::ordered_json::array();

    for (nlohmann::ordered_json& scope : scopes) {
        list.push_back(std::move(scope));
    }

    return list;
}

nlohmann::ordered_json Describer::locationOf(clang::SourceLocation location) {
    const std::string file = fileOf(location);

    if (file.empty()) {
        return nullptr;
    }

    const clang::SourceManager& sources = _context->getSourceManager();
    const clang::PresumedLoc presumed = sources.getPresumedLoc(sources.getExpansionLoc(location));
    auto written = _fileDisplay.find(file);

    if (written == _fileDisplay.end()) {
        std::string display = file;
        const std::optional<std::string> relative = relativeUnderRoot(file, _config.sourceRoot.lexically_normal());

        if (relative) {
            display = *relative;
        } else if (_headerSearch != nullptr) {
            bool isAngled = false;
            const std::string suggested = _headerSearch->suggestPathToFileForDiagnostics(file, "", "", &isAngled);

            if (!suggested.empty()) {
                display = suggested;
            }
        }

        const bool keepsRoot = std::filesystem::u8path(display).has_root_path();
        written = _fileDisplay.emplace(file, std::move(display)).first;

        if (keepsRoot) {
            diagnose("error",
                     std::format("cannot spell '{}' relative to --source-root or an include directory; set "
                                 "--source-root to a directory that contains it or add an include directory that "
                                 "contains it; descriptions must not carry host paths",
                                 file),
                     location);
        }
    }

    nlohmann::ordered_json object;
    object["file"] = written->second;
    object["line"] = presumed.getLine();
    object["column"] = presumed.getColumn();
    return object;
}

std::string Describer::fileOf(clang::SourceLocation location) {
    if (location.isInvalid()) {
        return {};
    }

    const clang::SourceManager& sources = _context->getSourceManager();
    const clang::PresumedLoc presumed = sources.getPresumedLoc(sources.getExpansionLoc(location));

    if (presumed.isInvalid()) {
        return {};
    }

    const auto text = std::filesystem::u8path(presumed.getFilename()).lexically_normal().generic_u8string();
    return {text.begin(), text.end()};
}

std::string Describer::sourceText(clang::SourceRange range) {
    if (range.isInvalid()) {
        return {};
    }

    const clang::SourceManager& sources = _context->getSourceManager();
    const clang::CharSourceRange fileRange = clang::Lexer::makeFileCharRange(
        clang::CharSourceRange::getTokenRange(range), sources, _context->getLangOpts());
    if (fileRange.isInvalid())
    {
        return {};
    }

    bool isInvalid = false;
    const llvm::StringRef text = clang::Lexer::getSourceText(fileRange, sources, _context->getLangOpts(), &isInvalid);

    if (isInvalid) {
        return {};
    }

    return withLineFeeds(text);
}

std::string Describer::idOf(const clang::Decl* declaration) {
    ensureDeclarationFacts(declaration);
    const clang::Decl* key = entryKeyOf(declaration);
    // Structural owner/type queries use temporary bindings and finite closure skeletons.
    // Their names must neither read canonical cache entries nor publish into that cache.
    if (_identityTypes || _identityLambdaContent || !_identityBindings.empty() || !_identityOwners.empty())
    {
        return computeId(key);
    }
    const auto cached = _ids.find(key);

    if (cached != _ids.end()) {
        return cached->second;
    }

    const std::string identifier = computeId(key);
    if (const auto owner = _idOwners.find(identifier); owner != _idOwners.end() && owner->second != key)
    {
        diagnose("error", std::format("distinct declarations have the same semantic id '{}'", identifier),
                 key->getLocation());
    }
    _idOwners.emplace(identifier, key);
    return _ids.emplace(key, identifier).first->second;
}

std::string Describer::completionKey(std::string_view operation, const clang::Decl* declaration,
                                     std::string_view operands)
{
    // The existing identity mode only reads canonical type facts. It neither enters the
    // discovery queue nor performs layout completion, and bypasses the published id cache.
    const llvm::SaveAndRestore identity(_identityTypes, true);
    const clang::Decl* owner = declaration;
    std::string parameter;
    if (const auto* argument = llvm::dyn_cast<clang::ParmVarDecl>(owner))
    {
        owner = clang::Decl::castFromDeclContext(argument->getDeclContext());
        parameter = std::format("/parameter{}", argument->getFunctionScopeIndex());
    }
    const std::string key =
        nlohmann::ordered_json::array({operation, computeId(owner->getCanonicalDecl()), parameter, operands}).dump();
    _completionLocations.try_emplace(key, locationOf(declaration != nullptr ? declaration->getLocation()
                                                                           : clang::SourceLocation()));
    return key;
}

void Describer::rememberFailedCompletions()
{
    if (_completionState == nullptr)
    {
        return;
    }
    for (const clang::Decl* declaration : _failedCompilerDeclarations)
    {
        const char* operation = llvm::isa<clang::FunctionDecl>(declaration) ? "exception_specification"
            : llvm::isa<clang::EnumDecl>(declaration) ? "enum_definition" : "record_definition";
        _completionState->unavailable.try_emplace(completionKey(operation, declaration));
    }
    for (auto& [request, diagnostic] : _completionState->unavailable)
    {
        if (!diagnostic.is_null())
        {
            continue;
        }
        const nlohmann::ordered_json key = nlohmann::ordered_json::parse(request);
        const auto location = _completionLocations.find(request);
        diagnostic = {{"severity", "note"},
            {"message", std::format("optional completion of '{}' failed during {}; affected facts remain unavailable",
                                     key.at(1).get<std::string>(), key.at(0).get<std::string>())},
            {"location", location != _completionLocations.end() ? location->second : nlohmann::ordered_json()}};
    }
}

std::string Describer::computeId(const clang::Decl* declaration)
{
    if (const auto binding = _identityBindings.find(declaration->getCanonicalDecl()); binding != _identityBindings.end())
    {
        return std::format("binding({})", binding->second);
    }
    if (const auto* parameter = llvm::dyn_cast<clang::TemplateTypeParmDecl>(declaration))
    {
        return std::format("parameter(type,{},{})", parameter->getDepth(), parameter->getIndex());
    }
    if (const auto* parameter = llvm::dyn_cast<clang::NonTypeTemplateParmDecl>(declaration))
    {
        return std::format("parameter(value,{},{})", parameter->getDepth(), parameter->getIndex());
    }
    if (const auto* parameter = llvm::dyn_cast<clang::TemplateTemplateParmDecl>(declaration))
    {
        return std::format("parameter(template,{},{})", parameter->getDepth(), parameter->getIndex());
    }
    if (const auto* parameter = llvm::dyn_cast<clang::ParmVarDecl>(declaration))
    {
        return std::format("parameter(function,{},{})", parameter->getFunctionScopeDepth(), parameter->getFunctionScopeIndex());
    }
    std::string family = declaration->getDeclKindName();
    if (llvm::isa<clang::ClassTemplateDecl>(declaration))
    {
        family = "class_template";
    }
    else if (llvm::isa<clang::CXXRecordDecl>(declaration))
    {
        family = "record";
    }
    else if (llvm::isa<clang::EnumDecl>(declaration))
    {
        family = "enum";
    }
    else if (llvm::isa<clang::TypedefNameDecl>(declaration) || llvm::isa<clang::TypeAliasTemplateDecl>(declaration))
    {
        family = "alias";
    }
    else if (const auto* functionTemplate = llvm::dyn_cast<clang::FunctionTemplateDecl>(declaration))
    {
        family = functionKindName(functionTemplate->getTemplatedDecl());
    }
    else if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(declaration))
    {
        family = functionKindName(function);
    }
    else if (llvm::isa<clang::EnumConstantDecl>(declaration))
    {
        family = "enumerator";
    }
    else if (llvm::isa<clang::FieldDecl>(declaration))
    {
        family = "field";
    }
    else if (llvm::isa<clang::VarDecl>(declaration) || llvm::isa<clang::VarTemplateDecl>(declaration))
    {
        family = "variable";
    }
    else if (llvm::isa<clang::NamespaceDecl>(declaration))
    {
        family = "namespace";
    }
    return family + ":" + identitySpellingOf(declaration);
}

std::string Describer::identitySpellingOf(const clang::Decl* declaration) {
    if (const auto local = _identityOwners.find(declaration->getCanonicalDecl()); local != _identityOwners.end())
    {
        return local->second;
    }
    const auto constrainedIdentity = [this](std::string key, const auto* partial)
    {
        llvm::SmallVector<clang::AssociatedConstraint, 4> constraints;
        partial->getAssociatedConstraints(constraints);
        for (const clang::AssociatedConstraint& constraint : constraints)
        {
            key += " requires " + expressionIdentity(constraint.ConstraintExpr);
        }
        return key;
    };
    if (const auto* functionTemplate = llvm::dyn_cast<clang::FunctionTemplateDecl>(declaration))
    {
        // Template wrappers retain the callable's identity rules, including the distinct
        // calling-convention entry points Clang synthesizes for generic lambdas.
        return identitySpellingOf(functionTemplate->getTemplatedDecl());
    }

    if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(declaration)) {
        std::string identity = joinScope(contextIdentity(function->getDeclContext()), signatureKeyOf(function, true));
        if (const auto* method = llvm::dyn_cast<clang::CXXMethodDecl>(function);
            method != nullptr && method->isLambdaStaticInvoker())
        {
            // Clang synthesizes distinct lambda entry points for supported calling conventions.
            // They share an overload signature but are different compiler declarations.
            const auto* type = function->getType()->getAs<clang::FunctionType>();
            identity += " [" + clang::FunctionType::getNameForCallConv(type->getCallConv()).str() + "]";
        }
        return identity;
    }

    if (const auto* enumerator = llvm::dyn_cast<clang::EnumConstantDecl>(declaration)) {
        return joinScope(identitySpellingOf(clang::Decl::castFromDeclContext(enumerator->getDeclContext())),
                         enumerator->getNameAsString());
    }

    if (const auto* partial = llvm::dyn_cast<clang::ClassTemplatePartialSpecializationDecl>(declaration)) {
        const std::string arguments = templateArgumentsIdentity(partial->getTemplateArgs().asArray());
        return constrainedIdentity(joinScope(contextIdentity(partial->getDeclContext()),
                                              partial->getNameAsString() + arguments), partial);
    }

    if (const auto* specialization = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(declaration)) {
        const std::string arguments = templateArgumentsIdentity(specialization->getTemplateArgs().asArray());
        return joinScope(contextIdentity(specialization->getDeclContext()), specialization->getNameAsString() + arguments);
    }

    if (const auto* variable = llvm::dyn_cast<clang::VarTemplateSpecializationDecl>(declaration)) {
        const std::string arguments = templateArgumentsIdentity(variable->getTemplateArgs().asArray());
        std::string key = joinScope(contextIdentity(variable->getDeclContext()), variable->getNameAsString() + arguments);
        if (const auto* partial = llvm::dyn_cast<clang::VarTemplatePartialSpecializationDecl>(variable))
        {
            return constrainedIdentity(std::move(key), partial);
        }
        return key;
    }

    const auto* named = llvm::dyn_cast<clang::NamedDecl>(declaration);

    if (named == nullptr) {
        return std::format("(declaration {})", declaration->getDeclKindName());
    }

    if (const auto* space = llvm::dyn_cast<clang::NamespaceDecl>(named); space != nullptr && space->isAnonymousNamespace())
    {
        return joinScope(contextIdentity(space->getDeclContext()), "(anonymous namespace)");
    }

    if (const auto* tag = llvm::dyn_cast<clang::TagDecl>(named); tag != nullptr && named->getDeclName().isEmpty())
    {
        const clang::TypedefNameDecl* linkage = tag->getTypedefNameForAnonDecl();
        return joinScope(contextIdentity(named->getDeclContext()),
                         linkage != nullptr ? linkage->getNameAsString() : unnamedName(named));
    }

    if (const auto* field = llvm::dyn_cast<clang::FieldDecl>(named)) {
        if (field->getDeclName().isEmpty()) {
            return joinScope(contextIdentity(field->getDeclContext()),
                             unnamedName(field));
        }
    }

    return joinScope(contextIdentity(named->getDeclContext()), named->getNameAsString());
}

std::string Describer::typeIdentity(clang::QualType type)
{
    if (type.isNull())
    {
        return "(unavailable type)";
    }
    // Identity and exported facts share the compiler type dispatch. The private mode avoids
    // requesting declarations or layouts while a declaration's own identity is being formed.
    llvm::SaveAndRestore identityMode(_identityTypes, true);
    return typeNode(type.getCanonicalType(), false, {}).at("identity").get<std::string>();
}

std::string Describer::expressionIdentity(const clang::Expr* expression)
{
    return statementIdentity(expression);
}

std::string Describer::statementIdentity(const clang::Stmt* statement)
{
    llvm::SaveAndRestore bindings(_identityBindings);
    class IdentityWriter final
    {
    public:
        explicit IdentityWriter(Describer& describer) : _describer(describer)
        {
        }

        void write(const clang::Stmt* statement, llvm::raw_ostream& stream)
        {
            if (statement == nullptr)
            {
                stream << "null";
                return;
            }
            if (writeSpecial(statement, stream))
            {
                return;
            }
            stream << statement->getStmtClassName() << "(";
            bool modeled = false;
            if (const auto* expression = llvm::dyn_cast<clang::Expr>(statement))
            {
                stream << "type=" << _describer.typeIdentity(expression->getType()) << ";";
            }
            if (const auto* integer = llvm::dyn_cast<clang::IntegerLiteral>(statement))
            {
                llvm::SmallString<40> bits;
                integer->getValue().toString(bits, 16, false);
                stream << bits;
                modeled = true;
            }
            else if (const auto* floating = llvm::dyn_cast<clang::FloatingLiteral>(statement))
            {
                llvm::SmallString<40> bits;
                floating->getValue().bitcastToAPInt().toString(bits, 16, false);
                stream << bits;
                modeled = true;
            }
            else if (const auto* fixed = llvm::dyn_cast<clang::FixedPointLiteral>(statement))
            {
                llvm::SmallString<40> bits;
                fixed->getValue().toString(bits, 16, false);
                stream << bits;
                modeled = true;
            }
            else if (const auto* character = llvm::dyn_cast<clang::CharacterLiteral>(statement))
            {
                stream << static_cast<int>(character->getKind()) << ":" << character->getValue();
                modeled = true;
            }
            else if (const auto* literal = llvm::dyn_cast<clang::StringLiteral>(statement))
            {
                stream << static_cast<int>(literal->getKind()) << ":" << literal->getLength() << ":";
                for (unsigned index = 0; index < literal->getLength(); ++index)
                {
                    stream << literal->getCodeUnit(index) << ",";
                }
                modeled = true;
            }
            else if (const auto* boolean = llvm::dyn_cast<clang::CXXBoolLiteralExpr>(statement))
            {
                stream << boolean->getValue();
                modeled = true;
            }
            else if (const auto* binary = llvm::dyn_cast<clang::BinaryOperator>(statement))
            {
                stream << "operation=" << static_cast<int>(binary->getOpcode());
                modeled = true;
            }
            else if (const auto* unary = llvm::dyn_cast<clang::UnaryOperator>(statement))
            {
                stream << "operation=" << static_cast<int>(unary->getOpcode());
                modeled = true;
            }
            else if (const auto* cast = llvm::dyn_cast<clang::ImplicitCastExpr>(statement))
            {
                stream << "conversion=" << static_cast<int>(cast->getCastKind());
                modeled = true;
            }
            else if (const auto* call = llvm::dyn_cast<clang::CallExpr>(statement))
            {
                if (const auto* operation = llvm::dyn_cast<clang::CXXOperatorCallExpr>(call))
                {
                    stream << "operation=" << static_cast<int>(operation->getOperator());
                }
                modeled = true;
            }
            else if (const auto* fold = llvm::dyn_cast<clang::CXXFoldExpr>(statement))
            {
                stream << "operation=" << static_cast<int>(fold->getOperator()) << ";right=" << fold->isRightFold();
                modeled = true;
            }
            else if (const auto* trait = llvm::dyn_cast<clang::UnaryExprOrTypeTraitExpr>(statement))
            {
                stream << "trait=" << static_cast<int>(trait->getKind());
                modeled = true;
            }
            else if (const auto* branch = llvm::dyn_cast<clang::IfStmt>(statement))
            {
                stream << "constexpr=" << branch->isConstexpr() << ";consteval=" << branch->isConsteval()
                       << ";negated=" << branch->isNegatedConsteval();
                modeled = true;
            }
            else if (const auto* deletion = llvm::dyn_cast<clang::CXXDeleteExpr>(statement))
            {
                stream << "global=" << deletion->isGlobalDelete() << ";array=" << deletion->isArrayForm();
                if (const clang::FunctionDecl* function = deletion->getOperatorDelete())
                {
                    stream << ";declaration=" << _describer.computeId(_describer.entryKeyOf(function));
                }
                modeled = true;
            }
            else if (const auto* argument = llvm::dyn_cast<clang::CXXDefaultArgExpr>(statement))
            {
                write(argument->getExpr(), stream);
                modeled = true;
            }
            else if (const auto* initializer = llvm::dyn_cast<clang::CXXDefaultInitExpr>(statement))
            {
                write(initializer->getExpr(), stream);
                modeled = true;
            }
            else if (const auto* rewritten = llvm::dyn_cast<clang::CXXRewrittenBinaryOperator>(statement))
            {
                stream << "operation=" << static_cast<int>(rewritten->getOpcode()) << ";reversed=" << rewritten->isReversed();
                modeled = true;
            }
            else if (const auto* indexed = llvm::dyn_cast<clang::PackIndexingExpr>(statement))
            {
                stream << "selected=" << indexed->isFullySubstituted();
                modeled = true;
            }
            else if (const auto* location = llvm::dyn_cast<clang::SourceLocExpr>(statement))
            {
                stream << "source_location=" << static_cast<int>(location->getIdentKind());
                modeled = true;
            }
            else if (const auto* predefined = llvm::dyn_cast<clang::PredefinedExpr>(statement))
            {
                stream << "predefined=" << static_cast<int>(predefined->getIdentKind());
                modeled = true;
            }
            else
            {
                // These categories have no semantic payload beyond their type and ordered children.
                // Unknown nodes must be modeled explicitly instead of silently using diagnostic text.
                modeled = llvm::isa<clang::CompoundStmt, clang::ReturnStmt, clang::NullStmt,
                    clang::BreakStmt, clang::ContinueStmt, clang::ForStmt, clang::WhileStmt, clang::DoStmt,
                    clang::SwitchStmt, clang::CaseStmt, clang::DefaultStmt, clang::CXXTryStmt,
                    clang::ParenExpr, clang::ArraySubscriptExpr, clang::ConditionalOperator,
                    clang::BinaryConditionalOperator, clang::CXXNullPtrLiteralExpr, clang::GNUNullExpr,
                    clang::CXXThisExpr, clang::CXXNoexceptExpr, clang::InitListExpr, clang::ParenListExpr,
                    clang::PackExpansionExpr, clang::SubstNonTypeTemplateParmExpr, clang::ConstantExpr,
                    clang::ExprWithCleanups, clang::MaterializeTemporaryExpr, clang::CXXBindTemporaryExpr,
                    clang::CXXThrowExpr, clang::OpaqueValueExpr, clang::StmtExpr,
                    clang::CXXParenListInitExpr, clang::ImplicitValueInitExpr,
                    clang::CXXStdInitializerListExpr>(statement);
            }
            if (!modeled)
            {
                _describer.diagnose("error", std::format("expression/statement kind '{}' has no structural identity",
                                    statement->getStmtClassName()), statement->getBeginLoc());
            }
            for (const clang::Stmt* child : statement->children())
            {
                stream << ";";
                write(child, stream);
            }
            stream << ")";
        }

    private:
        bool writeSpecial(const clang::Stmt* statement, llvm::raw_ostream& stream)
        {
            if (const auto* lambda = llvm::dyn_cast<clang::LambdaExpr>(statement))
            {
                stream << _describer.unnamedName(lambda->getLambdaClass());
                return true;
            }
            if (const auto* declarations = llvm::dyn_cast<clang::DeclStmt>(statement))
            {
                if (std::all_of(declarations->decl_begin(), declarations->decl_end(), [](const clang::Decl* declaration)
                    { return llvm::isa<clang::VarDecl, clang::TypedefNameDecl>(declaration); }))
                {
                    stream << "declarations(";
                    for (const clang::Decl* declaration : declarations->decls())
                    {
                        if (const auto* variable = llvm::dyn_cast<clang::VarDecl>(declaration))
                        {
                            _describer._identityBindings.emplace(variable->getCanonicalDecl(),
                                                                 _describer._identityBindings.size());
                            stream << _describer.computeId(variable) << ":" << _describer.typeIdentity(variable->getType())
                                   << ":storage=" << static_cast<int>(variable->getStorageClass())
                                   << ":constexpr=" << variable->isConstexpr()
                                   << ":initializer=" << _describer.expressionIdentity(variable->getInit()) << ";";
                        }
                        else
                        {
                            stream << "alias(" << _describer.typeIdentity(
                                llvm::cast<clang::TypedefNameDecl>(declaration)->getUnderlyingType()) << ");";
                        }
                    }
                    stream << ")";
                    return true;
                }
            }
            if (const auto* allocation = llvm::dyn_cast<clang::CXXNewExpr>(statement))
            {
                stream << "new(" << _describer.typeIdentity(allocation->getAllocatedType())
                       << ";global=" << allocation->isGlobalNew() << ";array=" << allocation->isArray()
                       << ";init=" << static_cast<int>(allocation->getInitializationStyle());
                if (const auto extent = allocation->getArraySize())
                {
                    stream << ";extent=" << _describer.expressionIdentity(*extent);
                }
                for (const clang::Expr* placement : allocation->placement_arguments())
                {
                    stream << ";placement=" << _describer.expressionIdentity(placement);
                }
                if (const clang::Expr* initializer = allocation->getInitializer())
                {
                    stream << ";initializer=" << _describer.expressionIdentity(initializer);
                }
                if (const clang::FunctionDecl* function = allocation->getOperatorNew())
                {
                    stream << ";allocate=" << _describer.computeId(_describer.entryKeyOf(function));
                }
                if (const clang::FunctionDecl* function = allocation->getOperatorDelete())
                {
                    stream << ";cleanup=" << _describer.computeId(_describer.entryKeyOf(function));
                }
                stream << ")";
                return true;
            }
            if (const auto* construct = llvm::dyn_cast<clang::CXXConstructExpr>(statement))
            {
                stream << "constructor(" << _describer.typeIdentity(construct->getType())
                       << ";list=" << construct->isListInitialization()
                       << ";declaration=" << _describer.computeId(construct->getConstructor());
                for (const clang::Expr* argument : construct->arguments())
                {
                    stream << "," << _describer.expressionIdentity(argument);
                }
                stream << ")";
                return true;
            }
            if (const auto* initializer = llvm::dyn_cast<clang::CXXScalarValueInitExpr>(statement))
            {
                stream << "value_init(" << _describer.typeIdentity(initializer->getType()) << ")";
                return true;
            }
            if (const auto* initializer = llvm::dyn_cast<clang::ImplicitValueInitExpr>(statement))
            {
                stream << "implicit_value_init(" << _describer.typeIdentity(initializer->getType()) << ")";
                return true;
            }
            if (const auto* literal = llvm::dyn_cast<clang::CompoundLiteralExpr>(statement))
            {
                stream << "compound_literal(" << _describer.typeIdentity(literal->getTypeSourceInfo()->getType())
                       << "," << _describer.expressionIdentity(literal->getInitializer()) << ")";
                return true;
            }
            if (const auto* typeidExpression = llvm::dyn_cast<clang::CXXTypeidExpr>(statement))
            {
                stream << "typeid(";
                if (typeidExpression->isTypeOperand())
                {
                    stream << "type=" << _describer.typeIdentity(typeidExpression->getTypeOperandSourceInfo()->getType());
                }
                else
                {
                    stream << "expression=" << _describer.expressionIdentity(typeidExpression->getExprOperand());
                }
                stream << ")";
                return true;
            }
            if (const auto* uuid = llvm::dyn_cast<clang::CXXUuidofExpr>(statement))
            {
                stream << "uuidof(";
                if (uuid->isTypeOperand())
                {
                    stream << "type=" << _describer.typeIdentity(uuid->getTypeOperandSourceInfo()->getType());
                }
                else
                {
                    stream << "expression=" << _describer.expressionIdentity(uuid->getExprOperand());
                }
                stream << ")";
                return true;
            }
            if (const auto* destructor = llvm::dyn_cast<clang::CXXPseudoDestructorExpr>(statement))
            {
                stream << "pseudo_destructor(" << _describer.expressionIdentity(destructor->getBase())
                       << ";arrow=" << destructor->isArrow();
                if (const clang::TypeSourceInfo* scope = destructor->getScopeTypeInfo())
                {
                    stream << ";scope=" << _describer.typeIdentity(scope->getType());
                }
                if (const clang::Type* qualifier = qualifierTypeOf(destructor->getQualifier()))
                {
                    stream << ";qualifier=" << _describer.typeIdentity(clang::QualType(qualifier, 0));
                }
                if (!destructor->getDestroyedType().isNull())
                {
                    stream << ";destroyed=" << _describer.typeIdentity(destructor->getDestroyedType());
                }
                else if (const clang::IdentifierInfo* name = destructor->getDestroyedTypeIdentifier())
                {
                    stream << ";member=" << name->getName();
                }
                stream << ")";
                return true;
            }
            if (const auto* offset = llvm::dyn_cast<clang::OffsetOfExpr>(statement))
            {
                stream << "offset_of(" << _describer.typeIdentity(offset->getTypeSourceInfo()->getType());
                for (unsigned index = 0; index < offset->getNumComponents(); ++index)
                {
                    const clang::OffsetOfNode& component = offset->getComponent(index);
                    switch (component.getKind())
                    {
                        case clang::OffsetOfNode::Array:
                            stream << ";index=" << _describer.expressionIdentity(offset->getIndexExpr(component.getArrayExprIndex()));
                            break;
                        case clang::OffsetOfNode::Field:
                            stream << ";field=" << _describer.computeId(component.getField());
                            break;
                        case clang::OffsetOfNode::Identifier:
                            stream << ";member=" << component.getFieldName()->getName();
                            break;
                        case clang::OffsetOfNode::Base:
                            stream << ";base=" << _describer.typeIdentity(component.getBase()->getType());
                            break;
                    }
                }
                stream << ")";
                return true;
            }
            if (const auto* trait = llvm::dyn_cast<clang::ArrayTypeTraitExpr>(statement))
            {
                stream << "array_type_trait(" << static_cast<int>(trait->getTrait()) << ","
                       << _describer.typeIdentity(trait->getQueriedType()) << ","
                       << _describer.expressionIdentity(trait->getDimensionExpression()) << ")";
                return true;
            }
            if (const auto* argument = llvm::dyn_cast<clang::VAArgExpr>(statement))
            {
                stream << "va_arg(" << _describer.typeIdentity(argument->getWrittenTypeInfo()->getType())
                       << ";abi=" << static_cast<int>(argument->getVarargABI()) << ","
                       << _describer.expressionIdentity(argument->getSubExpr()) << ")";
                return true;
            }
            if (const auto* pack = llvm::dyn_cast<clang::SizeOfPackExpr>(statement))
            {
                stream << "pack_size(" << _describer.computeId(pack->getPack());
                if (pack->isPartiallySubstituted())
                {
                    stream << _describer.templateArgumentsIdentity(pack->getPartialArguments());
                }
                if (!pack->isValueDependent())
                {
                    stream << ";length=" << pack->getPackLength();
                }
                stream << ")";
                return true;
            }
            if (const auto* construct = llvm::dyn_cast<clang::CXXUnresolvedConstructExpr>(statement))
            {
                stream << "construct(" << _describer.typeIdentity(construct->getTypeAsWritten())
                       << ";list=" << construct->isListInitialization();
                for (const clang::Expr* argument : construct->arguments())
                {
                    stream << "," << _describer.expressionIdentity(argument);
                }
                stream << ")";
                return true;
            }
            if (const auto* lookup = llvm::dyn_cast<clang::OverloadExpr>(statement))
            {
                stream << "lookup(" << nameIdentity(lookup->getName());
                if (const auto* unqualified = llvm::dyn_cast<clang::UnresolvedLookupExpr>(lookup))
                {
                    stream << ";adl=" << unqualified->requiresADL();
                }
                else if (const auto* member = llvm::dyn_cast<clang::UnresolvedMemberExpr>(lookup))
                {
                    stream << ";arrow=" << member->isArrow()
                           << ";base_type=" << _describer.typeIdentity(member->getBaseType());
                    if (!member->isImplicitAccess())
                    {
                        stream << ";base=" << _describer.expressionIdentity(member->getBase());
                    }
                }
                if (const clang::Type* qualifier = qualifierTypeOf(lookup->getQualifier()))
                {
                    stream << ";qualifier=" << _describer.typeIdentity(clang::QualType(qualifier, 0));
                }
                std::vector<std::string> declarations;
                for (const clang::NamedDecl* declaration : lookup->decls())
                {
                    declarations.push_back(_describer.computeId(_describer.entryKeyOf(declaration)));
                }
                std::sort(declarations.begin(), declarations.end());
                for (const std::string& declaration : declarations)
                {
                    stream << ";declaration=" << declaration;
                }
                for (const clang::TemplateArgumentLoc& argument : lookup->template_arguments())
                {
                    stream << ";argument=" << _describer.templateArgumentIdentity(argument.getArgument());
                }
                stream << ")";
                return true;
            }
            if (const auto* member = llvm::dyn_cast<clang::CXXDependentScopeMemberExpr>(statement))
            {
                stream << "dependent_member(" << nameIdentity(member->getMember()) << ";arrow=" << member->isArrow();
                if (!member->isImplicitAccess())
                {
                    stream << ";base=" << _describer.expressionIdentity(member->getBase());
                }
                if (const clang::Type* qualifier = qualifierTypeOf(member->getQualifier()))
                {
                    stream << ";qualifier=" << _describer.typeIdentity(clang::QualType(qualifier, 0));
                }
                for (const clang::TemplateArgumentLoc& argument : member->template_arguments())
                {
                    stream << ";argument=" << _describer.templateArgumentIdentity(argument.getArgument());
                }
                stream << ")";
                return true;
            }
            if (const auto* member = llvm::dyn_cast<clang::MemberExpr>(statement))
            {
                stream << "member(" << _describer.computeId(_describer.entryKeyOf(member->getMemberDecl()))
                       << ";arrow=" << member->isArrow() << ";base=" << _describer.expressionIdentity(member->getBase());
                for (const clang::TemplateArgumentLoc& argument : member->template_arguments())
                {
                    stream << ";argument=" << _describer.templateArgumentIdentity(argument.getArgument());
                }
                stream << ")";
                return true;
            }
            if (const auto* reference = llvm::dyn_cast<clang::DeclRefExpr>(statement))
            {
                stream << _describer.computeId(_describer.entryKeyOf(reference->getDecl()));
                return true;
            }
            if (const auto* trait = llvm::dyn_cast<clang::UnaryExprOrTypeTraitExpr>(statement);
                trait != nullptr && trait->isArgumentType())
            {
                stream << "trait(" << static_cast<int>(trait->getKind()) << ","
                       << _describer.typeIdentity(trait->getArgumentType()) << ")";
                return true;
            }
            if (const auto* conceptUse = llvm::dyn_cast<clang::ConceptSpecializationExpr>(statement))
            {
                stream << "concept(" << _describer.computeId(conceptUse->getNamedConcept())
                       << _describer.templateArgumentsIdentity(conceptUse->getTemplateArguments()) << ")";
                return true;
            }
            if (const auto* trait = llvm::dyn_cast<clang::TypeTraitExpr>(statement))
            {
                stream << "type_trait(" << static_cast<int>(trait->getTrait());
                for (const clang::TypeSourceInfo* argument : trait->getArgs())
                {
                    stream << "," << _describer.typeIdentity(argument->getType());
                }
                stream << ")";
                return true;
            }
            if (const auto* requirements = llvm::dyn_cast<clang::RequiresExpr>(statement))
            {
                const auto found = _describer._requirementPatterns.find(requirements->getBeginLoc().getRawEncoding());
                const clang::RequiresExpr* pattern = found != _describer._requirementPatterns.end() ? found->second : requirements;
                stream << "requires(";
                for (const clang::ParmVarDecl* parameter : requirements->getLocalParameters())
                {
                    stream << _describer.typeIdentity(parameter->getType()) << ";";
                }
                stream << "){";
                size_t requirementIndex = 0;
                for (const clang::concepts::Requirement* requirement : requirements->getRequirements())
                {
                    const clang::concepts::Requirement* original = requirementIndex < pattern->getRequirements().size()
                        ? pattern->getRequirements()[requirementIndex] : requirement;
                    ++requirementIndex;
                    stream << static_cast<int>(requirement->getKind()) << "(";
                    if (const auto* type = llvm::dyn_cast<clang::concepts::TypeRequirement>(requirement))
                    {
                        if (type->isSubstitutionFailure())
                        {
                            const auto* source = llvm::dyn_cast<clang::concepts::TypeRequirement>(original);
                            stream << "failed:";
                            if (source != nullptr && !source->isSubstitutionFailure())
                            {
                                stream << _describer.typeIdentity(source->getType()->getType());
                            }
                        }
                        else
                        {
                            stream << _describer.typeIdentity(type->getType()->getType());
                        }
                    }
                    else if (const auto* expression = llvm::dyn_cast<clang::concepts::ExprRequirement>(requirement))
                    {
                        stream << "noexcept=" << expression->hasNoexceptRequirement() << ";";
                        if (expression->isExprSubstitutionFailure())
                        {
                            const auto* source = llvm::dyn_cast<clang::concepts::ExprRequirement>(original);
                            stream << "failed:";
                            if (source != nullptr && !source->isExprSubstitutionFailure())
                            {
                                stream << _describer.expressionIdentity(source->getExpr());
                            }
                        }
                        else
                        {
                            stream << _describer.expressionIdentity(expression->getExpr());
                        }
                        const auto& result = expression->getReturnTypeRequirement();
                        if (result.isTypeConstraint())
                        {
                            stream << ";return=" << _describer.expressionIdentity(
                                result.getTypeConstraint()->getImmediatelyDeclaredConstraint());
                        }
                        else if (result.isSubstitutionFailure())
                        {
                            const auto* source = llvm::dyn_cast<clang::concepts::ExprRequirement>(original);
                            stream << ";return_failed:";
                            if (source != nullptr && source->getReturnTypeRequirement().isTypeConstraint())
                            {
                                stream << _describer.expressionIdentity(source->getReturnTypeRequirement()
                                    .getTypeConstraint()->getImmediatelyDeclaredConstraint());
                            }
                        }
                    }
                    else if (const auto* nested = llvm::dyn_cast<clang::concepts::NestedRequirement>(requirement))
                    {
                        if (nested->hasInvalidConstraint())
                        {
                            _describer.diagnose("error", "cannot form identity from an invalid nested requirement",
                                                requirements->getBeginLoc());
                        }
                        else
                        {
                            stream << _describer.expressionIdentity(nested->getConstraintExpr());
                        }
                    }
                    stream << ");";
                }
                stream << "}";
                return true;
            }
            if (const auto* dependent = llvm::dyn_cast<clang::DependentScopeDeclRefExpr>(statement))
            {
                if (const clang::Type* qualifier = qualifierTypeOf(dependent->getQualifier()))
                {
                    stream << "dependent(" << _describer.typeIdentity(clang::QualType(qualifier, 0)) << ","
                           << nameIdentity(dependent->getDeclName());
                    for (const clang::TemplateArgumentLoc& argument : dependent->template_arguments())
                    {
                        stream << "," << _describer.templateArgumentIdentity(argument.getArgument());
                    }
                    stream << ")";
                    return true;
                }
            }
            if (const auto* cast = llvm::dyn_cast<clang::ExplicitCastExpr>(statement))
            {
                stream << cast->getStmtClassName() << "(" << _describer.typeIdentity(cast->getTypeAsWritten())
                       << "," << _describer.expressionIdentity(cast->getSubExpr()) << ")";
                return true;
            }
            return false;
        }

    private:
        /** @brief Constructor/destructor/conversion names contain types rather than ordinary identifiers. */
        std::string nameIdentity(clang::DeclarationName name)
        {
            switch (name.getNameKind())
            {
                case clang::DeclarationName::CXXConstructorName:
                    return "constructor(" + _describer.typeIdentity(name.getCXXNameType()) + ")";
                case clang::DeclarationName::CXXDestructorName:
                    return "destructor(" + _describer.typeIdentity(name.getCXXNameType()) + ")";
                case clang::DeclarationName::CXXConversionFunctionName:
                    return "conversion(" + _describer.typeIdentity(name.getCXXNameType()) + ")";
                default:
                    return name.getAsString();
            }
        }

        Describer& _describer;
    } writer(*this);
    std::string key;
    llvm::raw_string_ostream stream(key);
    writer.write(statement, stream);
    stream.flush();
    return key;
}

std::string Describer::templateNameIdentity(const clang::TemplateName& name)
{
    llvm::SaveAndRestore identityMode(_identityTypes, true);
    const nlohmann::ordered_json head = templateHeadOf(name, {});
    const std::string kind = head.at("kind").get<std::string>();
    if (kind == "builtin")
    {
        return "builtin_template(" + head.at("name").get<std::string>() + ")";
    }
    if (kind == "declaration")
    {
        return head.at("id").get<std::string>();
    }
    if (kind == "parameter")
    {
        return std::format("parameter(template,{},{})", head.at("depth").get<unsigned>(),
                           head.at("index").get<unsigned>());
    }
    if (kind == "dependent")
    {
        return "dependent_template(" + head.value("qualifier_type", nlohmann::ordered_json::object())
                                               .value("identity", "") + "," + head.at("name").get<std::string>() + ")";
    }
    if (kind == "parameter_pack")
    {
        return head.at("identity").get<std::string>();
    }
    if (kind == "overload")
    {
        return "overload(" + head.at("candidates").dump() + ")";
    }
    if (kind == "assumed")
    {
        return "assumed(" + head.at("name").get<std::string>() + ")";
    }
    return "unavailable";
}

std::string Describer::templateArgumentsIdentity(llvm::ArrayRef<clang::TemplateArgument> arguments)
{
    std::string key = "<";
    for (const clang::TemplateArgument& argument : arguments)
    {
        if (key.size() != 1)
        {
            key += ", ";
        }
        key += templateArgumentIdentity(argument);
    }
    return key + ">";
}

std::string Describer::templateArgumentIdentity(const clang::TemplateArgument& argument)
{
    switch (argument.getKind())
    {
        case clang::TemplateArgument::Null:
            return "unavailable";
        case clang::TemplateArgument::Type:
            return typeIdentity(argument.getAsType());
        case clang::TemplateArgument::Integral:
            return "value(" + typeIdentity(argument.getIntegralType()) + "," +
                   integralValue(argument.getAsIntegral(), false)["value"].get<std::string>() + ")";
        case clang::TemplateArgument::NullPtr:
            return "nullptr(" + typeIdentity(argument.getNullPtrType()) + ")";
        case clang::TemplateArgument::StructuralValue:
        case clang::TemplateArgument::Declaration:
        {
            clang::QualType structuralType;
            if (const clang::APValue* structural = structuralTemplateValue(argument, structuralType))
            {
                return "structural(" + typeIdentity(structuralType) + "," + valueIdentity(*structural, structuralType) + ")";
            }
            clang::QualType type = argument.getParamTypeForDecl();
            if (!type->isPointerType() && !type->isMemberPointerType() && !type->isReferenceType())
            {
                type = _context->getLValueReferenceType(type);
            }
            return "declaration(" + typeIdentity(type) + "," + computeId(entryKeyOf(argument.getAsDecl())) + ")";
        }
        case clang::TemplateArgument::Expression:
        {
            return "expression(" + typeIdentity(argument.getAsExpr()->getType()) + "," +
                   expressionIdentity(argument.getAsExpr()) + ")";
        }
        case clang::TemplateArgument::Template:
        case clang::TemplateArgument::TemplateExpansion:
        {
            const std::string key = templateNameIdentity(argument.getAsTemplateOrTemplatePattern());
            return (argument.getKind() == clang::TemplateArgument::Template ? "template(" : "template_expansion(") + key + ")";
        }
        case clang::TemplateArgument::Pack:
            return "pack" + templateArgumentsIdentity(argument.getPackAsArray());
    }
    return "unavailable";
}

const clang::APValue* Describer::structuralTemplateValue(const clang::TemplateArgument& argument, clang::QualType& type)
{
    if (argument.getKind() == clang::TemplateArgument::StructuralValue)
    {
        type = argument.getStructuralValueType().getUnqualifiedType();
        return &argument.getAsStructuralValue();
    }
    if (argument.getKind() == clang::TemplateArgument::Declaration)
    {
        if (const auto* object = llvm::dyn_cast<clang::TemplateParamObjectDecl>(argument.getAsDecl()))
        {
            type = object->getType().getUnqualifiedType();
            return &object->getValue();
        }
    }
    return nullptr;
}

std::string Describer::valueIdentity(const clang::APValue& value, clang::QualType type)
{
    const auto unavailable = [this](std::string_view reason)
    {
        diagnose("error", "cannot form a semantic template value identity: " + std::string(reason),
                 _describing != nullptr ? _describing->getLocation() : clang::SourceLocation());
        return std::string("invalid_value");
    };
    if (value.isAbsent())
    {
        return "absent";
    }
    if (value.isIndeterminate())
    {
        return "indeterminate";
    }
    if (value.isInt())
    {
        return integralValue(value.getInt(), false)["value"].get<std::string>();
    }
    if (value.isFloat())
    {
        llvm::SmallString<40> bits;
        value.getFloat().bitcastToAPInt().toString(bits, 16, false);
        return "bits(" + std::string(bits.str()) + ")";
    }
    if (value.isFixedPoint())
    {
        const llvm::APFixedPoint& fixed = value.getFixedPoint();
        return std::format("fixed({},{},{},{},{},{},{})", fixed.getWidth(), fixed.getLsbWeight(), fixed.isSigned(),
                           fixed.isSaturated(), fixed.hasPadding(), fixed.getValue().isUnsigned(),
                           integralValue(fixed.getValue(), false)["value"].get<std::string>());
    }
    if (value.isComplexInt() || value.isComplexFloat())
    {
        const auto* complex = type->getAs<clang::ComplexType>();
        if (complex == nullptr)
        {
            return unavailable("a complex value has no complex type");
        }
        const clang::QualType element = complex->getElementType();
        const std::string real = value.isComplexInt() ? valueIdentity(clang::APValue(value.getComplexIntReal()), element)
                                                      : valueIdentity(clang::APValue(value.getComplexFloatReal()), element);
        const std::string imaginary = value.isComplexInt() ? valueIdentity(clang::APValue(value.getComplexIntImag()), element)
                                                           : valueIdentity(clang::APValue(value.getComplexFloatImag()), element);
        return "complex(" + real + "," + imaginary + ")";
    }
    if (value.isVector() || value.isMatrix())
    {
        const auto* vector = type->getAs<clang::VectorType>();
        const auto* matrix = type->getAs<clang::MatrixType>();
        if ((value.isVector() && vector == nullptr) || (value.isMatrix() && matrix == nullptr))
        {
            return unavailable("a vector or matrix value has no corresponding element type");
        }
        const clang::QualType element = value.isVector() ? vector->getElementType() : matrix->getElementType();
        const unsigned count = value.isVector() ? value.getVectorLength() : value.getMatrixNumElements();
        std::string key = value.isVector() ? "vector(" : "matrix(";
        for (unsigned index = 0; index < count; ++index)
        {
            key += valueIdentity(value.isVector() ? value.getVectorElt(index) : value.getMatrixElt(index), element) + ",";
        }
        return key + ")";
    }
    if (value.isUnion())
    {
        const clang::FieldDecl* active = value.getUnionField();
        return active == nullptr ? "union(empty)" : "union(" + computeId(entryKeyOf(active)) + "," +
                                                        valueIdentity(value.getUnionValue(), active->getType()) + ")";
    }
    if (value.isStruct())
    {
        const clang::RecordDecl* record = type->getAsRecordDecl();
        if (record == nullptr)
        {
            return unavailable("a struct value has no record declaration");
        }
        std::string key = "struct(";
        if (const auto* classRecord = llvm::dyn_cast_or_null<clang::CXXRecordDecl>(record))
        {
            unsigned index = 0;
            for (const clang::CXXBaseSpecifier& base : classRecord->bases())
            {
                key += "base(" + valueIdentity(value.getStructBase(index++), base.getType()) + ")";
            }
        }
        if (record != nullptr)
        {
            for (const clang::FieldDecl* field : record->fields())
            {
                if (field->isUnnamedBitField())
                {
                    key += "field(unavailable)";
                    continue;
                }
                if (field->getFieldIndex() >= value.getStructNumFields())
                {
                    diagnose("error", "a structural template argument has no value for its declared field", field->getLocation());
                    return "invalid_structural_value";
                }
                key += "field(" + valueIdentity(value.getStructField(field->getFieldIndex()), field->getType()) + ")";
            }
        }
        return key + ")";
    }
    if (value.isArray())
    {
        const clang::ArrayType* array = _context->getAsArrayType(type);
        if (array == nullptr)
        {
            return unavailable("an array value has no element type");
        }
        std::string key = "array(";
        for (unsigned index = 0; index < value.getArraySize(); ++index)
        {
            const clang::APValue& element = index < value.getArrayInitializedElts() ? value.getArrayInitializedElt(index)
                                                                                  : value.getArrayFiller();
            key += valueIdentity(element, array->getElementType()) + ",";
        }
        return key + ")";
    }
    if (value.isMemberPointer())
    {
        const clang::ValueDecl* member = value.getMemberPointerDecl();
        std::string key = "member_pointer(" + (member != nullptr ? computeId(entryKeyOf(member)) : "null") +
                          std::format(";derived={};path=", value.isMemberPointerToDerivedMember());
        for (const clang::CXXRecordDecl* record : value.getMemberPointerPath())
        {
            key += computeId(entryKeyOf(record)) + ";";
        }
        return key + ")";
    }
    if (value.isLValue())
    {
        const clang::APValue::LValueBase base = value.getLValueBase();
        std::string baseKey;
        if (base.isNull())
        {
            baseKey = "null";
        }
        else if (const auto* declaration = base.dyn_cast<const clang::ValueDecl*>())
        {
            if (const auto* object = llvm::dyn_cast<clang::TemplateParamObjectDecl>(declaration))
            {
                baseKey = "object(" + typeIdentity(object->getType()) + "," + valueIdentity(object->getValue(), object->getType()) + ")";
            }
            else
            {
                baseKey = computeId(entryKeyOf(declaration));
            }
        }
        else if (base.is<clang::TypeInfoLValue>())
        {
            baseKey = "typeinfo(" + typeIdentity(clang::QualType(base.get<clang::TypeInfoLValue>().getType(), 0)) + ")";
        }
        else
        {
            return unavailable("a pointer base has no persistent declaration or type identity");
        }
        std::string key = "lvalue(" + baseKey +
                          std::format(";offset={};null={};past={};call={};version={};has_path={};path=",
                                      value.getLValueOffset().getQuantity(), value.isNullPointer(), value.isLValueOnePastTheEnd(),
                                      value.getLValueCallIndex(), value.getLValueVersion(), value.hasLValuePath());
        if (value.hasLValuePath())
        {
            clang::QualType element = base.isNull() ? clang::QualType() : base.getType();
            for (const clang::APValue::LValuePathEntry& entry : value.getLValuePath())
            {
                if (element.isNull())
                {
                    return unavailable("a pointer subobject path has no type");
                }
                if (element->isRecordType())
                {
                    const auto member = entry.getAsBaseOrMember();
                    const clang::Decl* declaration = member.getPointer();
                    if (declaration == nullptr)
                    {
                        return unavailable("a pointer subobject path has no declaration");
                    }
                    key += std::format("member({};virtual={});", computeId(entryKeyOf(declaration)), member.getInt());
                    if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(declaration))
                    {
                        element = _context->getCanonicalTagType(record);
                    }
                    else if (const auto* field = llvm::dyn_cast<clang::ValueDecl>(declaration))
                    {
                        element = field->getType();
                    }
                    else
                    {
                        return unavailable("a pointer subobject path is neither a base nor a field");
                    }
                }
                else if (const clang::ArrayType* array = _context->getAsArrayType(element))
                {
                    key += std::format("index({});", entry.getAsArrayIndex());
                    element = array->getElementType();
                }
                else
                {
                    return unavailable("a pointer index has no array type");
                }
            }
        }
        return key + ")";
    }
    if (value.isAddrLabelDiff())
    {
        return "label_difference(" + computeId(entryKeyOf(value.getAddrLabelDiffLHS()->getLabel())) + "," +
               computeId(entryKeyOf(value.getAddrLabelDiffRHS()->getLabel())) + ")";
    }
    return unavailable("the compiler value kind has no semantic representation");
}

std::string Describer::qualifiedOf(const clang::NamedDecl* declaration) {
    if (const auto* enumerator = llvm::dyn_cast<clang::EnumConstantDecl>(declaration)) {
        const auto* enumeration = llvm::cast<clang::EnumDecl>(enumerator->getDeclContext());

        if (enumeration->isScoped()) {
            return joinScope(qualifiedOf(enumeration), enumerator->getNameAsString());
        }

        return joinScope(contextQualified(enumeration->getDeclContext()), enumerator->getNameAsString());
    }

    if (llvm::isa<clang::TagDecl>(declaration) && declaration->getDeclName().isEmpty()) {
        return joinScope(contextQualified(declaration->getDeclContext()), unnamedName(declaration));
    }

    if (const auto* functionTemplate = llvm::dyn_cast<clang::FunctionTemplateDecl>(declaration)) {
        const clang::FunctionDecl* function = functionTemplate->getTemplatedDecl();
        return joinScope(contextQualified(function->getDeclContext()), functionNameOf(function));
    }

    if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(declaration)) {
        return joinScope(contextQualified(function->getDeclContext()), functionNameOf(function));
    }

    return joinScope(contextQualified(declaration->getDeclContext()), declaration->getNameAsString());
}

std::string Describer::contextQualified(const clang::DeclContext* context) {
    if (context == nullptr || context->isTranslationUnit()) {
        return {};
    }

    if (const auto* space = llvm::dyn_cast<clang::NamespaceDecl>(context)) {
        const std::string parent = contextQualified(space->getParent());

        if (space->isInline()) {
            return parent;
        }

        std::string name = "(anonymous namespace)";

        if (!space->isAnonymousNamespace()) {
            name = space->getNameAsString();
        }

        return joinScope(parent, name);
    }

    if (const auto* specialization = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(context))
    {
        return printType(_context->getCanonicalTagType(specialization));
    }
    if (const auto* tag = llvm::dyn_cast<clang::TagDecl>(context))
    {
        return joinScope(contextQualified(context->getParent()),
                         tag->getDeclName().isEmpty() ? unnamedName(tag) : tag->getNameAsString());
    }
    if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(context))
    {
        return joinScope(contextQualified(context->getParent()), signatureKeyOf(function));
    }

    return contextQualified(context->getParent());
}

std::string Describer::contextIdentity(const clang::DeclContext* context)
{
    if (context == nullptr || context->isTranslationUnit())
    {
        return {};
    }
    if (const auto* space = llvm::dyn_cast<clang::NamespaceDecl>(context))
    {
        return joinScope(contextIdentity(context->getParent()),
                         space->isAnonymousNamespace() ? "(anonymous namespace)" : space->getNameAsString());
    }
    if (llvm::isa<clang::TagDecl>(context) || llvm::isa<clang::FunctionDecl>(context))
    {
        return identitySpellingOf(clang::Decl::castFromDeclContext(context));
    }
    return contextIdentity(context->getParent());
}

std::string Describer::identityReference(const nlohmann::ordered_json& key, clang::SourceLocation location)
{
    const std::string encoded = key.dump();
    llvm::SHA256 hash;
    hash.update(encoded);
    const std::string digest = llvm::toHex(hash.final(), true);
    const auto [found, inserted] = _identityReferences.try_emplace(digest, encoded);
    if (!inserted && found->second != encoded)
    {
        diagnose("error", "distinct structural identity nodes have the same digest", location);
    }
    return digest;
}

std::string Describer::lambdaStructure(const clang::CXXRecordDecl* record)
{
    const clang::Decl* key = record->getCanonicalDecl();
    const bool contextFree = _identityBindings.empty() && _identityOwners.empty() && _identityLambdas.empty();
    if (contextFree)
    {
        if (const auto cached = _lambdaStructures.find(key); cached != _lambdaStructures.end())
        {
            return cached->second;
        }
    }
    if (!_identityLambdas.insert(key).second)
    {
        return "lambda-self";
    }
    llvm::SaveAndRestore skeleton(_identityLambdaContent, true);
    llvm::SaveAndRestore owners(_identityOwners);
    llvm::SaveAndRestore bindings(_identityBindings);
    const clang::CXXMethodDecl* call = record->getLambdaCallOperator();
    _identityOwners[key] = "lambda-self";
    _identityOwners[call->getCanonicalDecl()] = "lambda-call";
    std::string structure = std::format("lambda(capture_default={};signature={}",
                                       static_cast<int>(record->getLambdaCaptureDefault()), typeIdentity(call->getType()));
    if (const clang::TemplateParameterList* parameters = record->getGenericLambdaTemplateParameterList())
    {
        structure += ";template=" + templateParameterKeyOf(parameters, true);
    }
    for (const clang::LambdaCapture& capture : record->captures())
    {
        structure += std::format(";capture={},pack={}", static_cast<int>(capture.getCaptureKind()), capture.isPackExpansion());
        if (capture.capturesVariable())
        {
            const clang::ValueDecl* variable = capture.getCapturedVar();
            _identityBindings.emplace(variable->getCanonicalDecl(), _identityBindings.size());
            structure += ",type=" + typeIdentity(variable->getType());
        }
    }
    structure += ")";
    _identityLambdas.erase(key);
    if (contextFree)
    {
        _lambdaStructures.emplace(key, structure);
    }
    return structure;
}

std::string Describer::unnamedName(const clang::Decl* declaration)
{
    if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(declaration))
    {
        if (record->isLambda())
        {
            if (_identityLambdaContent)
            {
                return lambdaStructure(record);
            }
            const clang::Decl* context = record->getLambdaContextDecl();
            if (const auto found = _lambdaOwners.find(record->getCanonicalDecl()); found != _lambdaOwners.end())
            {
                context = found->second;
            }
            std::string owner;
            const bool contextFree = _identityBindings.empty() && _identityOwners.empty() && _identityLambdas.empty();
            const auto cachedOwner = context != nullptr ? _lambdaOwnerIdentities.find(context->getCanonicalDecl())
                                                        : _lambdaOwnerIdentities.end();
            if (contextFree && cachedOwner != _lambdaOwnerIdentities.end())
            {
                owner = cachedOwner->second;
            }
            else
            {
                llvm::SaveAndRestore skeleton(_identityLambdaContent, true);
                const clang::Decl* anchor = context;
                if (const auto* family = llvm::dyn_cast_or_null<clang::FunctionTemplateDecl>(anchor))
                {
                    anchor = family->getTemplatedDecl();
                }
                std::string site;
                if (const auto* parameter = llvm::dyn_cast_or_null<clang::ParmVarDecl>(context))
                {
                    anchor = clang::Decl::castFromDeclContext(parameter->getDeclContext());
                    site = "/" + computeId(parameter);
                }
                owner = anchor != nullptr ? identitySpellingOf(anchor) : contextIdentity(record->getDeclContext());
                if (const auto* named = llvm::dyn_cast_or_null<clang::NamedDecl>(anchor))
                {
                    const std::string declarationShape = owner;
                    const clang::DeclContext* lexical = named->getLexicalDeclContext();
                    if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(named);
                        function != nullptr && function->getFriendObjectKind() != clang::Decl::FOK_None &&
                        lexical != function->getDeclContext())
                    {
                        owner = joinScope(contextIdentity(lexical), owner);
                    }
                    size_t ordinal = 0;
                    for (const clang::Decl* sibling : lexical->decls())
                    {
                        if (const auto* friendship = llvm::dyn_cast<clang::FriendDecl>(sibling))
                        {
                            sibling = friendship->getFriendDecl();
                            if (sibling == nullptr)
                            {
                                continue;
                            }
                        }
                        // Declaration contexts store function templates through their wrappers,
                        // while closures belong to the wrapped callable's declaration.
                        if (const auto* family = llvm::dyn_cast<clang::FunctionTemplateDecl>(sibling))
                        {
                            sibling = family->getTemplatedDecl();
                        }
                        if (sibling->getCanonicalDecl() == named->getCanonicalDecl())
                        {
                            break;
                        }
                        if (const auto* candidate = llvm::dyn_cast<clang::NamedDecl>(sibling);
                            candidate != nullptr && candidate->getDeclName() == named->getDeclName() &&
                            candidate->getKind() == named->getKind() && candidate == candidate->getCanonicalDecl() &&
                            identitySpellingOf(candidate) == declarationShape)
                        {
                            ++ordinal;
                        }
                    }
                    owner += std::format("#{}", ordinal);
                }
                owner = identityReference(nlohmann::ordered_json::array({"closure_owner", owner}),
                                          record->getLocation()) + site;
                if (contextFree && context != nullptr)
                {
                    _lambdaOwnerIdentities.emplace(context->getCanonicalDecl(), owner);
                }
            }
            const std::string shape = lambdaStructure(record);
            size_t ordinal = 0;
            if (context != nullptr)
            {
                if (const auto occurrences = _lambdaOccurrences.find(context->getCanonicalDecl());
                    occurrences != _lambdaOccurrences.end())
                {
                    ordinal = 0;
                    for (const clang::CXXRecordDecl* candidate : occurrences->second)
                    {
                        if (candidate->getCanonicalDecl() == record->getCanonicalDecl())
                        {
                            break;
                        }
                        ordinal += lambdaStructure(candidate) == shape;
                    }
                }
            }
            // Different declaration shapes do not renumber one another. Identical closures in one
            // owner remain distinct occurrences; their order is deliberately part of that identity.
            // The creation key remains structural, but references must not recursively copy
            // the owner's full signature (which itself contains every sibling closure).
            const std::string shapeKey = identityReference(nlohmann::ordered_json::array({"closure_shape", shape}),
                                                           record->getLocation());
            const std::string key = identityReference(nlohmann::ordered_json::array({"closure", owner, ordinal, shapeKey}),
                                                      record->getLocation());
            return std::format("(lambda {})", key);
        }
        if (const clang::CXXRecordDecl* pattern = record->getInstantiatedFromMemberClass())
        {
            return unnamedName(pattern);
        }
    }
    if (const auto* enumeration = llvm::dyn_cast<clang::EnumDecl>(declaration))
    {
        if (const clang::EnumDecl* pattern = enumeration->getInstantiatedFromMemberEnum())
        {
            return unnamedName(pattern);
        }
    }

    if (const auto* field = llvm::dyn_cast<clang::FieldDecl>(declaration);
        field != nullptr && field->isAnonymousStructOrUnion())
    {
        return "(anonymous field " + unnamedName(field->getType()->getAsRecordDecl()) + ")";
    }
    if (const auto* tag = llvm::dyn_cast<clang::TagDecl>(declaration);
        tag != nullptr && tag->isEmbeddedInDeclarator())
    {
        // TypeLoc identifies the declaration that actually defines this tag. Looking through
        // canonical types would also accept unrelated later uses of an alias to the same tag.
        for (const clang::Decl* sibling : tag->getDeclContext()->decls())
        {
            const auto* named = llvm::dyn_cast<clang::NamedDecl>(sibling);
            if (named == nullptr || named->getDeclName().isEmpty())
            {
                continue;
            }
            const clang::TypeSourceInfo* source = nullptr;
            if (const auto* declarator = llvm::dyn_cast<clang::DeclaratorDecl>(sibling))
            {
                source = declarator->getTypeSourceInfo();
            }
            else if (const auto* alias = llvm::dyn_cast<clang::TypedefNameDecl>(sibling))
            {
                source = alias->getTypeSourceInfo();
            }
            for (clang::TypeLoc location = source != nullptr ? source->getTypeLoc() : clang::TypeLoc();
                 !location.isNull(); location = location.getNextTypeLoc())
            {
                const clang::TagTypeLoc definition = location.getAs<clang::TagTypeLoc>();
                if (!definition.isNull() && definition.isDefinition() &&
                    definition.getDecl()->getCanonicalDecl() == tag->getCanonicalDecl())
                {
                    return std::format("(anonymous {} {})", named->getDeclKindName(), named->getNameAsString());
                }
            }
        }
    }
    const auto* tag = llvm::dyn_cast<clang::TagDecl>(declaration);
    const auto* aggregate = llvm::dyn_cast_or_null<clang::RecordDecl>(tag);
    const auto* enumeration = llvm::dyn_cast_or_null<clang::EnumDecl>(tag);
    if ((aggregate != nullptr && aggregate->isAnonymousStructOrUnion()) ||
        (enumeration != nullptr && !enumeration->isScoped()))
    {
        // Only these declarations inject their members into the enclosing scope. Other unnamed
        // records can share member names and must use their defining declarator or tag ordinal.
        for (const clang::Decl* member : tag->decls())
        {
            const auto* named = llvm::dyn_cast<clang::NamedDecl>(member);
            if (named != nullptr && !named->getDeclName().isEmpty())
            {
                return std::format("(anonymous {} {})", tag->Decl::getDeclKindName(), named->getNameAsString());
            }
        }
    }
    size_t ordinal = 0;
    for (const clang::Decl* sibling : declaration->getDeclContext()->decls())
    {
        if (sibling->getCanonicalDecl() == declaration->getCanonicalDecl())
        {
            break;
        }
        const auto* named = llvm::dyn_cast<clang::NamedDecl>(sibling);
        if (named != nullptr && named->getDeclName().isEmpty() &&
            sibling->getKind() == declaration->getKind() &&
            sibling->getCanonicalDecl() == sibling &&
            (!llvm::isa<clang::FieldDecl>(sibling) || llvm::cast<clang::FieldDecl>(sibling)->isUnnamedBitField()))
        {
            ++ordinal;
        }
    }
    return std::format("(anonymous {} {})", declaration->getDeclKindName(), ordinal);
}

const clang::FunctionTemplateDecl* Describer::describedTemplateOf(const clang::FunctionDecl* function)
{
    while (function != nullptr)
    {
        if (const clang::FunctionTemplateDecl* declared = function->getDescribedFunctionTemplate())
        {
            return declared;
        }

        const auto* constructor = llvm::dyn_cast<clang::CXXConstructorDecl>(function);

        if (constructor == nullptr || !constructor->isInheritingConstructor())
        {
            return nullptr;
        }

        function = constructor->getInheritedConstructor().getConstructor();
    }

    return nullptr;
}

std::string Describer::templateParameterKeyOf(const clang::TemplateParameterList* parameters, bool forIdentity)
{
    const clang::PrintingPolicy& policy = forIdentity ? *_identityPolicy : *_policy;
    std::string key = "<";
    for (const clang::NamedDecl* parameter : *parameters)
    {
        if (key.size() > 1)
        {
            key += ", ";
        }
        if (const auto* value = llvm::dyn_cast<clang::NonTypeTemplateParmDecl>(parameter))
        {
            key += "value:" + (forIdentity ? typeIdentity(value->getType())
                                            : value->getType().getCanonicalType().getAsString(policy));
        }
        else if (const auto* nested = llvm::dyn_cast<clang::TemplateTemplateParmDecl>(parameter))
        {
            key += "template" + templateParameterKeyOf(nested->getTemplateParameters(), forIdentity);

            // Constraints on a template-template parameter belong to that nested signature, not the function's.
            llvm::SmallVector<clang::AssociatedConstraint, 2> constraints;
            nested->getTemplateParameters()->getAssociatedConstraints(constraints);

            for (const clang::AssociatedConstraint& constraint : constraints)
            {
                std::string expression;
                llvm::raw_string_ostream stream(expression);
                constraint.ConstraintExpr->printPretty(stream, nullptr, policy);
                stream.flush();
                key += " requires " + (forIdentity ? expressionIdentity(constraint.ConstraintExpr) : expression);
            }
        }
        else
        {
            key += "type";
        }
        if (parameter->isParameterPack())
        {
            key += "...";
        }
    }
    return key + ">";
}

std::string Describer::signatureKeyOf(const clang::FunctionDecl* function, bool forIdentity) {
    if (forIdentity)
    {
        const clang::FunctionTemplateDecl* primary = function->getPrimaryTemplate();
        const clang::TemplateArgumentList* arguments = function->getTemplateSpecializationArgs();
        if (primary != nullptr && arguments != nullptr)
        {
            // A specialization is the primary declaration plus its arguments. Completed types
            // can hide SFINAE distinctions or contain a closure whose owner is this same function.
            return signatureKeyOf(primary->getTemplatedDecl(), true) + " [specialization " +
                   templateArgumentsIdentity(arguments->asArray()) + "]";
        }
    }
    const clang::PrintingPolicy& policy = forIdentity ? *_identityPolicy : *_policy;
    std::string key = functionNameOf(function);
    if (forIdentity)
    {
        if (const auto* conversion = llvm::dyn_cast<clang::CXXConversionDecl>(function))
        {
            // The declared name retains a placeholder conversion target even after deduction.
            // Using the completed return type would make a returned closure depend on itself.
            key = "operator " + typeIdentity(conversion->getDeclName().getCXXNameType());
        }
    }

    if (const clang::FunctionTemplateDecl* described = describedTemplateOf(function)) {
        key += templateParameterKeyOf(described->getTemplateParameters(), forIdentity);
    } else if (const clang::TemplateArgumentList* arguments = function->getTemplateSpecializationArgs()) {
        if (forIdentity)
        {
            key += templateArgumentsIdentity(arguments->asArray());
        }
        else
        {
            std::string printed;
            llvm::raw_string_ostream stream(printed);
            clang::printTemplateArgumentList(stream, arguments->asArray(), policy);
            stream.flush();
            key += printed;
        }
    }

    std::string parameters;

    for (const clang::ParmVarDecl* parameter : function->parameters()) {
        if (!parameters.empty()) {
            parameters += ", ";
        }

        parameters += forIdentity ? typeIdentity(_context->getSignatureParameterType(parameter->getType()))
                                  : parameter->getType().getAsString(policy);
    }

    if (function->isVariadic() && parameters.empty()) {
        parameters = "...";
    } else if (function->isVariadic()) {
        parameters += ", ...";
    }

    key += "(" + parameters + ")";

    if (const auto* method = llvm::dyn_cast<clang::CXXMethodDecl>(function)) {
        if (method->isConst()) {
            key += " const";
        }

        if (method->isVolatile()) {
            key += " volatile";
        }

        if (method->getRefQualifier() == clang::RQ_LValue) {
            key += " &";
        } else if (method->getRefQualifier() == clang::RQ_RValue) {
            key += " &&";
        }
    }

    // A function template's return type participates in its signature, including return-type SFINAE overloads.
    if (describedTemplateOf(function) != nullptr || function->getPrimaryTemplate() != nullptr)
    {
        key += " -> " + (forIdentity ? typeIdentity(function->getReturnType())
                                      : function->getReturnType().getAsString(policy));
    }

    for (const std::string& expression : constraintExpressionsOf(function, forIdentity))
    {
        key += " requires " + expression;
    }

    return key;
}

std::vector<std::string> Describer::constraintExpressionsOf(const clang::FunctionDecl* function, bool forIdentity)
{
    const clang::PrintingPolicy& policy = forIdentity ? *_identityPolicy : *_policy;
    llvm::SmallVector<clang::AssociatedConstraint, 4> constraints;
    const clang::FunctionTemplateDecl* functionTemplate = describedTemplateOf(function);

    if (functionTemplate == nullptr)
    {
        functionTemplate = function->getPrimaryTemplate();
    }

    if (functionTemplate != nullptr)
    {
        functionTemplate->getAssociatedConstraints(constraints);
    }
    else
    {
        function->getAssociatedConstraints(constraints);
    }

    std::vector<std::string> expressions;

    for (const clang::AssociatedConstraint& constraint : constraints)
    {
        std::string expression;
        llvm::raw_string_ostream stream(expression);
        constraint.ConstraintExpr->printPretty(stream, nullptr, policy);
        stream.flush();
        expressions.push_back(forIdentity ? expressionIdentity(constraint.ConstraintExpr) : std::move(expression));
    }

    return expressions;
}

std::string Describer::printType(clang::QualType type) {
    return type.getAsString(*_policy);
}

std::string Describer::displayText(std::string_view text, clang::SourceLocation location)
{
    if (text.empty())
    {
        return {};
    }
    const auto* current = reinterpret_cast<const llvm::UTF8*>(text.data());
    const auto* end = current + text.size();
    std::string result;
    bool escaped = false;
    while (current != end)
    {
        const llvm::UTF8* begin = current;
        const bool valid = llvm::isLegalUTF8String(&current, end);
        result.append(reinterpret_cast<const char*>(begin), static_cast<size_t>(current - begin));
        if (valid)
        {
            break;
        }
        result += std::format("\\x{:02X}", static_cast<unsigned>(*current++));
        escaped = true;
    }
    if (escaped)
    {
        diagnose("note", "non-UTF-8 source bytes are displayed as hexadecimal byte escapes; no source encoding was inferred",
                 location);
    }
    return result;
}

Describer::SemanticFacts& Describer::semanticFacts(const clang::Decl* declaration)
{
    SemanticFacts& facts = _semanticFacts[declaration->getCanonicalDecl()];
    if (!facts.captured)
    {
        facts.captured = true;
        facts.invalid = declaration->isInvalidDecl();
        if (const auto* tag = llvm::dyn_cast<clang::TagDecl>(declaration))
        {
            facts.definition = tag->getDefinition();
        }
        if (const auto* function = llvm::dyn_cast<clang::FunctionDecl>(declaration))
        {
            facts.deleted = function->isDeleted();
            facts.constexprValue = function->isConstexpr();
            if (const auto* method = llvm::dyn_cast<clang::CXXMethodDecl>(function))
            {
                facts.trivial = method->isTrivial();
            }
            facts.prototype = function->getType()->getAs<clang::FunctionProtoType>();
            const auto* friendOwner = llvm::dyn_cast<clang::CXXRecordDecl>(function->getLexicalDeclContext());
            facts.dependent = function->isDependentContext() || function->getType()->isDependentType() ||
                              describedTemplateOf(function) != nullptr ||
                              (function->getFriendObjectKind() != clang::Decl::FOK_None && friendOwner != nullptr &&
                               friendOwner->isDependentContext());
            if (facts.prototype != nullptr && facts.prototype->getNoexceptExpr() != nullptr &&
                facts.prototype->getNoexceptExpr()->containsErrors())
            {
                // Recovery expressions carry dependence flags too. They are failed facts, not a
                // dependent template that can safely bypass optional exception completion.
                facts.exception = FactState::Unavailable;
                facts.noexceptValue = {{"kind", "uninstantiated"}, {"nothrow", nullptr}, {"expression", nullptr}};
            }
            // An optional query can materialize and recover a nested specialization before its
            // declaration is discovered. A computed pattern cannot legitimately lose its expression.
            if (const clang::FunctionDecl* pattern = function->getTemplateInstantiationPattern(false);
                pattern != nullptr && pattern->getCanonicalDecl() != function->getCanonicalDecl())
            {
                const auto original = _semanticFacts.find(pattern->getCanonicalDecl());
                const clang::FunctionProtoType* prototype = original != _semanticFacts.end()
                    ? original->second.prototype : pattern->getType()->getAs<clang::FunctionProtoType>();
                if (prototype != nullptr && clang::isComputedNoexcept(prototype->getExceptionSpecType()) &&
                    facts.prototype != nullptr &&
                    !clang::isUnresolvedExceptionSpec(facts.prototype->getExceptionSpecType()) &&
                    facts.prototype->getNoexceptExpr() == nullptr)
                {
                    facts.exception = FactState::Unavailable;
                    facts.noexceptValue = {{"kind", "uninstantiated"}, {"nothrow", nullptr}, {"expression", nullptr}};
                }
            }
        }
    }
    return facts;
}

void Describer::exceptionUnavailable(const clang::FunctionDecl* function)
{
    SemanticFacts& facts = semanticFacts(function);
    const bool changed = facts.exception != FactState::Unavailable;
    facts.exception = FactState::Unavailable;
    facts.noexceptValue = {{"kind", "uninstantiated"}, {"nothrow", nullptr}, {"expression", nullptr}};
    if (const auto* owner = llvm::dyn_cast<clang::CXXRecordDecl>(function->getDeclContext()))
    {
        SemanticFacts& parent = semanticFacts(owner);
        if (changed)
        {
            parent.specialMembers = nullptr;
            ++parent.specialMemberRevision;
        }
    }
    if (changed)
    {
        factsChanged(function, true);
    }
}

void Describer::exceptionDependency(const clang::Decl* declaration)
{
    if (_exceptionQuery == nullptr || declaration == nullptr)
    {
        return;
    }
    declaration = declaration->getCanonicalDecl();
    if (declaration == _exceptionQuery->getCanonicalDecl())
    {
        return;
    }
    if (const auto* method = llvm::dyn_cast<clang::CXXMethodDecl>(_exceptionQuery);
        method != nullptr && method->isTrivial() && declaration == method->getParent()->getCanonicalDecl())
    {
        // Reading its own class to declare a trivial operation does not make it depend on every
        // other overload in that class. Triviality is a compiler fact, not an inferred body shape.
        return;
    }
    auto& dependencies = semanticFacts(_exceptionQuery).exceptionDependencies;
    if (std::find(dependencies.begin(), dependencies.end(), declaration) == dependencies.end())
    {
        dependencies.push_back(declaration);
    }
}

void Describer::refreshCompilerFacts()
{
    std::vector<const clang::Decl*> changed;
    for (auto& [declaration, facts] : _semanticFacts)
    {
        const auto* tag = llvm::dyn_cast<clang::TagDecl>(declaration);
        const clang::Decl* definition = tag != nullptr ? tag->getDefinition() : nullptr;
        const bool invalid = declaration->isInvalidDecl() || (definition != nullptr && definition->isInvalidDecl());
        if (facts.definition != definition || facts.invalid != invalid)
        {
            facts.definition = definition;
            facts.invalid = invalid;
            if (invalid)
            {
                facts.completion = FactState::Unavailable;
            }
            changed.push_back(declaration);
        }
    }
    for (const clang::Decl* declaration : changed)
    {
        ensureDeclarationFacts(declaration);
        factsChanged(declaration, true);
    }
    invalidateRecoveredFacts();
}

void Describer::invalidateRecoveredFacts()
{
    std::vector<const clang::FunctionDecl*> failed;
    for (auto& [declaration, facts] : _semanticFacts)
    {
        const auto* function = llvm::dyn_cast<clang::FunctionDecl>(declaration);
        if (function != nullptr && facts.exception == FactState::Unavailable)
        {
            failed.push_back(function);
        }
        if (function == nullptr || facts.prototype == nullptr || facts.exception == FactState::Unavailable ||
            !clang::isUnresolvedExceptionSpec(facts.prototype->getExceptionSpecType()))
        {
            continue;
        }
        const auto* prototype = function->getMostRecentDecl()->getType()->getAs<clang::FunctionProtoType>();
        if (prototype == nullptr || prototype == facts.prototype)
        {
            continue;
        }
        const clang::Expr* expression = prototype->getNoexceptExpr();
        const clang::FunctionProtoType* origin = facts.prototype;
        if (const clang::FunctionDecl* pattern = origin->getExceptionSpecTemplate())
        {
            const auto original = _semanticFacts.find(pattern->getCanonicalDecl());
            origin = original != _semanticFacts.end() ? original->second.prototype
                : pattern->getType()->getAs<clang::FunctionProtoType>();
        }
        if (!clang::isUnresolvedExceptionSpec(prototype->getExceptionSpecType()) &&
            ((origin != nullptr && clang::isComputedNoexcept(origin->getExceptionSpecType()) && expression == nullptr) ||
             (expression != nullptr && expression->containsErrors())))
        {
            failed.push_back(function);
        }
    }
    for (const clang::FunctionDecl* function : failed)
    {
        exceptionUnavailable(function);
    }
    bool changed;
    do
    {
        failed.clear();
        for (auto& [declaration, facts] : _semanticFacts)
        {
            const auto* function = llvm::dyn_cast<clang::FunctionDecl>(declaration);
            if (function == nullptr || facts.exception == FactState::Unavailable)
            {
                continue;
            }
            const bool unavailable = std::any_of(facts.exceptionDependencies.begin(), facts.exceptionDependencies.end(),
                [this](const clang::Decl* dependency)
                {
                    const auto found = _semanticFacts.find(dependency->getCanonicalDecl());
                    return dependency->isInvalidDecl() || (found != _semanticFacts.end() &&
                        (found->second.exception == FactState::Unavailable ||
                         found->second.completion == FactState::Unavailable));
                });
            if (unavailable)
            {
                failed.push_back(function);
            }
        }
        changed = !failed.empty();
        for (const clang::FunctionDecl* function : failed)
        {
            exceptionUnavailable(function);
        }
    } while (changed);
}

void Describer::finalizeMemberFacts(const clang::CXXRecordDecl* record, FactState state)
{
    for (const clang::CXXMethodDecl* method : record->methods())
    {
        if (!method->isImplicit() && !method->isDefaulted())
        {
            continue;
        }
        SemanticFacts& member = semanticFacts(method);
        if (member.completion == FactState::Unavailable)
        {
            continue;
        }
        member.completion = state;
        if (state == FactState::Unavailable)
        {
            member.deleted = nullptr;
            member.constexprValue = nullptr;
            member.trivial = nullptr;
            member.exception = FactState::Unavailable;
            member.noexceptValue = {{"kind", "uninstantiated"}, {"nothrow", nullptr}, {"expression", nullptr}};
        }
        else
        {
            member.deleted = method->isDeleted();
            member.constexprValue = method->isConstexpr();
            member.trivial = method->isTrivial();
        }
    }
}

void Describer::complete(const clang::CXXRecordDecl* record)
{
    const clang::CXXRecordDecl* definition = record->getDefinition();

    if (definition == nullptr || _sema == nullptr || definition->isDependentContext() || definition->isInvalidDecl() ||
        !definition->isCompleteDefinition()) {
        return;
    }

    SemanticFacts& facts = semanticFacts(definition);
    if (facts.completion != FactState::Unrequested)
    {
        return;
    }
    facts.completion = FactState::Complete;
    for (const clang::CXXMethodDecl* method : definition->methods())
    {
        semanticFacts(method);
    }
    const CompletionDiagnostics errors(*this, completionKey("implicit_members", definition));
    if (errors.available())
    {
        _sema->ForceDeclarationOfImplicitMembers(const_cast<clang::CXXRecordDecl*>(definition));
    }
    if (errors.hasErrorOccurred())
    {
        facts.completion = FactState::Unavailable;
    }
    finalizeMemberFacts(definition, facts.completion);
    factsChanged(record);
}

void Describer::completeDefaultArgument(const clang::FunctionDecl* function, const clang::ParmVarDecl* parameter)
{
    SemanticFacts& facts = semanticFacts(parameter);
    if (facts.defaultArgument != FactState::Unrequested || !parameter->hasDefaultArg())
    {
        return;
    }
    facts.defaultArgument = FactState::Complete;
    if (!parameter->hasUninstantiatedDefaultArg() || _sema == nullptr)
    {
        return;
    }
    const CompletionDiagnostics errors(*this, completionKey("default_argument", parameter));
    const bool failed = !errors.available() || _sema->InstantiateDefaultArgument(parameter->getLocation(),
        const_cast<clang::FunctionDecl*>(function), const_cast<clang::ParmVarDecl*>(parameter));
    if (errors.hasErrorOccurred(failed || parameter->hasUninstantiatedDefaultArg() ||
        parameter->getDefaultArg() == nullptr || parameter->getDefaultArg()->containsErrors()))
    {
        facts.defaultArgument = FactState::Unavailable;
        return;
    }
    // Substitution can introduce closures and local declarations. Capture their lexical ownership
    // before constant projection or type traversal can publish an identity for them.
    indexDeclarationFacts(parameter);
}

const clang::Expr* Describer::completeDefaultInitializer(const clang::FieldDecl* field)
{
    if (!field->hasInClassInitializer() || field->getParent()->isDependentContext() || _sema == nullptr)
    {
        return nullptr;
    }
    SemanticFacts& facts = semanticFacts(field);
    if (facts.defaultInitializer != FactState::Unrequested)
    {
        return facts.initializer;
    }
    const CompletionDiagnostics errors(*this, completionKey("default_initializer", field));
    const clang::ExprResult initializer = errors.available()
        ? _sema->BuildCXXDefaultInitExpr(field->getLocation(), const_cast<clang::FieldDecl*>(field))
        : clang::ExprResult();
    if (errors.hasErrorOccurred(initializer.isInvalid() || initializer.get() == nullptr))
    {
        facts.defaultInitializer = FactState::Unavailable;
        return nullptr;
    }
    facts.defaultInitializer = FactState::Complete;
    facts.initializer = initializer.get();
    indexDeclarationFacts(field);
    return facts.initializer;
}

bool Describer::exceptionDependenciesAvailable(const clang::FunctionDecl* function)
{
    const auto defaultKind = _sema->getDefaultedFunctionKind(function);
    if (defaultKind.isComparison())
    {
        if (function->isDeleted())
        {
            return true;
        }
        const CompletionDiagnostics errors(*this, completionKey("defaulted_comparison", function));
        if (!errors.available())
        {
            return false;
        }
        if (!function->doesThisDeclarationHaveABody())
        {
            _sema->DefineDefaultedComparison(function->getLocation(), const_cast<clang::FunctionDecl*>(function),
                defaultKind.asComparison());
        }
        // Sema's synthesized body contains the actual selected operators, including rewritten
        // comparisons and conversions. Do not reconstruct those overload rules in the reflector.
        return !errors.hasErrorOccurred(!function->hasBody()) && function->hasBody() &&
               expressionExceptionsAvailable(function->getBody());
    }
    if (!defaultKind.isSpecialMember())
    {
        return true;
    }
    const auto* method = llvm::cast<clang::CXXMethodDecl>(function);
    const clang::CXXSpecialMemberKind kind = defaultKind.asSpecialMember();
    const bool assignment = kind == clang::CXXSpecialMemberKind::CopyAssignment ||
                            kind == clang::CXXSpecialMemberKind::MoveAssignment;
    const bool argument = method->getNumParams() != 0;
    const clang::QualType argumentType = argument ? method->getParamDecl(0)->getType().getNonReferenceType()
                                                  : clang::QualType();
    const auto checkType = [&](clang::QualType type, bool mutableField)
    {
        type = _context->getBaseElementType(type);
        const auto* record = type->getAsCXXRecordDecl();
        if (record == nullptr)
        {
            return true;
        }
        const bool constArgument = argument && ((argumentType.isConstQualified() && !mutableField) ||
                                               type.isConstQualified());
        const bool volatileArgument = argument && (argumentType.isVolatileQualified() || type.isVolatileQualified());
        const CompletionDiagnostics errors(*this, completionKey("exception_member_lookup", record,
            std::format("{}|{}|{}|{}|{}", static_cast<int>(kind), constArgument, volatileArgument,
                        assignment && type.isConstQualified(), assignment && type.isVolatileQualified())));
        if (!errors.available())
        {
            return false;
        }
        const auto selected = _sema->LookupSpecialMember(const_cast<clang::CXXRecordDecl*>(record), kind,
            constArgument, volatileArgument, false, assignment && type.isConstQualified(),
            assignment && type.isVolatileQualified());
        if (errors.hasErrorOccurred())
        {
            return false;
        }
        const clang::CXXMethodDecl* dependency = selected.getMethod();
        if (dependency == nullptr)
        {
            // Absence/deletion is an overload fact. The compiler remains responsible for deciding
            // whether it deletes the containing member; do not invent an exception dependency.
            return true;
        }
        resolvedPrototype(dependency);
        return semanticFacts(dependency).exception != FactState::Unavailable;
    };

    const clang::CXXRecordDecl* owner = method->getParent();
    for (const clang::CXXBaseSpecifier& base : owner->bases())
    {
        if (!checkType(base.getType(), false))
        {
            return false;
        }
    }
    for (const clang::CXXBaseSpecifier& base : owner->vbases())
    {
        if (!checkType(base.getType(), false))
        {
            return false;
        }
    }
    for (const clang::FieldDecl* field : owner->fields())
    {
        if (field->isInvalidDecl() || field->isUnnamedBitField())
        {
            continue;
        }
        if (kind == clang::CXXSpecialMemberKind::DefaultConstructor && field->hasInClassInitializer())
        {
            const clang::Expr* initializer = completeDefaultInitializer(field);
            if (initializer == nullptr || !expressionExceptionsAvailable(initializer))
            {
                return false;
            }
            continue;
        }
        if (!checkType(field->getType(), field->isMutable()))
        {
            return false;
        }
    }
    return true;
}

bool Describer::expressionExceptionsAvailable(const clang::Stmt* statement)
{
    class Dependencies final : public clang::ConstEvaluatedExprVisitor<Dependencies>
    {
    public:
        explicit Dependencies(Describer& describer)
            : clang::ConstEvaluatedExprVisitor<Dependencies>(*describer._context), _describer(describer)
        {
        }

        void VisitCallExpr(const clang::CallExpr* expression)
        {
            if (!expression->isUnevaluatedBuiltinCall(Context))
            {
                check(expression->getDirectCallee());
                VisitExpr(expression);
            }
        }

        void VisitCXXConstructExpr(const clang::CXXConstructExpr* expression)
        {
            check(expression->getConstructor());
            VisitExpr(expression);
        }

        void VisitCXXBindTemporaryExpr(const clang::CXXBindTemporaryExpr* expression)
        {
            check(expression->getTemporary()->getDestructor());
            VisitExpr(expression);
        }

        void VisitCXXDefaultInitExpr(const clang::CXXDefaultInitExpr* expression)
        {
            Visit(expression->getExpr());
        }

        void VisitCXXDefaultArgExpr(const clang::CXXDefaultArgExpr* expression)
        {
            Visit(expression->getExpr());
        }

        void VisitCXXNoexceptExpr(const clang::CXXNoexceptExpr* expression)
        {
            // Its operand is not evaluated, but its exception availability determines this value.
            Visit(expression->getOperand());
        }

        void VisitDeclRefExpr(const clang::DeclRefExpr* expression)
        {
            checkDeclaration(expression->getDecl());
        }

        void VisitMemberExpr(const clang::MemberExpr* expression)
        {
            checkDeclaration(expression->getMemberDecl());
            Visit(expression->getBase());
        }

        [[nodiscard]] bool available() const
        {
            return _available;
        }

    private:
        void checkDeclaration(const clang::Decl* declaration)
        {
            while (declaration != nullptr)
            {
                if (declaration->isInvalidDecl())
                {
                    _available = false;
                    return;
                }
                const clang::DeclContext* context = declaration->getDeclContext();
                declaration = context != nullptr ? clang::Decl::castFromDeclContext(context) : nullptr;
            }
        }

        void check(const clang::FunctionDecl* function)
        {
            if (function != nullptr)
            {
                _describer.resolvedPrototype(function);
                _available &= _describer.semanticFacts(function).exception != FactState::Unavailable;
            }
        }

        Describer& _describer;
        bool _available = true;
    } dependencies(*this);
    const auto* expression = llvm::dyn_cast_or_null<clang::Expr>(statement);
    if (statement == nullptr || (expression != nullptr && expression->containsErrors()))
    {
        return false;
    }
    dependencies.Visit(statement);
    return dependencies.available();
}

const clang::FunctionProtoType* Describer::resolvedPrototype(const clang::FunctionDecl* function)
{
    function = function->getCanonicalDecl();
    exceptionDependency(function);
    SemanticFacts& facts = semanticFacts(function);
    if (facts.exception != FactState::Unrequested)
    {
        return facts.prototype;
    }
    const clang::FunctionProtoType* prototype = facts.prototype;
    facts.exception = FactState::Complete;
    facts.noexceptValue = noexceptOf(prototype);
    if (prototype == nullptr || _sema == nullptr || facts.dependent)
    {
        return prototype;
    }
    if (_completionState != nullptr &&
        _completionState->unavailable.contains(completionKey("exception_specification", function)))
    {
        exceptionUnavailable(function);
        return prototype;
    }
    const llvm::SaveAndRestore query(_exceptionQuery, function);
    if ((function->isImplicit() || function->isDefaulted()) &&
        function->getExceptionSpecSourceRange().isInvalid() &&
        !exceptionDependenciesAvailable(function))
    {
        exceptionUnavailable(function);
        return prototype;
    }
    if (!clang::isUnresolvedExceptionSpec(prototype->getExceptionSpecType()))
    {
        if (const clang::Expr* expression = prototype->getNoexceptExpr();
            expression != nullptr && !expressionExceptionsAvailable(expression))
        {
            exceptionUnavailable(function);
        }
        return prototype;
    }
    // Completion can instantiate arbitrary user code. Keep the original unresolved prototype
    // when that optional query fails; Clang may replace the function's type during recovery.
    const clang::FunctionProtoType* origin = prototype;
    if (const clang::FunctionDecl* pattern = prototype->getExceptionSpecTemplate())
    {
        origin = semanticFacts(pattern).prototype;
    }
    const CompletionDiagnostics errors(*this, completionKey("exception_specification", function));
    const clang::FunctionProtoType* resolved = errors.available()
        ? _sema->ResolveExceptionSpec(function->getLocation(), prototype) : nullptr;
    // A cached invalid instantiation can recover without emitting another diagnostic. A completed
    // computed exception specification must still contain its expression and a resolved outcome;
    // losing that specification is recovery, not evidence that the function can throw.
    const clang::Expr* expression = resolved != nullptr ? resolved->getNoexceptExpr() : nullptr;
    const bool computed = origin != nullptr && clang::isComputedNoexcept(origin->getExceptionSpecType());
    const bool resolvedState = resolved != nullptr &&
        !clang::isUnresolvedExceptionSpec(resolved->getExceptionSpecType()) &&
        resolved->getExceptionSpecType() != clang::EST_Unparsed &&
        resolved->getExceptionSpecType() != clang::EST_DependentNoexcept &&
        (!computed || expression != nullptr);
    const bool failed = errors.hasErrorOccurred(!resolvedState);
    invalidateRecoveredFacts();
    if (failed || facts.exception == FactState::Unavailable ||
        (computed && expression != nullptr && !expressionExceptionsAvailable(expression)))
    {
        exceptionUnavailable(function);
        return prototype;
    }
    facts.prototype = resolved;
    facts.noexceptValue = noexceptOf(resolved);
    return resolved;
}

void Describer::diagnose(const std::string& severity, const std::string& message, clang::SourceLocation location) {
    nlohmann::ordered_json where = locationOf(location);
    const std::string key = std::format("{}|{}|{}", severity, message, where.dump());

    if (!_diagnosticKeys.insert(key).second) {
        return;
    }

    if (severity == "error") {
        _failed = true;
    }

    nlohmann::ordered_json diagnostic;
    diagnostic["severity"] = severity;
    diagnostic["message"] = message;
    diagnostic["location"] = std::move(where);
    _diagnostics.push_back(std::move(diagnostic));
}

}  // namespace Volary::Core::Reflect
