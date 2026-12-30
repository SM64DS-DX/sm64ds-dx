// The view maths (hires.h).
#include "core/scene/hires.h"

#include <cmath>

void view_inverse(const float *V, float M[9]) {
    double A[3][3];   // e = T + A w: A[c][r] = V[r*3+c]
    for (int c = 0; c < 3; ++c) for (int r = 0; r < 3; ++r) A[c][r] = V[r * 3 + c];
    const double det = A[0][0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1]) - A[0][1] * (A[1][0] * A[2][2] - A[1][2] * A[2][0]) + A[0][2] * (A[1][0] * A[2][1] - A[1][1] * A[2][0]);
    if (std::fabs(det) < 1e-12) { for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) M[r * 3 + c] = V[r * 3 + c]; return; }   // (degenerate: the transpose)
    const double id = 1.0 / det;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {   // inv[r][c] = cofactor[c][r] / det
            const int r1 = (c + 1) % 3, r2 = (c + 2) % 3, c1 = (r + 1) % 3, c2 = (r + 2) % 3;
            M[r * 3 + c] = (float)((A[r1][c1] * A[r2][c2] - A[r1][c2] * A[r2][c1]) * id);
        }
}
