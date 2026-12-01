#pragma once

#include "sim/components.hpp"
#include <cstddef>
#include <cstdint>
#include <entt/entity/registry.hpp>
#include <string>
#include <unordered_map>
#include <utility>

namespace db::sim
{
class World
{
  public:
    using Entity = entt::entity;

    [[nodiscard]] Entity create()
    {
        if (next_stable_id_ == 0)
        {
            return entt::null;
        }
        return create_with_id(next_stable_id_, "Entity " + std::to_string(next_stable_id_));
    }

    [[nodiscard]] Entity create_with_id(std::uint64_t stable_id, std::string name)
    {
        if (stable_id == 0 || stable_to_entity_.contains(stable_id))
        {
            return entt::null;
        }
        const Entity entity = registry_.create();
        registry_.emplace<StableEntityId>(entity, StableEntityId{stable_id});
        registry_.emplace<Name>(entity, Name{std::move(name)});
        stable_to_entity_.emplace(stable_id, entity);
        ++entity_count_;
        if (stable_id == UINT64_MAX)
        {
            next_stable_id_ = 0;
        }
        else if (next_stable_id_ != 0 && next_stable_id_ <= stable_id)
        {
            next_stable_id_ = stable_id + 1;
        }
        return entity;
    }

    void destroy(Entity entity)
    {
        if (registry_.valid(entity))
        {
            if (registry_.all_of<StableEntityId>(entity))
            {
                stable_to_entity_.erase(registry_.get<StableEntityId>(entity).value);
            }
            registry_.destroy(entity);
            --entity_count_;
        }
    }

    void clear()
    {
        registry_.clear();
        stable_to_entity_.clear();
        entity_count_ = 0;
        next_stable_id_ = 1;
    }

    [[nodiscard]] bool valid(Entity entity) const noexcept
    {
        return registry_.valid(entity);
    }

    [[nodiscard]] Entity find(std::uint64_t stable_id) const noexcept
    {
        const auto found = stable_to_entity_.find(stable_id);
        return found == stable_to_entity_.end() ? entt::null : found->second;
    }

    [[nodiscard]] std::uint64_t stable_id(Entity entity) const noexcept
    {
        return registry_.valid(entity) && registry_.all_of<StableEntityId>(entity)
                   ? registry_.get<StableEntityId>(entity).value
                   : 0;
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

    template <typename Component> bool remove(Entity entity)
    {
        if (!registry_.valid(entity) || !registry_.all_of<Component>(entity))
        {
            return false;
        }
        registry_.remove<Component>(entity);
        return true;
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
    std::unordered_map<std::uint64_t, Entity> stable_to_entity_;
    std::size_t entity_count_{0};
    std::uint64_t next_stable_id_{1};
};
} // namespace db::sim
