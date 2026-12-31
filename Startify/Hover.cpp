#include "pch.h"
#include "Core.h"
#include "Apps.h"
#include "Hover.h"
#include "Surface.h"
#include "TileControl.xaml.h"

using namespace mux;
using namespace winrt::Microsoft::UI::Composition;
using winrt::Windows::UI::Color;
using winrt::Windows::Foundation::Numerics::float2;
using winrt::Windows::Foundation::Numerics::float3;
using std::chrono::milliseconds;

namespace st::hover
{
    enum class Kind { None, Ink, Ripple, Glass, Slime, Bounce, Lift, Aurora, Dust, Mosaic, Rainbow, Reveal };

    static Kind Current()
    {
        static const std::pair<const wchar_t*, Kind> names[] =
        {
            { L"None", Kind::None }, { L"Ink", Kind::Ink }, { L"Ripple", Kind::Ripple }, { L"Glass", Kind::Glass },
            { L"Slime", Kind::Slime }, { L"Bounce", Kind::Bounce }, { L"Lift", Kind::Lift }, { L"Aurora", Kind::Aurora },
            { L"Stardust", Kind::Dust }, { L"Mosaic", Kind::Mosaic }, { L"Rainbow", Kind::Rainbow }, { L"Reveal", Kind::Reveal },
            { L"Liquid", Kind::Glass },
        };
        for (auto& [n, k] : names) if (Same(g_options.hover, n)) return k;
        return Kind::Ripple;    // some old one thats gone
    }

    Surface::Mode SurfaceMode()
    {
        if (Current() == Kind::Rainbow) return Surface::Mode::Rainbow;
        if (!g_options.animations) return Surface::Mode::Off;
        switch (Current())
        {
        case Kind::Ripple: return Surface::Mode::Ripple;
        case Kind::Glass: return Surface::Mode::Glass;
        case Kind::Slime: return Surface::Mode::Slime;
        default: return Surface::Mode::Off;
        }
    }

    // ---- little helpers

    static Color Mix(Color a, Color b, double t)
    {
        auto m = [t](BYTE x, BYTE y) { return (BYTE)std::lround(x + (y - x) * t); };
        return { m(a.A, b.A), m(a.R, b.R), m(a.G, b.G), m(a.B, b.B) };
    }

    static float Rnd(float a, float b) { return a + (b - a) * (rand() / (float)RAND_MAX); }
    static float Len(float2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }

    struct SpringOf { float damping; int ms; };

    static void Spring(CompositionObject const& o, winrt::hstring const& what, float3 to, SpringOf s, std::optional<float3> kick = {}, int delay = 0)
    {
        auto a = o.Compositor().CreateSpringVector3Animation();
        a.FinalValue(wf::IReference<float3>(to));
        a.DampingRatio(s.damping);
        a.Period(milliseconds(s.ms));
        if (kick) a.InitialVelocity(*kick);
        if (delay) a.DelayTime(milliseconds(delay));
        o.StartAnimation(what, a);
    }

    static void Spring(CompositionObject const& o, winrt::hstring const& what, float2 to, SpringOf s)
    {
        auto a = o.Compositor().CreateSpringVector2Animation();
        a.FinalValue(wf::IReference<float2>(to));
        a.DampingRatio(s.damping);
        a.Period(milliseconds(s.ms));
        o.StartAnimation(what, a);
    }

    static void Fade(CompositionObject const& o, float to, int ms, int delay = 0)
    {
        auto a = o.Compositor().CreateScalarKeyFrameAnimation();
        a.InsertKeyFrame(1, to);
        a.Duration(milliseconds(ms));
        if (delay) a.DelayTime(milliseconds(delay));
        o.StartAnimation(L"Opacity", a);
    }

    // ---- per tile

    struct Fx
    {
        Compositor c{ nullptr };
        Visual face{ nullptr }, logo{ nullptr };
        float w = 0, h = 0, round = 0;

        // under the icon, cut to the shape of the tile
        ContainerVisual ink{ nullptr }, aurora{ nullptr };
        RectangleClip inkClip{ nullptr };
        SpriteVisual fill{ nullptr };
        CompositionRadialGradientBrush light{ nullptr };
        CompositionColorGradientStop stops[3]{ nullptr, nullptr, nullptr };

