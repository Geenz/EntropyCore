/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/**
 * @file PublicationTests.cpp
 * @brief Checks publication against actual filesystem path identity and relative directories
 */

#include <EntropyReflect/Generator.h>
#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace
{

using Volary::Core::Reflect::Generator;

/** @brief Owns an isolated directory on the test working directory's filesystem. */
class PublicationTest : public testing::Test
{
protected:
    void SetUp() override
    {
        _directory = std::filesystem::current_path() /
                     ("publication-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(_directory);
        _config.outputDir = _directory;
        _config.name = "fixture";
    }

    void TearDown() override
    {
        std::error_code error;
        std::filesystem::remove_all(_directory, error);
    }

    /** @brief Reads the published bytes for an assertion. */
    std::string read(const std::string& name) const
    {
        std::ifstream stream(_directory / name, std::ios::binary);
        return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    }

    std::filesystem::path _directory;
    Generator::Config _config;
};

TEST_F(PublicationTest, RelativeDirectoriesAndNestedOutputsRetainUnchangedTimestamps)
{
    _config.outputDir = _directory.filename();
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{"nested/value.txt", "value"}}));
    EXPECT_EQ(read("nested/value.txt"), "value");
    const auto time = std::filesystem::last_write_time(_directory / "nested/value.txt");
    ASSERT_TRUE(generator.publish({{"nested/value.txt", "value"}}));
    EXPECT_EQ(std::filesystem::last_write_time(_directory / "nested/value.txt"), time);
}

TEST_F(PublicationTest, FilesystemEquivalentNamesNeverReplacePreviouslyPublishedFiles)
{
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{"A.txt", "original"}}));
    const bool sameFile = std::filesystem::exists(_directory / "a.txt");
    const bool published = generator.publish({{"A.txt", "first"}, {"a.txt", "second"}});
    if (sameFile)
    {
        EXPECT_FALSE(published);
        EXPECT_EQ(read("A.txt"), "original");
        // Collisions must also be detected when the first output is unchanged.
        EXPECT_FALSE(generator.publish({{"A.txt", "original"}, {"a.txt", "second"}}));
        EXPECT_EQ(read("A.txt"), "original");
    }
    else
    {
        EXPECT_TRUE(published);
        EXPECT_EQ(read("A.txt"), "first");
        EXPECT_EQ(read("a.txt"), "second");
    }
}

TEST_F(PublicationTest, DuplicateAndFileDirectoryConflictsFailBeforeReplacement)
{
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{"value.txt", "original"}}));
    EXPECT_FALSE(generator.publish({{"value.txt", "changed"}, {"sub/../value.txt", "other"}}));
    EXPECT_EQ(read("value.txt"), "original");
    EXPECT_FALSE(generator.publish({{"value.txt", "changed"}, {"value.txt/child", "child"}}));
    EXPECT_EQ(read("value.txt"), "original");
    EXPECT_FALSE(generator.publish({{"value.txt", "changed"}, {"/rooted-output.txt", "other"}}));
    EXPECT_EQ(read("value.txt"), "original");
}

TEST_F(PublicationTest, LongStagingPathsSupportReplacementNoOpAndCleanup)
{
    // A valid name makes staging exceed Windows' legacy 260-character limit
    // while the final output remains short enough for the assertion helpers.
    _config.name = std::string(180, 'p');
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{"nested/value.txt", "first"}}));
    ASSERT_TRUE(generator.publish({{"nested/value.txt", "second"}}));
    EXPECT_EQ(read("nested/value.txt"), "second");
    const auto time = std::filesystem::last_write_time(_directory / "nested/value.txt");
    ASSERT_TRUE(generator.publish({{"nested/value.txt", "second"}}));
    EXPECT_EQ(std::filesystem::last_write_time(_directory / "nested/value.txt"), time);
    EXPECT_FALSE(generator.publish({{"nested/value.txt", "third"}, {"nested/value.txt/child", "child"}}));
    EXPECT_EQ(read("nested/value.txt"), "second");
    for (const auto& entry : std::filesystem::directory_iterator(_directory))
    {
        EXPECT_TRUE(entry.path().filename() == "nested" || entry.path().filename() == "." + _config.name + ".outputs.json");
    }
}

