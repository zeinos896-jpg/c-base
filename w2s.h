#include "../memory.hpp"
#include "../globals.hpp"
#include "../math.h"
#include "../offsets.hpp"

// Cached view matrix and dimensions for performance
extern Matrixes::Matrix4 g_cached_view_matrix;
extern Vectors::Vector2 g_cached_dimensions;
extern bool g_matrix_cache_valid;

inline Vectors::Vector2 WorldToScreen(const Vectors::Vector3& world) {
    // Use cached matrix instead of reading from memory every time
    const auto& view_matrix = g_cached_view_matrix;
    const auto& dimensions = g_cached_dimensions;

    Vectors::Vector4 quaternion;

    // Optimized matrix multiplication - unroll the loop
    quaternion.x = (world.x * view_matrix.data[0]) + (world.y * view_matrix.data[1]) + (world.z * view_matrix.data[2]) + view_matrix.data[3];
    quaternion.y = (world.x * view_matrix.data[4]) + (world.y * view_matrix.data[5]) + (world.z * view_matrix.data[6]) + view_matrix.data[7];
    quaternion.z = (world.x * view_matrix.data[8]) + (world.y * view_matrix.data[9]) + (world.z * view_matrix.data[10]) + view_matrix.data[11];
    quaternion.w = (world.x * view_matrix.data[12]) + (world.y * view_matrix.data[13]) + (world.z * view_matrix.data[14]) + view_matrix.data[15];

    // Early exit for invalid depth
    if (quaternion.w < 0.1f)
        return { -1, -1 };

    // Pre-calculate reciprocal to avoid division
    const float inv_w = 1.0f / quaternion.w;

    // Direct screen space calculation without intermediate NDC
    const float screen_x = (dimensions.x * 0.5f * quaternion.x * inv_w) + (dimensions.x * 0.5f);
    const float screen_y = -(dimensions.y * 0.5f * quaternion.y * inv_w) + (dimensions.y * 0.5f);

    // Fast bounds check
    if (screen_x < 0 || screen_x > dimensions.x || screen_y < 0 || screen_y > dimensions.y)
        return { -1, -1 };

    return { screen_x, screen_y };
}

// Batch world-to-screen conversion for multiple points
inline void WorldToScreenBatch(const Vectors::Vector3* world_positions, Vectors::Vector2* screen_positions, int count) {
    const auto& view_matrix = g_cached_view_matrix;
    const auto& dimensions = g_cached_dimensions;

    const float half_width = dimensions.x * 0.5f;
    const float half_height = dimensions.y * 0.5f;

    for (int i = 0; i < count; ++i) {
        const auto& world = world_positions[i];

        const float qx = (world.x * view_matrix.data[0]) + (world.y * view_matrix.data[1]) + (world.z * view_matrix.data[2]) + view_matrix.data[3];
        const float qy = (world.x * view_matrix.data[4]) + (world.y * view_matrix.data[5]) + (world.z * view_matrix.data[6]) + view_matrix.data[7];
        const float qw = (world.x * view_matrix.data[12]) + (world.y * view_matrix.data[13]) + (world.z * view_matrix.data[14]) + view_matrix.data[15];

        if (qw < 0.1f) {
            screen_positions[i] = { -1, -1 };
            continue;
        }

        const float inv_w = 1.0f / qw;
        const float screen_x = (half_width * qx * inv_w) + half_width;
        const float screen_y = -(half_height * qy * inv_w) + half_height;

        if (screen_x < 0 || screen_x > dimensions.x || screen_y < 0 || screen_y > dimensions.y) {
            screen_positions[i] = { -1, -1 };
        }
        else {
            screen_positions[i] = { screen_x, screen_y };
        }
    }
}