        // mosaic
        ContainerVisual bits{ nullptr };
        struct Cell { SpriteVisual v{ nullptr }; float2 at; };
        std::vector<Cell> cells;
        float cellsW = 0, cellsH = 0;
        float2 last{}, dropAt{};

        muxm::SolidColorBrush text{ nullptr };
        Color base{ 255, 128, 128, 128 };
        Color tint{};
        bool inked = false, dark = true;
    };

    std::shared_ptr<Fx> MakeFx(TileControl& t)
    {
        using Hosting::ElementCompositionPreview;
        auto f = std::make_shared<Fx>();
        f->face = ElementCompositionPreview::GetElementVisual(t.Face());
        f->logo = ElementCompositionPreview::GetElementVisual(t.Logo());
        f->c = f->face.Compositor();
        ElementCompositionPreview::SetIsTranslationEnabled(t.Face(), true);
        ElementCompositionPreview::SetIsTranslationEnabled(t.Logo(), true);
        f->face.Properties().InsertVector3(L"Translation", {});
        f->logo.Properties().InsertVector3(L"Translation", {});

        auto& c = f->c;
        f->ink = c.CreateContainerVisual();
        f->inkClip = c.CreateRectangleClip();
        f->ink.Clip(f->inkClip);
        f->fill = c.CreateSpriteVisual();
        f->light = c.CreateRadialGradientBrush();
        f->light.MappingMode(CompositionMappingMode::Absolute);
        for (int i = 0; i < 3; i++)
        {
            f->stops[i] = c.CreateColorGradientStop(i * 0.5f, {});
            f->light.ColorStops().Append(f->stops[i]);
        }
        f->fill.Brush(f->light);
        f->fill.Opacity(0);
        f->ink.Children().InsertAtTop(f->fill);
        f->bits = c.CreateContainerVisual();
        f->ink.Children().InsertAtTop(f->bits);
        ElementCompositionPreview::SetElementChildVisual(t.InkHost(), f->ink);
        return f;
    }

    static void Fit(TileControl& t, Fx& f)
    {
        float w = (float)t.Width(), h = (float)t.Height();
        f.dark = t.Face().ActualTheme() != ElementTheme::Light;
        float round = (float)g_options.Radius();
        if (w == f.w && h == f.h && round == f.round) return;
        f.round = round;
        f.w = w;
        f.h = h;
        f.ink.Size({ w, h });
        f.fill.Size({ w, h });
        f.bits.Size({ w, h });
        f.bits.Children().RemoveAll();
        f.cells.clear();
        f.inkClip.Right(w);
        f.inkClip.Bottom(h);
        float2 r{ round, round };
        f.inkClip.TopLeftRadius(r);
        f.inkClip.TopRightRadius(r);
        f.inkClip.BottomLeftRadius(r);
        f.inkClip.BottomRightRadius(r);
        f.light.EllipseRadius({ std::max(w, 100.0f) * 1.05f, std::max(h, 100.0f) * 1.05f });
        f.logo.CenterPoint({ (float)t.Logo().Width() / 2, (float)t.Logo().Height() / 2, 0 });
        f.face.CenterPoint({ w / 2, h / 2, 0 });
        if (f.aurora) { f.ink.Children().Remove(f.aurora); f.aurora = nullptr; }
    }

    // far = 0 next to the mouse, 1 on the other side
    static Color Shade(Fx const& f, double far_)
    {
        Color white{ 255, 255, 255, 255 }, black{ 255, 0, 0, 0 };
        return f.dark ? Mix(white, f.base, 0.08 + 0.52 * far_) : Mix(Mix(f.base, white, 0.25), black, 0.35 * far_);
    }

