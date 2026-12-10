module;
#include <windows.h>
#include <d3d11.h>
#include "shape_vs.fxo.h"
#include "shape_rect_ps.fxo.h"
#include "blur_ps.fxo.h"
#include "glass_ps.fxo.h"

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
constexpr double panel_border = 1.0;
constexpr double panel_shadow_offset = 24.0;
constexpr double panel_shadow_softness = 70.0;
//glass is blurred at an eighth of the screen's size, this many times across and down
constexpr int glass_blur_passes = 2;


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
    float border;
    float padding[2];
};

//what blur_ps.hlsl expects
struct s_blur_constants
{
    float texel_x;
    float texel_y;
    float direction_x;
    float direction_y;
    float mode;
    float padding[3];
};

//what glass_ps.hlsl expects
struct s_glass_constants
{
    float width;
    float height;
    float radius;
    float alpha;
    s_color tint;
    float screen_width;
    float screen_height;
    float saturation;
    float padding;
};

//a texture the blur draws into and reads back
struct s_target
{
    ID3D11Texture2D *texture = nullptr;
    ID3D11RenderTargetView *rtv = nullptr;
    ID3D11ShaderResourceView *srv = nullptr;
    int width = 0;
    int height = 0;

    bool create(int w, int h, DXGI_FORMAT format, bool render_target)
    {
        release();
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = (std::max)(w, 1);
        desc.Height = (std::max)(h, 1);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | (render_target ? D3D11_BIND_RENDER_TARGET : 0);
        if (FAILED(d3dDev->CreateTexture2D(&desc, NULL, &texture)))
            return false;
        if (render_target && FAILED(d3dDev->CreateRenderTargetView(texture, NULL, &rtv)))
            return false;
        if (FAILED(d3dDev->CreateShaderResourceView(texture, NULL, &srv)))
            return false;
        width = desc.Width;
        height = desc.Height;
        return true;
    }

    void release()
    {
        ReleaseCOM(srv);
        ReleaseCOM(rtv);
        ReleaseCOM(texture);
        width = height = 0;
    }
};

void draw_shape(double left, double top, double right, double bottom, double radius, s_color color, double softness,
                float shape, double border);

struct s_pipeline
{
    int refs = 0;
    bool tried = false;
    c_shader_pass *pass = nullptr;
    c_shader_pass *blur_pass = nullptr;
    c_shader_pass *glass_pass = nullptr;
    ID3D11Buffer *constants = nullptr;
    ID3D11Buffer *blur_constants = nullptr;
    ID3D11Buffer *glass_constants = nullptr;
    ID3D11InputLayout *layout = nullptr;
    ID3D11Buffer *vertices = nullptr;
    ID3D11SamplerState *sampler = nullptr;
    //the screen as it was when a glass panel was drawn, then shrunk and blurred
    s_target copy;
    s_target quarter;
    s_target eighth[2];
    DXGI_FORMAT copy_format = DXGI_FORMAT_UNKNOWN;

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
        D3D11_BLEND_DESC no_blend = no_blend_desc();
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
        blur_pass = new c_shader_pass();
        blur_pass->create({g_shape_vs, sizeof(g_shape_vs), g_blur_ps, sizeof(g_blur_ps), &no_blend, &depth, &raster});
        glass_pass = new c_shader_pass();
        glass_pass->create({g_shape_vs, sizeof(g_shape_vs), g_glass_ps, sizeof(g_glass_ps), &blend, &depth, &raster});
        constants = create_constant_buffer<s_rect_constants>();
        blur_constants = create_constant_buffer<s_blur_constants>();
        glass_constants = create_constant_buffer<s_glass_constants>();
        sampler = create_linear_sampler(D3D11_TEXTURE_ADDRESS_CLAMP);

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

