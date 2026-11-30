#pragma once

#include "sim/components.hpp"
#include <cstddef>
#include <entt/entity/registry.hpp>
#include <utility>

namespace db::sim
{
class World
{
  public:
    using Entity = entt::entity;

    [[nodiscard]] Entity create()
    {
        ++entity_count_;
        return registry_.create();
    }
    void destroy(Entity entity)
    {
        if (registry_.valid(entity))
        {
            registry_.destroy(entity);
            --entity_count_;
        }
    }
    void clear()
    {
        registry_.clear();
        entity_count_ = 0;
    }

    [[nodiscard]] bool valid(Entity entity) const noexcept
    {
        return registry_.valid(entity);
    }

    template <typename Component> [[nodiscard]] bool has(Entity entity) const
    {
        return registry_.all_of<Component>(entity);
    }

    template <typename Component, typename... Arguments>
    decltype(auto) emplace(Entity entity, Arguments&&... arguments)
    {
        return registry_.emplace<Component>(entity, std::forward<Arguments>(arguments)...);
    }

    template <typename Component> [[nodiscard]] decltype(auto) get(Entity entity)
    {
        return registry_.get<Component>(entity);
    }

    template <typename Component> [[nodiscard]] decltype(auto) get(Entity entity) const
    {
        return registry_.get<Component>(entity);
    }

    template <typename... Components> [[nodiscard]] auto view()
    {
        return registry_.view<Components...>();
    }

    template <typename... Components> [[nodiscard]] auto view() const
    {
        return registry_.view<Components...>();
    }

    [[nodiscard]] std::size_t entity_count() const noexcept
    {
        return entity_count_;
    }

  private:
    entt::registry registry_;
    std::size_t entity_count_{0};
};
} // namespace db::sim