    // white text on dark, black once the light gets under it. other way round in light mode
    static void Text(TileControl& t, Fx& f, bool on, int ms)
    {
        Color plain = f.dark ? Color{ 255, 255, 255, 255 } : Color{ 228, 0, 0, 0 };
        Color over = f.dark ? Color{ 230, 0, 0, 0 } : Color{ 255, 255, 255, 255 };
        if (!f.text) f.text = muxm::SolidColorBrush(plain);
        t.Caption().Foreground(f.text);
        muxa::ColorAnimation a;
        a.To(wf::IReference<Color>(on ? over : plain));
        a.Duration(DurationHelper::FromTimeSpan(milliseconds(g_options.animations ? ms : 1)));
        a.EnableDependentAnimation(true);
        muxa::Storyboard::SetTarget(a, f.text);
        muxa::Storyboard::SetTargetProperty(a, L"Color");
        muxa::Storyboard sb;
        sb.Children().Append(a);
        if (!on) sb.Completed([weak = t.get_weak()](auto&&, auto&&)
        {
            // hand the text back to the theme
            auto me = weak.get();
            if (!me || !me->fx || me->fx->inked) return;
            me->Caption().ClearValue(muxc::TextBlock::ForegroundProperty());
            me->fx->text = nullptr;
        });
        sb.Begin();
    }

    // live tiles bring their own pictures, only move those
    static bool CanInk(TileControl& t) { return t.Logo().Visibility() == Visibility::Visible && !t.Painted(); }

    static Color Icon(TileControl& t) { return IconColor(t.tile->aumid.empty() ? t.tile->path : L"shell:AppsFolder\\" + t.tile->aumid); }

    Color Tint(TileControl& t)
    {
        if (Same(g_options.colors, L"Accent")) return g_options.accent;
        if (Same(g_options.colors, L"Icon") && t.tile) return Icon(t);
        return {};
    }

    static void Colors(TileControl& t, Fx& f)
    {
        f.base = Icon(t);
        for (int i = 0; i < 3; i++) f.stops[i].Color(Shade(f, i * 0.5));
    }

    // ---- mosaic: a tile made of tiny tiles

    static void BuildMosaic(Fx& f)
    {
        if (!f.cells.empty() && f.cellsW == f.w && f.cellsH == f.h) return;
        f.bits.Children().RemoveAll();
        f.cells.clear();
        f.cellsW = f.w;
        f.cellsH = f.h;
        int nx = std::max(4, (int)std::lround(f.w / 13)), ny = std::max(4, (int)std::lround(f.h / 13));
        float cw = f.w / nx, ch = f.h / ny;
        for (int y = 0; y < ny; y++)
            for (int x = 0; x < nx; x++)
            {
                auto v = f.c.CreateSpriteVisual();
                v.Size({ cw + 0.5f, ch + 0.5f });
                v.Offset({ x * cw, y * ch, 0 });
                v.CenterPoint({ cw / 2, ch / 2, 0 });
                v.Scale({ 0, 1, 1 });
                f.bits.Children().InsertAtTop(v);
                f.cells.push_back({ v, { (x + 0.5f) * cw, (y + 0.5f) * ch } });
            }
    }

    static void Flip(TileControl& t, Fx& f, float2 p, bool on)
    {
        if (on)
        {
            if (!CanInk(t)) return;
            BuildMosaic(f);
            Colors(t, f);
        }
        else if (!f.inked) return;
        f.inked = on;
        Text(t, f, on, on ? 160 : 250);
        float reach = Len({ f.w, f.h });
        for (auto& cell : f.cells)
        {
            float d = Len(cell.at - p);
            if (on) cell.v.Brush(f.c.CreateColorBrush(Shade(f, std::clamp(d / reach + Rnd(-0.12f, 0.12f), 0.0f, 1.0f))));
            float3 to{ on ? 1.0f : 0.0f, 1, 1 };
            if (!g_options.animations) { cell.v.Scale(to); continue; }
            if (on) Spring(cell.v, L"Scale", to, { 0.5f, 40 }, {}, (int)(d * 1.5f));
            else
            {
                auto a = f.c.CreateVector3KeyFrameAnimation();
                a.InsertKeyFrame(1, to, f.c.CreateCubicBezierEasingFunction({ 0.5f, 0 }, { 1, 1 }));
                a.Duration(milliseconds(130));
                a.DelayTime(milliseconds((int)((reach - d) * 0.9f)));
                cell.v.StartAnimation(L"Scale", a);
            }
        }
    }

