#pragma once

#include "shared/components.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace db::game::network
{
inline constexpr std::uint16_t PROTOCOL_VERSION = 1;
inline constexpr std::size_t MAX_PACKET_BYTES = 1200;
inline constexpr std::size_t MAX_PLAYER_NAME_BYTES = 32;
inline constexpr std::size_t MAX_SCENE_NAME_BYTES = 128;
inline constexpr std::size_t MAX_DISCONNECT_MESSAGE_BYTES = 128;
inline constexpr std::size_t MAX_SCENE_TRANSFER_BYTES = 1024 * 1024;
inline constexpr std::size_t MAX_SCENE_CHUNK_BYTES = 1024;
inline constexpr std::uint8_t KNOWN_INPUT_BUTTON_BITS = 0x01;

enum class MessageType : std::uint8_t
{
    Hello = 1,
    Welcome = 2,
    Input = 3,
    Snapshot = 4,
    Disconnect = 5,
    SceneChunk = 6
};

struct Hello
{
    std::uint16_t version{PROTOCOL_VERSION};
    std::string player_name;
};

struct Welcome
{
    std::uint16_t version{PROTOCOL_VERSION};
    std::uint32_t player_network_id{0};
    std::uint64_t server_tick{0};
    std::string scene_name;
    std::uint32_t scene_transfer_id{0};
    std::uint16_t scene_chunk_count{0};
    std::uint32_t scene_byte_count{0};
    std::uint64_t scene_hash{0};
};

struct Input
{
    std::vector<game::InputCommand> commands;
};

struct SnapshotEntity
{
    // Bit 0: player; bit 1: grounded. No other bits are currently defined.
    std::uint8_t flags{0};
    std::uint32_t network_id{0};
    std::uint64_t stable_id{0};
    game::Transform transform{};
    game::Vec3 velocity{};
};

struct Snapshot
{
    std::uint64_t tick{0};
    std::uint64_t acknowledged_input_tick{0};
    std::uint32_t sequence{0};
    std::uint8_t part_index{0};
    std::uint8_t part_count{1};
    std::vector<SnapshotEntity> entities;
    std::vector<std::uint32_t> removed_network_ids;
    std::vector<std::uint64_t> removed_stable_ids;
};

struct Disconnect
{
    std::uint8_t reason{0};
    std::string message;
};

struct SceneChunk
{
    std::uint32_t transfer_id{0};
    std::uint16_t index{0};
    std::uint16_t count{0};
    std::uint32_t total_bytes{0};
    std::uint64_t scene_hash{0};
    std::vector<std::uint8_t> bytes;
};

using Message = std::variant<Hello, Welcome, Input, Snapshot, Disconnect, SceneChunk>;

struct DecodeResult
{
    std::optional<Message> message;
    std::string error;

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return message.has_value();
    }
};

[[nodiscard]] std::optional<std::vector<std::uint8_t>> encode(const Message& message,
                                                              std::string* error = nullptr);
[[nodiscard]] DecodeResult decode(std::span<const std::uint8_t> packet);
} // namespace db::game::network
