#extension GL_OES_standard_derivatives : enable

#include "sdf.glsl"

uniform sampler2D texUnit;
uniform sampler2D pictureUnit;
uniform sampler2D bodyUnit;
uniform float modulation;
uniform vec4 box;
uniform vec4 cornerRadius;
uniform vec4 pictureRect;
uniform vec2 pictureSize;
uniform vec2 bodySize;
uniform bool fadedWindow;

varying vec2 uv;
varying vec2 vertex;

void main(void)
{
    // from the top left corner of the window's picture
    vec2 position = (vertex - pictureRect.xy) / pictureRect.zw;
    float alpha = texture2D(pictureUnit, vec2(position.x, 1.0 - position.y)).a;

    // Nothing to blur for, or nothing would be visible of it. Half a step of 8 bit is no step.
    const float HALF_STEP = 0.5 / 255.0;
    if (alpha < HALF_STEP || (alpha > 1.0 - HALF_STEP && !fadedWindow)) {
        discard;
    }

    // The body was measured before the last resize, keep the distance to the closest border
    vec2 pixel = position * pictureSize;
    vec2 bodyPixel = mix(pixel, bodySize - (pictureSize - pixel), step(pictureSize * 0.5, pixel));
    vec2 bodyPosition = clamp(bodyPixel / bodySize, 0.0, 1.0);
    float body = texture2D(bodyUnit, vec2(bodyPosition.x, 1.0 - bodyPosition.y)).r;

    float rounding = 1.0;
    if (cornerRadius != vec4(0.0)) {
        float f = sdfRoundedBox(vertex, box.xy, box.zw, cornerRadius);
        float df = fwidth(f);
        rounding = clamp(0.5 - f / df, 0.0, 1.0);
    }

    gl_FragColor = vec4(texture2D(texUnit, uv).rgb, modulation * rounding * body);
}
