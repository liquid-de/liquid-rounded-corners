#version 140

// Analytic drop shadow of a squircle box: the box convolved with a Gaussian.
// Like Evan Wallace's rounded-rectangle shadow, the x direction is integrated exactly
// (erf) for each row of the shape, and the y direction is integrated numerically.
// Each y slice is weighted by its exact Gaussian mass, so straight edges are exact
// and only the corners are approximated. Two layers: a large soft "key" shadow and a
// tight "contact" shadow. Nothing is drawn inside the window shape itself.

#include "liquidroundedcorners_shape.glsl"

uniform vec4 box;          // window shape: xy = centre, zw = half size
uniform float radius;      // window corner extent
uniform float squircle;    // corner exponent

uniform vec4 keyBox;       // key shadow shape (offset + spread applied)
uniform float keyRadius;
uniform float keySigma;
uniform vec4 keyColor;     // premultiplied, already in the render target's encoding

uniform vec4 contactBox;
uniform float contactRadius;
uniform float contactSigma;
uniform vec4 contactColor;

in vec2 uv;
in vec2 vertex;

out vec4 fragColor;

const int SLICES = 8;

vec2 erf2(vec2 x)
{
    vec2 s = sign(x);
    vec2 a = abs(x);
    vec2 t = 1.0 + (0.278393 + (0.230389 + 0.078108 * (a * a)) * a) * a;
    t *= t;
    return s - s / (t * t);
}

// Half width of the squircle box at height y (relative to its centre).
float halfWidthAt(float y, vec2 halfSize, float r, float n)
{
    float t = abs(y) - (halfSize.y - r);
    if (t <= 0.0 || r <= 0.5) {
        return halfSize.x;
    }
    float u = clamp(t / r, 0.0, 1.0);
    return halfSize.x - r + r * pow(max(1.0 - pow(u, n), 0.0), 1.0 / n);
}

float boxShadow(vec2 p, vec4 shape, float r, float sigma)
{
    p -= shape.xy;
    vec2 halfSize = shape.zw;
    float k = 0.70710678 / sigma;

    // Rows of the shape within 3 sigma of p.
    float lo = clamp(-3.0 * sigma, p.y - halfSize.y, p.y + halfSize.y);
    float hi = clamp(3.0 * sigma, p.y - halfSize.y, p.y + halfSize.y);
    float step = (hi - lo) / float(SLICES);
    if (step <= 0.0) {
        return 0.0;
    }

    float value = 0.0;
    float y0 = lo;
    float e0 = erf2(vec2(y0 * k)).x;
    for (int i = 0; i < SLICES; ++i) {
        float y1 = y0 + step;
        float e1 = erf2(vec2(y1 * k)).x;
        float mass = 0.5 * (e1 - e0);
        float w = halfWidthAt(p.y - (y0 + 0.5 * step), halfSize, r, squircle);
        vec2 ex = erf2(vec2(p.x + w, p.x - w) * k);
        value += mass * 0.5 * (ex.x - ex.y);
        y0 = y1;
        e0 = e1;
    }
    return clamp(value, 0.0, 1.0);
}

void main(void)
{
    float outside = 1.0 - coverage(sdSquircleBox(vertex, box.xy, box.zw, radius, squircle));
    if (outside <= 0.0) {
        discard;
    }

    vec4 c = vec4(0.0);
    if (keyColor.a > 0.0) {
        c = keyColor * boxShadow(vertex, keyBox, keyRadius, keySigma);
    }
    if (contactColor.a > 0.0) {
        vec4 contact = contactColor * boxShadow(vertex, contactBox, contactRadius, contactSigma);
        c = contact + c * (1.0 - contact.a);
    }

    fragColor = c * outside;
}
