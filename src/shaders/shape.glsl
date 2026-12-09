// Shared shape helpers. All lengths are device pixels.

// Signed distance (positive outside) to a box whose corners are superellipse arcs
// (|x|^n + |y|^n = r^n), i.e. continuous-curvature "squircle" corners like macOS.
// n = 2 is a plain rounded rectangle. The superellipse term isn't a true distance, so
// it's divided by its gradient length, which keeps antialiasing and strokes even.
float sdSquircleBox(vec2 p, vec2 center, vec2 halfSize, float r, float n)
{
    vec2 q = abs(p - center) - halfSize + vec2(r);
    if (r > 0.5 && q.x > 0.0 && q.y > 0.0) {
        vec2 m = q / r;
        float l = pow(pow(m.x, n) + pow(m.y, n), 1.0 / n);
        vec2 grad = pow(m, vec2(n - 1.0)) / pow(max(l, 1e-4), n - 1.0);
        return r * (l - 1.0) / max(length(grad), 1e-4);
    }
    return max(q.x, q.y) - r;
}

// Antialiased coverage of the inside of a distance field.
float coverage(float d)
{
    return clamp(0.5 - d, 0.0, 1.0);
}

// Coverage of the band between depth a and depth b (a < b) inside the edge.
float band(float d, float a, float b)
{
    return coverage(d + a) - coverage(d + b);
}
