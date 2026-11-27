/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/**
 * @file RulesDocumentTests.cpp
 * @brief Rules document ownership, partial-output contracts and report diagnostics
 */

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Report.h"
#include "RulesDocument.h"

namespace
{

class RulesDocumentTest : public testing::Test
{
protected:
    void SetUp() override {
        _directory = std::filesystem::temp_directory_path() /
                     ("entropy-rules-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(_directory);
    }

    void TearDown() override {
        std::error_code error;
        std::filesystem::remove_all(_directory, error);
    }

    void write(const std::string& name, const std::string& text) const {
        std::ofstream stream(_directory / name, std::ios::binary);
        stream << text;
        ASSERT_TRUE(stream.good());
    }

    std::filesystem::path _directory;
};

TEST_F(RulesDocumentTest, OwnsOrderedJsonAndSubstitutesValuesOnly) {
    write("set.jsonc", R"({// comment
        "{prefix}": ["{prefix}/{prefix}", {"inner": "{prefix}"}], "format_version": 1
    })");
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::RulesDocument document({_directory / "set.jsonc", _directory, "set", report});
    ASSERT_TRUE(document.load("Fx"));
    ASSERT_TRUE(document.checkFormatVersion());
    EXPECT_EQ(document.root().begin().key(), "{prefix}");
    EXPECT_EQ(document.root().at("{prefix}").at(0), "Fx/Fx");
    EXPECT_EQ(document.root().at("{prefix}").at(1).at("inner"), "Fx");
    EXPECT_EQ(document.source().directory, _directory);
    EXPECT_FALSE(report.failed());
}

TEST_F(RulesDocumentTest, ReportsReadParseAndRootFailuresAtTheirSource) {
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::RulesDocument missing({_directory / "missing.jsonc", _directory, "set", report});
    EXPECT_FALSE(missing.load(""));
    write("bad.jsonc", "{\n\"key\":\n!\n}");
    Volary::Core::Bind::RulesDocument malformed({_directory / "bad.jsonc", _directory, "profile", report});
    EXPECT_FALSE(malformed.load(""));
    write("array.jsonc", "[]");
    Volary::Core::Bind::RulesDocument array({_directory / "array.jsonc", _directory, "set", report});
    EXPECT_FALSE(array.load(""));
    ASSERT_EQ(report.diagnostics().size(), 3u);
    const auto missingBytes = (_directory / "missing.jsonc").generic_u8string();
    EXPECT_EQ(report.diagnostics()[0].file, std::string(missingBytes.begin(), missingBytes.end()));
    EXPECT_EQ(report.diagnostics()[0].line, 0u);
    EXPECT_EQ(report.diagnostics()[1].line, 3u);
    EXPECT_EQ(report.diagnostics()[2].message, "the top level must be an object");
}

TEST_F(RulesDocumentTest, RejectsDuplicateDecodedKeysWithTheirDocumentPath)
{
    write("duplicates.jsonc", R"({
        "items": [0, {"a/b": {"~key": 1, "\u007ekey": 2}}],
        "format_version": 1, "format_version": 1
    })");
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::RulesDocument document({_directory / "duplicates.jsonc", _directory, "profile", report});
    EXPECT_FALSE(document.load(""));
    ASSERT_EQ(report.diagnostics().size(), 2u);
    EXPECT_EQ(report.diagnostics()[0].message, "duplicate key '~key' at '/items/1/a~1b/~0key'");
    EXPECT_EQ(report.diagnostics()[1].message, "duplicate key 'format_version' at '/format_version'");
    EXPECT_TRUE(document.root().is_null());

    // Identical keys in distinct objects are independent, including after nested containers.
    write("duplicates.jsonc", R"({"items": [{"key": 1}, [], {"key": 2}], "key": 3})");
    Volary::Core::Bind::Report validReport;
    Volary::Core::Bind::RulesDocument valid({_directory / "duplicates.jsonc", _directory, "profile", validReport});
    EXPECT_TRUE(valid.load(""));
    EXPECT_FALSE(validReport.failed());
}

TEST_F(RulesDocumentTest, FormatVersionRequiresIntegerOne) {
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::RulesDocument document({_directory / "set.jsonc", _directory, "set", report});

    const std::pair<const char*, const char*> cases[] = {{R"({"format_version":true})", "format_version must be 1"},
                                                         {R"({"format_version":1.0})", "format_version must be 1"},
                                                         {R"({"format_version":2})", "format_version must be 1"},
                                                         {R"({})", "the top level needs 'format_version'"}};
    for (const auto& [text, expected] : cases) {
        SCOPED_TRACE(text);
        write("set.jsonc", text);
        ASSERT_TRUE(document.load(""));
        EXPECT_FALSE(document.checkFormatVersion());
        ASSERT_FALSE(report.diagnostics().empty());
        EXPECT_EQ(report.diagnostics().back().message, expected);
    }

    ASSERT_EQ(report.diagnostics().size(), 4u);
}

