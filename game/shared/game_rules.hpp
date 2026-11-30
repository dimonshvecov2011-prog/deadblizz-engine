#pragma once

namespace db::game
{
inline constexpr char GAME_TITLE[] = "Deadblizz";
inline constexpr int INITIAL_WINDOW_WIDTH = 1280;
inline constexpr int INITIAL_WINDOW_HEIGHT = 720;

inline constexpr float PLAYER_CAPSULE_RADIUS = 0.4F;
inline constexpr float PLAYER_CAPSULE_HEIGHT = 1.8F;
inline constexpr float PLAYER_MOVE_SPEED = 5.0F;
inline constexpr float PLAYER_MOVE_ACCELERATION = 24.0F;
inline constexpr float PLAYER_GRAVITY = 9.81F;
inline constexpr float PLAYER_JUMP_SPEED = 5.0F;
inline constexpr float PLAYER_MAX_SLOPE_DEGREES = 45.0F;

inline constexpr float SCENE_CHUNK_GROUND_HALF_EXTENT = 32.0F;
inline constexpr float SCENE_GROUND_THICKNESS = 0.2F;
} // namespace db::game
