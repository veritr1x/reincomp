#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace fsr31 {
using Matrix = std::array<float,16>;

namespace motion {
// Unity and OpenGL both store matrices by column. Keep the unjittered
// camera in double until the large world translations have cancelled out.
using Camera = std::array<double,16>;
inline constexpr Matrix identity{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};

inline Camera camera(const Matrix &projection, const Matrix &view) {
    Camera result{};
    for (int col=0; col<4; ++col) for (int row=0; row<4; ++row)
        for (int k=0; k<4; ++k) result[4*col+row]+=double(projection[4*k+row])*view[4*col+k];
    return result;
}

// Find H such that H * current = previous. Reading the columns as rows
// gives [current^T | previous^T]. Row reduction leaves [I | H^T], already
// in the order we need for the shader. No per-pixel world position.
inline std::optional<Matrix> previousFromCurrent(const Camera &previous, const Camera &current) {
    double rows[4][8];
    for (int i=0; i<4; ++i) for (int j=0; j<4; ++j) {
        rows[i][j]=current[4*i+j];
        rows[i][4+j]=previous[4*i+j];
    }
    for (int i=0; i<4; ++i) {
        int pivot=i;
        for (int j=i+1; j<4; ++j)
            if (std::abs(rows[j][i])>std::abs(rows[pivot][i])) pivot=j;
        if (pivot!=i) std::swap(rows[i],rows[pivot]);
        const double divisor=rows[i][i];
        if (!std::isfinite(divisor) || std::abs(divisor)<1e-12) return std::nullopt;
        for (double &v : rows[i]) v/=divisor;
        for (int j=0; j<4; ++j) if (j!=i) {
            const double scale=rows[j][i];
            for (int k=0; k<8; ++k) rows[j][k]-=scale*rows[i][k];
        }
    }
    Matrix result;
    for (int i=0; i<4; ++i) for (int j=0; j<4; ++j) {
        const double v=rows[i][4+j];
        if (!std::isfinite(v) || std::abs(v)>std::numeric_limits<float>::max()) return std::nullopt;
        result[4*i+j]=float(v);
    }
    return result;
}
} // namespace motion
} // namespace fsr31
