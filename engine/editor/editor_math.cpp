#include "editor/editor_math.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
namespace db::editor::math
{
namespace
{
constexpr float PI = 3.14159265358979323846F;
Vector normalize(Vector value) noexcept
{
    const float length = std::sqrt(value[0] * value[0] + value[1] * value[1] + value[2] * value[2]);
    if (length <= 1.0e-7F)
    {
        return {0.0F, 0.0F, -1.0F};
    }
    return {value[0] / length, value[1] / length, value[2] / length};
}
Vector cross(Vector a, Vector b) noexcept
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
float dot(Vector a, Vector b) noexcept
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
} // namespace
Matrix identity() noexcept
{
    Matrix result{};
    result[0] = result[5] = result[10] = result[15] = 1.0F;
    return result;
}
Matrix multiply(const Matrix& left, const Matrix& right) noexcept
{
    Matrix result{};
    for (std::size_t column = 0; column < 4; ++column)
    {
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t inner = 0; inner < 4; ++inner)
            {
                result[column * 4 + row] += left[inner * 4 + row] * right[column * 4 + inner];
            }
        }
    }
    return result;
}
Matrix entity_matrix(const game::Transform& transform) noexcept
{
    const float x = transform.rotation.x;
    const float y = transform.rotation.y;
    const float z = transform.rotation.z;
    const float cx = std::cos(x), sx = std::sin(x);
    const float cy = std::cos(y), sy = std::sin(y);
    const float cz = std::cos(z), sz = std::sin(z);
    Matrix rotation = identity();
    // Rz * Ry * Rx (Euler XYZ), followed by per-axis scale.
    rotation[0] = cz * cy;
    rotation[1] = sz * cy;
    rotation[2] = -sy;
    rotation[4] = cz * sy * sx - sz * cx;
    rotation[5] = sz * sy * sx + cz * cx;
    rotation[6] = cy * sx;
    rotation[8] = cz * sy * cx + sz * sx;
    rotation[9] = sz * sy * cx - cz * sx;
    rotation[10] = cy * cx;
    for (std::size_t row = 0; row < 3; ++row)
    {
        rotation[row] *= transform.scale.x;
        rotation[4 + row] *= transform.scale.y;
        rotation[8 + row] *= transform.scale.z;
    }
    rotation[12] = transform.position.x;
    rotation[13] = transform.position.y;
    rotation[14] = transform.position.z;
    return rotation;
}
Matrix view_matrix(const renderer::CameraSettings& camera) noexcept
{
    const float distance = std::max(camera.horizontal_distance, 0.05F);
    const Vector target{camera.target[0], camera.target[1], camera.target[2]};
    const Vector eye{target[0] + std::sin(camera.yaw_radians) * distance,
                     target[1] + std::max(camera.height, 0.05F),
                     target[2] + std::cos(camera.yaw_radians) * distance};
    const Vector forward = normalize({target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]});
    const Vector right = normalize(cross(forward, {0.0F, 1.0F, 0.0F}));
    const Vector up = cross(right, forward);
    Matrix view{};
    view[0] = right[0];
    view[1] = up[0];
    view[2] = -forward[0];
    view[4] = right[1];
    view[5] = up[1];
    view[6] = -forward[1];
    view[8] = right[2];
    view[9] = up[2];
    view[10] = -forward[2];
    view[12] = -dot(right, eye);
    view[13] = -dot(up, eye);
    view[14] = dot(forward, eye);
    view[15] = 1.0F;
    return view;
}
Matrix projection_matrix(const renderer::CameraSettings& camera, float aspect) noexcept
{
    const float safe_aspect = std::max(aspect, 1.0e-4F);
    const float fov = std::clamp(camera.vertical_fov_degrees, 10.0F, 120.0F);
    const float focal = 1.0F / std::tan(fov * (PI / 360.0F));
    constexpr float near_plane = 0.1F;
    constexpr float far_plane = 1000.0F;
    Matrix projection{};
    projection[0] = focal / safe_aspect;
    projection[5] = -focal;
    projection[10] = far_plane / (near_plane - far_plane);
    projection[11] = -1.0F;
    projection[14] = far_plane * near_plane / (near_plane - far_plane);
    return projection;
}
Matrix view_projection(const renderer::CameraSettings& camera, float aspect) noexcept
{
    return multiply(projection_matrix(camera, aspect), view_matrix(camera));
}
std::optional<Matrix> inverse(const Matrix& matrix) noexcept
{
    float augmented[4][8]{};
    for (std::size_t row = 0; row < 4; ++row)
    {
        for (std::size_t column = 0; column < 4; ++column)
        {
            augmented[row][column] = matrix[column * 4 + row];
        }
        augmented[row][row + 4] = 1.0F;
    }
    for (std::size_t column = 0; column < 4; ++column)
    {
        std::size_t pivot = column;
        for (std::size_t row = column + 1; row < 4; ++row)
        {
            if (std::fabs(augmented[row][column]) > std::fabs(augmented[pivot][column]))
                pivot = row;
        }
        if (std::fabs(augmented[pivot][column]) < 1.0e-9F)
            return std::nullopt;
        if (pivot != column)
        {
            for (std::size_t index = 0; index < 8; ++index)
                std::swap(augmented[pivot][index], augmented[column][index]);
        }
        const float divisor = augmented[column][column];
        for (float& value : augmented[column])
            value /= divisor;
        for (std::size_t row = 0; row < 4; ++row)
        {
            if (row == column)
                continue;
            const float factor = augmented[row][column];
            for (std::size_t index = 0; index < 8; ++index)
                augmented[row][index] -= factor * augmented[column][index];
        }
    }
    Matrix result{};
    for (std::size_t row = 0; row < 4; ++row)
        for (std::size_t column = 0; column < 4; ++column)
            result[column * 4 + row] = augmented[row][column + 4];
    return result;
}
Vector transform_point(const Matrix& matrix, Vector point) noexcept
{
    const float x = matrix[0] * point[0] + matrix[4] * point[1] + matrix[8] * point[2] + matrix[12];
    const float y = matrix[1] * point[0] + matrix[5] * point[1] + matrix[9] * point[2] + matrix[13];
    const float z =
        matrix[2] * point[0] + matrix[6] * point[1] + matrix[10] * point[2] + matrix[14];
    const float w =
        matrix[3] * point[0] + matrix[7] * point[1] + matrix[11] * point[2] + matrix[15];
    if (std::fabs(w) > 1.0e-7F && w != 1.0F)
        return {x / w, y / w, z / w};
    return {x, y, z};
}
std::optional<Vector> project(const Matrix& vp, Vector point, float width, float height) noexcept
{
    if (width <= 0.0F || height <= 0.0F)
        return std::nullopt;
    const float x = vp[0] * point[0] + vp[4] * point[1] + vp[8] * point[2] + vp[12];
    const float y = vp[1] * point[0] + vp[5] * point[1] + vp[9] * point[2] + vp[13];
    const float z = vp[2] * point[0] + vp[6] * point[1] + vp[10] * point[2] + vp[14];
    const float w = vp[3] * point[0] + vp[7] * point[1] + vp[11] * point[2] + vp[15];
    if (w <= 1.0e-5F)
        return std::nullopt;
    return Vector{(x / w * 0.5F + 0.5F) * width, (0.5F - y / w * 0.5F) * height, z / w};
}
std::optional<std::array<Vector, 2>>
ray(const Matrix& vp, float x, float y, float width, float height) noexcept
{
    if (width <= 0.0F || height <= 0.0F)
        return std::nullopt;
    const auto inverted = inverse(vp);
    if (!inverted)
        return std::nullopt;
    const float nx = 2.0F * x / width - 1.0F;
    const float ny = 1.0F - 2.0F * y / height;
    const auto point = [&inverted, nx, ny](float depth) -> Vector
    {
        const Matrix& m = *inverted;
        const float px = m[0] * nx + m[4] * ny + m[8] * depth + m[12];
        const float py = m[1] * nx + m[5] * ny + m[9] * depth + m[13];
        const float pz = m[2] * nx + m[6] * ny + m[10] * depth + m[14];
        const float pw = m[3] * nx + m[7] * ny + m[11] * depth + m[15];
        return {px / pw, py / pw, pz / pw};
    };
    return std::array<Vector, 2>{point(0.0F), point(1.0F)};
}
} // namespace db::editor::math
