/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file ReflectAction.h
 * @brief Clang frontend action and AST consumer that describe the parsed translation unit
 *
 * ReflectAction is handed to clang::tooling::runToolOnCodeWithArgs; its consumer runs the Describer on the parsed
 * translation unit and stores the outcome in a caller-owned result.
 */

#pragma once

#include <clang/Frontend/FrontendAction.h>
#include <clang/AST/ASTMutationListener.h>
#include <clang/Sema/SemaConsumer.h>
#include <llvm/ADT/StringRef.h>

#include <memory>

#include "Describer.h"

namespace clang
{
class HeaderSearch;
}  // namespace clang

namespace Volary::Core::Reflect
{

/**
 * @brief Describes the translation unit once it is parsed
 *
 * A parse with errors skips description; Clang has already printed the diagnostics. Otherwise the Describer runs
 * with the parse's Sema and stores its outcome before collecting header dependencies. The consumer borrows its
 * result storage, header search and Sema; it does not own the compiler state.
 *
 * @note HandleTranslationUnit catches and logs exceptions. The result keeps its initial state until describe()
 * returns; dependency collection follows assignment of that result. Callers must inspect the parse outcome and
 * DescribeResult::status before consuming the description.
 *
 * @code
 * DescribeResult description;
 * auto consumer = std::make_unique<ReflectConsumer>(&description, config, &headerSearch);
 * @endcode
 */
class ReflectConsumer : public clang::SemaConsumer, public clang::ASTMutationListener
{
public:
    /**
     * @brief Creates a consumer writing into @p description
     *
     * @param description Non-null result storage, normally initialized to NotRun; must outlive the consumer
     * @param describerConfig Selection and paths of the description
     * @param headerSearch Header search of the parse (must outlive the consumer)
     */
    ReflectConsumer(DescribeResult* description, Describer::Config describerConfig,
                    const clang::HeaderSearch* headerSearch, Describer::CompletionState* completion = nullptr);

    /**
     * @brief Borrows the Sema that builds the AST
     *
     * @param sema Sema of the parse, valid until Clang calls ForgetSema()
     */
    void InitializeSema(clang::Sema& sema) override;

    /**
     * @brief Clears the borrowed Sema pointer when Clang ends its lifetime
     */
    void ForgetSema() override;

    /** @brief Observes compiler-created closures throughout parsing and optional completion. */
    clang::ASTMutationListener* GetASTMutationListener() override;

    /** @brief Records a completed closure's creation context before later references are traversed. */
    void CompletedTagDefinition(const clang::TagDecl* declaration) override;

    /**
     * @brief Describes the parsed translation unit
     *
     * @param context AST of the parsed translation unit
     * @note Parse errors leave the result untouched. Description diagnostics are returned in the result;
     * unexpected exceptions are caught and logged.
     */
    void HandleTranslationUnit(clang::ASTContext& context) override;

private:
    DescribeResult* _description;              ///< Receives the Describer's outcome (not owned)
    Describer::Config _describerConfig;        ///< Selection and paths of the description
    const clang::HeaderSearch* _headerSearch;  ///< Header search of the parse (not owned)
    clang::Sema* _sema = nullptr;              ///< Sema of the parse while it exists (not owned)
    std::unique_ptr<Describer> _describer;     ///< Captures creation facts from parsing through description
    Describer::CompletionState* _completion; ///< Failed request dispositions owned by the extraction call
};

/**
 * @brief Frontend action that installs a ReflectConsumer
 *
 * @code
 * DescribeResult description;
 * bool ran = clang::tooling::runToolOnCodeWithArgs(
 *     std::make_unique<ReflectAction>(&description, config), unit, arguments);
 * @endcode
 */
class ReflectAction : public clang::ASTFrontendAction
{
public:
    /**
     * @brief Creates an action writing into @p description
     *
     * @param description Non-null result storage that must outlive the action and its consumer
     * @param describerConfig Selection and paths of the description
     */
    ReflectAction(DescribeResult* description, Describer::Config describerConfig,
                  Describer::CompletionState* completion = nullptr);

    /** @brief Preserves compiler diagnostics while reporting identical retry messages only once. */
    bool BeginInvocation(clang::CompilerInstance& instance) override;

    /**
     * @brief Creates the consumer for the translation unit
     *
     * @param instance Compiler instance running the action
     * @param inFile Name of the parsed file; unused because the consumer describes the whole translation unit
     * @return A consumer owned by Clang, or nullptr after logging a construction failure
     */
    std::unique_ptr<clang::ASTConsumer> CreateASTConsumer(clang::CompilerInstance& instance,
                                                          llvm::StringRef inFile) override;

private:
    class Diagnostics;
    DescribeResult* _description;        ///< Receives the Describer's outcome (not owned)
    Describer::Config _describerConfig;  ///< Selection and paths of the description
    Describer::CompletionState* _completion; ///< Failed request dispositions owned by the extraction call
};

}  // namespace Volary::Core::Reflect
