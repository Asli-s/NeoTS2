#include "scene/pagoda_heights.hpp"

#include <algorithm>
#include <cstddef>

namespace ts2::scene::pagoda {

namespace {

// A point's height on the curve that shapes a pagoda's slope, from its foot p0 through the pull p1 to
// its top p2, at t from 0 to 1.
float curve(float p0, float p1, float p2, float t) {
    const double t2 = static_cast<double>(t) * t;
    const float b = static_cast<float>(2.0 * (static_cast<double>(p1) - p0));
    return static_cast<float>(((static_cast<double>(p2) - p0 - b) * t2 + static_cast<double>(b) * t) + p0);
}

// The number of curve points for a half width m: m rounded up.
int pointsFor(float m) {
    int n = static_cast<int>(m);
    if (static_cast<float>(n) < m) {
        n = static_cast<int>(m + 1.0);
    }
    return std::max(n, 1);
}

}  // namespace

std::vector<float> hip(int nx, int ny, bool flare, bool diagonal, const content::PagodaTuning& tuning) {
    std::vector<float> table(static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny), 0.0f);
    const float m = static_cast<float>(0.5 * static_cast<float>(std::min(nx, ny)));
    const int n = pointsFor(m);
    std::vector<float> points(static_cast<std::size_t>(n), 1.0f);
    auto at = [&](int k) { return points[static_cast<std::size_t>(std::clamp(k, 0, n - 1))]; };
    const float pull = static_cast<float>((m - static_cast<double>(tuning.slopeControlY) * m) + 1.0);
    const float step = static_cast<float>(1.0 / m);
    for (int i = 0; i < n; ++i) {
        points[static_cast<std::size_t>(i)] = curve(1, pull, m, static_cast<float>(static_cast<float>(i) * step));
    }
    const int hx = nx >> 1, hy = ny >> 1;
    auto put = [&](int j, int i, float v) {
        table[static_cast<std::size_t>(j * nx + i)] = table[static_cast<std::size_t>((ny - 1 - j) * nx + (nx - 1 - i))] =
            table[static_cast<std::size_t>((ny - 1 - j) * nx + i)] = table[static_cast<std::size_t>(j * nx + (nx - 1 - i))] = v;
    };
    for (int j = 0; j <= hy; ++j) {
        for (int i = 0; i <= hx; ++i) {
            put(j, i, at(std::min(i, j)));
        }
    }
    if (flare && (ny >= 3 || nx >= 3)) {
        // The corners curve up over a few points, fewer on small roofs.
        const float e = m > 19.5f ? 19.5f : m - 6.5f;
        double r = (0.25 - static_cast<double>(e) * 0.07692308f * 0.1) * m;
        r = std::min(r, 4.0);
        const float reach = std::min(static_cast<float>(r + r), 7.0f);
        const int count = static_cast<int>(reach);
        const float flareStep = static_cast<float>(1.0 / reach);
        for (int i = 0; i < count && i < n; ++i) {
            points[static_cast<std::size_t>(i)] = curve(1, pull, static_cast<float>(r), static_cast<float>(static_cast<float>(i) * flareStep));
        }
        if (reach > 0) {
            for (int a = 0; static_cast<float>(a) < reach && a <= hy; ++a) {
                for (int b = 0; static_cast<float>(b) < reach && b <= hx; ++b) {
                    const float v = at(static_cast<int>(reach - static_cast<float>(std::max(a, b)) - 1.0));
                    const float now = table[static_cast<std::size_t>(a * nx + b)];
                    if (now <= v) {
                        put(a, b, v);
                    } else if (now - v < 0.1) {
                        put(a, b, static_cast<float>((static_cast<double>(now) + v) * 0.5));
                    }
                }
            }
        }
    }
    // The lift is read from the middle row at the column twice the eave setting, which on a
    // diagonal grid is not the eave line.
    const int column = static_cast<int>(static_cast<float>(hy * nx) + 2.0 * tuning.curveEaveX());
    const double eaveHeight = table[static_cast<std::size_t>(std::clamp(column, 0, nx * ny - 1))];
    double lift = 1.0 - eaveHeight;
    if (diagonal) {
        lift = flare ? 1.0 - eaveHeight * 0.35 : 1.0 - eaveHeight;
    } else if (const float edge = table[static_cast<std::size_t>(hy * nx)]; edge < 0) {
        lift = -edge;
    }
    for (int j = 0; j <= hy; ++j) {
        for (int i = 0; i <= hx; ++i) {
            put(j, i, static_cast<float>(lift + table[static_cast<std::size_t>(j * nx + i)]));
        }
    }
    return table;
}

std::vector<float> gable(int nx, int ny, bool lengthwise, bool diagonal, const content::PagodaTuning& tuning) {
    std::vector<float> table(static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny), 0.0f);
    const int across = lengthwise ? ny : nx;
    const float m = static_cast<float>(0.5 * static_cast<float>(across));
    const int n = pointsFor(m);
    const float pull = static_cast<float>(m - static_cast<double>(tuning.slopeControlY) * m);
    const float step = static_cast<float>(1.0 / m);
    auto on = [&](float t) { return curve(0, pull, m, t); };
    // A straight pagoda stands one step high at twice its eave setting, a diagonal one 1.4 steps
    // high at the setting itself.
    const float eave = tuning.curveEaveY();
    const float lift = diagonal ? static_cast<float>(1.4 - on(static_cast<float>(static_cast<double>(eave) * step)))
                                : static_cast<float>(1.0 - on(static_cast<float>(2.0 * (static_cast<double>(eave) * step))));
    std::vector<float> points(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        points[static_cast<std::size_t>(i)] = static_cast<float>(static_cast<double>(lift) + on(static_cast<float>(static_cast<float>(i) * step)));
    }
    auto at = [&](int k) { return points[static_cast<std::size_t>(std::clamp(k, 0, n - 1))]; };
    for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
            table[static_cast<std::size_t>(j * nx + i)] = lengthwise ? at(std::min(j, ny - 1 - j)) : at(std::min(i, nx - 1 - i));
        }
    }
    return table;
}

std::vector<float> shed(int nx, int ny, bool lengthwise, bool columnsUp, bool rowsUp, bool diagonal,
                        const content::PagodaTuning& tuning) {
    std::vector<float> table(static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny), 0.0f);
    const int across = std::max(lengthwise ? ny : nx, 1);
    const float m = static_cast<float>(across);
    const float pull = static_cast<float>(m - static_cast<double>(tuning.slopeControlY) * m);
    const float step = static_cast<float>(1.0 / m);
    auto on = [&](float t) { return curve(0, pull, m, t); };
    // A straight pagoda stands one step high at twice its eave setting, a diagonal one 1.5 steps
    // above the curve everywhere.
    const float lift = diagonal ? 1.5f : static_cast<float>(1.0 - on(static_cast<float>(2.0 * (static_cast<double>(tuning.curveEaveY()) * step))));
    std::vector<float> points(static_cast<std::size_t>(across));
    for (int i = 0; i < across; ++i) {
        points[static_cast<std::size_t>(i)] = static_cast<float>(static_cast<double>(lift) + on(static_cast<float>(static_cast<float>(i) * step)));
    }
    for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
            const int k = lengthwise ? (rowsUp ? j : ny - 1 - j) : (columnsUp ? i : nx - 1 - i);
            table[static_cast<std::size_t>(j * nx + i)] = points[static_cast<std::size_t>(std::clamp(k, 0, across - 1))];
        }
    }
    return table;
}

} // namespace ts2::scene::pagoda
