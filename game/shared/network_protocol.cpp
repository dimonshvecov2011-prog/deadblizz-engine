#include "shared/network_protocol.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <type_traits>
#include <utility>

namespace db::game::network
{
namespace
{
constexpr std::uint8_t MAGIC[] = {'D', 'B', 'N'};
constexpr double TWO_PI = 2.0 * std::numbers::pi_v<double>;
constexpr double CELL_METERS = 64.0;
constexpr std::int64_t CELL_CENTIMETERS = 6400;
constexpr std::uint8_t ENTITY_FLAGS_MASK = 0x03;

class Writer
{
  public:
    void u8(std::uint8_t value)
    {
        bytes_.push_back(value);
    }
    void u16(std::uint16_t value)
    {
        u8(static_cast<std::uint8_t>(value & 0xffU));
        u8(static_cast<std::uint8_t>((value >> 8U) & 0xffU));
    }
    void u32(std::uint32_t value)
    {
        for (unsigned shift = 0; shift < 32; shift += 8)
        {
            u8(static_cast<std::uint8_t>((value >> shift) & 0xffU));
        }
    }
    void u64(std::uint64_t value)
    {
        for (unsigned shift = 0; shift < 64; shift += 8)
        {
            u8(static_cast<std::uint8_t>((value >> shift) & 0xffU));
        }
    }
    void text(const std::string& value)
    {
        bytes_.insert(bytes_.end(), value.begin(), value.end());
    }
    [[nodiscard]] std::vector<std::uint8_t> take()
    {
        return std::move(bytes_);
    }

  private:
    std::vector<std::uint8_t> bytes_;
};

class Reader
{
  public:
    explicit Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    bool u8(std::uint8_t& value)
    {
        if (offset_ >= bytes_.size())
        {
            return false;
        }
        value = bytes_[offset_++];
        return true;
    }
    bool u16(std::uint16_t& value)
    {
        std::uint8_t a = 0;
        std::uint8_t b = 0;
        if (!u8(a) || !u8(b))
        {
            return false;
        }
        value = static_cast<std::uint16_t>(static_cast<std::uint16_t>(a) |
                                           (static_cast<std::uint16_t>(b) << 8U));
        return true;
    }
    bool u32(std::uint32_t& value)
    {
        value = 0;
        for (unsigned shift = 0; shift < 32; shift += 8)
        {
            std::uint8_t byte = 0;
            if (!u8(byte))
            {
                return false;
            }
            value |= static_cast<std::uint32_t>(byte) << shift;
        }
        return true;
    }
    bool u64(std::uint64_t& value)
    {
        value = 0;
        for (unsigned shift = 0; shift < 64; shift += 8)
        {
            std::uint8_t byte = 0;
            if (!u8(byte))
            {
                return false;
            }
            value |= static_cast<std::uint64_t>(byte) << shift;
        }
        return true;
    }
    bool raw(std::size_t length, std::string& value)
    {
        if (length > remaining())
        {
            return false;
        }
        value.assign(reinterpret_cast<const char*>(bytes_.data() + offset_), length);
        offset_ += length;
        return true;
    }
    [[nodiscard]] std::size_t remaining() const
    {
        return bytes_.size() - offset_;
    }

