#include "shared/network_protocol.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <variant>
#include <vector>

namespace
{
namespace net = db::game::network;

net::Message decode_encoded(const net::Message& message)
{
    const auto packet = net::encode(message);
    REQUIRE(packet);
    const auto result = net::decode(*packet);
    REQUIRE(result);
    return *result.message;
}
} // namespace

TEST_CASE("M6 protocol round-trips all message types")
{
    const net::Hello hello{net::PROTOCOL_VERSION, "Player-é"};
    const auto hello_result = decode_encoded(hello);
    REQUIRE(std::get<net::Hello>(hello_result).version == net::PROTOCOL_VERSION);
    REQUIRE(std::get<net::Hello>(hello_result).player_name == hello.player_name);

    const net::Welcome welcome{net::PROTOCOL_VERSION,
                               0x12345678U,
                               0x0102030405060708ULL,
                               "scene_日本",
                               77,
                               2,
                               1200,
                               0x1234};
    const auto welcome_result = decode_encoded(welcome);
    const auto& welcome_decoded = std::get<net::Welcome>(welcome_result);
    REQUIRE(welcome_decoded.version == welcome.version);
    REQUIRE(welcome_decoded.player_network_id == welcome.player_network_id);
    REQUIRE(welcome_decoded.server_tick == welcome.server_tick);
    REQUIRE(welcome_decoded.scene_name == welcome.scene_name);
    REQUIRE(welcome_decoded.scene_transfer_id == welcome.scene_transfer_id);
    REQUIRE(welcome_decoded.scene_chunk_count == welcome.scene_chunk_count);
    REQUIRE(welcome_decoded.scene_byte_count == welcome.scene_byte_count);
    REQUIRE(welcome_decoded.scene_hash == welcome.scene_hash);

    net::Input input;
    input.commands = {
        {42, 0.25F, -1.0F, 1.234F, 1}, {43, -0.5F, 0.75F, 3.0F, 0}, {44, 1.0F, 0.0F, 0.0F, 1}};
    const auto input_result = decode_encoded(input);
    const auto& decoded_input = std::get<net::Input>(input_result);
    REQUIRE(decoded_input.commands.size() == input.commands.size());
    for (std::size_t i = 0; i < input.commands.size(); ++i)
    {
        REQUIRE(decoded_input.commands[i].tick == input.commands[i].tick);
        REQUIRE(decoded_input.commands[i].move_x ==
                Catch::Approx(input.commands[i].move_x).margin(0.00004F));
        REQUIRE(decoded_input.commands[i].move_z ==
                Catch::Approx(input.commands[i].move_z).margin(0.00004F));
        REQUIRE(decoded_input.commands[i].aim_yaw ==
                Catch::Approx(input.commands[i].aim_yaw).margin(0.0001F));
        REQUIRE(decoded_input.commands[i].buttons == input.commands[i].buttons);
    }

    net::Snapshot snapshot;
    snapshot.tick = 200;
    snapshot.acknowledged_input_tick = 198;
    snapshot.sequence = 1234;
    snapshot.part_index = 1;
    snapshot.part_count = 3;
    net::SnapshotEntity static_entity;
    static_entity.flags = 2;
    static_entity.stable_id = 9001;
    static_entity.transform.position = {-64.125F, 127.999F, 0.005F};
    static_entity.transform.rotation.y = 1.25F;
    static_entity.velocity = {1.23F, -2.34F, 0.0F};
    snapshot.entities.push_back(static_entity);
    net::SnapshotEntity player;
    player.flags = 3;
    player.network_id = 77;
    player.transform.position = {0.0F, 64.0F, -0.01F};
    player.transform.rotation.y = 6.0F;
    player.velocity = {-12.34F, 0.01F, 32.0F};
    snapshot.entities.push_back(player);
    snapshot.removed_network_ids = {8, 9};
    snapshot.removed_stable_ids = {1001};
    const auto snapshot_result = decode_encoded(snapshot);
    const auto& decoded_snapshot = std::get<net::Snapshot>(snapshot_result);
    REQUIRE(decoded_snapshot.tick == snapshot.tick);
    REQUIRE(decoded_snapshot.acknowledged_input_tick == snapshot.acknowledged_input_tick);
    REQUIRE(decoded_snapshot.sequence == snapshot.sequence);
    REQUIRE(decoded_snapshot.part_index == snapshot.part_index);
    REQUIRE(decoded_snapshot.part_count == snapshot.part_count);
    REQUIRE(decoded_snapshot.entities.size() == snapshot.entities.size());
    REQUIRE(decoded_snapshot.entities[0].flags == 2);
    REQUIRE(decoded_snapshot.entities[0].network_id == 0);
    REQUIRE(decoded_snapshot.entities[0].stable_id == 9001);
    REQUIRE(decoded_snapshot.entities[0].transform.position.x ==
            Catch::Approx(-64.125F).margin(0.006F));
    REQUIRE(decoded_snapshot.entities[0].transform.position.y ==
            Catch::Approx(127.99F).margin(0.011F));
    REQUIRE(decoded_snapshot.entities[0].transform.position.z ==
            Catch::Approx(0.0F).margin(0.0051F));
    REQUIRE(decoded_snapshot.entities[0].transform.rotation.y ==
            Catch::Approx(1.25F).margin(0.0001F));
    REQUIRE(decoded_snapshot.entities[0].velocity.x == Catch::Approx(1.23F).margin(0.011F));
    REQUIRE(decoded_snapshot.entities[0].velocity.y == Catch::Approx(-2.34F).margin(0.011F));
    REQUIRE(decoded_snapshot.entities[1].network_id == 77);
    REQUIRE(decoded_snapshot.entities[1].transform.position.z ==
            Catch::Approx(-0.01F).margin(0.0001F));
    REQUIRE(decoded_snapshot.entities[1].transform.rotation.y ==
            Catch::Approx(6.0F).margin(0.0001F));
    REQUIRE(decoded_snapshot.removed_network_ids == snapshot.removed_network_ids);
    REQUIRE(decoded_snapshot.removed_stable_ids == snapshot.removed_stable_ids);

    const net::Disconnect disconnect{7, "server maintenance"};
    const auto disconnect_result = decode_encoded(disconnect);
    REQUIRE(std::get<net::Disconnect>(disconnect_result).reason == disconnect.reason);
    REQUIRE(std::get<net::Disconnect>(disconnect_result).message == disconnect.message);

    net::SceneChunk scene_chunk;
    scene_chunk.transfer_id = 77;
    scene_chunk.index = 1;
    scene_chunk.count = 2;
    scene_chunk.total_bytes = 1200;
    scene_chunk.scene_hash = 0x1234;
    scene_chunk.bytes.resize(176, 0xa5);
    const auto chunk_result = decode_encoded(scene_chunk);
    const auto& chunk_decoded = std::get<net::SceneChunk>(chunk_result);
    REQUIRE(chunk_decoded.transfer_id == scene_chunk.transfer_id);
    REQUIRE(chunk_decoded.index == scene_chunk.index);
    REQUIRE(chunk_decoded.count == scene_chunk.count);
    REQUIRE(chunk_decoded.total_bytes == scene_chunk.total_bytes);
    REQUIRE(chunk_decoded.scene_hash == scene_chunk.scene_hash);
    REQUIRE(chunk_decoded.bytes == scene_chunk.bytes);
}

