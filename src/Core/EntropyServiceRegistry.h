/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#pragma once

#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../TypeSystem/Annotations.h"
#include "Core/EntropyService.h"
#include "Core/HandleSlot.h"
#include "Core/RefObject.h"
#include "CoreCommon.h"
#include "TypeSystem/TypeID.h"

namespace EntropyEngine
{
namespace Core
{

/**
 * @brief Registry and lifecycle orchestrator for EntropyService instances.
 *
 * Services are registered and looked up by static TypeID (RTTI-less). The registry
 * can load/start/stop/unload all registered services honoring their declared type
 * dependencies.
 *
 * Services are stamped with handle identity (owner/index/generation) on registration,
 * enabling generation-based validation and WeakRef support for safe cross-subsystem
 * references.
 */
class ENTROPY_CLASS() EntropyServiceRegistry
{
public:
    ENTROPY_FUNCTION()
    EntropyServiceRegistry() = default;
    ~EntropyServiceRegistry();

    // Non-copyable, non-movable (services hold back-references)
    EntropyServiceRegistry(const EntropyServiceRegistry&) = delete;
    EntropyServiceRegistry& operator=(const EntropyServiceRegistry&) = delete;
    EntropyServiceRegistry(EntropyServiceRegistry&&) = delete;
    EntropyServiceRegistry& operator=(EntropyServiceRegistry&&) = delete;

    // Registration API
    ENTROPY_FUNCTION()
    bool registerService(RefObject<EntropyService> service);
    // Preferred: register with static type to avoid dynamic RTTI lookups
    template <typename TService>
    bool registerService(RefObject<TService> service) {
        static_assert(std::is_base_of_v<EntropyService, TService>, "TService must derive from EntropyService");
        // Delegate to non-template version for stamping (implicit upcast via converting move ctor)
        return registerService(RefObject<EntropyService>(std::move(service)));
    }

    /**
     * @brief Unregister a service by type
     *
     * Clears the service's handle stamp and removes it from the registry, so isValid() rejects it.
     * WeakRefs to the service stay lockable while any strong reference keeps it alive.
     *
     * @return true if service was found and unregistered
     */
    bool unregisterService(const TypeSystem::TypeID& tid);
    template <typename T>
    bool unregisterService() {
        return unregisterService(TypeSystem::createTypeId<T>());
    }

    // Type-based lookup API
    RefObject<EntropyService> get(const TypeSystem::TypeID& tid) const;
    template <typename T>
    RefObject<T> get() const {
        auto base = get(TypeSystem::createTypeId<T>());
        if (!base) return {};
        // Lookup is by exact TypeID, so the downcast is static; ref_static_cast retains
        return ref_static_cast<T>(base);
    }

    /**
     * @brief Get weak reference to service by type
     *
     * Returns a WeakRef that does not prevent service unregistration.
     * Caller must lock() before use and handle the case where service is gone.
     *
     * @return WeakRef<T> to the service, empty if not found
     */
    template <typename T>
    WeakRef<T> getWeak() const {
        auto strong = get<T>();
        if (!strong) return WeakRef<T>();
        return WeakRef<T>(strong);
    }

    bool has(const TypeSystem::TypeID& tid) const noexcept;
    template <typename T>
    bool has() const noexcept {
        return has(TypeSystem::createTypeId<T>());
    }

    /**
     * @brief Validate a service is still registered with matching generation
     */
    bool isValid(const EntropyService* service) const noexcept;

    ENTROPY_FUNCTION()
    size_t serviceCount() const noexcept {
        return _slots.size();
    }

    // Lifecycle control (throws std::runtime_error on dependency errors)
    ENTROPY_FUNCTION()
    void loadAll();
    ENTROPY_FUNCTION()
    void startAll();
    ENTROPY_FUNCTION()
    void stopAll();
    ENTROPY_FUNCTION()
    void unloadAll();

private:
    /**
     * @brief Internal slot for service storage with generation tracking
     */
    struct ServiceSlot
    {
        RefObject<EntropyService> service;  ///< The service instance
        SlotGeneration generation;          ///< Handle validation counter
        uint32_t slotIndex = 0;             ///< Index used for handle stamping
    };

    // Returns topologically sorted type ids according to dependencies
    std::vector<TypeSystem::TypeID> topoOrder() const;

    // Get slot by type (internal)
    const ServiceSlot* getSlot(const TypeSystem::TypeID& tid) const;
    ServiceSlot* getSlot(const TypeSystem::TypeID& tid);

    std::unordered_map<TypeSystem::TypeID, ServiceSlot> _slots;  ///< Type -> slot mapping
    uint32_t _nextSlotIndex = 0;                                 ///< Counter for unique slot indices
};

}  // namespace Core
}  // namespace EntropyEngine