  private:
    std::span<const std::uint8_t> bytes_;
    std::size_t offset_{0};
};

bool valid_utf8(const std::string& text)
{
    const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
    std::size_t i = 0;
    while (i < text.size())
    {
        const unsigned char first = bytes[i];
        if (first <= 0x7fU)
        {
            ++i;
            continue;
        }
        std::size_t count = 0;
        std::uint32_t codepoint = 0;
        if (first >= 0xc2U && first <= 0xdfU)
        {
            count = 2;
            codepoint = first & 0x1fU;
        }
        else if (first >= 0xe0U && first <= 0xefU)
        {
            count = 3;
            codepoint = first & 0x0fU;
        }
        else if (first >= 0xf0U && first <= 0xf4U)
        {
            count = 4;
            codepoint = first & 0x07U;
        }
        else
        {
            return false;
        }
        if (count > text.size() - i)
        {
            return false;
        }
        for (std::size_t j = 1; j < count; ++j)
        {
            const unsigned char next = bytes[i + j];
            if ((next & 0xc0U) != 0x80U)
            {
                return false;
            }
            codepoint = (codepoint << 6U) | (next & 0x3fU);
        }
        if ((count == 2 && codepoint < 0x80U) || (count == 3 && codepoint < 0x800U) ||
            (count == 4 && codepoint < 0x10000U) || codepoint > 0x10ffffU ||
            (codepoint >= 0xd800U && codepoint <= 0xdfffU))
        {
            return false;
        }
        i += count;
    }
    return true;
}

void write_string(Writer& writer, const std::string& text)
{
    writer.u8(static_cast<std::uint8_t>(text.size()));
    writer.text(text);
}

bool read_string(Reader& reader, std::size_t maximum, std::string& text)
{
    std::uint8_t length = 0;
    if (!reader.u8(length) || length > maximum || !reader.raw(length, text) || !valid_utf8(text))
    {
        return false;
    }
    return true;
}

std::int16_t signed16(std::uint16_t value)
{
    return std::bit_cast<std::int16_t>(value);
}
std::int32_t signed32(std::uint32_t value)
{
    return std::bit_cast<std::int32_t>(value);
}

bool quantize_unit(float value, std::int16_t& result)
{
    if (!std::isfinite(value) || value < -1.0F || value > 1.0F)
    {
        return false;
    }
    result = static_cast<std::int16_t>(std::lround(static_cast<double>(value) * 32767.0));
    return true;
}

bool quantize_yaw(float yaw, std::uint16_t& result)
{
    if (!std::isfinite(yaw) || yaw < 0.0F || static_cast<double>(yaw) >= TWO_PI)
    {
        return false;
    }
    auto quantized = std::llround(static_cast<double>(yaw) * 65536.0 / TWO_PI);
    quantized %= 65536;
    if (quantized < 0)
    {
        quantized += 65536;
    }
    result = static_cast<std::uint16_t>(quantized);
    return true;
}

bool quantize_position_axis(float position, std::int32_t& chunk, std::uint16_t& local_cm)
{
    if (!std::isfinite(position))
    {
        return false;
    }
    const double coordinate = static_cast<double>(position);
    const double chunk_value = std::floor(coordinate / CELL_METERS);
    if (chunk_value < static_cast<double>(std::numeric_limits<std::int32_t>::min()) ||
        chunk_value > static_cast<double>(std::numeric_limits<std::int32_t>::max()))
    {
        return false;
    }
    auto centimeter = std::llround((coordinate - chunk_value * CELL_METERS) * 100.0);
    auto normalized_chunk = static_cast<std::int64_t>(chunk_value);
    if (centimeter == CELL_CENTIMETERS)
    {
        ++normalized_chunk;
        centimeter = 0;
    }
    if (normalized_chunk < std::numeric_limits<std::int32_t>::min() ||
        normalized_chunk > std::numeric_limits<std::int32_t>::max() || centimeter < 0 ||
        centimeter >= CELL_CENTIMETERS)
    {
        return false;
    }
    chunk = static_cast<std::int32_t>(normalized_chunk);
    local_cm = static_cast<std::uint16_t>(centimeter);
    return true;
}

bool quantize_velocity(float velocity, std::int16_t& result)
{
    if (!std::isfinite(velocity))
    {
        return false;
    }
    const double centimeters = std::round(static_cast<double>(velocity) * 100.0);
    if (centimeters < std::numeric_limits<std::int16_t>::min() ||
        centimeters > std::numeric_limits<std::int16_t>::max())
    {
        return false;
    }
    result = static_cast<std::int16_t>(centimeters);
    return true;
}

bool write_entity(Writer& writer, const SnapshotEntity& entity)
{
    if ((entity.flags & ~ENTITY_FLAGS_MASK) != 0 ||
        (entity.network_id == 0 && entity.stable_id == 0))
    {
        return false;
    }
    const auto& transform = entity.transform;
    if (!std::isfinite(transform.position.x) || !std::isfinite(transform.position.y) ||
        !std::isfinite(transform.position.z) || !std::isfinite(transform.rotation.x) ||
        !std::isfinite(transform.rotation.y) || !std::isfinite(transform.rotation.z) ||
        !std::isfinite(transform.scale.x) || !std::isfinite(transform.scale.y) ||
        !std::isfinite(transform.scale.z))
    {
        return false;
    }
    std::int32_t chunks[3]{};
    std::uint16_t locals[3]{};
    if (!quantize_position_axis(transform.position.x, chunks[0], locals[0]) ||
        !quantize_position_axis(transform.position.y, chunks[1], locals[1]) ||
        !quantize_position_axis(transform.position.z, chunks[2], locals[2]))
    {
        return false;
    }
    std::uint16_t yaw = 0;
    std::int16_t velocity[3]{};
    if (!quantize_yaw(transform.rotation.y, yaw) ||
        !quantize_velocity(entity.velocity.x, velocity[0]) ||
        !quantize_velocity(entity.velocity.y, velocity[1]) ||
        !quantize_velocity(entity.velocity.z, velocity[2]))
    {
        return false;
    }
    writer.u8(entity.flags);
    writer.u32(entity.network_id);
    writer.u64(entity.stable_id);
    for (std::size_t axis = 0; axis < 3; ++axis)
    {
        writer.u32(std::bit_cast<std::uint32_t>(chunks[axis]));
        writer.u16(locals[axis]);
    }
    writer.u16(yaw);
    for (const auto component : velocity)
    {
        writer.u16(std::bit_cast<std::uint16_t>(component));
    }
    return true;
}

bool read_entity(Reader& reader, SnapshotEntity& entity)
{
    std::uint8_t flags = 0;
    std::uint32_t network_id = 0;
    std::uint64_t stable_id = 0;
    std::int32_t chunks[3]{};
    std::uint16_t locals[3]{};
    std::uint16_t yaw = 0;
    std::int16_t velocity[3]{};
    if (!reader.u8(flags) || !reader.u32(network_id) || !reader.u64(stable_id))
    {
        return false;
    }
    for (std::size_t axis = 0; axis < 3; ++axis)
    {
        std::uint32_t encoded_chunk = 0;
        if (!reader.u32(encoded_chunk) || !reader.u16(locals[axis]))
        {
            return false;
        }
        chunks[axis] = signed32(encoded_chunk);
        if (locals[axis] >= CELL_CENTIMETERS)
        {
            return false;
        }
    }
    if (!reader.u16(yaw))
    {
        return false;
    }
    for (auto& component : velocity)
    {
        std::uint16_t encoded = 0;
        if (!reader.u16(encoded))
        {
            return false;
        }
        component = signed16(encoded);
    }
    if ((flags & ~ENTITY_FLAGS_MASK) != 0 || (network_id == 0 && stable_id == 0))
    {
        return false;
    }
    entity.flags = flags;
    entity.network_id = network_id;
    entity.stable_id = stable_id;
    entity.transform.position = {
        static_cast<float>(static_cast<double>(chunks[0]) * CELL_METERS + locals[0] / 100.0),
        static_cast<float>(static_cast<double>(chunks[1]) * CELL_METERS + locals[1] / 100.0),
        static_cast<float>(static_cast<double>(chunks[2]) * CELL_METERS + locals[2] / 100.0)};
    entity.transform.rotation = {
        0.0F, static_cast<float>(static_cast<double>(yaw) * TWO_PI / 65536.0), 0.0F};
    entity.transform.scale = {1.0F, 1.0F, 1.0F};
    entity.velocity = {static_cast<float>(velocity[0]) / 100.0F,
                       static_cast<float>(velocity[1]) / 100.0F,
                       static_cast<float>(velocity[2]) / 100.0F};
    return true;
}

bool valid_scene_transfer(std::uint32_t transfer_id,
                          std::uint16_t chunk_count,
                          std::uint32_t total_bytes,
                          std::uint64_t scene_hash)
{
    if (transfer_id == 0 && chunk_count == 0 && total_bytes == 0 && scene_hash == 0)
    {
        return true;
    }
    if (transfer_id == 0 || chunk_count == 0 || total_bytes == 0 || scene_hash == 0 ||
        total_bytes > MAX_SCENE_TRANSFER_BYTES)
    {
        return false;
    }
    const auto expected_count =
        (static_cast<std::size_t>(total_bytes) + MAX_SCENE_CHUNK_BYTES - 1) / MAX_SCENE_CHUNK_BYTES;
    return expected_count == chunk_count;
}

void fail(std::string* error, const char* message)
{
    if (error != nullptr)
    {
        *error = message;
    }
}

DecodeResult decode_failure(const char* message)
{
    return {std::nullopt, message};
}
} // namespace

std::optional<std::vector<std::uint8_t>> encode(const Message& message, std::string* error)
{
    if (error != nullptr)
    {
        error->clear();
    }
    Writer writer;
    for (const auto byte : MAGIC)
    {
        writer.u8(byte);
    }
    writer.u16(PROTOCOL_VERSION);
    MessageType type{};
    bool valid = std::visit(
        [&writer, &type](const auto& value) -> bool
        {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, Hello>)
            {
                type = MessageType::Hello;
                if (value.version != PROTOCOL_VERSION ||
                    value.player_name.size() > MAX_PLAYER_NAME_BYTES ||
                    !valid_utf8(value.player_name))
                {
                    return false;
                }
                writer.u16(value.version);
                write_string(writer, value.player_name);
                return true;
            }
            else if constexpr (std::is_same_v<T, Welcome>)
            {
                type = MessageType::Welcome;
                if (value.version != PROTOCOL_VERSION ||
                    value.scene_name.size() > MAX_SCENE_NAME_BYTES ||
                    !valid_utf8(value.scene_name) ||
                    !valid_scene_transfer(value.scene_transfer_id,
                                          value.scene_chunk_count,
                                          value.scene_byte_count,
                                          value.scene_hash))
                {
                    return false;
                }
                writer.u16(value.version);
                writer.u32(value.player_network_id);
                writer.u64(value.server_tick);
                write_string(writer, value.scene_name);
                writer.u32(value.scene_transfer_id);
                writer.u16(value.scene_chunk_count);
                writer.u32(value.scene_byte_count);
                writer.u64(value.scene_hash);
                return true;
            }
            else if constexpr (std::is_same_v<T, Input>)
            {
                type = MessageType::Input;
                if (value.commands.empty() || value.commands.size() > 3)
                {
                    return false;
                }
                writer.u8(static_cast<std::uint8_t>(value.commands.size()));
                for (const auto& command : value.commands)
                {
                    std::int16_t move_x = 0;
                    std::int16_t move_z = 0;
                    std::uint16_t yaw = 0;
                    if (!quantize_unit(command.move_x, move_x) ||
                        !quantize_unit(command.move_z, move_z) ||
                        !quantize_yaw(command.aim_yaw, yaw) ||
                        (command.buttons & ~KNOWN_INPUT_BUTTON_BITS) != 0)
                    {
                        return false;
                    }
                    writer.u64(command.tick);
                    writer.u16(std::bit_cast<std::uint16_t>(move_x));
                    writer.u16(std::bit_cast<std::uint16_t>(move_z));
                    writer.u16(yaw);
                    writer.u8(command.buttons);
                }
                return true;
            }
            else if constexpr (std::is_same_v<T, Snapshot>)
            {
                type = MessageType::Snapshot;
                if (value.part_count == 0 || value.part_index >= value.part_count ||
                    value.entities.size() > std::numeric_limits<std::uint16_t>::max() ||
                    value.removed_network_ids.size() > std::numeric_limits<std::uint16_t>::max() ||
                    value.removed_stable_ids.size() > std::numeric_limits<std::uint16_t>::max())
                {
                    return false;
                }
                writer.u64(value.tick);
                writer.u64(value.acknowledged_input_tick);
                writer.u32(value.sequence);
                writer.u8(value.part_index);
                writer.u8(value.part_count);
                writer.u16(static_cast<std::uint16_t>(value.entities.size()));
                for (const auto& entity : value.entities)
                {
                    if (!write_entity(writer, entity))
                    {
                        return false;
                    }
                }
                writer.u16(static_cast<std::uint16_t>(value.removed_network_ids.size()));
                for (const auto id : value.removed_network_ids)
                {
                    if (id == 0)
                    {
                        return false;
                    }
                    writer.u32(id);
                }
                writer.u16(static_cast<std::uint16_t>(value.removed_stable_ids.size()));
                for (const auto id : value.removed_stable_ids)
                {
                    if (id == 0)
                    {
                        return false;
                    }
                    writer.u64(id);
                }
                return true;
            }
            else if constexpr (std::is_same_v<T, Disconnect>)
            {
                type = MessageType::Disconnect;
                if (value.message.size() > MAX_DISCONNECT_MESSAGE_BYTES ||
                    !valid_utf8(value.message))
                {
                    return false;
                }
                writer.u8(value.reason);
                write_string(writer, value.message);
                return true;
            }
            else
            {
                type = MessageType::SceneChunk;
                if (value.transfer_id == 0 || value.count == 0 || value.index >= value.count ||
                    value.bytes.empty() || value.bytes.size() > MAX_SCENE_CHUNK_BYTES ||
                    !valid_scene_transfer(
                        value.transfer_id, value.count, value.total_bytes, value.scene_hash))
                {
                    return false;
                }
                const std::size_t offset =
                    static_cast<std::size_t>(value.index) * MAX_SCENE_CHUNK_BYTES;
                const std::size_t expected_size = std::min(
                    MAX_SCENE_CHUNK_BYTES, static_cast<std::size_t>(value.total_bytes) - offset);
                if (value.bytes.size() != expected_size)
                {
                    return false;
                }
                writer.u32(value.transfer_id);
                writer.u16(value.index);
                writer.u16(value.count);
                writer.u32(value.total_bytes);
                writer.u64(value.scene_hash);
                for (const auto byte : value.bytes)
                {
                    writer.u8(byte);
                }
                return true;
            }
        },
        message);
    if (!valid)
    {
        fail(error, "invalid message field or value outside protocol bounds");
        return std::nullopt;
    }

