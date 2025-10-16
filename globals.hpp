#pragma once
#include <cstdint>
#include "math.h"

extern Vectors::Vector3 g_camera_position; // Global camera position
extern Matrixes::Matrix4 g_view_matrix;   // Global view matrix
extern Matrixes::Matrix4 g_cached_view_matrix; // Cached view matrix
extern Vectors::Vector2 g_cached_dimensions; // Cached screen dimensions
extern bool g_matrix_cache_valid; // Flag indicating if matrix cache is valid

namespace globals {
    inline uintptr_t VisualEngine = 0; // Set this in main.cpp after you read it
}// Sync ImGui menu values to globals
#pragma once

namespace globals {
    namespace misc {
        inline bool autorotate = false;
        inline float autorotatespeed = 5.0f;
        inline int spindirection = 0;
        // Animation changer config
        inline bool animation_enable = false;
        inline int animationtype = 0;

    }
}
// Add this struct definition at the top or in an appropriate place in globals.hpp

struct Matrix3 {
    float data[9];

    Matrix3() {
        for (int i = 0; i < 9; ++i) data[i] = 0.0f;
    }

    // Matrix multiplication
    Matrix3 operator*(const Matrix3& other) const {
        Matrix3 result;
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                result.data[row * 3 + col] = 0.0f;
                for (int k = 0; k < 3; ++k) {
                    result.data[row * 3 + col] += data[row * 3 + k] * other.data[k * 3 + col];
                }
            }
        }
        return result;
    }
};
namespace globals {
    namespace instances {
        // Example: define your LocalPlayer type and lp variable
        struct LocalPlayer {
            // Example member, replace with your actual implementation
            struct HRP {
                bool is_valid() const { return true; }
                uintptr_t address = 1;
                Matrix3 read_part_cframe() const { return Matrix3(); }
                void write_part_cframe(const Matrix3&) {}
            } hrp;
        };

        extern LocalPlayer lp;
    }
}