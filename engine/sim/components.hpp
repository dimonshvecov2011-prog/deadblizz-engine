#pragma once

#include "shared/components.hpp"

namespace db::sim
{
using Vec3 = db::game::Vec3;
using StableEntityId = db::game::StableEntityId;
using Name = db::game::Name;
using Transform = db::game::Transform;
using PreviousTransform = db::game::PreviousTransform;
using MeshRef = db::game::MeshRef;
using Velocity = db::game::Velocity;
using ColliderShape = db::game::ColliderShape;
using Collider = db::game::Collider;
using StaticBody = db::game::StaticBody;
using PlayerControlled = db::game::PlayerControlled;
using DirectionalLight = db::game::DirectionalLight;
using InputButton = db::game::InputButton;
using InputCommand = db::game::InputCommand;
} // namespace db::sim