    // little tiles under the mouse hop
    static void Poke(Fx& f, float2 p, float radius)
    {
        if (!g_options.animations) return;
        for (auto& cell : f.cells)
        {
            float d = Len(cell.at - p);
            if (d < radius) Spring(cell.v, L"Scale", float3{ 1, 1, 1 }, { 0.3f, 50 }, float3{ -9 * (1 - d / radius), -9 * (1 - d / radius), 0 });
        }
    }

    // ---- aurora: slow curtains of light behind the icon

    static void MakeAurora(Fx& f, Color tint)
    {
        if (f.aurora && f.tint == tint) return;
        if (f.aurora) f.ink.Children().Remove(f.aurora);
        f.tint = tint;
        auto& c = f.c;
        f.aurora = c.CreateContainerVisual();
        f.aurora.Opacity(0);
        f.aurora.Size({ f.w, f.h });
        Color colors[] = { { 190, 46, 230, 170 }, { 180, 40, 150, 255 }, { 175, 150, 80, 255 }, { 120, 255, 90, 170 } };
        if (tint.A)
            for (int i = 0; i < 4; i++)
            {
                BYTE a = colors[i].A;
                colors[i] = Mix(tint, i == 3 ? Color{ 255, 0, 0, 0 } : Color{ 255, 255, 255, 255 }, i * 0.22 * (i == 3 ? 0.4 : 1));
                colors[i].A = a;
            }
        float big = std::max(f.w, f.h);
        for (int i = 0; i < 4; i++)
        {
            float r = big * (0.62f + 0.09f * i);
            Color k = colors[i], none = k, mid = k;
            none.A = 0;
            mid.A = (BYTE)(k.A * 0.45);
            auto b = c.CreateRadialGradientBrush();
            b.ColorStops().Append(c.CreateColorGradientStop(0, k));
            b.ColorStops().Append(c.CreateColorGradientStop(0.45f, mid));
            b.ColorStops().Append(c.CreateColorGradientStop(1, none));
            auto v = c.CreateSpriteVisual();
            v.Size({ r * 2.2f, r * 1.3f });
            v.CenterPoint({ r * 1.1f, r * 0.65f, 0 });
            v.RotationAngleInDegrees(-18.0f + i * 14);
            v.Brush(b);
            // every curtain has its own pace so it never looks the same twice
            auto a = c.CreateVector3KeyFrameAnimation();
            auto soft = c.CreateCubicBezierEasingFunction({ 0.45f, 0 }, { 0.55f, 1 });
            auto spot = [&](float x, float y) { return float3{ f.w * x - r * 1.1f, f.h * y - r * 0.65f, 0 }; };
            float s = i % 2 ? 1.0f : -1.0f;
            a.InsertKeyFrame(0, spot(0.5f + 0.42f * s, 0.25f + 0.18f * i));
            a.InsertKeyFrame(0.35f, spot(0.5f - 0.1f * s, 0.75f - 0.12f * i), soft);
            a.InsertKeyFrame(0.7f, spot(0.5f - 0.45f * s, 0.4f + 0.1f * i), soft);
            a.InsertKeyFrame(1, spot(0.5f + 0.42f * s, 0.25f + 0.18f * i), soft);
            a.Duration(milliseconds(6500 + i * 1700));
            a.IterationBehavior(AnimationIterationBehavior::Forever);
            v.StartAnimation(L"Offset", a);
            f.aurora.Children().InsertAtTop(v);
        }
        f.ink.Children().InsertAtTop(f.aurora);
    }

    // ---- stardust: few warm motes that drift off and burn out behind the icon

    static CompositionRadialGradientBrush Glowing(Compositor const& c, Color k)
    {
        Color none = k, mid = k;
        none.A = 0;
        mid.A = (BYTE)(k.A * 0.28);
        auto b = c.CreateRadialGradientBrush();
        b.ColorStops().Append(c.CreateColorGradientStop(0, k));
        b.ColorStops().Append(c.CreateColorGradientStop(0.18f, k));
        b.ColorStops().Append(c.CreateColorGradientStop(0.34f, mid));
        b.ColorStops().Append(c.CreateColorGradientStop(1, none));
        return b;
    }

