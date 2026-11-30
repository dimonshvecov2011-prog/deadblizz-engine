#pragma once

#include "sim/scene.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace db::sim
{
struct SceneCommand
{
    std::string label;
    SceneDocument before;
    SceneDocument after;
};

class SceneHistory final
{
  public:
    static constexpr std::size_t DEFAULT_CAPACITY = 256;
    static constexpr std::size_t MINIMUM_CAPACITY = 100;

    explicit SceneHistory(std::size_t capacity = DEFAULT_CAPACITY);
    void commit(std::string label, SceneDocument before, SceneDocument after);
    [[nodiscard]] std::optional<SceneDocument> undo();
    [[nodiscard]] std::optional<SceneDocument> redo();
    [[nodiscard]] bool can_undo() const noexcept;
    [[nodiscard]] bool can_redo() const noexcept;
    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] std::size_t cursor() const noexcept;

  private:
    std::size_t capacity_;
    std::size_t cursor_{0};
    std::vector<SceneCommand> commands_;
};
} // namespace db::sim
