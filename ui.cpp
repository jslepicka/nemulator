module;
#include <windows.h>
#include <d3d11.h>
#include "shape_vs.fxo.h"
#include "shape_rect_ps.fxo.h"

#define ReleaseCOM(x) { if(x) { x->Release(); x = 0; } }

module ui;
import shader_pass;

extern ID3D11Device *d3dDev;
extern ID3D11DeviceContext *d3dContext;
extern int clientWidth;
extern int clientHeight;

namespace
{
constexpr double design_height = 720.0;

//a key hint's cap and spacing, in design pixels
constexpr double hint_cap_padding_x = 7.0;
constexpr double hint_cap_padding_y = 1.0;
constexpr double hint_cap_radius = 3.0;
constexpr double hint_key_gap = 6.0; //between the cap and the action
constexpr double hint_gap = 18.0; //between hints
constexpr double panel_radius = 14.0;
constexpr double panel_border = 1.0;
constexpr double panel_shadow_offset = 24.0;
constexpr double panel_shadow_softness = 70.0;

struct s_vertex
{
    float x, y, z;
    float u, v;
};

//what shape_rect_ps.hlsl expects
struct s_rect_constants
{
    float width;
    float height;
    float radius;
    float softness;
    s_color color;
    float shape; //0 for a rectangle, 1 for a triangle pointing down
    float padding[3];
};

void draw_shape(double left, double top, double right, double bottom, double radius, s_color color, double softness,
                float shape);

struct s_pipeline
{
    int refs = 0;
    bool tried = false;
    c_shader_pass *pass = nullptr;
    ID3D11Buffer *constants = nullptr;
    ID3D11InputLayout *layout = nullptr;
    ID3D11Buffer *vertices = nullptr;

    bool ready()
    {
        if (!tried)
        {
            tried = true;
            create();
        }
        return pass && pass->is_created() && constants && layout && vertices;
    }

    void create()
    {
        D3D11_BLEND_DESC blend = alpha_blend_desc();
        D3D11_DEPTH_STENCIL_DESC depth = {};
        depth.DepthEnable = FALSE;
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        depth.DepthFunc = D3D11_COMPARISON_LESS;
        D3D11_RASTERIZER_DESC raster = {};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        pass = new c_shader_pass();
        if (!pass->create({g_shape_vs, sizeof(g_shape_vs), g_shape_rect_ps, sizeof(g_shape_rect_ps), &blend, &depth,
                           &raster}))
            return;
        constants = create_constant_buffer<s_rect_constants>();

        D3D11_INPUT_ELEMENT_DESC desc[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        d3dDev->CreateInputLayout(desc, 2, g_shape_vs, sizeof(g_shape_vs), &layout);

        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.ByteWidth = sizeof(s_vertex) * 4;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        d3dDev->CreateBuffer(&bd, NULL, &vertices);
    }

    void release()
    {
        delete pass;
        pass = nullptr;
        ReleaseCOM(constants);
        ReleaseCOM(layout);
        ReleaseCOM(vertices);
        tried = false;
    }
};

s_pipeline pipeline;

float to_linear(unsigned int channel)
{
    double c = channel / 255.0;
    return (float)(c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4));
}
} //namespace

namespace ui
{
double scale()
{
    return clientHeight / design_height;
}

int px(double design_pixels)
{
    return (int)std::lround(design_pixels * scale());
}

c_font *make_font(const char *face, double design_pixels, int weight)
{
    return new c_font(-(std::max)(px(design_pixels), 1), face, weight);
}

s_color srgb(unsigned int rgb, float alpha)
{
    return {to_linear((rgb >> 16) & 0xff), to_linear((rgb >> 8) & 0xff), to_linear(rgb & 0xff), alpha};
}

s_color faded(s_color color, double alpha)
{
    color.a *= (float)alpha;
    return color;
}

const s_palette &palette()
{
    static const s_palette p = {
        .text = srgb(0xffffff),
        .text_muted = srgb(0xaeaeb8),
        .text_disabled = srgb(0x55555f),
        .accent = srgb(0xff4d3f),
        .on_accent = srgb(0x14090a),
        .key_cap = srgb(0x24252b),
        .panel = srgb(0x15151a),
        .panel_border = srgb(0x2c2c35),
        .row_focus = srgb(0x3a1a18),
        .row_text = srgb(0xe6e6ec),
        .row_value = srgb(0xa4a4b0),
        .row_arrow = srgb(0xff7a6f),
        .shadow = {0.0f, 0.0f, 0.0f, .7f},
    };
    return p;
}

std::string short_system_name(const std::string &name)
{
    for (std::string_view maker : {"Nintendo ", "Sega ", "NEC "})
    {
        if (name.starts_with(maker) && name.size() > maker.size())
            return name.substr(maker.size());
    }
    return name;
}

c_user::c_user()
{
    pipeline.refs++;
}

c_user::~c_user()
{
    if (--pipeline.refs == 0)
        pipeline.release();
}

void draw_rect(double left, double top, double right, double bottom, double radius, s_color color, double softness)
{
    draw_shape(left, top, right, bottom, radius, color, softness, 0.0f);
}

void draw_down_arrow(double left, double top, double right, double bottom, s_color color)
{
    draw_shape(left, top, right, bottom, 0.0, color, 1.0, 1.0f);
}
} //namespace ui

