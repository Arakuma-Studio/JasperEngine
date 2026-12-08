# Local patches to JoltPhysics

Jolt is vendored at v5.2.0. Each changed line carries a `JasperEngine patch` comment, and each patch
is listed here, so an update of Jolt knows what to carry over (or drop, once upstream has it).

## 1. The depth of a contact replayed from the cache (upstream v5.4.0)

A body pair that barely moved since the last step reuses its cached manifolds
(`ContactConstraintManager::GetContactsFromCache`) and calls `ContactListener::OnContactPersisted`
with a penetration depth estimated from the cached points. The loop over the points read point 0
every time, so the estimate was the first point's depth, not the deepest one's. A body resting on
an edge whose first cached point was a speculative one (not touching yet) read as apart for as long
as it rested: `PlacementWorld`'s decomposed ring over a peg never fell asleep on Windows (its
"falling" rule waits for a touching contact), and `Contact3D::getPenetrationDepth` (also Lua's)
gave that point's depth. Which point comes first follows the platform's floating point: the ring
rested that way on MSVC builds and not on GCC's.

- `Jolt/Physics/Constraints/ContactConstraintManager.cpp`, `GetContactsFromCache`: the depth of
  point `i`, as upstream's v5.4.0 ("Fixed passing underestimate of penetration depth in
  `ContactListener::OnContactPersisted` when the contact comes from the contact cache").

Drop on an update to v5.4.0 or later. Covered by `JoltContactCache.PersistedDepthIsTheDeepestCachedPoint`
(`engine/tests/core/physics/JoltContactCacheTest.cpp`) and `PlacementWorldColliders.RingOverPeg`
(`editor/tests/engine/physics/PlacementWorldTest.cpp`, on Windows).

## 2. A body out of the world is never activated (not upstream)

`BodyManager::ActivateBodies` asserted that the body was in the broad phase and, in a build without
asserts, put a removed body in the active list anyway. Every `BodyInterface` call that wakes a body
goes through it (`ActivateBody`, `SetLinearVelocity`, `AddForce`, `AddImpulse`, `SetPosition` with
`EActivation::Activate`, `MoveKinematic`, a constraint's `BuildIslands`, a vehicle's step), so a
script driving the body of a switched-off GameObject (`setActive(false)` removes it from the world)
woke it, and the next step updated a broad phase entry it did not have: a crash on a job thread in
`QuadTree::NotifyBodiesAABBChanged` from `PhysicsSystem::CheckSleepAndUpdateBounds`, a heap overflow
under ASan (#432). Upstream treats the call as a usage error; the engine has too many callers, Lua's
included, to guard each one.

- `Jolt/Physics/Body/BodyManager.cpp`, `ActivateBodies`: a body not in the broad phase is skipped (it
  keeps the velocity or force it was given, and `AddBody` with `EActivation::Activate` wakes it).

Carry over on every update. Covered by `ContactEvents3DTest.BodiesOfSwitchedOffRootsStayAsleepWhateverDrivesThem`
(`engine/tests/core/physics/ContactEvents3DTest.cpp`).