    static void Dust(Fx& f, float2 p, Color tint)
    {
        auto& c = f.c;
        for (int i = 0; i < 2 && f.ink.Children().Count() < 36; i++)
        {
            float size = Rnd(5, 14);
            Color k = rand() % 3 ? Color{ 255, 255, 240, 214 } : rand() % 2 ? Color{ 255, 255, 206, 140 } : Color{ 255, 205, 228, 255 };
            if (!f.dark) k = Color{ 255, 214, 140, 30 };
            if (tint.A) k = Mix(tint, { 255, 255, 255, 255 }, f.dark ? Rnd(0.05f, 0.6f) : 0);
            auto v = c.CreateSpriteVisual();
            v.Size({ size, size });
            v.Brush(Glowing(c, k));
            float3 from{ p.x + Rnd(-16, 16) - size / 2, p.y + Rnd(-16, 16) - size / 2, 0 };
            v.Offset(from);
            v.Opacity(0);
            f.ink.Children().InsertAtTop(v);
            int life = (int)Rnd(1500, 2900);
            auto batch = c.CreateScopedBatch(CompositionBatchTypes::Animation);
            auto drift = c.CreateVector3KeyFrameAnimation();
            drift.InsertKeyFrame(1, from + float3{ Rnd(-28, 28), Rnd(-44, -6), 0 }, c.CreateCubicBezierEasingFunction({ 0.1f, 0.5f }, { 0.4f, 1 }));
            drift.Duration(milliseconds(life));
            auto burn = c.CreateScalarKeyFrameAnimation();
            float bright = Rnd(0.5f, 1);
            burn.InsertKeyFrame(0.12f, bright);
            burn.InsertKeyFrame(0.4f, bright * 0.55f);
            burn.InsertKeyFrame(0.6f, bright * 0.9f);
            burn.InsertKeyFrame(1, 0);
            burn.Duration(milliseconds(life));
            v.StartAnimation(L"Offset", drift);
            v.StartAnimation(L"Opacity", burn);
            batch.End();
            batch.Completed([v, box = f.ink](auto&&, auto&&) { box.Children().Remove(v); });
        }
    }

    // ---- one tile

    static void Ink(TileControl& t, Fx& f, float2 p, bool on)
    {
        if (on == f.inked || (on && !CanInk(t))) return;
        f.inked = on;
        if (on)
        {
            Colors(t, f);
            f.light.EllipseCenter(p);
        }
        Text(t, f, on, on ? 130 : 350);
        Fade(f.fill, on ? 1.0f : 0.0f, !g_options.animations ? 1 : on ? 180 : 375);
    }

    // soft white light under the mouse, for lift
    static void Sheen(Fx& f, float2 p, bool on)
    {
        if (on)
        {
            BYTE a[] = { 46, 16, 0 };
            for (int i = 0; i < 3; i++) f.stops[i].Color({ a[i], 255, 255, 255 });
            f.light.EllipseCenter(p);
        }
        Fade(f.fill, on ? 1.0f : 0.0f, on ? 160 : 300);
    }

    void Enter(TileControl& t, wf::Point at)
    {
        Kind k = Current();
        if (!t.fx) return;
        auto& f = *t.fx;
        Fit(t, f);
        float2 p{ at.X, at.Y };
        bool move = g_options.animations;
        f.last = f.dropAt = p;
        switch (k)
        {
        case Kind::None:
            // the plain frame w10 had before the glowing one
            if (g_options.Win10()) t.Edge().BorderBrush(muxm::SolidColorBrush(f.dark ? Color{ 102, 255, 255, 255 } : Color{ 90, 0, 0, 0 }));
            break;
        case Kind::Dust:
            Sheen(f, p, true);
            if (move) Dust(f, p, Tint(t));
            break;
        case Kind::Mosaic:
            muxc::Canvas::SetZIndex(t, 1);
            Flip(t, f, p, true);
            break;
        case Kind::Ink:
            Ink(t, f, p, true);
            break;
        case Kind::Bounce:
            // just the icon, one soft overshoot
            if (move) Spring(f.logo, L"Scale", float3{ 1.16f, 1.16f, 1 }, { 0.5f, 55 });
            break;
        case Kind::Lift:
            muxc::Canvas::SetZIndex(t, 1);
            Sheen(f, p, true);
            if (move)
            {
                Spring(f.face, L"Scale", float3{ 1.045f, 1.045f, 1 }, { 0.8f, 50 });
                Spring(f.face, L"Translation", float3{ 0, -2, 0 }, { 0.8f, 50 });
            }
            break;
        case Kind::Aurora:
            MakeAurora(f, Tint(t));
            Fade(f.aurora, 0.85f, move ? 550 : 1);
            break;
        }
    }