TEST_F(RulesDocumentTest, ReadersKeepTheirDistinctPartialMutationContracts) {
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::RulesDocument document({_directory / "set.jsonc", _directory, "set", report});
    const Volary::Core::Bind::Json object =
        Volary::Core::Bind::Json::parse(R"({"empty":"","wrong":false,"list":["valid",4],"map":{"one":"ok","bad":"","two":"yes"}})");
    std::string text = "old";
    EXPECT_TRUE(document.readString(object, "absent", "test", text));
    EXPECT_EQ(text, "old");
    EXPECT_FALSE(document.readString(object, "wrong", "test", text));
    EXPECT_EQ(text, "old");
    EXPECT_FALSE(document.readString(object, "empty", "test", text, true));
    EXPECT_TRUE(text.empty());
    std::vector<std::string> list{"old"};
    EXPECT_FALSE(document.readStringList(object, "list", "test", list));
    EXPECT_EQ(list, std::vector<std::string>{"old"});
    bool flag = true;
    EXPECT_FALSE(document.readBool(object, "empty", "test", flag));
    EXPECT_TRUE(flag);
}

TEST_F(RulesDocumentTest, MetadataCommitsOutputsOnlyAfterSuccessfulValidation) {
    write("set.jsonc", R"({"format_version":1,"view":"c","compat_aliases":["new"],"parent":3})");
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::RulesDocument document({_directory / "set.jsonc", _directory, "set", report});
    ASSERT_TRUE(document.load(""));
    std::vector<std::string> aliases{"existing"};
    std::string parent = "old";
    EXPECT_TRUE(document.setView(aliases, parent).empty());
    EXPECT_EQ(aliases, std::vector<std::string>{"existing"});
    EXPECT_EQ(parent, "old");
    write("set.jsonc", R"({"format_version":1,"view":"c","compat_aliases":["new"]})");
    ASSERT_TRUE(document.load(""));
    EXPECT_EQ(document.setView(aliases, parent), "c");
    EXPECT_EQ(aliases, (std::vector<std::string>{"existing", "new"}));
    EXPECT_TRUE(parent.empty());
}

TEST_F(RulesDocumentTest, SetViewRejectsUnknownKeysAndBadFormatVersion) {
    const std::pair<const char*, const char*> cases[] = {
        {R"({"format_version":1,"view":"c","bogus_key":{}})", "unknown key 'bogus_key' in the top level"},
        {R"({"format_version":1,"view":"c","compat_alias":["new"]})", "unknown key 'compat_alias' in the top level"},
        {R"({"format_version":99,"view":"c"})", "format_version must be 1"},
        {R"({"view":"c"})", "the top level needs 'format_version'"}};
    for (const auto& [text, expected] : cases) {
        SCOPED_TRACE(text);
        Volary::Core::Bind::Report report;
        Volary::Core::Bind::RulesDocument document({_directory / "set.jsonc", _directory, "set", report});
        write("set.jsonc", text);
        ASSERT_TRUE(document.load(""));
        std::vector<std::string> aliases{"existing"};
        std::string parent = "old";
        EXPECT_TRUE(document.setView(aliases, parent).empty());
        EXPECT_EQ(aliases, std::vector<std::string>{"existing"});
        EXPECT_EQ(parent, "old");
        ASSERT_EQ(report.diagnostics().size(), 1u);
        EXPECT_EQ(report.diagnostics().back().message, expected);
    }
}

TEST(ReflectReport, NullableLocationsAndStrictMetadataPreserveSeverity) {
    Volary::Core::Bind::Report report;
    report.warning(nullptr, "no location");
    EXPECT_FALSE(report.failed());
    const Volary::Core::Bind::Json badLocation{{"file", false}, {"line", 2.5}};
    report.error(&badLocation, "wrong metadata");
    ASSERT_EQ(report.diagnostics().size(), 2u);
    EXPECT_TRUE(report.failed());
    EXPECT_TRUE(report.diagnostics()[0].file.empty());
    EXPECT_EQ(report.diagnostics()[0].line, 0u);
    EXPECT_TRUE(report.diagnostics()[1].file.empty());
    EXPECT_EQ(report.diagnostics()[1].line, 0u);
}

}  // namespace
