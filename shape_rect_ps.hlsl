//see shape_vs.hlsl

//a rectangle with rounded corners, for the menu panels, key caps and highlights, or a triangle pointing down
//that fills the rectangle, for arrows.  Local is the position in pixels from the rectangle's top left corner.
//The quad reaches past the rectangle by half the softness, so a soft edge (a shadow, say) isn't cut off
cbuffer rect_constants : register(b0)
{
    float2 rect_size; //pixels
    float rect_radius; //pixels
    float rect_softness; //how many pixels the edge fades over; 1 is just antialiased
    float4 rect_color;
    float rect_shape; //0 for the rectangle, 1 for the triangle
    float rect_border; //pixels; if it's more than 0, only an outline this wide is drawn
};

struct PS_INPUT
{
    float4 Pos : SV_POSITION;
    float2 Local : TEXCOORD0;
};

//signed distance from p to the edge from a to b, positive outside.  the triangle's corners go clockwise on
//the screen, where y points down, so (dy, -dx) points out
float edge_distance(float2 p, float2 a, float2 b)
{
    float2 d = b - a;
    return dot(p - a, normalize(float2(d.y, -d.x)));
}

float4 main(PS_INPUT input) : SV_Target
{
    float2 p = input.Local;
    float d;
    if (rect_shape > 0.5)
    {
        float2 top_left = float2(0.0, 0.0);
        float2 top_right = float2(rect_size.x, 0.0);
        float2 bottom = float2(rect_size.x * 0.5, rect_size.y);
        d = max(edge_distance(p, top_left, top_right),
                max(edge_distance(p, top_right, bottom), edge_distance(p, bottom, top_left)));
    }
    else
    {
        float2 half_size = rect_size * 0.5;
        float radius = min(rect_radius, min(half_size.x, half_size.y));
        //signed distance to the rounded rectangle, negative inside
        float2 q = abs(p - half_size) - (half_size - radius);
        d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
    }
    float coverage = saturate(0.5 - d / max(rect_softness, 1.0));
    if (rect_border > 0.0)
        coverage *= saturate(0.5 + d + rect_border);
    return float4(rect_color.rgb, rect_color.a * coverage);
}