    // The header is serialized explicitly after validating the message body.
    auto packet = writer.take();
    packet.insert(packet.begin() + 5, static_cast<std::uint8_t>(type));
    if (packet.size() > MAX_PACKET_BYTES)
    {
        fail(error, "encoded packet exceeds MAX_PACKET_BYTES");
        return std::nullopt;
    }
    return packet;
}

DecodeResult decode(std::span<const std::uint8_t> packet)
{
    if (packet.size() > MAX_PACKET_BYTES)
    {
        return decode_failure("packet exceeds MAX_PACKET_BYTES");
    }
    if (packet.size() < 6)
    {
        return decode_failure("truncated packet header");
    }
    if (packet[0] != MAGIC[0] || packet[1] != MAGIC[1] || packet[2] != MAGIC[2])
    {
        return decode_failure("invalid packet magic");
    }
    Reader reader(packet.subspan(3));
    std::uint16_t version = 0;
    std::uint8_t raw_type = 0;
    if (!reader.u16(version) || !reader.u8(raw_type))
    {
        return decode_failure("truncated packet header");
    }
    if (version != PROTOCOL_VERSION)
    {
        return decode_failure("unsupported protocol version");
    }
    if (raw_type < static_cast<std::uint8_t>(MessageType::Hello) ||
        raw_type > static_cast<std::uint8_t>(MessageType::SceneChunk))
    {
        return decode_failure("unknown message type");
    }

    Message message;
    bool valid = false;
    switch (static_cast<MessageType>(raw_type))
    {
    case MessageType::Hello:
    {
        Hello value;
        valid = reader.u16(value.version) && value.version == PROTOCOL_VERSION &&
                read_string(reader, MAX_PLAYER_NAME_BYTES, value.player_name);
        message = std::move(value);
        break;
    }
    case MessageType::Welcome:
    {
        Welcome value;
        valid = reader.u16(value.version) && value.version == PROTOCOL_VERSION &&
                reader.u32(value.player_network_id) && reader.u64(value.server_tick) &&
                read_string(reader, MAX_SCENE_NAME_BYTES, value.scene_name) &&
                reader.u32(value.scene_transfer_id) && reader.u16(value.scene_chunk_count) &&
                reader.u32(value.scene_byte_count) && reader.u64(value.scene_hash) &&
                valid_scene_transfer(value.scene_transfer_id,
                                     value.scene_chunk_count,
                                     value.scene_byte_count,
                                     value.scene_hash);
        message = std::move(value);
        break;
    }
    case MessageType::Input:
    {
        Input value;
        std::uint8_t count = 0;
        valid = reader.u8(count) && count >= 1 && count <= 3;
        for (std::uint8_t i = 0; valid && i < count; ++i)
        {
            game::InputCommand command;
            std::uint16_t move_x_bits = 0;
            std::uint16_t move_z_bits = 0;
            std::uint16_t yaw = 0;
            valid = reader.u64(command.tick) && reader.u16(move_x_bits) &&
                    reader.u16(move_z_bits) && reader.u16(yaw) && reader.u8(command.buttons) &&
                    (command.buttons & ~KNOWN_INPUT_BUTTON_BITS) == 0;
            if (valid)
            {
                const auto quantized_move_x = signed16(move_x_bits);
                const auto quantized_move_z = signed16(move_z_bits);
                valid = quantized_move_x >= -32767 && quantized_move_z >= -32767;
                if (!valid)
                {
                    break;
                }
                command.move_x = static_cast<float>(quantized_move_x) / 32767.0F;
                command.move_z = static_cast<float>(quantized_move_z) / 32767.0F;
                command.aim_yaw = static_cast<float>(static_cast<double>(yaw) * TWO_PI / 65536.0);
                value.commands.push_back(command);
            }
        }
        message = std::move(value);
        break;
    }
    case MessageType::Snapshot:
    {
        Snapshot value;
        std::uint16_t entity_count = 0;
        valid = reader.u64(value.tick) && reader.u64(value.acknowledged_input_tick) &&
                reader.u32(value.sequence) && reader.u8(value.part_index) &&
                reader.u8(value.part_count) && value.part_count != 0 &&
                value.part_index < value.part_count && reader.u16(entity_count);
        for (std::uint16_t i = 0; valid && i < entity_count; ++i)
        {
            SnapshotEntity entity;
            valid = read_entity(reader, entity);
            if (valid)
            {
                value.entities.push_back(entity);
            }
        }
        std::uint16_t removed_network_count = 0;
        valid = valid && reader.u16(removed_network_count);
        for (std::uint16_t i = 0; valid && i < removed_network_count; ++i)
        {
            std::uint32_t id = 0;
            valid = reader.u32(id) && id != 0;
            if (valid)
            {
                value.removed_network_ids.push_back(id);
            }
        }
        std::uint16_t removed_stable_count = 0;
        valid = valid && reader.u16(removed_stable_count);
        for (std::uint16_t i = 0; valid && i < removed_stable_count; ++i)
        {
            std::uint64_t id = 0;
            valid = reader.u64(id) && id != 0;
            if (valid)
            {
                value.removed_stable_ids.push_back(id);
            }
        }
        message = std::move(value);
        break;
    }
    case MessageType::Disconnect:
    {
        Disconnect value;
        valid = reader.u8(value.reason) &&
                read_string(reader, MAX_DISCONNECT_MESSAGE_BYTES, value.message);
        message = std::move(value);
        break;
    }
    case MessageType::SceneChunk:
    {
        SceneChunk value;
        valid = reader.u32(value.transfer_id) && reader.u16(value.index) &&
                reader.u16(value.count) && reader.u32(value.total_bytes) &&
                reader.u64(value.scene_hash) &&
                valid_scene_transfer(
                    value.transfer_id, value.count, value.total_bytes, value.scene_hash) &&
                value.index < value.count;
        const std::size_t offset = static_cast<std::size_t>(value.index) * MAX_SCENE_CHUNK_BYTES;
        const std::size_t expected_size =
            valid ? std::min(MAX_SCENE_CHUNK_BYTES,
                             static_cast<std::size_t>(value.total_bytes) - offset)
                  : 0;
        if (valid && expected_size <= reader.remaining())
        {
            value.bytes.reserve(expected_size);
            for (std::size_t index = 0; index < expected_size; ++index)
            {
                std::uint8_t byte = 0;
                valid = reader.u8(byte);
                if (!valid)
                {
                    break;
                }
                value.bytes.push_back(byte);
            }
        }
        else
        {
            valid = false;
        }
        message = std::move(value);
        break;
    }
    }
    if (!valid)
    {
        return decode_failure("malformed or out-of-bounds message body");
    }
    if (reader.remaining() != 0)
    {
        return decode_failure("trailing bytes after message body");
    }
    return {std::move(message), {}};
}
} // namespace db::game::network
