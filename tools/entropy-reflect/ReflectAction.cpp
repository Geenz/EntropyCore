/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file ReflectAction.cpp
 * @brief Connects Clang's frontend lifecycle to description and header dependency collection
 */

#include "ReflectAction.h"

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/Basic/Diagnostic.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Sema/Sema.h>
#include <llvm/ADT/SmallString.h>

#include <exception>
#include <format>
#include <string>
#include <utility>

#include "Logging/Logger.h"

namespace Volary::Core::Reflect
{

/** @brief Forwards distinct compiler messages without retaining source-manager data between attempts. */
class ReflectAction::Diagnostics final : public clang::DiagnosticConsumer
{
public:
    Diagnostics(clang::DiagnosticConsumer* client, std::unique_ptr<clang::DiagnosticConsumer> owned,
                std::unordered_set<std::string>& reported)
        : _client(client), _owned(std::move(owned)), _reported(reported), _previouslyReported(reported)
    {
    }

    void BeginSourceFile(const clang::LangOptions& options, const clang::Preprocessor* preprocessor) override
    {
        _client->BeginSourceFile(options, preprocessor);
    }

    void EndSourceFile() override
    {
        _client->EndSourceFile();
    }

    bool IncludeInDiagnosticCounts() const override
    {
        return _client->IncludeInDiagnosticCounts();
    }

    void HandleDiagnostic(clang::DiagnosticsEngine::Level level, const clang::Diagnostic& diagnostic) override
    {
        llvm::SmallString<256> message;
        diagnostic.FormatDiagnostic(message);
        clang::PresumedLoc location;
        if (diagnostic.hasSourceManager() && diagnostic.getLocation().isValid())
        {
            location = diagnostic.getSourceManager().getPresumedLoc(diagnostic.getLocation());
        }
        const std::string file = location.isValid() ? location.getFilename() : "";
        // Compiler diagnostics may quote bytes from a non-UTF-8 input. This private key
        // retains those bytes without imposing the reflection product's JSON text encoding.
        std::string key = std::format("{}|{}|{}:{}|{}|{}|{}:", static_cast<int>(level), diagnostic.getID(),
            file.size(), file, location.isValid() ? location.getLine() : 0,
            location.isValid() ? location.getColumn() : 0, message.size());
        key.append(message.data(), message.size());
        _reported.insert(key);
        if (!_previouslyReported.contains(key))
        {
            clang::DiagnosticConsumer::HandleDiagnostic(level, diagnostic);
            _client->HandleDiagnostic(level, diagnostic);
        }
    }

private:
    clang::DiagnosticConsumer* _client; ///< Original renderer; owned only when the compiler owned it
    std::unique_ptr<clang::DiagnosticConsumer> _owned;
    std::unordered_set<std::string>& _reported; ///< Owning message keys retained by the extraction call
    const std::unordered_set<std::string> _previouslyReported; ///< Prior attempts only; notes in this attempt retain their groups
};

ReflectConsumer::ReflectConsumer(DescribeResult* description, Describer::Config describerConfig,
                                 const clang::HeaderSearch* headerSearch, Describer::CompletionState* completion)
    : _description(description), _describerConfig(std::move(describerConfig)), _headerSearch(headerSearch),
      _completion(completion) {}

void ReflectConsumer::InitializeSema(clang::Sema& sema) {
    _sema = &sema;
    _describer = std::make_unique<Describer>(&sema.getASTContext(), &sema, _headerSearch, std::move(_describerConfig));
    _describer->_completionState = _completion;
}

void ReflectConsumer::ForgetSema() {
    _describer.reset();
    _sema = nullptr;
}

clang::ASTMutationListener* ReflectConsumer::GetASTMutationListener()
{
    return this;
}

void ReflectConsumer::CompletedTagDefinition(const clang::TagDecl* declaration)
{
    if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(declaration);
        _describer != nullptr && record != nullptr && record->isLambda())
    {
        _describer->captureLambda(record);
    }
}

void ReflectConsumer::HandleTranslationUnit(clang::ASTContext& context) {
    try {
        if (context.getDiagnostics().hasErrorOccurred()) {
            return;
        }

        *_description = _describer->describe();

        const clang::SourceManager& sources = context.getSourceManager();
        const auto mainFile = sources.getFileEntryRefForID(sources.getMainFileID());
        for (auto file = sources.fileinfo_begin(); file != sources.fileinfo_end(); ++file) {
            if (!mainFile || file->first != *mainFile) {
                _description->dependencies.emplace_back(std::filesystem::u8path(file->first.getName().str()));
            }
        }
    } catch (const Describer::RetryCompletion&) {
        // The failed attempt owns no publishable product. Its AST is destroyed before the driver retries.
        _describer->rememberFailedCompletions();
    } catch (const std::exception& exception) {
        ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("internal error while describing: {}", exception.what()));
    } catch (...) {
        ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::string("internal error while describing: unknown exception"));
    }
}

ReflectAction::ReflectAction(DescribeResult* description, Describer::Config describerConfig,
                             Describer::CompletionState* completion)
    : _description(description), _describerConfig(std::move(describerConfig)), _completion(completion) {}

bool ReflectAction::BeginInvocation(clang::CompilerInstance& instance)
{
    if (_completion != nullptr)
    {
        clang::DiagnosticsEngine& diagnostics = instance.getDiagnostics();
        clang::DiagnosticConsumer* client = diagnostics.getClient();
        auto owned = diagnostics.takeClient();
        auto consumer = std::make_unique<Diagnostics>(client, std::move(owned), _completion->reportedDiagnostics);
        diagnostics.setClient(consumer.release());
    }
    return true;
}

std::unique_ptr<clang::ASTConsumer> ReflectAction::CreateASTConsumer(clang::CompilerInstance& instance,
                                                                     [[maybe_unused]] llvm::StringRef inFile) {
    try {
        return std::make_unique<ReflectConsumer>(_description, _describerConfig,
                                                 &instance.getPreprocessor().getHeaderSearchInfo(), _completion);
    } catch (const std::exception& exception) {
        ENTROPY_LOG_ERROR_CAT("EntropyReflect",
                              std::format("internal error while creating the consumer: {}", exception.what()));
        return nullptr;
    } catch (...) {
        ENTROPY_LOG_ERROR_CAT("EntropyReflect",
                              std::string("internal error while creating the consumer: unknown exception"));
        return nullptr;
    }
}

}  // namespace Volary::Core::Reflect