    //the blur's textures follow the size of the screen
    bool ready_glass(int width, int height, DXGI_FORMAT format)
    {
        if (!blur_pass || !blur_pass->is_created() || !glass_pass || !glass_pass->is_created() || !blur_constants ||
            !glass_constants || !sampler)
            return false;
        if (copy.texture && copy.width == width && copy.height == height && copy_format == format)
            return true;
        copy_format = format;
        DXGI_FORMAT target_format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        return copy.create(width, height, format, false) &&
               quarter.create((width + 3) / 4, (height + 3) / 4, target_format, true) &&
               eighth[0].create((width + 7) / 8, (height + 7) / 8, target_format, true) &&
               eighth[1].create((width + 7) / 8, (height + 7) / 8, target_format, true);
    }

    void release()
    {
        delete pass;
        pass = nullptr;
        delete blur_pass;
        blur_pass = nullptr;
        delete glass_pass;
        glass_pass = nullptr;
        ReleaseCOM(constants);
        ReleaseCOM(blur_constants);
        ReleaseCOM(glass_constants);
        ReleaseCOM(layout);
        ReleaseCOM(vertices);
        ReleaseCOM(sampler);
        copy.release();
        quarter.release();
        eighth[0].release();
        eighth[1].release();
        tried = false;
    }
};

s_pipeline pipeline;

float to_linear(unsigned int channel)
{
    double c = channel / 255.0;
    return (float)(c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4));
}