TEST_F(PublicationTest, UnicodePathsPublishReplaceAndLoadSavedDescriptions)
{
    _config.outputDir = _directory / std::filesystem::path(u8"caf\u00e9-\u7ec4\u4ef6");
    const std::filesystem::path nativeName(u8"r\u00e9sum\u00e9.json");
    const auto encodedName = nativeName.generic_u8string();
    const std::string name(encodedName.begin(), encodedName.end());
    const Volary::Core::Bind::Json document{
        {"format_version", Volary::Core::Bind::Description::FORMAT_VERSION},
        {"producer", {{"tool", "entropy-reflect"}, {"clang", "test"}}},
        {"target", {{"triple", "test"}, {"data_layout", ""}, {"builtins", Volary::Core::Bind::Json::object()}}},
        {"inputs",
         {{"headers", Volary::Core::Bind::Json::array()}, {"select", Volary::Core::Bind::Json::array()}, {"describe", Volary::Core::Bind::Json::array()}}},
        {"declarations", Volary::Core::Bind::Json::array()},
        {"diagnostics", Volary::Core::Bind::Json::array()}};
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{name, document.dump()}}));
    const auto saved = _config.outputDir / nativeName;
    ASSERT_TRUE(std::filesystem::exists(saved));
    ASSERT_TRUE(generator.publish({{name, document.dump() + "\n"}}));
    const auto time = std::filesystem::last_write_time(saved);
    ASSERT_TRUE(generator.publish({{name, document.dump() + "\n"}}));
    EXPECT_EQ(std::filesystem::last_write_time(saved), time);
    auto loadedConfig = _config;
    loadedConfig.descriptionFile = saved;
    const auto loaded = Generator(loadedConfig).describe();
    ASSERT_TRUE(loaded.succeeded);
    EXPECT_EQ(loaded.description, document);
    for (const auto& entry : std::filesystem::directory_iterator(_config.outputDir))
    {
        EXPECT_TRUE(entry.path().filename() == nativeName || entry.path().filename() == ".fixture.outputs.json");
    }
}

TEST_F(PublicationTest, RetiresOnlyOwnedOutputsAndKeepsParserAndUnrelatedFiles)
{
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{"enabled.txt", "first"}, {"disabled.txt", "old"}}));
    std::ofstream(_directory / "unrelated.txt") << "user";
    ASSERT_TRUE(generator.publish({{"fixture.description.json", "description"}, {"fixture.d", "dependencies"}}));
    EXPECT_EQ(read("disabled.txt"), "old");
    ASSERT_TRUE(generator.publish({{"enabled.txt", "second"}}));
    EXPECT_FALSE(std::filesystem::exists(_directory / "disabled.txt"));
    EXPECT_EQ(read("enabled.txt"), "second");
    EXPECT_EQ(read("unrelated.txt"), "user");
    EXPECT_EQ(read("fixture.description.json"), "description");
    EXPECT_EQ(read("fixture.d"), "dependencies");
    ASSERT_TRUE(generator.publish({}));
    EXPECT_FALSE(std::filesystem::exists(_directory / "enabled.txt"));
    EXPECT_EQ(read("unrelated.txt"), "user");
}

TEST_F(PublicationTest, RetiresChangedGeneratedOutputsAndReclaimsLegacyPreservedOutputs)
{
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{"enabled.txt", "first"}, {"disabled.txt", "old"}}));
    std::ofstream(_directory / "disabled.txt") << "edited";
    ASSERT_TRUE(generator.publish({{"enabled.txt", "second"}}));
    EXPECT_EQ(read("enabled.txt"), "second");
    EXPECT_FALSE(std::filesystem::exists(_directory / "disabled.txt"));
    ASSERT_TRUE(Generator(_config).publish({{"enabled.txt", "third"}}));
    // Older inventories could protect edited build products indefinitely.
    auto inventory = Volary::Core::Bind::Json::parse(read(".fixture.outputs.json"));
    inventory["preserved"] = {{"disabled.txt", "old digest"}};
    std::ofstream(_directory / ".fixture.outputs.json") << inventory.dump();
    std::ofstream(_directory / "disabled.txt") << "legacy preserved edit";
    ASSERT_TRUE(Generator(_config).publish({{"enabled.txt", "fourth"}, {"disabled.txt", "new"}}));
    EXPECT_EQ(read("disabled.txt"), "new");
    std::ofstream(_directory / "disabled.txt") << "edited again";
    // Active build products still repair damaged output automatically.
    ASSERT_TRUE(Generator(_config).publish({{"enabled.txt", "fifth"}, {"disabled.txt", "newer"}}));
    EXPECT_EQ(read("enabled.txt"), "fifth");
    EXPECT_EQ(read("disabled.txt"), "newer");
    std::ofstream(_directory / "disabled.txt") << "retired edit";
    ASSERT_TRUE(Generator(_config).publish({{"enabled.txt", "fifth"}}));
    EXPECT_FALSE(std::filesystem::exists(_directory / "disabled.txt"));
    ASSERT_TRUE(Generator(_config).publish({{"enabled.txt", "sixth"}, {"disabled.txt", "recreated"}}));
    EXPECT_EQ(read("disabled.txt"), "recreated");
    std::ofstream(_directory / ".fixture.outputs.json") << "{}";
    ASSERT_TRUE(generator.publish({{"enabled.txt", "seventh"}}));
    EXPECT_EQ(read("enabled.txt"), "seventh");
}

