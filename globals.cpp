#include "globals.hpp"

namespace globals {
    namespace instances {
        LocalPlayer lp;
    }
}
bool g_matrix_cache_valid = false;
Vectors::Vector2 g_cached_dimensions = {};
Matrixes::Matrix4 g_cached_view_matrix = {};