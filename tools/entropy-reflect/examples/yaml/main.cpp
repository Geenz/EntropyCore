/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/** @file main.cpp
 *  @brief Minimal installed-library consumer generating one YAML component preset
 */

#include <EntropyReflect/Generator.h>

#include <iostream>
#include <memory>
#include <string>

#ifdef _WIN32
#include <llvm/Support/ConvertUTF.h>

#include <string_view>
#endif

#include "ComponentYaml.h"

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc != 4)
    {
        std::cerr << "usage: component-yaml <description.json> <qualified-class> <output-directory>\n";
        return 2;
    }

    std::string component;
#ifdef _WIN32
    if (!llvm::convertWideToUTF8(std::wstring_view(argv[2]), component)) {
        std::cerr << "Cannot convert class name to UTF-8.\n";
        return 1;
    }
#else
    component = argv[2];
#endif

    Volary::Core::Reflect::Generator::Config config;
    config.moduleDir = ENTROPY_REFLECT_MODULE_DIR;
    config.descriptionFile = argv[1];
    config.outputDir = argv[3];
    config.name = "component";
    config.targets = {"ComponentYaml"};
    config.modules.push_back([component] {
        return std::make_unique<Example::ComponentYaml>(component);
    });

    Volary::Core::Reflect::Generator generator(std::move(config));
    const auto described = generator.describe();
    for (const auto& diagnostic : described.diagnostics)
    {
        std::cerr << diagnostic.severity << ": " << diagnostic.message << '\n';
    }
    if (!described.succeeded)
    {
        return 1;
    }
    const auto generated = generator.generate(described.description);
    for (const auto& diagnostic : generated.diagnostics)
    {
        std::cerr << diagnostic.severity << ": " << diagnostic.message << '\n';
    }
    if (!generated.succeeded)
    {
        return 1;
    }
    if (!generator.publish(generated.files))
    {
        std::cerr << "cannot publish component preset\n";
        return 1;
    }
    return 0;
}