    void Move(TileControl& t, wf::Point at)
    {
        if (!t.fx || !t.fx->w) return;
        auto& f = *t.fx;
        float2 p{ at.X, at.Y };
        Kind k = Current();
        f.last = p;
        if (k == Kind::Dust && g_options.animations && Len(p - f.dropAt) > 13)
        {
            f.dropAt = p;
            Dust(f, p, Tint(t));
        }
        if (k == Kind::Mosaic && f.inked && Len(p - f.dropAt) > 8)
        {
            f.dropAt = p;
            Poke(f, p, 24);
        }
        if ((k == Kind::Ink && f.inked) || k == Kind::Lift || k == Kind::Dust)
        {
            if (g_options.animations) Spring(f.light, L"EllipseCenter", p, { 1, 30 });
            else f.light.EllipseCenter(p);
        }
        if (k == Kind::Lift && g_options.animations)
        {
            float2 n{ std::clamp(p.x / f.w * 2 - 1, -1.0f, 1.0f), std::clamp(p.y / f.h * 2 - 1, -1.0f, 1.0f) };
            Spring(f.logo, L"Translation", float3{ n.x * 2.5f, n.y * 2.5f, 0 }, { 0.95f, 60 });
        }
    }

    static void Rest(Fx& f)
    {
        for (auto const& v : { f.face, f.logo })
        {
            if (g_options.animations)
            {
                Spring(v, L"Scale", float3{ 1, 1, 1 }, { 0.85f, 50 });
                Spring(v, L"Translation", float3{}, { 0.9f, 50 });
                continue;
            }
            v.StopAnimation(L"Scale");
            v.StopAnimation(L"Translation");
            v.Scale({ 1, 1, 1 });
            v.Properties().InsertVector3(L"Translation", {});
        }
    }

    void Leave(TileControl& t, wf::Point at)
    {
        if (!t.fx || !t.fx->w) return;
        auto& f = *t.fx;
        Kind k = Current();
        muxc::Canvas::SetZIndex(t, 0);
        if (k == Kind::None) t.Edge().BorderBrush(nullptr);
        if (k == Kind::Ink) Ink(t, f, {}, false);
        else if (k == Kind::Lift || k == Kind::Dust) Sheen(f, {}, false);
        else if (k == Kind::Mosaic) Flip(t, f, { std::clamp(at.X, 0.0f, f.w), std::clamp(at.Y, 0.0f, f.h) }, false);
        if (f.aurora) Fade(f.aurora, 0, g_options.animations ? 750 : 1);
        Rest(f);
    }

    void Press(TileControl& t, bool down)
    {
        if (!g_options.press || !t.fx) return;
        // water, glass and slime answer by themselves
        if (SurfaceMode() == Surface::Mode::Ripple || SurfaceMode() == Surface::Mode::Slime) return;
        auto& f = *t.fx;
        Fit(t, f);
        if (Current() == Kind::Mosaic && g_options.animations)
        {
            if (down) Spring(f.face, L"Scale", float3{ 0.92f, 0.92f, 1 }, { 0.6f, 32 });
            else
            {
                Spring(f.face, L"Scale", float3{ 1, 1, 1 }, { 0.26f, 48 }, float3{ 2, 2, 0 });
                Poke(f, f.last, 200);
            }
            return;
        }
        float to = down ? 0.965f : Current() == Kind::Lift && t.IsPointerOver() ? 1.045f : 1.0f;
        if (g_options.animations) Spring(f.face, L"Scale", float3{ to, to, 1 }, { 0.8f, down ? 30 : 45 });
        else f.face.Scale({ to, to, 1 });
    }

