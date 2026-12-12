#version 140

// Composites the offscreen copy of a window (backdrop + blur + window, all already
// blended) back onto the screen through a squircle mask, adding a two-line edge:
// an outline at the very edge (default 1px black, faint grey in a light colour scheme) and an inner line just inside it
// (default 1px #707070, lighten-only: a lighter rim, never a dark band). The effect snaps the box to device pixels, so with whole-pixel
// widths each line covers exactly one pixel row/column in light and dark windows alike.

#include "liquidroundedcorners_shape.glsl"
#include "colormanagement.glsl"

uniform sampler2D texUnit;
uniform vec4 box;             // xy = centre, zw = half size of the window shape
uniform float radius;         // corner extent
uniform float squircle;       // corner exponent
uniform float outlineWidth;
uniform vec4 outlineColor;    // straight alpha, sRGB
uniform float highlightWidth;
uniform vec4 highlightColor;  // straight alpha, sRGB

in vec2 uv;
in vec2 vertex;

out vec4 fragColor;

vec4 toTarget(vec4 straight)
{
    vec4 c = nitsToDestinationEncoding(sourceEncodingToNitsInDestinationColorspace(vec4(straight.rgb, 1.0)));
    return vec4(c.rgb, 1.0) * straight.a;
}

void main(void)
{
    float d = sdSquircleBox(vertex, box.xy, box.zw, radius, squircle);
    float cov = coverage(d);
    if (cov <= 0.0) {
        discard;
    }

    vec4 c = texture(texUnit, uv);

    float h = band(d, outlineWidth, outlineWidth + highlightWidth) * highlightColor.a;
    if (h > 0.0) {
        // Lighten only: the inner line never darkens the window. On dark windows it shows
        // as the highlight colour, a lighter rim inside the outline; on light windows
        // the content is already lighter, so only the 1px outline shows, not a 2px
        // dark band.
        vec3 lit = max(c.rgb, toTarget(vec4(highlightColor.rgb, 1.0)).rgb * c.a);
        c.rgb = mix(c.rgb, lit, h);
    }
    float o = band(d, 0.0, outlineWidth) * outlineColor.a;
    if (o > 0.0) {
        c = toTarget(vec4(outlineColor.rgb, o)) + c * (1.0 - o);
    }

    fragColor = c * cov;
}