TEST_F(PublicationTest, DeclaredOutputsRegenerateWithoutInventoryAndKeepUnrelatedFiles)
{
    Generator generator(_config);
    std::ofstream(_directory / "value.txt") << "stale generated content";
    std::ofstream(_directory / "unrelated.txt") << "user content";
    ASSERT_TRUE(generator.publish({{"value.txt", "generated"}, {"other.txt", "other"}}));
    EXPECT_EQ(read("value.txt"), "generated");
    EXPECT_EQ(read("other.txt"), "other");
    EXPECT_EQ(read("unrelated.txt"), "user content");
    const auto time = std::filesystem::last_write_time(_directory / "value.txt");
    ASSERT_TRUE(generator.publish({{"value.txt", "generated"}}));
    EXPECT_EQ(std::filesystem::last_write_time(_directory / "value.txt"), time);
    std::filesystem::remove(_directory / ".fixture.outputs.json");
    std::ofstream(_directory / "value.txt") << "edited without inventory";
    ASSERT_TRUE(generator.publish({{"value.txt", "new"}}));
    EXPECT_EQ(read("value.txt"), "new");
    EXPECT_EQ(read("unrelated.txt"), "user content");
    EXPECT_TRUE(std::filesystem::exists(_directory / ".fixture.outputs.json"));
}

TEST_F(PublicationTest, ParserOutputsRegenerateWithoutOwnershipAndPreserveRendererInventory)
{
    Generator generator(_config);
    for (const std::string name : {"fixture.description.json", "fixture.d"})
    {
        std::ofstream(_directory / name) << "stale generated data";
        ASSERT_TRUE(generator.publish({{name, "generated"}}));
        EXPECT_EQ(read(name), "generated");
    }
    ASSERT_TRUE(generator.publish({{"fixture.description.json", "first"}, {"fixture.d", "deps"},
                                   {"binding.h", "header"}}));
    ASSERT_TRUE(generator.publish({{"fixture.description.json", "second"}, {"fixture.d", "deps2"}}));
    EXPECT_EQ(read("binding.h"), "header");
    ASSERT_TRUE(generator.publish({{"binding.h", "updated"}}));
    EXPECT_EQ(read("fixture.description.json"), "second");
    EXPECT_EQ(read("fixture.d"), "deps2");
    std::filesystem::remove(_directory / ".fixture.outputs.json");
    std::ofstream(_directory / "fixture.description.json") << "unowned edit";
    ASSERT_TRUE(generator.publish({{"fixture.description.json", "third"}, {"fixture.d", "deps3"}}));
    EXPECT_EQ(read("fixture.description.json"), "third");
    EXPECT_EQ(read("fixture.d"), "deps3");
    EXPECT_EQ(read("binding.h"), "updated");
    ASSERT_TRUE(generator.publish({{"binding.h", "current"}}));
    EXPECT_EQ(read("fixture.description.json"), "third");
    EXPECT_EQ(read("binding.h"), "current");
}

