#pragma once

// ── Jolt compile-time configuration ───────────────────────────────────────
// This header must be included before any Jolt header in every translation
// unit inside engine.physics. Centralising the defines here means a config
// change is a one-line edit rather than a hunt across every .cpp file.

// Use double precision positions — disabled for a game engine (float is fine)
// #define JPH_USE_AVX2
// #define JPH_USE_AVX
// #define JPH_USE_SSE4_1
// #define JPH_USE_SSE4_2

// Disable the debug renderer (we have our own)
// Define this in a shipping build to strip all assertions
// #define JPH_DISABLE_ASSERTS

// Disable the profiler in non-profile builds
// #define JPH_PROFILE_ENABLED

// Cross-platform compat — required on MSVC
#define JPH_COMPILER_MSVC

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/RegisterTypes.h>