//writes a quad from (left, top) to (right, bottom) in client pixels, with Local running from local_left,
//local_top to local_right, local_bottom across it
bool write_quad(double left, double top, double right, double bottom, double local_left, double local_top,
                double local_right, double local_bottom, int width, int height)
{
    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(d3dContext->Map(pipeline.vertices, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        return false;
    s_vertex *v = (s_vertex *)mapped.pData;
    const double x[2] = {left, right};
    const double y[2] = {top, bottom};
    const double u[2] = {local_left, local_right};
    const double w[2] = {local_top, local_bottom};
    static const int corners[4][2] = {{0, 0}, {0, 1}, {1, 0}, {1, 1}};
    for (int i = 0; i < 4; i++)
    {
        int cx = corners[i][0];
        int cy = corners[i][1];
        v[i] = {(float)(x[cx] / width * 2.0 - 1.0), (float)(1.0 - y[cy] / height * 2.0), 0.5f, (float)u[cx],
                (float)w[cy]};
    }
    d3dContext->Unmap(pipeline.vertices, 0);
    UINT stride = sizeof(s_vertex);
    UINT offset = 0;
    d3dContext->IASetInputLayout(pipeline.layout);
    d3dContext->IASetVertexBuffers(0, 1, &pipeline.vertices, &stride, &offset);
    d3dContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    return true;
}

//the state the passes here change, put back afterwards, since the game panels don't set their own
//rasterizer state and nothing expects the render target to move
struct s_saved_state
{
    ID3D11BlendState *blend = NULL;
    FLOAT blend_factor[4] = {};
    UINT sample_mask = 0;
    ID3D11DepthStencilState *depth = NULL;
    UINT stencil_ref = 0;
    ID3D11RasterizerState *raster = NULL;

    s_saved_state()
    {
        d3dContext->OMGetBlendState(&blend, blend_factor, &sample_mask);
        d3dContext->OMGetDepthStencilState(&depth, &stencil_ref);
        d3dContext->RSGetState(&raster);
    }

    ~s_saved_state()
    {
        d3dContext->OMSetBlendState(blend, blend_factor, sample_mask);
        d3dContext->OMSetDepthStencilState(depth, stencil_ref);
        d3dContext->RSSetState(raster);
        ReleaseCOM(blend);
        ReleaseCOM(depth);
        ReleaseCOM(raster);
    }
};

//one pass of the blur, from source into target
void blur_into(s_target &target, ID3D11ShaderResourceView *source, int source_width, int source_height, float mode,
               float direction_x, float direction_y)
{
    ID3D11ShaderResourceView *none = NULL;
    d3dContext->PSSetShaderResources(0, 1, &none);
    d3dContext->OMSetRenderTargets(1, &target.rtv, NULL);
    D3D11_VIEWPORT vp = {0.0f, 0.0f, (float)target.width, (float)target.height, 0.0f, 1.0f};
    d3dContext->RSSetViewports(1, &vp);
    if (!write_quad(0, 0, target.width, target.height, 0.0, 0.0, 1.0, 1.0, target.width, target.height))
        return;
    s_blur_constants constants = {1.0f / source_width, 1.0f / source_height, direction_x, direction_y, mode};
    d3dContext->UpdateSubresource(pipeline.blur_constants, 0, NULL, &constants, 0, 0);
    d3dContext->PSSetConstantBuffers(0, 1, &pipeline.blur_constants);
    d3dContext->PSSetShaderResources(0, 1, &source);
    d3dContext->PSSetSamplers(0, 1, &pipeline.sampler);
    pipeline.blur_pass->apply();
    d3dContext->Draw(4, 0);
}

//copies what's on the screen and blurs it into eighth[0], for glass drawn over it
bool blur_screen()
{
    ID3D11RenderTargetView *rtv = NULL;
    ID3D11DepthStencilView *dsv = NULL;
    d3dContext->OMGetRenderTargets(1, &rtv, &dsv);
    if (!rtv)
    {
        ReleaseCOM(dsv);
        return false;
    }
    ID3D11Resource *resource = NULL;
    rtv->GetResource(&resource);
    ID3D11Texture2D *back_buffer = NULL;
    bool done = false;
    if (resource && SUCCEEDED(resource->QueryInterface(__uuidof(ID3D11Texture2D), (void **)&back_buffer)))
    {
        D3D11_TEXTURE2D_DESC desc;
        back_buffer->GetDesc(&desc);
        if (desc.SampleDesc.Count == 1 && pipeline.ready_glass(desc.Width, desc.Height, desc.Format))
        {
            UINT num_viewports = 1;
            D3D11_VIEWPORT viewport;
            d3dContext->RSGetViewports(&num_viewports, &viewport);

            d3dContext->CopyResource(pipeline.copy.texture, back_buffer);
            blur_into(pipeline.quarter, pipeline.copy.srv, pipeline.copy.width, pipeline.copy.height, 0.0f, 0.0f,
                      0.0f);
            blur_into(pipeline.eighth[0], pipeline.quarter.srv, pipeline.quarter.width, pipeline.quarter.height, 1.0f,
                      0.0f, 0.0f);
            for (int i = 0; i < glass_blur_passes; i++)
            {
                blur_into(pipeline.eighth[1], pipeline.eighth[0].srv, pipeline.eighth[0].width,
                          pipeline.eighth[0].height, 2.0f, 1.0f, 0.0f);
                blur_into(pipeline.eighth[0], pipeline.eighth[1].srv, pipeline.eighth[1].width,
                          pipeline.eighth[1].height, 2.0f, 0.0f, 1.0f);
            }

            ID3D11ShaderResourceView *none = NULL;
            d3dContext->PSSetShaderResources(0, 1, &none);
            d3dContext->OMSetRenderTargets(1, &rtv, dsv);
            if (num_viewports)
                d3dContext->RSSetViewports(1, &viewport);
            done = true;
        }
    }
    ReleaseCOM(back_buffer);
    ReleaseCOM(resource);
    ReleaseCOM(rtv);
    ReleaseCOM(dsv);
    return done;
}

//a frosted glass rectangle: what's on the screen under it, blurred, under the palette's tint.  false if it
//couldn't be drawn
bool draw_glass(double left, double top, double right, double bottom, double radius, double alpha)
{
    const ui::s_palette &p = ui::palette();
    s_saved_state saved;
    if (!blur_screen())
        return false;
    if (!write_quad(left - 1, top - 1, right + 1, bottom + 1, -1.0, -1.0, right - left + 1, bottom - top + 1,
                    clientWidth, clientHeight))
        return false;
    s_glass_constants constants = {(float)(right - left), (float)(bottom - top), (float)radius, (float)alpha, p.glass_tint,
                                   (float)clientWidth, (float)clientHeight, (float)p.glass_saturation};
    d3dContext->UpdateSubresource(pipeline.glass_constants, 0, NULL, &constants, 0, 0);
    d3dContext->PSSetConstantBuffers(0, 1, &pipeline.glass_constants);
    d3dContext->PSSetShaderResources(0, 1, &pipeline.eighth[0].srv);
    d3dContext->PSSetSamplers(0, 1, &pipeline.sampler);
    pipeline.glass_pass->apply();
    d3dContext->Draw(4, 0);
    ID3D11ShaderResourceView *none = NULL;
    d3dContext->PSSetShaderResources(0, 1, &none);
    return true;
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
    //blending is linear, so translucent white shows brighter than the same alpha would on a web page
    static const s_palette p = {
        .text = srgb(0xffffff),
        .text_muted = srgb(0xc4c4cc),
        .text_disabled = srgb(0x6a6a72),
        .accent = srgb(0xffffff, .92f),
        .on_accent = srgb(0x111114),
        .key_cap = srgb(0xffffff, .07f),
        .panel = srgb(0x1a1a20, .6f),
        .panel_border = srgb(0xffffff, .07f),
        .row_focus = srgb(0xffffff, .07f),
        .row_text = srgb(0xf2f2f6),
        .row_value = srgb(0xbcbcc4),
        .row_focus_text = srgb(0xffffff),
        .row_focus_value = srgb(0xffffff),
        .row_arrow = srgb(0xffffff),
        .strip_focus = srgb(0xffffff, .05f),
        .note = srgb(0xffb0a4),
        .shadow = {0.0f, 0.0f, 0.0f, .5f},
        .ring = {1.0f, 1.0f, 1.0f, 1.0f},
        .panel_radius = 22.0,
        .row_radius = 12.0,
        .pill_radius = 999.0,
        .glass_tint = srgb(0x1a1a20, .5f),
        .glass_saturation = 1.5,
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

void draw_rect(double left, double top, double right, double bottom, double radius, s_color color, double softness,
               double border)
{
    draw_shape(left, top, right, bottom, radius, color, softness, 0.0f, border);
}

void draw_down_arrow(double left, double top, double right, double bottom, s_color color)
{
    draw_shape(left, top, right, bottom, 0.0, color, 1.0, 1.0f, 0.0);
}
} //namespace ui

namespace
{
void draw_shape(double left, double top, double right, double bottom, double radius, s_color color, double softness,
                float shape, double border)
{
    if (right <= left || bottom <= top || color.a <= 0.0f || !pipeline.ready())
        return;

    //the quad reaches past the rectangle so the edge has room to fade.  Local is measured from the
    //rectangle's top left corner
    double reach = softness / 2.0 + 1.0;
    if (!write_quad(left - reach, top - reach, right + reach, bottom + reach, -reach, -reach, right - left + reach,
                    bottom - top + reach, clientWidth, clientHeight))
        return;
    s_saved_state saved;
    s_rect_constants constants = {(float)(right - left), (float)(bottom - top), (float)radius, (float)softness, color,
                                  shape, (float)border};
    d3dContext->UpdateSubresource(pipeline.constants, 0, NULL, &constants, 0, 0);
    d3dContext->PSSetConstantBuffers(0, 1, &pipeline.constants);
    pipeline.pass->apply();
    d3dContext->Draw(4, 0);
}
} //namespace

namespace ui
{
void draw_panel(double left, double top, double right, double bottom, bool shadow, double alpha, double radius)
{
    const s_palette &p = palette();
    if (radius < 0.0)
        radius = px(p.panel_radius);
    double offset = px(panel_shadow_offset);
    if (shadow)
        draw_rect(left, top + offset, right, bottom + offset, radius, faded(p.shadow, alpha), px(panel_shadow_softness));
    double border = (std::max)(px(panel_border), 1);
    //frosted glass, or a plain panel if the blur can't be drawn
    if (pipeline.ready() && draw_glass(left, top, right, bottom, radius, alpha))
    {
        draw_rect(left, top, right, bottom, radius, faded(p.panel_border, alpha), 1.0, border);
        return;
    }
    draw_rect(left, top, right, bottom, radius, faded(p.panel_border, alpha));
    draw_rect(left + border, top + border, right - border, bottom - border, radius - border, faded(p.panel, alpha));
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
