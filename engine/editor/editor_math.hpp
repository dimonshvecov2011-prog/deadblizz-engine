#pragma once
#include "renderer/render_settings.hpp"
#include "shared/components.hpp"
#include <array>
#include <optional>
namespace db::editor::math
{
using Matrix = std::array<float, 16>;
using Vector = std::array<float, 3>;
[[nodiscard]] Matrix identity() noexcept;
[[nodiscard]] Matrix multiply(const Matrix& left, const Matrix& right) noexcept;
[[nodiscard]] Matrix entity_matrix(const game::Transform& transform) noexcept;
[[nodiscard]] Matrix view_matrix(const renderer::CameraSettings& camera) noexcept;
[[nodiscard]] Matrix projection_matrix(const renderer::CameraSettings& camera,
                                       float aspect) noexcept;
[[nodiscard]] Matrix view_projection(const renderer::CameraSettings& camera, float aspect) noexcept;
[[nodiscard]] std::optional<Matrix> inverse(const Matrix& matrix) noexcept;
[[nodiscard]] Vector transform_point(const Matrix& matrix, Vector point) noexcept;
[[nodiscard]] std::optional<Vector>
project(const Matrix& view_projection, Vector point, float width, float height) noexcept;
[[nodiscard]] std::optional<std::array<Vector, 2>>
ray(const Matrix& view_projection, float x, float y, float width, float height) noexcept;
} // namespace db::editor::math
