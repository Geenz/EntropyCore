/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#pragma once

#include "bind/Description.h"
#include "bind/IGeneratorModule.h"

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Volary::Core::Bind {

// Partitions one unit's SWIG declarations into the seams named by the unit manifest.
class SwigSeams {
public:
    SwigSeams(const ModuleRun& run, const Description& description);
    // Parses and checks the unit manifest; nullopt with the reason in error when it is unusable.
    [[nodiscard]] static std::optional<Json> readManifest(const std::filesystem::path& path, std::string& error);
    [[nodiscard]] bool split() const noexcept;
    [[nodiscard]] const std::vector<std::string>& seams() const noexcept;
    [[nodiscard]] std::string_view runtime() const noexcept;
    [[nodiscard]] std::string_view functions() const noexcept;
    void place(const DeclarationView& declaration);
    void use(const DeclarationView& user, const DeclarationView& used);
    // Places a director and a record whose callable names it in the functions seam; pass a lone director twice.
    void colocate(const DeclarationView& first, const DeclarationView& second);
    // A null primary means a std container. Called after settle(), it returns the settled seam and records nothing.
    std::string_view placeInstance(const DeclarationView& primary, const std::vector<DeclarationView>& components);
    void settle();
    [[nodiscard]] std::string_view seamOf(const DeclarationView& declaration) const;
    [[nodiscard]] std::vector<std::string> ordered() const;
    [[nodiscard]] std::vector<std::string> importsOf(std::string_view seam) const;

private:
    using SeamEdges = std::vector<std::set<size_t>>;

    [[nodiscard]] DeclarationView anchorOf(const DeclarationView& declaration) const;
    [[nodiscard]] size_t rawSeamOf(const DeclarationView& declaration) const;
    [[nodiscard]] size_t headerSeamOf(const DeclarationView& anchor) const;
    [[nodiscard]] size_t latestSeamOf(const DeclarationView& primary,
                                      const std::vector<DeclarationView>& components) const;
    [[nodiscard]] std::vector<DeclarationView> argumentsOf(const DeclarationView& record) const;
    [[nodiscard]] bool isSpecialization(const DeclarationView& anchor) const;
    [[nodiscard]] size_t settledSeamOf(size_t seam) const;
    void collectEdges(SeamEdges& edges) const;
    // Returns whether the runtime seam reaches the functions seam.
    [[nodiscard]] bool mergeCycles(const SeamEdges& edges);
    // Pins unlisted-header declarations that use the functions seam into it; false when none is left to pin.
    [[nodiscard]] bool promoteRuntimeUsers();
    void condense(const SeamEdges& edges);
    void orderSeams();

    const ModuleRun& _run;
    const Description& _description;
    std::map<std::string, size_t, std::less<>> _headerSeams;
    std::vector<std::string> _seams;
    bool _split = false;
    bool _settled = false;
    std::set<std::string, std::less<>> _pinned;
    std::vector<DeclarationView> _placed;
    std::vector<std::pair<DeclarationView, DeclarationView>> _uses;
    std::vector<std::pair<DeclarationView, std::vector<DeclarationView>>> _instances;
    std::vector<size_t> _representatives;
    SeamEdges _dependencies;
    std::vector<size_t> _order;
};

}  // namespace Volary::Core::Bind
