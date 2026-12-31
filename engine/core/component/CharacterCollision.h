// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef CHARACTER_COLLISION_H
#define CHARACTER_COLLISION_H

#include "math/Quaternion.h"
#include "math/Vector3.h"

namespace jasperengine{

    // CharacterController(2D).move's result (Unity's CollisionFlags): the parts of the capsule
    // that touched something during the last move
    enum CharacterCollisionFlags : int {
        CharacterCollision_None = 0,
        CharacterCollision_Sides = 1,
        CharacterCollision_Above = 2,
        CharacterCollision_Below = 4
    };

    // Both controllers' interpolation: how far the last fixed step moved a character (root motion, a
    // platform, effectors and launches, a script's moves in onFixedUpdate) and, while its Transform
    // holds the pose drawn between the steps, the pose it goes back to. The drawn pose is in the
    // Transform from the cameras' update to the end of the frame only (PhysicsSystem::drawCharacters),
    // so onFixedUpdate, onUpdate and the physics read the real one
    struct CharacterDrawPose{
        Vector3 motion;                 // of the last fixed step, world
        float yaw = 0.0f;               // its turn about the world's Y, radians
        bool stepEnded = true;          // the next motion of a fixed step starts from zero
        bool drawn = false;             // the Transform holds the drawn pose
        // local, and the world position
        Vector3 steppedPosition;
        Quaternion steppedRotation;
        Vector3 steppedWorldPosition;
        Vector3 drawnPosition;
        Quaternion drawnRotation;
        Vector3 drawnWorldPosition;

        void add(const Vector3& stepMotion, float stepYaw){
            if (stepEnded){
                stop();
                stepEnded = false;
            }
            motion = motion + stepMotion;
            yaw += stepYaw;
        }
        // a move after the step's physics (Coroutine.waitForFixedUpdate): still the step's
        void addAfterStep(const Vector3& stepMotion){ motion = motion + stepMotion; }
        // nothing to draw between: a teleport, a step that moved nothing
        void stop(){
            motion = Vector3(0.0f, 0.0f, 0.0f);
            yaw = 0.0f;
        }
        void endStep(){
            if (stepEnded)
                stop();
            stepEnded = true;
        }
        bool moved() const{
            return yaw != 0.0f || motion.x != 0.0f || motion.y != 0.0f || motion.z != 0.0f;
        }
    };

}

#endif //CHARACTER_COLLISION_H
