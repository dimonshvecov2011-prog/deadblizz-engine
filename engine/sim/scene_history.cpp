#include "sim/scene_history.hpp"

#include <algorithm>
#include <utility>

namespace db::sim
{
SceneHistory::SceneHistory(std::size_t capacity) : capacity_(std::max(capacity, MINIMUM_CAPACITY))
{
}

void SceneHistory::commit(std::string label, SceneDocument before, SceneDocument after)
{
    if (before == after)
    {
        return;
    }
    commands_.erase(commands_.begin() + static_cast<std::ptrdiff_t>(cursor_), commands_.end());
    commands_.push_back({std::move(label), std::move(before), std::move(after)});
    cursor_ = commands_.size();
    if (commands_.size() > capacity_)
    {
        const std::size_t excess = commands_.size() - capacity_;
        commands_.erase(commands_.begin(), commands_.begin() + static_cast<std::ptrdiff_t>(excess));
        cursor_ -= excess;
    }
}

std::optional<SceneDocument> SceneHistory::undo()
{
    if (!can_undo())
    {
        return std::nullopt;
    }
    --cursor_;
    return commands_[cursor_].before;
}

std::optional<SceneDocument> SceneHistory::redo()
{
    if (!can_redo())
    {
        return std::nullopt;
    }
    const SceneDocument result = commands_[cursor_].after;
    ++cursor_;
    return result;
}

bool SceneHistory::can_undo() const noexcept
{
    return cursor_ > 0;
}

bool SceneHistory::can_redo() const noexcept
{
    return cursor_ < commands_.size();
}

std::size_t SceneHistory::size() const noexcept
{
    return commands_.size();
}

std::size_t SceneHistory::cursor() const noexcept
{
    return cursor_;
}
} // namespace db::sim