    void Reset(TileControl& t)
    {
        t.Edge().BorderBrush(nullptr);
        t.Shine().Background(nullptr);
        if (!t.fx || !t.fx->w) return;
        auto& f = *t.fx;
        muxc::Canvas::SetZIndex(t, 0);
        f.inked = false;
        f.fill.StopAnimation(L"Opacity");
        f.fill.Opacity(0);
        if (f.aurora) { f.ink.Children().Remove(f.aurora); f.aurora = nullptr; }
        f.text = nullptr;
        t.Caption().ClearValue(muxc::TextBlock::ForegroundProperty());
        f.bits.Children().RemoveAll();
        f.cells.clear();
        for (auto const& v : { f.face, f.logo })
        {
            v.StopAnimation(L"Scale");
            v.StopAnimation(L"Translation");
            v.Scale({ 1, 1, 1 });
            v.Properties().InsertVector3(L"Translation", {});
        }
    }

    // ---- whole board

    constexpr double RevealRadius = 70, ShineRadius = 100;

    struct Stop { float at; BYTE alpha; };

    // the brush doesnt notice a color changed later, so another look needs another brush
    static muxm::Brush Spot(muxm::Brush const& now, wf::Point p, double radius, BYTE shade, std::initializer_list<Stop> look)
    {
        auto b = now.try_as<muxm::RadialGradientBrush>();
        if (!b || b.GradientStops().GetAt(0).Color() != Color{ look.begin()->alpha, shade, shade, shade })
        {
            b = muxm::RadialGradientBrush();
            b.MappingMode(muxm::BrushMappingMode::Absolute);
            b.RadiusX(radius);
            b.RadiusY(radius);
            for (auto& l : look)
            {
                muxm::GradientStop s;
                s.Color({ l.alpha, shade, shade, shade });
                s.Offset(l.at);
                b.GradientStops().Append(s);
            }
        }
        b.Center(p);
        b.GradientOrigin(p);
        return b;
    }

    static void Dark(TileControl& t)
    {
        t.Edge().BorderBrush(nullptr);
        t.Shine().Background(nullptr);
    }

    // numbers come from w10 screenshots. the one under the mouse has the whole frame and glows inside, others only catch some light
    static void RevealAt(TileControl& t, wf::Point p)
    {
        bool near_ = p.X > -RevealRadius && p.Y > -RevealRadius && p.X < t.ActualWidth() + RevealRadius && p.Y < t.ActualHeight() + RevealRadius;
        if (!near_) { Dark(t); return; }
        bool over = p.X >= 0 && p.Y >= 0 && p.X < t.ActualWidth() && p.Y < t.ActualHeight();
        BYTE shade = t.Face().ActualTheme() == ElementTheme::Light ? 0 : 255;
        auto edge = t.Edge().BorderBrush();
        auto lit = over ? Spot(edge, p, RevealRadius, shade, { { 0, 168 }, { 0.25f, 168 }, { 0.45f, 162 }, { 0.62f, 153 }, { 0.8f, 146 }, { 1, 139 } })
            : Spot(edge, p, RevealRadius, shade, { { 0, 64 }, { 0.25f, 63 }, { 0.45f, 46 }, { 0.62f, 31 }, { 0.77f, 20 }, { 0.9f, 9 }, { 1, 0 } });
        if (lit != edge) t.Edge().BorderBrush(lit);
        auto inside = t.Shine().Background();
        muxm::Brush glow{ nullptr };
        if (over) glow = Spot(inside, p, ShineRadius, shade, { { 0, 25 }, { 0.3f, 24 }, { 0.64f, 18 }, { 0.82f, 11 }, { 0.92f, 5 }, { 1, 0 } });
        if (glow != inside) t.Shine().Background(glow);
    }

    void Board(std::vector<TileControl*> const& all, UIElement const& board, wf::Point p)
    {
        Kind k = Current();
        if (k != Kind::Reveal) return;
        for (auto t : all)
        {
            if (t->ActualWidth() < 1 || !t->fx) continue;
            RevealAt(*t, board.TransformToVisual(*t).TransformPoint(p));
        }
    }

    void BoardLeave(std::vector<TileControl*> const& all)
    {
        for (auto t : all) Dark(*t);
    }
}
