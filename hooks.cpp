// hooks.cpp
#include "hooks.hpp"
#include <thread>
#include <chrono>
#include "globals.hpp" // for globals::misc and globals::instances

void hooks::spinbot() {
    while (true) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (!globals::misc::autorotate) continue;
        if (!globals::instances::lp.hrp.is_valid() || globals::instances::lp.hrp.address == 0) continue;
        try {
            Matrix3 currentRotation = globals::instances::lp.hrp.read_part_cframe();
            float rotationSpeed = globals::misc::autorotatespeed;
            if (globals::misc::spindirection == 1) rotationSpeed = -rotationSpeed;
            float angle = rotationSpeed * 0.01f;
            Matrix3 rotationMatrix;
            rotationMatrix.data[0] = cosf(angle);
            rotationMatrix.data[1] = 0;
            rotationMatrix.data[2] = sinf(angle);
            rotationMatrix.data[3] = 0;
            rotationMatrix.data[4] = 1;
            rotationMatrix.data[5] = 0;
            rotationMatrix.data[6] = -sinf(angle);
            rotationMatrix.data[7] = 0;
            rotationMatrix.data[8] = cosf(angle);
            Matrix3 newRotation = currentRotation * rotationMatrix;
            globals::instances::lp.hrp.write_part_cframe(newRotation);
        }
        catch (...) {}
    }
}