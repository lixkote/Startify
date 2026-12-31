#include "pch.h"
#include "Core.h"
#include "Panels.h"
#include "Surface.h"
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <microsoft.ui.xaml.media.dxinterop.h>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")

using winrt::com_ptr;
using winrt::check_hresult;

namespace st
{
    constexpr float CellSize = 2;       // dips per simulation cell

    static const char* Shader = R"(
cbuffer C : register(b0)
{
    float2 origin; float2 size;     // board, dips
    float2 mouse;  float2 field;    // field = size of the simulation in dips
    float4 box;    float4 tail;     // center, half size
    float2 texel;  float scale; float mode;
    float alpha;   float dark;  float turn;  float count;
    float corner;  float3 unused;
    float4 rings[64];               // tiles, x y w h
    float4 tilt[64];                // ice: how it leans, how far it drifted
    float4 lean[64];                // same lean but -1..1 and how deep it sits
    float4 tint[64];                // color instead of the rainbow
};
Texture2D board : register(t0);
Texture2D<float2> sim : register(t1);
SamplerState clear : register(s0);
SamplerState smooth_ : register(s1);

float4 VS(uint id : SV_VertexID) : SV_Position
{
    return float4(id == 1 ? 3 : -1, id == 2 ? -3 : 1, 0, 1);
}

float4 Tiles(float2 p) { return board.SampleLevel(clear, (p - origin) / size, 0); }
float4 White(float4 c, float a) { a = saturate(a); return c * (1 - a) + a; }
float4 Black(float4 c, float a) { a = saturate(a); return c * (1 - a) + float4(0, 0, 0, a); }

float Round(float2 p, float4 b, float r)
{
    float2 q = abs(p - b.xy) - b.zw + r;
    return length(max(q, 0)) + min(max(q.x, q.y), 0) - r;
}

bool AtHome(float2 p)
{
    for (int n = 0; n < (int)count; n++)
        if (all(p > rings[n].xy - 1) && all(p < rings[n].xy + rings[n].zw + 1)) return true;
    return false;
}

// open water with the tiles floating on it like sheets of ice. light comes from the top left
float4 Ripple(float2 p)
{
    float2 uv = p / field;
    // wide soft samples, real water has no hard lines in it
    float2 o = texel * 1.5;
    float a00 = sim.SampleLevel(smooth_, uv - o, 0).x, a11 = sim.SampleLevel(smooth_, uv + o, 0).x;
    float a10 = sim.SampleLevel(smooth_, uv + float2(o.x, -o.y), 0).x, a01 = sim.SampleLevel(smooth_, uv + float2(-o.x, o.y), 0).x;
    float2 g = float2(a10 + a11 - a00 - a01, a01 + a11 - a00 - a10) * 0.5;
    float3 L = normalize(float3(-0.45, -0.7, 0.75)), H = normalize(L + float3(0, 0, 1));
    float3 n = normalize(float3(-g * 5.5, 1));
    float lit = dot(n, L) - L.z;
    float shiny = saturate(dot(n, H));
    float glint = saturate(pow(shiny, 16) - pow(H.z, 16)) * 0.45 + saturate(pow(shiny, 60) - pow(H.z, 60)) * 0.35;

    // group names are the only thing in the water itself
    float2 bent = p - clamp(g * 34, -5, 5);
    float4 c = AtHome(p) ? 0 : Tiles(AtHome(bent) ? p : bent);
    c = Black(c, -lit * 0.08);
    c = White(c, max(lit, 0) * 0.16 + glint * 0.34);

    for (int i = 0; i < (int)count; i++)
    {
        float2 size_ = rings[i].zw / 2, middle = rings[i].xy + size_;
        float2 q = p - middle - tilt[i].zw;
        if (any(abs(q) > size_ + 14)) continue;
        // seen from above, the side that went under is further away
        q *= 1 + lean[i].z * 0.028;
        float2 s = q / (1 - dot(tilt[i].xy, q));
        float4 shape = float4(0, 0, size_);
        float e = Round(s, shape, corner);
        float cover = saturate(0.5 - e * scale);
        // water climbs up the edge a little
        c = White(c, exp(-max(e, 0) * 0.9) * 0.10 * alpha * (1 - cover));
        if (cover <= 0) continue;

        float4 ice = Tiles(middle + s);
        float2 lead = lean[i].xy;
        float3 top = normalize(float3(lead * 0.42, 1));
        float shine = dot(top, L) - L.z;
        ice = Black(ice, -shine * 0.10 * alpha);
        ice = White(ice, max(shine, 0) * 0.42 * alpha);
        // a soft streak of light that slides over the sheet as it rocks
        float2 dir = float2(0.55, 0.835);
        float along = dot(s, dir) / dot(size_, dir) + 0.55 + dot(lead, dir) * 1.3;
        ice = White(ice, exp(-along * along * 14) * 0.06 * saturate(length(lead) * 3) * alpha);
        // rim: ice is thick, the edge catches light
        float2 out_ = normalize(float2(Round(s + float2(0.5, 0), shape, corner) - Round(s - float2(0.5, 0), shape, corner), Round(s + float2(0, 0.5), shape, corner) - Round(s - float2(0, 0.5), shape, corner)) + 0.0001);
        float facing = dot(out_, normalize(float2(-0.54, -0.84)));
        ice = White(ice, exp(-abs(e + 0.8) * 1.2) * (0.13 + 0.42 * facing * facing) * alpha);
        // waves go on underneath
        ice = White(ice, (max(lit, 0) * 0.07 + glint * 0.12));
        c = lerp(c, ice, cover);
    }
    return c;
}

// two shapes that melt together, thats where the stretchy neck between tiles comes from
float Shape(float2 p)
{
    float a = Round(p, box, corner * 1.2), b = Round(p, tail, corner * 1.2);
    // melting makes it fatter, so only while its moving
    float k = clamp(length(box.xy - tail.xy) * 0.6, 0.01, 22);
    float h = saturate(0.5 + 0.5 * (b - a) / k);
    return lerp(b, a, h) - k * h * (1 - h) * 0.9;
}

float4 Glass(float2 p)
{
    float d = Shape(p);
    float2 n = float2(Shape(p + float2(0.5, 0)) - Shape(p - float2(0.5, 0)), Shape(p + float2(0, 0.5)) - Shape(p - float2(0, 0.5)));
    n /= max(length(n), 0.001);
    // only on tiles and the thin gaps between them
    float off_ = 1000;
    for (int i = 0; i < (int)count; i++) off_ = min(off_, Round(p, float4(rings[i].xy + rings[i].zw / 2, rings[i].zw / 2 + 2.5), corner * 1.4));
    float inside = saturate(0.5 - max(d, off_) * scale);
    float4 c = Tiles(p);

    // thick rounded edge bends a lot, the middle is flat so text stays readable
    float edge = saturate(1 + d / 15);
    float bend = edge * edge * edge * 17 * alpha;
    float2 q = p - n * bend;
    float split = edge * edge * 1.3 * alpha;
    float4 g = Tiles(q), gr = Tiles(q - n * split), gb = Tiles(q + n * split);
    g.r = gr.r; g.b = gb.b; g.a = max(g.a, max(gr.a, gb.a));
    g = White(g, dark > 0.5 ? 0.055 : 0.25);
    // rim: bright where it faces the light and again on the far side
    float facing = dot(n, normalize(float2(-0.6, -0.8)));
    float rim = exp(-abs(d + 0.9) * 1.5) * (0.22 + 0.75 * pow(abs(facing), 2.5));
    float sheen = exp(-dot(p - mouse, p - mouse) / 2600) * 0.10;
    g = White(g, rim + sheen + edge * edge * 0.06);
    return lerp(c, g, inside * alpha);
}

// every tile is printed on its own piece of gel, the background stays out of it
float4 Slime(float2 p)
{
    float4 c = Tiles(p);
    for (int i = 0; i < (int)count; i++)
    {
        float4 t = rings[i];
        float cover = saturate(0.5 - Round(p, float4(t.xy + t.zw / 2, t.zw / 2), corner) * scale);
        if (cover <= 0) continue;
        float2 uv = p / field;
        float2 o = sim.SampleLevel(smooth_, uv, 0);
        float2 ox = sim.SampleLevel(smooth_, uv + float2(texel.x * 2, 0), 0) - sim.SampleLevel(smooth_, uv - float2(texel.x * 2, 0), 0);
        float2 oy = sim.SampleLevel(smooth_, uv + float2(0, texel.y * 2), 0) - sim.SampleLevel(smooth_, uv - float2(0, texel.y * 2), 0);
        float4 gel = Tiles(clamp(p - o, t.xy + 2, t.xy + t.zw - 2));
        // the frame doesnt move, only whats inside
        float2 in_ = min(p - t.xy, t.xy + t.zw - p);
        gel = lerp(c, gel, saturate((min(in_.x, in_.y) - 1.5) / 3));
        // squeezed gel piles up and shines, stretched gel gets thin
        float pile = -(ox.x + oy.y);
        float3 n = normalize(float3(o * 0.09 + float2(ox.x + ox.y, oy.x + oy.y) * 0.22, 1));
        float3 H = normalize(float3(-0.35, -0.6, 1.5));
        float gloss = pow(saturate(dot(n, H)), 26) - pow(H.z, 26);
        gel = Black(gel, saturate(-pile * 0.05));
        gel = White(gel, saturate(gloss) * 0.45 + saturate(pile * 0.045));
        return lerp(c, gel, cover);
    }
    return c;
}

// five lights walk around the mouse and only the frames catch them
static const float3 Lights[5] = { float3(0, 240, 255) / 255, float3(173, 0, 255) / 255, float3(255, 80, 120) / 255, float3(0, 255, 148) / 255, float3(0, 140, 255) / 255 };
static const float Pale[5] = { 0, 0.4, 0.1, 0.6, 0.2 };       // shades when theres just one color

float4 Rainbow(float2 p)
{
    if (dot(p - mouse, p - mouse) > 110 * 110) return 0;
    for (int n = 0; n < (int)count; n++)
    {
        float4 r = rings[n];
        if (any(p < r.xy) || any(p > r.xy + r.zw)) continue;
        float4 shape = float4(r.xy + r.zw / 2, r.zw / 2);
        float edge = Round(p, shape, corner);
        // the glow needs a bigger radius or it ends in a sharp corner inside
        float soft = Round(p, shape, corner * 2);
        // and nothing outside of the tile, it used to fill up the corners
        float body = saturate(0.5 - edge * scale);
        float4 c = 0;
        // soft glow that dies within a few pixels, then the 1px line on top
        [unroll] for (int l = 0; l < 2; l++)
        {
            float cover = (l ? saturate((0.5 - abs(edge + 0.5)) * scale + 0.5) : exp(min(soft, 0) / 1.5) * 0.3) * body;
            [unroll] for (int i = 0; i < 5; i++)
            {
                float a = turn + i * 1.2566;
                float far_ = length(p - mouse - 34 * float2(cos(a), sin(a))) / 74;
                float k = far_ < 0.45 ? lerp(1, 0.549, far_ / 0.45) : lerp(0.549, 0, saturate((far_ - 0.45) / 0.55));
                k *= cover;
                c = c * (1 - k) + float4((tint[n].a > 0.5 ? lerp(tint[n].rgb, 1, Pale[i]) : Lights[i]) * k, k);
            }
        }
        return c * alpha;
    }
    return 0;
}

float4 PS(float4 pos : SV_Position) : SV_Target
{
    float2 p = pos.xy / scale;
    if (mode < 1.5) return Ripple(p);
    if (mode < 2.5) return Glass(p);
    if (mode < 3.5) return Slime(p);
    return Rainbow(p);
}
)";

    struct Constants
    {
        float origin[2], size[2], mouse[2], field[2], box[4], tail[4], texel[2], scale, mode, alpha, dark, turn, count, corner, unused[3], rings[64][4], tilt[64][4], lean[64][4], tint[64][4];
    };

    struct Surface::Gpu
    {
        com_ptr<ID3D11Device> device;
        com_ptr<ID3D11DeviceContext> context;
        com_ptr<ISurfaceImageSourceNative> picture;
        com_ptr<ID3D11Texture2D> canvas;
        muxc::Image image;
        com_ptr<ID3D11RenderTargetView> target;
        com_ptr<ID3D11VertexShader> vs;
        com_ptr<ID3D11PixelShader> ps;
        com_ptr<ID3D11Buffer> constants;
        com_ptr<ID3D11SamplerState> clear, smooth;
        com_ptr<ID3D11Texture2D> board, sim;
        com_ptr<ID3D11ShaderResourceView> boardView, simView;
        UINT w = 0, h = 0, boardW = 0, boardH = 0;
        int simW = 0, simH = 0;
        float scale = 1;

        Gpu()
        {
            D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
            HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, &level, 1, D3D11_SDK_VERSION, device.put(), nullptr, context.put());
            if (FAILED(hr)) check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, &level, 1, D3D11_SDK_VERSION, device.put(), nullptr, context.put()));

            if (auto mt = context.try_as<ID3D11Multithread>()) mt->SetMultithreadProtected(TRUE);

            auto compile = [](const char* entry, const char* target)
            {
                com_ptr<ID3DBlob> code, errors;
                if (FAILED(D3DCompile(Shader, strlen(Shader), nullptr, nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, code.put(), errors.put())))
                {
                    Log(L"shader: " + std::wstring(winrt::to_hstring(errors ? (const char*)errors->GetBufferPointer() : "?")));
                    winrt::throw_hresult(E_FAIL);
                }
                return code;
            };
            auto v = compile("VS", "vs_5_0"), p = compile("PS", "ps_5_0");
            check_hresult(device->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, vs.put()));
            check_hresult(device->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, ps.put()));

            D3D11_BUFFER_DESC b{ sizeof(Constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
            check_hresult(device->CreateBuffer(&b, nullptr, constants.put()));
            D3D11_SAMPLER_DESC s{};
            s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            s.MaxLOD = D3D11_FLOAT32_MAX;
            // nothing outside of the tiles
            s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
            check_hresult(device->CreateSamplerState(&s, clear.put()));
            s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            check_hresult(device->CreateSamplerState(&s, smooth.put()));
        }

        // SwapChainPanel cuts a hole in everything under it, so this is a normal picture instead
        void Resize(muxc::Grid const& panel, UINT width, UINT height, float s)
        {
            if (panel.Children().Size() == 0) panel.Children().Append(image);
            if (picture && width == w && height == h && s == scale) return;
            target = nullptr;
            picture = nullptr;
            w = width;
            h = height;
            scale = s;
            D3D11_TEXTURE2D_DESC d{};
            d.Width = w;
            d.Height = h;
            d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
            d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            d.BindFlags = D3D11_BIND_RENDER_TARGET;
            canvas = nullptr;
            check_hresult(device->CreateTexture2D(&d, nullptr, canvas.put()));
            check_hresult(device->CreateRenderTargetView(canvas.get(), nullptr, target.put()));

            muxm::Imaging::SurfaceImageSource source((int)w, (int)h, false);
            auto native = source.as<ISurfaceImageSourceNative>();
            check_hresult(native->SetDevice(device.as<IDXGIDevice>().get()));
            image.Source(source);
            image.Stretch(muxm::Stretch::Fill);
            image.HorizontalAlignment(mux::HorizontalAlignment::Left);
            image.VerticalAlignment(mux::VerticalAlignment::Top);
            image.Width(w / s);
            image.Height(h / s);
            image.IsHitTestVisible(false);
            picture = native;
        }

        void Texture(UINT width, UINT height, DXGI_FORMAT format, com_ptr<ID3D11Texture2D>& tex, com_ptr<ID3D11ShaderResourceView>& view)
        {
            D3D11_TEXTURE2D_DESC d{};
            d.Width = width;
            d.Height = height;
            d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
            d.Format = format;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            tex = nullptr;
            view = nullptr;
            check_hresult(device->CreateTexture2D(&d, nullptr, tex.put()));
            check_hresult(device->CreateShaderResourceView(tex.get(), nullptr, view.put()));
        }

        void Board(UINT width, UINT height, const BYTE* pixels)
        {
            if (!board || width != boardW || height != boardH) Texture(width, height, DXGI_FORMAT_B8G8R8A8_UNORM, board, boardView);
            boardW = width;
            boardH = height;
            context->UpdateSubresource(board.get(), 0, nullptr, pixels, width * 4, 0);
        }

        void Sim(int width, int height, const float* data)
        {
            if (!sim || width != simW || height != simH) Texture(width, height, DXGI_FORMAT_R32G32_FLOAT, sim, simView);
            simW = width;
            simH = height;
            context->UpdateSubresource(sim.get(), 0, nullptr, data, width * 8, 0);
        }

        HRESULT Draw(Constants const& c)
        {
            context->UpdateSubresource(constants.get(), 0, nullptr, &c, 0, 0);
            D3D11_VIEWPORT vp{ 0, 0, (float)w, (float)h, 0, 1 };
            ID3D11RenderTargetView* t = target.get();
            ID3D11ShaderResourceView* views[] = { boardView.get(), simView.get() };
            ID3D11SamplerState* samplers[] = { clear.get(), smooth.get() };
            ID3D11Buffer* cb = constants.get();
            context->OMSetRenderTargets(1, &t, nullptr);
            context->RSSetViewports(1, &vp);
            context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            context->VSSetShader(vs.get(), nullptr, 0);
            context->PSSetShader(ps.get(), nullptr, 0);
            context->PSSetConstantBuffers(0, 1, &cb);
            context->PSSetShaderResources(0, 2, views);
            context->PSSetSamplers(0, 2, samplers);
            context->Draw(3, 0);

            RECT all{ 0, 0, (LONG)w, (LONG)h };
            POINT at{};
            com_ptr<IDXGISurface> page;
            HRESULT hr = picture->BeginDraw(all, page.put(), &at);
            if (FAILED(hr)) return hr;
            D3D11_BOX box{ 0, 0, 0, w, h, 1 };
            if (auto tex = page.try_as<ID3D11Texture2D>()) context->CopySubresourceRegion(tex.get(), 0, at.x, at.y, 0, canvas.get(), 0, &box);
            else hr = E_NOINTERFACE;
            page = nullptr;
            HRESULT end = picture->EndDraw();
            return FAILED(hr) ? hr : end;
        }

        void Show(bool on) { image.Visibility(on ? mux::Visibility::Visible : mux::Visibility::Collapsed); }
    };

    // on the composition side, so the captured picture doesnt go blank with it. clicks still work
    static void Hide(mux::UIElement const& e, bool on) { mux::Hosting::ElementCompositionPreview::GetElementVisual(e).Opacity(on ? 0.0f : 1.0f); }

    Surface::Surface(muxc::Grid const& p, mux::UIElement const& f, mux::UIElement const& b) : panel(p), fade(f), board(b) {}
    Surface::~Surface() { if (running) muxm::CompositionTarget::Rendering(frame); }

    void Surface::Use(Mode m)
    {
        if (m == mode) return;
        Stop();
        mode = m;
        // get it ready now, not on the first hover
        if (m == Mode::Off || gpu) return;
        try { gpu = std::make_unique<Gpu>(); Log(L"surface ok"); }
        catch (...) { LogError(L"surface"); }
    }

    void Surface::Start()
    {
        lastInput = GetTickCount64();
        if (running || mode == Mode::Off || panel.ActualWidth() < 8 || panel.ActualHeight() < 8) return;
        try
        {
            if (!gpu) gpu = std::make_unique<Gpu>();
            float s = (float)panel.XamlRoot().RasterizationScale();
            gpu->Resize(panel, (UINT)std::lround(panel.ActualWidth() * s), (UINT)std::lround(panel.ActualHeight() * s), s);
        }
        catch (...)
        {
            LogError(L"surface");
            gpu = nullptr;
            mode = Mode::Off;
            return;
        }
        gw = std::max(8, (int)std::ceil(panel.ActualWidth() / CellSize));
        gh = std::max(8, (int)std::ceil(panel.ActualHeight() / CellSize));
        for (auto a : { &h, &v, &hy, &vy }) a->assign((size_t)gw * gh, 0.0f);
        mix.assign((size_t)gw * gh * 2, 0.0f);
        alpha = 0;
        running = true;
        shown = captured = false;
        session++;
        lastFrame = 0;
        light = mouse;
        floes.clear();
        over = -1;
        down = false;
        FindTiles();
        frame = muxm::CompositionTarget::Rendering([weak = weak_from_this()](auto&&, auto&&) { if (auto me = weak.lock()) me->Tick(); });
        if (mode != Mode::Rainbow) Capture();
    }

    void Surface::Stop()
    {
        inside = false;
        if (!running) return;
        running = false;
        session++;
        muxm::CompositionTarget::Rendering(frame);
        Hide(fade, false);
        if (gpu) gpu->Show(false);
    }

    // keeps the picture fresh, live tiles and button states change under us
    winrt::fire_and_forget Surface::Capture()
    {
        auto me = shared_from_this();
        int mine = session;
        winrt::apartment_context ui;
        try
        {
            int shots = 0;
            ULONGLONG since = GetTickCount64();
            while (running && mine == session)
            {
                muxm::Imaging::RenderTargetBitmap b;
                co_await b.RenderAsync(board);
                auto px = co_await b.GetPixelsAsync();
                if (!running || mine != session || !gpu) co_return;
                if (b.PixelWidth() > 0 && b.PixelHeight() > 0) 
                {
                    gpu->Board(b.PixelWidth(), b.PixelHeight(), px.data());
                    if (!captured)
                    {
                        auto size = board.ActualSize();
                        if (std::abs(size.x * gpu->scale - b.PixelWidth()) > 1 || std::abs(size.y * gpu->scale - b.PixelHeight()) > 1)
                            Log(L"picture is " + std::to_wstring(b.PixelWidth()) + L"x" + std::to_wstring(b.PixelHeight()) + L", board " + std::to_wstring((int)(size.x * gpu->scale)) + L"x" + std::to_wstring((int)(size.y * gpu->scale)));
                    }
                    captured = true;
                }
                if (lively && lively())
                {
                    // no waiting, rendering takes a frame anyway
                    if (++shots == 60)
                    {
                        static bool said = false;
                        if (!said) Log(L"gif under an effect, " + std::to_wstring(60000 / std::max<ULONGLONG>(1, GetTickCount64() - since)) + L" fps");
                        said = true;
                    }
                    continue;
                }
                shots = 0;
                co_await winrt::resume_after(std::chrono::milliseconds(90));
                co_await ui;
                since = GetTickCount64();
            }
        }
        catch (...)
        {
            LogError(L"surface capture");
            if (mine == session) Stop();
        }
    }

    void Surface::Move(wf::Point p)
    {
        if (mode == Mode::Off) return;
        if (!running) FindTiles();
        int t = TileAt(p);
        // over the empty space theres only water, and the rainbow needs to know its close
        if (t >= 0 || mode == Mode::Rainbow || mode == Mode::Ripple) Start();
        if (!running) return;
        float dx = p.X - mouse.X, dy = p.Y - mouse.Y, far_ = std::sqrt(dx * dx + dy * dy);
        if (!inside || far_ > 300)
        {
            inside = true;
            mouse = p;
            if (alpha < 0.03f) light = p;
            if (mode == Mode::Glass) inside = t >= 0;
            if (mode == Mode::Ripple && t < 0) Drop(p, 14, 0.10f);
            return;
        }
        if (mode == Mode::Glass) inside = t >= 0;
        if (mode == Mode::Ripple && t >= 0)
        {
            // on ice it pushes the whole sheet instead
            auto& f = floes[t];
            f.go[0] = std::clamp(f.go[0] + dx * 0.5f, -16.0f, 16.0f);
            f.go[1] = std::clamp(f.go[1] + dy * 0.5f, -16.0f, 16.0f);
        }
        else if (mode == Mode::Ripple)
        {
            // finger through water, a line of little drops
            if (far_ < 5) return;
            int n = std::max(1, (int)(far_ / 9));
            for (int i = 1; i <= n; i++) Drop({ mouse.X + dx * i / n, mouse.Y + dy * i / n }, 13, 0.045f);
        }
        else if (mode == Mode::Slime && t >= 0) Drag(p, dx, dy, rects[t]);
        mouse = p;
    }

    static bool Holds(wf::Rect const& r, int x, int y)
    {
        return x * CellSize >= r.X && y * CellSize >= r.Y && x * CellSize <= r.X + r.Width && y * CellSize <= r.Y + r.Height;
    }

    void Surface::Press(wf::Point p)
    {
        if (mode == Mode::Off) return;
        if (!running) FindTiles();
        int t = TileAt(p);
        if (t < 0 && mode != Mode::Ripple) return;
        Start();
        if (!running) return;
        down = true;
        if (t < 0) { Drop(p, 18, 0.35f); return; }
        if (mode == Mode::Slime)
        {
            // pokes a dimple
            for (int y = 0; y < gh; y++)
                for (int x = 0; x < gw; x++)
                {
                    if (!Holds(rects[t], x, y)) continue;
                    float dx = x * CellSize - p.X, dy = y * CellSize - p.Y, d = std::sqrt(dx * dx + dy * dy);
                    if (d < 1 || d > 70) continue;
                    float k = std::exp(-(d - 22) * (d - 22) / 420) * 95 / d;
                    vy[(size_t)y * gw + x] += dy * k;
                    v[(size_t)y * gw + x] += dx * k;
                }
        }
    }

    void Surface::Hover(std::optional<wf::Rect> r)
    {
        if (mode != Mode::Glass || !r) return;
        Start();
        float t[4] = { r->X + r->Width / 2, r->Y + r->Height / 2, r->Width / 2 + 1, r->Height / 2 + 1 };
        memcpy(want, t, sizeof(want));
        inside = true;
        if (alpha < 0.03f)
        {
            // grows out of the tile the first time
            float small_[4] = { t[0], t[1], t[2] * 0.8f, t[3] * 0.8f };
            memcpy(box, small_, sizeof(box));
            memcpy(tail, small_, sizeof(tail));
        }
    }

    void Surface::Release() { down = false; }

    void Surface::Leave()
    {
        inside = down = false;
        lastInput = GetTickCount64();
    }

    void Surface::Drop(wf::Point p, float radius, float power)
    {
        float cx = p.X / CellSize, cy = p.Y / CellSize, r = radius / CellSize;
        int reach = (int)(r * 3) + 1;
        for (int y = std::max(1, (int)cy - reach); y < std::min(gh - 1, (int)cy + reach); y++)
            for (int x = std::max(1, (int)cx - reach); x < std::min(gw - 1, (int)cx + reach); x++)
            {
                float d = ((x - cx) * (x - cx) + (y - cy) * (y - cy)) / (r * r);
                h[(size_t)y * gw + x] -= power * std::exp(-d);
            }
    }

    // plain wave equation
    float Surface::StepWater(int steps)
    {
        for (int s = 0; s < steps; s++)
        {
            for (int y = 1; y < gh - 1; y++)
            {
                float* a = &h[(size_t)y * gw];
                float* sp = &v[(size_t)y * gw];
                for (int x = 1; x < gw - 1; x++) sp[x] = (sp[x] + (a[x - 1] + a[x + 1] + a[x - gw] + a[x + gw] - 4 * a[x]) * 0.2f) * 0.989f;
            }
            for (int y = 1; y < gh - 1; y++)
            {
                // soak the waves up at the edges, they should leave and not come back
                int ey = std::min(y, gh - 1 - y);
                float* a = &h[(size_t)y * gw];
                float* sp = &v[(size_t)y * gw];
                for (int x = 1; x < gw - 1; x++)
                {
                    int e = std::min(ey, std::min(x, gw - 1 - x));
                    if (e < 14)
                    {
                        float k = 1 - (14 - e) * 0.006f;
                        sp[x] *= k;
                        a[x] *= k;
                    }
                    // thick enough to eat the tiny sharp ones
                    a[x] = (a[x] + sp[x] + (a[x - 1] + a[x + 1] + a[x - gw] + a[x + gw] - 4 * a[x]) * 0.035f) * 0.999f;
                }
            }
        }
        float top = 0;
        for (size_t i = 0; i < h.size(); i++)
        {
            mix[i * 2] = h[i];
            top = std::max(top, std::abs(h[i]));
        }
        return top;
    }

    void Surface::FindTiles()
    {
        rects.clear();
        tints.clear();
        if (tiles) tiles(rects, tints);
        if (rects.size() > 64) rects.resize(64);
        if (floes.size() != rects.size()) floes.assign(rects.size(), {});
    }

    int Surface::TileAt(wf::Point p) const
    {
        for (size_t i = 0; i < rects.size(); i++)
        {
            auto& r = rects[i];
            if (p.X >= r.X && p.Y >= r.Y && p.X <= r.X + r.Width && p.Y <= r.Y + r.Height) return (int)i;
        }
        return -1;
    }

    // sheets of ice: lean towards the mouse, rock on the waves, bump into each other and make waves doing it
    float Surface::StepIce(float dt)
    {
        auto cell = [&](float x, float y) -> size_t
        {
            int cx = std::clamp((int)(x / CellSize), 1, gw - 2), cy = std::clamp((int)(y / CellSize), 1, gh - 2);
            return (size_t)cy * gw + cx;
        };
        int now = inside ? TileAt(mouse) : -1;
        if (now != over && now >= 0) floes[now].dive += 0.5f;     // stepping on it
        over = now;

        float top = 0;
        for (size_t i = 0; i < floes.size(); i++)
        {
            auto& f = floes[i];
            auto& r = rects[i];
            float half[2] = { r.Width / 2, r.Height / 2 }, mid[2] = { r.X + half[0], r.Y + half[1] };
            float at[2] = { mouse.X, mouse.Y };
            // big ones are lazy
            float k = 32 * std::clamp(100 / std::max(r.Width, r.Height), 0.55f, 1.2f), drag_ = 1.8f * std::sqrt(k);     // no wobbling, it makes people sick
            float slope[2] =
            {
                h[cell(r.X + r.Width, mid[1])] - h[cell(r.X, mid[1])],
                h[cell(mid[0], r.Y + r.Height)] - h[cell(mid[0], r.Y)],
            };
            for (int a = 0; a < 2; a++)
            {
                float want_ = (int)i == over ? std::clamp((at[a] - mid[a]) / half[a], -1.0f, 1.0f) * (down ? 0.6f : 0.38f) : 0;
                f.spin[a] += ((want_ - f.lean[a]) * k - f.spin[a] * drag_ - slope[a] * 9) * dt;
                f.lean[a] = std::clamp(f.lean[a] + f.spin[a] * dt, -1.4f, 1.4f);
                f.go[a] += (-f.off[a] * 14 - f.go[a] * 6.5f - slope[a] * 5) * dt;
                f.off[a] = std::clamp(f.off[a] + f.go[a] * dt, -3.0f, 3.0f);
            }
            float deep = (int)i == over ? (down ? 0.7f : 0.2f) : 0;
            f.dive += ((deep - f.sink) * 60 - f.dive * 14) * dt;
            f.sink += f.dive * dt;

            // the edge shoves the water next to it
            float power = 0.32f * dt * std::min(1.0f, alpha * 3);
            auto push = [&](float x, float y, float nx, float ny)
            {
                float lx = (x - mid[0]) / half[0], ly = (y - mid[1]) / half[1];
                float sinking = f.spin[0] * lx + f.spin[1] * ly + f.dive * 0.8f + (f.go[0] * nx + f.go[1] * ny) * 0.03f;
                for (int s = 1; s <= 3; s++) h[cell(x + nx * s * CellSize, y + ny * s * CellSize)] += sinking * power * (0.62f - s * 0.15f);
            };
            for (float x = r.X; x <= r.X + r.Width; x += CellSize) { push(x, r.Y, 0, -1); push(x, r.Y + r.Height, 0, 1); }
            for (float y = r.Y; y <= r.Y + r.Height; y += CellSize) { push(r.X, y, -1, 0); push(r.X + r.Width, y, 1, 0); }

            for (int a = 0; a < 2; a++) top = std::max({ top, std::abs(f.lean[a]), std::abs(f.spin[a]) * 0.1f, std::abs(f.off[a]) * 0.1f, std::abs(f.go[a]) * 0.01f });
            top = std::max(top, std::abs(f.sink));
        }

        // clunk
        for (size_t i = 0; i < floes.size(); i++)
            for (size_t j = 0; j < floes.size(); j++)
            {
                if (i == j) continue;
                float a0[2] = { rects[i].X, rects[i].Y }, a1[2] = { a0[0] + rects[i].Width, a0[1] + rects[i].Height };
                float b0[2] = { rects[j].X, rects[j].Y }, b1[2] = { b0[0] + rects[j].Width, b0[1] + rects[j].Height };
                auto &f = floes[i], &o = floes[j];
                for (int a = 0; a < 2; a++)
                {
                    int b = 1 - a;
                    float gap = b0[a] - a1[a];
                    if (gap < -0.5f || gap > 16) continue;     // j is not the next one on this side
                    float lo = std::max(a0[b], b0[b]), hi = std::min(a1[b], b1[b]);
                    if (hi - lo < 4) continue;
                    float in = f.off[a] - o.off[a] - gap;
                    if (in <= 0) continue;
                    float ma = rects[i].Width * rects[i].Height, mb = rects[j].Width * rects[j].Height, sum = ma + mb;
                    f.off[a] -= in * mb / sum;
                    o.off[a] += in * ma / sum;
                    float hit = f.go[a] - o.go[a];
                    if (hit <= 0) continue;
                    f.go[a] -= hit * 1.4f * mb / sum;
                    o.go[a] += hit * 1.4f * ma / sum;
                    if (hit < 2) continue;
                    // both edges ride up on each other
                    f.spin[a] -= hit * 0.055f * mb / sum * 2;
                    o.spin[a] += hit * 0.055f * ma / sum * 2;
                    float where[2];
                    where[a] = a1[a] + gap / 2;
                    where[b] = (lo + hi) / 2;
                    Drop({ where[0], where[1] }, 14, std::min(0.10f, hit * 0.006f));
                }
            }
        return top;
    }

    void Surface::Drag(wf::Point p, float dx, float dy, wf::Rect const& tile)
    {
        for (int y = 0; y < gh; y++)
        {
            float ay = y * CellSize - p.Y;
            if (std::abs(ay) > 105) continue;
            for (int x = 0; x < gw; x++)
            {
                float ax = x * CellSize - p.X, d = ax * ax + ay * ay;
                if (d > 105 * 105 || !Holds(tile, x, y)) continue;
                float k = std::exp(-d / 1500) * 0.5f;
                size_t i = (size_t)y * gw + x;
                h[i] = std::clamp(h[i] + dx * k, -20.0f, 20.0f);
                hy[i] = std::clamp(hy[i] + dy * k, -20.0f, 20.0f);
            }
        }
    }

    // thick gel: pulls back slowly, one soft wobble and its done
    float Surface::StepSlime(float dt)
    {
        float top = 0;
        int steps = 2;
        dt /= steps;
        for (int s = 0; s < steps; s++)
            for (auto [a, sp] : { std::pair{ &h, &v }, std::pair{ &hy, &vy } })
            {
                for (int y = 1; y < gh - 1; y++)
                    for (int x = 1; x < gw - 1; x++)
                    {
                        size_t i = (size_t)y * gw + x;
                        float around = ((*a)[i - 1] + (*a)[i + 1] + (*a)[i - gw] + (*a)[i + gw]) * 0.25f - (*a)[i];
                        (*sp)[i] += (around * 900 - (*a)[i] * 95 - (*sp)[i] * 11) * dt;
                    }
                for (size_t i = 0; i < a->size(); i++) (*a)[i] += (*sp)[i] * dt;
            }
        for (size_t i = 0; i < h.size(); i++)
        {
            mix[i * 2] = h[i];
            mix[i * 2 + 1] = hy[i];
            top = std::max(top, std::max(std::abs(h[i]), std::abs(hy[i])));
        }
        return top;
    }

    void Surface::Tick()
    {
        if (!running || !gpu) return;
        // GetTickCount only moves every 16 ms, looks choppy on 144 hz
        LARGE_INTEGER ticks, rate;
        QueryPerformanceCounter(&ticks);
        QueryPerformanceFrequency(&rate);
        float dt = lastFrame ? std::clamp((float)((double)(ticks.QuadPart - lastFrame) / rate.QuadPart), 0.001f, 0.033f) : 0.016f;
        lastFrame = ticks.QuadPart;
        ULONGLONG now = GetTickCount64();
        bool busy = true;
        FindTiles();
        if (mode == Mode::Ripple)
        {
            float ice = StepIce(dt / 2);
            ice = StepIce(dt / 2);
            owed = std::min(owed + dt * 150, 8.0f);
            int steps = (int)owed;
            owed -= steps;
            bool calm = StepWater(steps) < 0.004f && ice < 0.012f && over < 0 && now - lastInput > 250;
            // let the ice look fade before the real tiles come back
            alpha += ((calm ? 0.0f : 1.0f) - alpha) * (1 - std::exp(-dt * 5));
            busy = !calm || alpha > 0.02f;
        }
        else if (mode == Mode::Slime) busy = StepSlime(dt) > 0.06f;
        else if (mode == Mode::Rainbow)
        {
            float k = 1 - std::exp(-dt * 90);       // glued to the mouse, just enough to hide the steps
            light.X += (mouse.X - light.X) * k;
            light.Y += (mouse.Y - light.Y) * k;
            turn = std::fmod(turn + dt * 1.25664f, 6.28318f);
            alpha += ((inside ? 1.0f : 0.0f) - alpha) * (1 - std::exp(-dt * 20));
            busy = inside || alpha > 0.01f;
        }
        else
        {
            float quick = 1 - std::exp(-dt * 13), slow = 1 - std::exp(-dt * 7.5f), fast = 1 - std::exp(-dt * 11);
            for (int i = 0; i < 4; i++)
            {
                box[i] += (want[i] - box[i]) * quick;
                tail[i] += (box[i] - tail[i]) * slow * 1.6f;
            }
            alpha += ((inside ? 1.0f : 0.0f) - alpha) * fast;
            busy = inside || alpha > 0.01f;
        }
        if (!busy && now - lastInput > 250) { Stop(); return; }
        // not the picture from the last time, that one flashes
        if (mode != Mode::Rainbow && !captured) return;

        try
        {
            Constants c{};
            wf::Point at{}, m = mouse;
            if (mode == Mode::Rainbow)
            {
                m = light;
                c.turn = turn;
                c.corner = (float)g_options.Radius();
            }
            for (size_t i = 0; i < rects.size(); i++)
            {
                auto& r = rects[i];
                if (mode == Mode::Rainbow && (r.X > m.X + 110 || r.Y > m.Y + 110 || r.X + r.Width < m.X - 110 || r.Y + r.Height < m.Y - 110)) continue;
                int n = (int)c.count++;
                float ring[4] = { r.X, r.Y, r.Width, r.Height };
                memcpy(c.rings[n], ring, sizeof(ring));
                auto& f = floes[i];
                // times alpha, so its all exactly in place when the real tiles come back
                float t[4] = { f.lean[0] * alpha * 0.055f / (r.Width / 2), f.lean[1] * alpha * 0.055f / (r.Height / 2), f.off[0] * alpha, f.off[1] * alpha };
                float l[4] = { f.lean[0] * alpha, f.lean[1] * alpha, f.sink * alpha, 0 };
                memcpy(c.tilt[n], t, sizeof(t));
                memcpy(c.lean[n], l, sizeof(l));
                auto k = tints[i];
                float color[4] = { k.R / 255.0f, k.G / 255.0f, k.B / 255.0f, k.A ? 1.0f : 0.0f };
                memcpy(c.tint[n], color, sizeof(color));
            }
            if (mode != Mode::Rainbow)
            {
                if (mode != Mode::Glass) gpu->Sim(gw, gh, mix.data());
                at = board.TransformToVisual(panel).TransformPoint({ 0, 0 });
            }
            c.origin[0] = at.X;
            c.origin[1] = at.Y;
            c.size[0] = gpu->boardW / gpu->scale;
            c.size[1] = gpu->boardH / gpu->scale;
            c.mouse[0] = m.X;
            c.mouse[1] = m.Y;
            c.field[0] = gw * CellSize;
            c.field[1] = gh * CellSize;
            memcpy(c.box, box, sizeof(box));
            memcpy(c.tail, tail, sizeof(tail));
            c.texel[0] = 1.0f / gw;
            c.texel[1] = 1.0f / gh;
            c.scale = gpu->scale;
            c.mode = (float)mode;
            c.alpha = alpha;
            c.dark = panel.ActualTheme() == mux::ElementTheme::Light ? 0.0f : 1.0f;
            check_hresult(gpu->Draw(c));
            if (!shown)
            {
                shown = true;
                gpu->Show(true);
                if (mode != Mode::Rainbow) Hide(fade, true);
            }
        }
        catch (...)
        {
            // driver reset and such, next hover makes a new one
            LogError(L"surface draw");
            Stop();
            panel.Children().Clear();
            gpu = nullptr;
        }
    }
}