TEST_F(PublicationTest, InvalidInventoriesAreRebuiltWithoutRetiringUnknownFiles)
{
    Generator generator(_config);
    for (const std::string inventory : {
        "{", "{}", R"({"format_version":99,"outputs":{}})",
        R"({"format_version":1,"outputs":{"../outside.txt":"hash"}})",
        R"({"format_version":1,"outputs":{"unrelated.txt":42}})",
        R"({"format_version":1,"outputs":{},"preserved":[]})"})
    {
        SCOPED_TRACE(inventory);
        std::ofstream(_directory / ".fixture.outputs.json") << inventory;
        std::ofstream(_directory / "value.txt") << "stale";
        std::ofstream(_directory / "unrelated.txt") << "user content";
        ASSERT_TRUE(generator.publish({{"value.txt", "generated"}}));
        EXPECT_EQ(read("value.txt"), "generated");
        EXPECT_EQ(read("unrelated.txt"), "user content");
        const auto restored = Volary::Core::Bind::Json::parse(read(".fixture.outputs.json"));
        EXPECT_EQ(restored.at("format_version"), 1);
        EXPECT_EQ(restored.at("outputs").size(), 1);
        EXPECT_TRUE(restored.at("outputs").contains("value.txt"));
    }
}

TEST_F(PublicationTest, OwnedFilesCanBecomeDirectoriesAndRetiredEmptyParentsAreRemoved)
{
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{"nested", "old"}, {"obsolete/deep/value.txt", "old"}}));
    ASSERT_TRUE(generator.publish({{"nested/deep/value.txt", "new"}}));
    EXPECT_EQ(read("nested/deep/value.txt"), "new");
    EXPECT_FALSE(std::filesystem::exists(_directory / "obsolete"));
    std::ofstream(_directory / "nested/user.txt") << "user";
    ASSERT_TRUE(generator.publish({}));
    EXPECT_FALSE(std::filesystem::exists(_directory / "nested/deep"));
    EXPECT_EQ(read("nested/user.txt"), "user");
}

TEST_F(PublicationTest, FailedFileToDirectoryPublicationRestoresThePreviousLayout)
{
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{"nested", "original"}}));
    const auto inventory = read(".fixture.outputs.json");
    std::ofstream(_directory / "unowned") << "user";
    EXPECT_FALSE(generator.publish({{"nested/deep/value.txt", "new"}, {"unowned/child.txt", "blocked"}}));
    EXPECT_EQ(read("nested"), "original");
    EXPECT_EQ(read("unowned"), "user");
    EXPECT_EQ(read(".fixture.outputs.json"), inventory);
}

TEST_F(PublicationTest, OwnedDirectoriesCanBecomeFilesWithoutDeletingTheReplacement)
{
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{"nested/deep/first.txt", "first"}, {"nested/second.txt", "second"}}));
    ASSERT_TRUE(generator.publish({{"nested", "replacement"}}));
    EXPECT_EQ(read("nested"), "replacement");
    ASSERT_TRUE(generator.publish({{"nested/new.txt", "new"}}));
    EXPECT_EQ(read("nested/new.txt"), "new");
}

TEST_F(PublicationTest, DirectoryReplacementKeepsUnrelatedFilesAndRollsBack)
{
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{"nested/deep/value.txt", "original"}}));
    const auto inventory = read(".fixture.outputs.json");
    std::ofstream(_directory / "nested/user.txt") << "user";
    EXPECT_FALSE(generator.publish({{"nested", "replacement"}}));
    EXPECT_EQ(read("nested/user.txt"), "user");
    EXPECT_EQ(read("nested/deep/value.txt"), "original");
    EXPECT_EQ(read(".fixture.outputs.json"), inventory);
    std::filesystem::remove(_directory / "nested/user.txt");
    std::ofstream(_directory / "nested/deep/value.txt") << "edited";
    std::ofstream(_directory / "unowned") << "user";
    EXPECT_FALSE(generator.publish({{"nested", "replacement"}, {"unowned/child.txt", "blocked"}}));
    EXPECT_EQ(read("nested/deep/value.txt"), "edited");
    EXPECT_EQ(read("unowned"), "user");
    EXPECT_EQ(read(".fixture.outputs.json"), inventory);
    ASSERT_TRUE(generator.publish({{"nested", "replacement"}}));
    EXPECT_EQ(read("nested"), "replacement");
}

