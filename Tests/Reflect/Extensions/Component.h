/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/** @file Component.h
 *  @brief Unannotated mixed-visibility root used by downstream extension tests.
 */

namespace Example
{
enum Annotation
{
    YamlName,
    ExternalName,
    Unrecognized [[clang::annotate("entropy::annotation", R"({"name":"example::label","owner":"Labels","marker":"review::unknown","targets":["function"],"arguments":["string"]})")]]
};
}

class Movement
{
public:
    bool enabled = false;
    [[clang::annotate("entropy::field", Example::YamlName, "movementSpeed")]]
    float speed = 5.0f;
    unsigned layer = 0;

private:
    float _elapsed = 0.0f;
};

[[clang::annotate("entropy::function", Example::ExternalName, "custom")]]
int taggedFirst();

[[clang::annotate("entropy::function", Example::ExternalName, "other")]]
int namedFirst();

[[clang::annotate("review::unknown", Example::Unrecognized, "preserved")]]
int unregistered();
