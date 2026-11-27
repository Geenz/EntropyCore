/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Sample.h
 * @brief entropy-reflect description fixture: std-heavy signatures behind a project's own marker
 */

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#define SAMPLE_API(...) [[clang::annotate("sample::api" __VA_OPT__(, ) __VA_ARGS__)]]

namespace sample {

enum class SAMPLE_API() Mode : std::uint8_t {
    Off,
    On = 4,
    Auto
};

/// Pixel color.
struct SAMPLE_API() Color {
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;
    std::uint8_t alpha = 255;
};

template <typename T>
struct Box {
    T value{};
};

template <>
struct SAMPLE_API("box") Box<std::string> {
    std::string value;

    SAMPLE_API()
    std::size_t length() const;
};

/// A drawing target.
class SAMPLE_API("surface", 7) Surface {
public:
    virtual ~Surface() = default;

    SAMPLE_API()
    virtual void paint(const Color& color) = 0;

    SAMPLE_API()
    void setLabel(std::string label);

    SAMPLE_API()
    void setLabel(const char* label);

    SAMPLE_API()
    const std::string& label() const;

    SAMPLE_API()
    std::vector<std::string> tags() const;

    SAMPLE_API()
    std::optional<Color> pick(int x, int y = 0) const;

    SAMPLE_API()
    void onResize(std::function<void(int, const std::string&)> callback);

    SAMPLE_API()
    std::unique_ptr<Surface> clone() const;

    SAMPLE_API()
    std::shared_ptr<Surface> share();

    SAMPLE_API()
    Box<std::string> title() const;

private:
    std::string _label;
};

enum class SAMPLE_API() Purpose : int {
    Retain,
    Release
};

constexpr int DEFAULT_WIDTH = 640;

/// A counted base; its annotations name an enumerator and carry literals.
class SAMPLE_API() Counted {
public:
    virtual ~Counted() = default;

    SAMPLE_API(Purpose::Retain)
    void addRef() noexcept;

    SAMPLE_API(Purpose::Release, "drop", 3, 2.5f, true, nullptr)
    void dropRef() noexcept;
};

struct Identified {
    int identifier = 0;
};

/// A bit-field, a union and an anonymous struct.
struct SAMPLE_API() Packed {
    unsigned flags : 3 = 0;

    union Bits {
        float real;
        int integer;
    } bits;

    struct {
        int x;
    } anonymousField;
};

template <typename T>
using BoxOf = Box<T>;

/// A virtual base, operators and an alias template in a signature.
class SAMPLE_API("canvas") Canvas : public Counted, public virtual Identified {
public:
    explicit Canvas(int width = DEFAULT_WIDTH, int height = 480);

    SAMPLE_API()
    Canvas& operator+=(const Color& color);

    SAMPLE_API()
    bool operator==(const Canvas& other) const;

    SAMPLE_API()
    explicit operator bool() const;

    SAMPLE_API()
    BoxOf<int> boxed() const;
};

template <typename T>
T clamp(T value, T low, T high);

struct SAMPLE_API() Visitor {
    template <typename T>
    static void visit(T value);
};

using VisitHandler = void (*)(int);
using Limiter = int (*)(int, int, int);

/// Defaults that name a specialization or a library constant, or construct an object.
SAMPLE_API()
void configure(VisitHandler handler = &Visitor::visit<int>, Limiter limiter = &clamp<int>,
               std::chrono::nanoseconds timeout = std::chrono::milliseconds(1),
               std::optional<int> start = std::nullopt, std::size_t position = std::string::npos,
               std::string label = "none");

SAMPLE_API()
void resize(std::size_t count, std::uint8_t fill, const std::size_t* counts, std::vector<std::uint8_t>& fills);

/// A class template whose pattern has a selected member.
template <typename T>
struct SAMPLE_API("pattern") Pattern {
    SAMPLE_API()
    T take();

    T held;
};

/// A partial specialization whose nested type and method are selected.
template <typename T>
struct Pattern<T*> {
    struct SAMPLE_API() Inner {
        int count;
    };

    SAMPLE_API()
    T* pointer() const;

    T* held;
};

#ifdef _MSC_VER
struct __declspec(uuid("12345678-1234-1234-1234-123456789abc")) Guided;

SAMPLE_API()
void identify(const _GUID* id = &__uuidof(Guided));
#endif

}  // namespace sample