TEST_F(PublicationTest, OutputLinksCannotReplaceFilesOutsideTheOutputDirectory)
{
    _config.outputDir = _directory / "outputs";
    std::filesystem::create_directories(_config.outputDir);
    std::ofstream(_directory / "outside.txt") << "original";
    std::error_code error;
    std::filesystem::create_symlink(_directory / "outside.txt", _config.outputDir / "link.txt", error);
    if (error)
    {
        GTEST_SKIP() << "This filesystem does not permit symbolic links: " << error.message();
    }
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{"value.txt", "original"}}));
    EXPECT_FALSE(generator.publish({{"value.txt", "changed"}, {"link.txt", "outside changed"}}));
    EXPECT_EQ(read("outputs/value.txt"), "original");
    EXPECT_EQ(read("outside.txt"), "original");
    EXPECT_TRUE(std::filesystem::is_symlink(_config.outputDir / "link.txt"));
    std::filesystem::create_directories(_directory / "outside");
    std::filesystem::create_directory_symlink(_directory / "outside", _config.outputDir / "directory", error);
    ASSERT_FALSE(error) << error.message();
    EXPECT_FALSE(generator.publish({{"directory/new.txt", "outside new"}}));
    EXPECT_FALSE(std::filesystem::exists(_directory / "outside/new.txt"));
    EXPECT_EQ(read("outputs/value.txt"), "original");
}

TEST_F(PublicationTest, OutputLinksKeepTheirIdentityAndCannotAliasAnotherOutput)
{
    std::filesystem::create_directories(_directory);
    std::ofstream(_directory / "target.txt") << "original";
    std::error_code error;
    std::filesystem::create_symlink("target.txt", _directory / "link.txt", error);
    if (error)
    {
        GTEST_SKIP() << "This filesystem does not permit symbolic links: " << error.message();
    }
    Generator generator(_config);
    ASSERT_TRUE(generator.publish({{"link.txt", "original"}}));
    ASSERT_TRUE(generator.publish({{"link.txt", "changed"}}));
    EXPECT_TRUE(std::filesystem::is_symlink(_directory / "link.txt"));
    EXPECT_EQ(read("target.txt"), "changed");
    EXPECT_FALSE(generator.publish({{"link.txt", "new"}, {"target.txt", "other"}}));
    EXPECT_EQ(read("target.txt"), "changed");
    ASSERT_TRUE(generator.publish({}));
    EXPECT_FALSE(std::filesystem::is_symlink(_directory / "link.txt"));
    EXPECT_EQ(read("target.txt"), "changed");
}

TEST_F(PublicationTest, DirectoryAliasesCannotCollideOrRetireAnActiveOutput)
{
    std::filesystem::create_directories(_directory / "real");
    std::error_code error;
    std::filesystem::create_directory_symlink(_directory / "real", _directory / "first", error);
    if (error)
    {
        GTEST_SKIP() << "This filesystem does not permit directory links: " << error.message();
    }
    std::filesystem::create_directory_symlink(_directory / "real", _directory / "second", error);
    ASSERT_FALSE(error) << error.message();
    Generator generator(_config);
    EXPECT_FALSE(generator.publish({{"first/result.txt", "one"}, {"second/result.txt", "two"}}));
    EXPECT_FALSE(std::filesystem::exists(_directory / "real/result.txt"));
    std::ofstream(_directory / "real/CaseProbe") << "probe";
    const bool caseAliases = std::filesystem::exists(_directory / "real/caseprobe");
    std::filesystem::remove(_directory / "real/CaseProbe");
    EXPECT_EQ(generator.publish({{"first/Result.txt", "one"}, {"second/result.txt", "two"}}), !caseAliases);
    if (caseAliases)
    {
        EXPECT_FALSE(std::filesystem::exists(_directory / "real/result.txt"));
    }
    else
    {
        EXPECT_EQ(read("real/Result.txt"), "one");
        EXPECT_EQ(read("real/result.txt"), "two");
    }
    ASSERT_TRUE(generator.publish({{"first/result.txt", "first"}}));
    ASSERT_TRUE(generator.publish({{"second/result.txt", "second"}}));
    EXPECT_EQ(read("real/result.txt"), "second");
    ASSERT_TRUE(generator.publish({}));
    EXPECT_FALSE(std::filesystem::exists(_directory / "real/result.txt"));
    ASSERT_TRUE(generator.publish({{"first/result.txt", "again"}}));
    EXPECT_EQ(read("real/result.txt"), "again");
}

}  // namespace
