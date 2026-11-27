/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file LineEditTests.cpp
 * @brief Tests for makeLineEdit, standalone and through FileSystemService::editFile
 */

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "FileSystem/LineEdit.h"
#include "FileSystemConformance.h"

namespace EntropyEngine::Core::Testing {

namespace {

using FileSystem::LineChange;

constexpr auto LINE_EDIT_WAIT_TIMEOUT = std::chrono::seconds(10);

LineChange deleteLine(size_t line) {
    return LineChange{LineChange::Kind::Delete, line, ""};
}

LineChange insertLine(size_t line, std::string text) {
    return LineChange{LineChange::Kind::Insert, line, std::move(text)};
}

LineChange replaceLine(size_t line, std::string text) {
    return LineChange{LineChange::Kind::Replace, line, std::move(text)};
}

LineChange appendLine(std::string text) {
    return LineChange{LineChange::Kind::Append, 0, std::move(text)};
}

std::string applyEdit(std::string_view original, const std::vector<LineChange>& changes) {
    FileSystem::EditFunction edit = FileSystem::makeLineEdit(changes);
    std::vector<uint8_t> content = bytesOf(original);

    EXPECT_TRUE(edit(content));
    return std::string(content.begin(), content.end());
}

}  // namespace

TEST(LineEditTest, AppliesDeleteInsertReplaceAndAppendInOrder) {
    const std::vector<LineChange> changes = {
        deleteLine(1),
        insertLine(1, "new"),
        replaceLine(0, "ZERO"),
        appendLine("end")
    };

    EXPECT_EQ(applyEdit("zero\none\ntwo\nthree\n", changes), "ZERO\nnew\ntwo\nthree\nend\n");
}

TEST(LineEditTest, InsertPastTheEndPadsWithEmptyLines) {
    const std::vector<LineChange> changes = {
        insertLine(3, "x")
    };

    EXPECT_EQ(applyEdit("a\n", changes), "a\n\n\nx\n");
}

TEST(LineEditTest, ReplacePastTheEndPadsWithEmptyLines) {
    const std::vector<LineChange> changes = {
        replaceLine(2, "c")
    };

    EXPECT_EQ(applyEdit("a\n", changes), "a\n\nc\n");
}

TEST(LineEditTest, DeletePastTheEndIsIgnored) {
    const std::vector<LineChange> changes = {
        deleteLine(5)
    };

    EXPECT_EQ(applyEdit("a\nb\n", changes), "a\nb\n");
}

TEST(LineEditTest, DeletesUseOriginalLineNumbers) {
    const std::vector<LineChange> changes = {
        deleteLine(0),
        deleteLine(2)
    };

    EXPECT_EQ(applyEdit("a\nb\nc\n", changes), "b\n");
}

TEST(LineEditTest, KeepsCrlfLineEndings) {
    const std::vector<LineChange> changes = {
        appendLine("c")
    };

    EXPECT_EQ(applyEdit("a\r\nb\r\n", changes), "a\r\nb\r\nc\r\n");
}

TEST(LineEditTest, KeepsAMissingFinalNewline) {
    const std::vector<LineChange> changes = {
        appendLine("c")
    };

    EXPECT_EQ(applyEdit("a\nb", changes), "a\nb\nc");
}

TEST(LineEditTest, AppendToEmptyContent) {
    const std::vector<LineChange> changes = {
        appendLine("x")
    };

    EXPECT_EQ(applyEdit("", changes), "x");
}

TEST(LineEditTest, DeletingEveryLineLeavesEmptyContent) {
    const std::vector<LineChange> changes = {
        deleteLine(0)
    };

    EXPECT_EQ(applyEdit("a\n", changes), "");
}

TEST(LineEditTest, InsertsAtTheSameIndexKeepListOrder) {
    const std::vector<LineChange> changes = {
        insertLine(1, "x"),
        insertLine(1, "y")
    };

    EXPECT_EQ(applyEdit("a\nb\n", changes), "a\nx\ny\nb\n");
}

TEST(LineEditTest, LaterReplaceOfTheSameLineWins) {
    const std::vector<LineChange> changes = {
        replaceLine(0, "x"),
        replaceLine(0, "y")
    };

    EXPECT_EQ(applyEdit("a\n", changes), "y\n");
}

TEST(LineEditTest, ReplaceAtTheLargestLineThrowsInsteadOfOverflowing) {
    FileSystem::EditFunction edit = FileSystem::makeLineEdit({
        replaceLine(std::numeric_limits<size_t>::max(), "x")
    });
    std::vector<uint8_t> content = bytesOf("a\nb\n");

    EXPECT_THROW(edit(content), std::length_error);
}

TEST(LineEditTest, ReturnsTrueAndAcceptsNoChanges) {
    const std::vector<LineChange> changes;

    EXPECT_EQ(applyEdit("a\nb\n", changes), "a\nb\n");
}

TEST(LineEditTest, EditFileAppliesALineEditThroughTheService) {
    FileSystemTestEnvironment environment;
    FileSystem::FileSystemService& fileSystem = environment.fileSystem();

    FileSystem::WriteOptions options;
    options.createParents = true;
    auto written = fileSystem.writeFile("memory://notes.txt", bytesOf("a\nb\n"), options);
    ASSERT_TRUE(written.wait(LINE_EDIT_WAIT_TIMEOUT));
    ASSERT_EQ(written.status(), Concurrency::OperationStatus::Complete) << written.error().message;

    const std::vector<LineChange> changes = {
        appendLine("c")
    };

    auto edited = fileSystem.editFile("memory://notes.txt", FileSystem::makeLineEdit(changes));
    ASSERT_TRUE(edited.wait(LINE_EDIT_WAIT_TIMEOUT));
    ASSERT_EQ(edited.status(), Concurrency::OperationStatus::Complete) << edited.error().message;

    auto read = fileSystem.readFile("memory://notes.txt");
    ASSERT_TRUE(read.wait(LINE_EDIT_WAIT_TIMEOUT));
    ASSERT_EQ(read.status(), Concurrency::OperationStatus::Complete) << read.error().message;
    EXPECT_EQ(read.value(), bytesOf("a\nb\nc\n"));
}

}  // namespace EntropyEngine::Core::Testing