TEST_CASE("M6 packet header and body use the specified little-endian wire layout")
{
    const auto packet = net::encode(net::Welcome{1, 0x12345678U, 0x0102030405060708ULL, ""});
    REQUIRE(packet);
    REQUIRE(packet->size() == 39);
    REQUIRE((*packet)[0] == 'D');
    REQUIRE((*packet)[1] == 'B');
    REQUIRE((*packet)[2] == 'N');
    REQUIRE((*packet)[3] == 1);
    REQUIRE((*packet)[4] == 0);
    REQUIRE((*packet)[5] == static_cast<std::uint8_t>(net::MessageType::Welcome));
    REQUIRE((*packet)[6] == 1);
    REQUIRE((*packet)[7] == 0);
    REQUIRE((*packet)[8] == 0x78);
    REQUIRE((*packet)[9] == 0x56);
    REQUIRE((*packet)[10] == 0x34);
    REQUIRE((*packet)[11] == 0x12);
}

TEST_CASE("M6 decoder rejects malformed headers, bodies, and trailing bytes")
{
    const auto valid = net::encode(net::Hello{1, "Tester"});
    REQUIRE(valid);

    for (std::size_t size = 0; size < valid->size(); ++size)
    {
        REQUIRE_FALSE(net::decode(std::span<const std::uint8_t>(valid->data(), size)));
    }
    auto bad_magic = *valid;
    bad_magic[0] = 'X';
    REQUIRE_FALSE(net::decode(bad_magic));

    auto bad_version = *valid;
    bad_version[3] = 2;
    REQUIRE_FALSE(net::decode(bad_version));

    auto unknown_type = *valid;
    unknown_type[5] = 99;
    REQUIRE_FALSE(net::decode(unknown_type));

    auto trailing = *valid;
    trailing.push_back(0);
    REQUIRE_FALSE(net::decode(trailing));

    auto wrong_body_version = *valid;
    wrong_body_version[6] = 2;
    REQUIRE_FALSE(net::decode(wrong_body_version));

    auto invalid_name_length = *valid;
    invalid_name_length[8] = 33;
    REQUIRE_FALSE(net::decode(invalid_name_length));

    const auto encoded_input = net::encode(net::Input{{{1, 0.0F, 0.0F, 0.0F, 0}}});
    REQUIRE(encoded_input);
    auto invalid_move = *encoded_input;
    invalid_move[15] = 0x00;
    invalid_move[16] = 0x80;
    REQUIRE_FALSE(net::decode(invalid_move));
    auto invalid_buttons = *encoded_input;
    invalid_buttons[21] = 0x80;
    REQUIRE_FALSE(net::decode(invalid_buttons));

    std::vector<std::uint8_t> oversized(net::MAX_PACKET_BYTES + 1, 0);
    REQUIRE_FALSE(net::decode(oversized));
}

