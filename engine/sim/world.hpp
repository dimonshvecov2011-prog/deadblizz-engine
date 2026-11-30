#pragma once

#include "sim/components.hpp"
#include <cstddef>
#include <entt/entity/registry.hpp>

namespace db::sim
{
class World
{
  public:
    using Entity = entt::entity;

    [[nodiscard]] Entity create() { return registry_.create(); }
    void destroy(Entity entity) { registry_.destroy(entity); }

    template <typename Component, typename... Arguments>
    Component& emplace(Entity entity, Arguments&&... arguments)
    {
        return registry_.emplace<Component>(entity, static_cast<Arguments&&>(arguments)...);
    }

    template <typename Component>
    [[nodiscard]] Component& get(Entity entity)
    {
        return registry_.get<Component>(entity);
    }

    template <typename Component>
    [[nodiscard]] const Component& get(Entity entity) const
    {
        return registry_.get<Component>(entity);
    }

    template <typename... Components>
    [[nodiscard]] auto view()
    {
        return registry_.view<Components...>();
    }

    template <typename... Components>
    [[nodiscard]] auto view() const
    {
        return registry_.view<Components...>();
    }

    [[nodiscard]] std::size_t entity_count() const noexcept { return registry_.alive(); }
    [[nodiscard]] entt::registry& registry() noexcept { return registry_; }
    [[nodiscard]] const entt::registry& registry() const noexcept { return registry_; }

  private:
    entt::registry registry_;
};
} // namespace db::sim
