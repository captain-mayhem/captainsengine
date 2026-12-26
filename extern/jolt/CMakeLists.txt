# Jolt Physics (Jorrit Rouwe, MIT; https://github.com/jrouwe/JoltPhysics),
# version 5.7.0: rigid bodies, characters, vehicles and collision queries for
# Engine/physics. Only the Jolt/ folder of the repository, without the hair
# simulation and the GPU compute backends it needs (Compute, Shaders,
# Physics/Hair).
add_library(jolt STATIC
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/AABBTree/AABBTreeBuilder.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/Color.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/Factory.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/IssueReporting.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/JobSystemSingleThreaded.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/JobSystemThreadPool.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/JobSystemWithBarrier.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/LinearCurve.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/Memory.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/Profiler.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/RTTI.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/Semaphore.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/StringTools.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Core/TickCounter.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Geometry/ConvexHullBuilder.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Geometry/ConvexHullBuilder2D.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Geometry/Indexify.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Geometry/OrientedBox.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Math/Vec3.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/ObjectStream/ObjectStream.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/ObjectStream/ObjectStreamBinaryIn.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/ObjectStream/ObjectStreamBinaryOut.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/ObjectStream/ObjectStreamIn.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/ObjectStream/ObjectStreamOut.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/ObjectStream/ObjectStreamTextIn.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/ObjectStream/ObjectStreamTextOut.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/ObjectStream/SerializableObject.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/ObjectStream/TypeDeclarations.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Body/Body.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Body/BodyCreationSettings.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Body/BodyInterface.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Body/BodyManager.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Body/MassProperties.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Body/MotionProperties.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Character/Character.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Character/CharacterBase.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Character/CharacterVirtual.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/BroadPhase/BroadPhase.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/BroadPhase/BroadPhaseBruteForce.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/BroadPhase/BroadPhaseQuadTree.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/BroadPhase/QuadTree.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/CastConvexVsTriangles.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/CastSphereVsTriangles.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/CollideConvexVsTriangles.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/CollideSphereVsTriangles.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/CollisionDispatch.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/CollisionGroup.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/EstimateCollisionResponse.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/GroupFilter.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/GroupFilterTable.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/ManifoldBetweenTwoFaces.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/NarrowPhaseQuery.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/NarrowPhaseStats.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/PhysicsMaterial.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/PhysicsMaterialSimple.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/BoxShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/CapsuleShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/CompoundShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/ConvexHullShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/ConvexShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/CylinderShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/DecoratedShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/EmptyShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/HeightFieldShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/MeshShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/MutableCompoundShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/PlaneShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/RotatedTranslatedShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/ScaledShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/Shape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/SphereShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/StaticCompoundShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/TaperedCapsuleShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/TaperedCylinderShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/Shape/TriangleShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Collision/TransformedShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/ConeConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/Constraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/ConstraintManager.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/ContactConstraintManager.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/DistanceConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/FixedConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/GearConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/HingeConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/MotorSettings.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/PathConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/PathConstraintPath.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/PathConstraintPathHermite.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/PointConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/PulleyConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/RackAndPinionConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/SixDOFConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/SliderConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/SpringSettings.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/SwingTwistConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Constraints/TwoBodyConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/DeterminismLog.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/IslandBuilder.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/LargeIslandSplitter.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/PhysicsScene.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/PhysicsSystem.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/PhysicsUpdateContext.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Ragdoll/Ragdoll.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/SoftBody/SoftBodyCreationSettings.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/SoftBody/SoftBodyMotionProperties.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/SoftBody/SoftBodyShape.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/SoftBody/SoftBodySharedSettings.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/StateRecorderImpl.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Vehicle/MotorcycleController.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Vehicle/TrackedVehicleController.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Vehicle/VehicleAntiRollBar.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Vehicle/VehicleCollisionTester.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Vehicle/VehicleConstraint.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Vehicle/VehicleController.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Vehicle/VehicleDifferential.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Vehicle/VehicleEngine.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Vehicle/VehicleTrack.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Vehicle/VehicleTransmission.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Vehicle/Wheel.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Physics/Vehicle/WheeledVehicleController.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/RegisterTypes.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Renderer/DebugRenderer.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Renderer/DebugRendererPlayback.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Renderer/DebugRendererRecorder.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Renderer/DebugRendererSimple.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Skeleton/SkeletalAnimation.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Skeleton/Skeleton.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Skeleton/SkeletonMapper.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Skeleton/SkeletonPose.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/TriangleSplitter/TriangleSplitter.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/TriangleSplitter/TriangleSplitterBinning.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/Jolt/TriangleSplitter/TriangleSplitterMean.cpp
)
# as system headers, so that the engine's own warning settings don't apply to them
target_include_directories(jolt SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(jolt PROPERTIES POSITION_INDEPENDENT_CODE ON)
# These change Jolt's classes, so its users must have the same ones.
# The same steps give the same result on every platform and compiler, so a
# game plays the same everywhere; that rules out fused multiply-adds.
target_compile_definitions(jolt PUBLIC JPH_CROSS_PLATFORM_DETERMINISTIC JPH_OBJECT_LAYER_BITS=16)
# Only the instructions every x64 processor has (SSE2, the default without
# JPH_USE_SSE4_1 and the like).
if (MSVC)
	target_compile_options(jolt PRIVATE /fp:precise /MP)
else()
	target_compile_options(jolt PUBLIC -ffp-contract=off)
	if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		# false positives of GCC, which Jolt's own build switches off, too
		target_compile_options(jolt PRIVATE -Wno-stringop-overflow -Wno-psabi)
	endif()
endif()
target_precompile_headers(jolt PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Jolt/Jolt.h)
if (NOT WIN32 AND NOT EMSCRIPTEN AND NOT ANDROID)
	find_package(Threads REQUIRED)
	target_link_libraries(jolt PUBLIC Threads::Threads)
endif()