namespace
{
void draw_shape(double left, double top, double right, double bottom, double radius, s_color color, double softness,
                float shape)
{
    if (right <= left || bottom <= top || color.a <= 0.0f || !pipeline.ready())
        return;

    //the quad reaches past the rectangle so the edge has room to fade.  Local is measured from the
    //rectangle's top left corner
    double reach = softness / 2.0 + 1.0;
    double quad[4] = {left - reach, top - reach, right + reach, bottom + reach};
    static const int corners[4][2] = {{0, 1}, {0, 3}, {2, 1}, {2, 3}};
    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(d3dContext->Map(pipeline.vertices, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        return;
    s_vertex *v = (s_vertex *)mapped.pData;
    for (int i = 0; i < 4; i++)
    {
        double x = quad[corners[i][0]];
        double y = quad[corners[i][1]];
        v[i] = {(float)(x / clientWidth * 2.0 - 1.0), (float)(1.0 - y / clientHeight * 2.0), 0.5f, (float)(x - left),
                (float)(y - top)};
    }
    d3dContext->Unmap(pipeline.vertices, 0);

    //the pass sets blend, depth, and rasterizer state; put back whatever was there, since the game panels
    //don't set their own rasterizer state
    ID3D11BlendState *blend = NULL;
    FLOAT blend_factor[4];
    UINT sample_mask;
    d3dContext->OMGetBlendState(&blend, blend_factor, &sample_mask);
    ID3D11DepthStencilState *depth = NULL;
    UINT stencil_ref;
    d3dContext->OMGetDepthStencilState(&depth, &stencil_ref);
    ID3D11RasterizerState *raster = NULL;
    d3dContext->RSGetState(&raster);

    UINT stride = sizeof(s_vertex);
    UINT offset = 0;
    d3dContext->IASetInputLayout(pipeline.layout);
    d3dContext->IASetVertexBuffers(0, 1, &pipeline.vertices, &stride, &offset);
    d3dContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    s_rect_constants constants = {(float)(right - left), (float)(bottom - top), (float)radius, (float)softness, color,
                                  shape};
    d3dContext->UpdateSubresource(pipeline.constants, 0, NULL, &constants, 0, 0);
    d3dContext->PSSetConstantBuffers(0, 1, &pipeline.constants);
    pipeline.pass->apply();
    d3dContext->Draw(4, 0);

    d3dContext->OMSetBlendState(blend, blend_factor, sample_mask);
    d3dContext->OMSetDepthStencilState(depth, stencil_ref);
    d3dContext->RSSetState(raster);
    ReleaseCOM(blend);
    ReleaseCOM(depth);
    ReleaseCOM(raster);
}
} //namespace

namespace ui
{
void draw_panel(double left, double top, double right, double bottom, bool shadow)
{
    const s_palette &p = palette();
    double radius = px(panel_radius);
    double offset = px(panel_shadow_offset);
    if (shadow)
        draw_rect(left, top + offset, right, bottom + offset, radius, p.shadow, px(panel_shadow_softness));
    draw_rect(left, top, right, bottom, radius, p.panel_border);
    double border = (std::max)(px(panel_border), 1);
    draw_rect(left + border, top + border, right - border, bottom - border, radius - border, p.panel);
}

int measure_hints(c_font *key_font, c_font *action_font, const std::vector<s_hint> &hints)
{
    int width = 0;
    for (size_t i = 0; i < hints.size(); i++)
    {
        if (i > 0)
            width += px(hint_gap);
        width += key_font->measure(hints[i].key.c_str()) + px(hint_cap_padding_x) * 2 + px(hint_key_gap) +
                 action_font->measure(hints[i].action.c_str());
    }
    return width;
}

void draw_hints(c_font *key_font, c_font *action_font, const std::vector<s_hint> &hints, int left, int center_y,
                double alpha)
{
    const s_palette &p = palette();
    int x = left;
    int cap_height = key_font->get_line_height() + px(hint_cap_padding_y) * 2;
    int action_height = action_font->get_line_height();
    for (size_t i = 0; i < hints.size(); i++)
    {
        if (i > 0)
            x += px(hint_gap);
        int key_width = key_font->measure(hints[i].key.c_str());
        int cap_width = key_width + px(hint_cap_padding_x) * 2;
        int cap_top = center_y - cap_height / 2;
        draw_rect(x, cap_top, x + cap_width, cap_top + cap_height, px(hint_cap_radius), faded(p.key_cap, alpha));
        RECT key_rect = {x, cap_top, x + cap_width, cap_top + cap_height};
        key_font->draw(hints[i].key.c_str(), key_rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE, faded(p.text, alpha));
        x += cap_width + px(hint_key_gap);
        RECT action_rect = {x, center_y - action_height / 2, clientWidth, center_y - action_height / 2 + action_height};
        action_font->draw(hints[i].action.c_str(), action_rect, DT_LEFT | DT_SINGLELINE, faded(p.text_muted, alpha));
        x += action_font->measure(hints[i].action.c_str());
    }
}
} //namespace ui