TEST_CASE("M6 encoder rejects invalid field bounds and non-finite values")
{
    std::string error;
    auto too_long_name = net::encode(net::Hello{1, std::string(33, 'a')}, &error);
    REQUIRE_FALSE(too_long_name);
    REQUIRE_FALSE(error.empty());
    REQUIRE_FALSE(net::encode(net::Welcome{1, 1, 0, std::string(129, 's')}));
    REQUIRE_FALSE(net::encode(net::Disconnect{0, std::string(129, 'x')}));
    REQUIRE_FALSE(net::encode(net::Hello{2, "version mismatch"}));

    net::Input bad_input;
    bad_input.commands.push_back({0, std::numeric_limits<float>::quiet_NaN(), 0.0F, 0.0F, 0});
    REQUIRE_FALSE(net::encode(bad_input));
    bad_input.commands[0].move_x = 1.01F;
    REQUIRE_FALSE(net::encode(bad_input));
    bad_input.commands[0].move_x = 0.0F;
    bad_input.commands[0].buttons = 0x80;
    REQUIRE_FALSE(net::encode(bad_input));
    bad_input.commands[0].buttons = 0;
    bad_input.commands[0].aim_yaw = std::numeric_limits<float>::infinity();
    REQUIRE_FALSE(net::encode(bad_input));
    bad_input.commands[0].aim_yaw = -0.1F;
    REQUIRE_FALSE(net::encode(bad_input));
    REQUIRE_FALSE(net::encode(net::Input{}));
    bad_input.commands.resize(4);
    REQUIRE_FALSE(net::encode(bad_input));

    net::Snapshot invalid_snapshot;
    invalid_snapshot.part_count = 0;
    REQUIRE_FALSE(net::encode(invalid_snapshot));
    invalid_snapshot.part_count = 2;
    invalid_snapshot.part_index = 2;
    REQUIRE_FALSE(net::encode(invalid_snapshot));
    invalid_snapshot.part_index = 0;
    net::SnapshotEntity invalid_entity;
    invalid_entity.stable_id = 1;
    invalid_entity.transform.position.x = std::numeric_limits<float>::quiet_NaN();
    invalid_snapshot.entities.push_back(invalid_entity);
    REQUIRE_FALSE(net::encode(invalid_snapshot));

    net::Snapshot too_large;
    for (std::uint32_t id = 1; id <= 40; ++id)
    {
        net::SnapshotEntity entity;
        entity.stable_id = id;
        too_large.entities.push_back(entity);
    }
    REQUIRE_FALSE(net::encode(too_large, &error));
    REQUIRE(error.find("MAX_PACKET_BYTES") != std::string::npos);

    net::SceneChunk invalid_chunk;
    invalid_chunk.transfer_id = 1;
    invalid_chunk.index = 0;
    invalid_chunk.count = 1;
    invalid_chunk.total_bytes = 1;
    invalid_chunk.scene_hash = 42;
    invalid_chunk.bytes = {1, 2};
    REQUIRE_FALSE(net::encode(invalid_chunk));
    invalid_chunk.bytes = {1};
    invalid_chunk.total_bytes = static_cast<std::uint32_t>(net::MAX_SCENE_TRANSFER_BYTES + 1);
    REQUIRE_FALSE(net::encode(invalid_chunk));
}

TEST_CASE(
    "M6 snapshot transform encoding quantizes local centimeters and rejects invalid IDs or flags")
{
    net::Snapshot snapshot;
    net::SnapshotEntity entity;
    entity.stable_id = 42;
    entity.transform.position = {-0.006F, 63.999F, 64.006F};
    entity.transform.rotation.y = 1.0F;
    snapshot.entities.push_back(entity);
    const auto packet = net::encode(snapshot);
    REQUIRE(packet);
    const auto decoded = net::decode(*packet);
    REQUIRE(decoded);
    const auto& position = std::get<net::Snapshot>(*decoded.message).entities[0].transform.position;
    REQUIRE(position.x == Catch::Approx(-0.01F).margin(0.0001F));
    REQUIRE(position.y == Catch::Approx(64.0F).margin(0.0001F));
    REQUIRE(position.z == Catch::Approx(64.01F).margin(0.0001F));

    entity.stable_id = 0;
    snapshot.entities[0] = entity;
    REQUIRE_FALSE(net::encode(snapshot));
    entity.stable_id = 43;
    entity.flags = 0x04;
    snapshot.entities[0] = entity;
    REQUIRE_FALSE(net::encode(snapshot));
}
