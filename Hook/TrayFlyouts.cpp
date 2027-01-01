// sits in ShellExperienceHost and gives the w10 tray flyouts w11 controls and corners.
// the windows stay the ones from windows, the styles come from the winui package that already lives in that process
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <ocidl.h>
#include <winstring.h>
#include <xamlom.h>
#include <corewindow.h>
#undef GetCurrentTime
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.UI.Xaml.Interop.h>
#include <winrt/Windows.UI.Xaml.Markup.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <string>
#include <utility>
#include "StartifyHook.h"

using namespace winrt;
using namespace winrt::Windows::UI::Xaml;
namespace wuxc = winrt::Windows::UI::Xaml::Controls;

static const CLSID CLSID_Tap = { 0x2b7c51e8, 0x4d06, 0x4f7a, { 0x95, 0xe3, 0x7a, 0x1b, 0x60, 0xc8, 0x3d, 0x52 } };
static HINSTANCE g_self;
static std::wstring g_log;
static HWND Marker() { return FindWindowW(L"StartifyFlyouts", nullptr); }
static int g_what;
// 1 flyouts, 2 the old action center, 4 which is docked. only as long as startify is there
static bool On(int what)
{
    static std::atomic<HWND> last;
    HWND m = Marker();
    if (!m) return false;
    // startify came back, maybe with other settings
    wchar_t first[2]{};
    if (m != last && GetWindowTextW(m, first, 2)) { g_what = first[0] - L'0'; last = m; }
    return g_what & what;
}

static void Log(std::wstring const& text)
{
    static std::mutex gate;
    std::lock_guard lock(gate);
    static int lines;
    if (g_log.empty() || ++lines > 6000) return;
    HANDLE f = CreateFileW(g_log.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    static const ULONGLONG start = GetTickCount64();
    std::string s = std::to_string(GetTickCount64() - start) + " " + std::to_string(GetCurrentThreadId()) + " " + to_string(text) + "\r\n";
    DWORD n;
    WriteFile(f, s.data(), (DWORD)s.size(), &n, nullptr);
    CloseHandle(f);
}

static bool Host()
{
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    PCWSTR name = wcsrchr(exe, L'\\');
    return name && !_wcsicmp(name + 1, L"ShellExperienceHost.exe");
}

// ---- one flyout, every one has its own window and thread

struct View
{
    int kind = 0;       // 1 volume, 2 clock, 3 network
    weak_ref<FrameworkElement> page;
    ResourceDictionary styles{ nullptr };
    weak_ref<wuxc::CalendarView> calendar;
    weak_ref<FrameworkElement> dressed;
    HWND hwnd = nullptr;
    bool queued = false;
    bool keys = false;
    bool hidden = false;    // until its done
};
enum : UINT_PTR { Ready = 0x5701, Late = 0x5702, Again = 0x5703, Gone = 0x5704, Show = 0x5705 };
static thread_local View t_view;

static int KindOf(PCWSTR type)
{
    if (!type) return 0;
    if (!wcscmp(type, L"MtcUvc.View.MtcUvcView")) return 1;
    if (!wcscmp(type, L"ClockFlyoutExperience.MainPage")) return 2;
    if (!wcscmp(type, L"NetworkUX.MainPage")) return 3;
    return 0;
}

static Style Find(PCWSTR key)
{
    auto k = box_value(key);
    return t_view.styles && t_view.styles.HasKey(k) ? t_view.styles.Lookup(k).try_as<Style>() : nullptr;
}

static bool Use(wuxc::Control const& c, PCWSTR key)
{
    auto s = Find(key), old = c.Style();
    if (!s || old == s) return false;
    c.Style(s);
    // right now, when xaml trips over it later the whole process goes down
    try { c.ApplyTemplate(); }
    catch (...)
    {
        Log(std::wstring(key) + L" doesnt fit: " + std::wstring(to_message()));
        c.Style(old);
        return false;
    }
    Log(std::wstring(key) + L" ok");
    return true;
}

static void Brush(Media::Brush const& b)
{
    std::wstring s = L"background ";
    if (!b) s += L"none";
    else s += get_class_name(b);
    if (auto a = b.try_as<Media::AcrylicBrush>())
        s += L", source " + std::to_wstring((int)a.BackgroundSource()) + L", tint " + std::to_wstring(a.TintOpacity()) + L", flat " + std::to_wstring(a.AlwaysUseFallback());
    auto hex = [](Windows::UI::Color c) { wchar_t t[12]; swprintf_s(t, L" %02x%02x%02x%02x", c.A, c.R, c.G, c.B); return std::wstring(t); };
    if (auto a = b.try_as<Media::AcrylicBrush>())
    {
        s += hex(a.TintColor()) + L", without" + hex(a.FallbackColor());
        if (auto l = a.TintLuminosityOpacity()) s += L", luminosity " + std::to_wstring(l.Value());
    }
    Log(s);
}

// w11 flyouts dont touch the taskbar or the edge of the screen. moving the window doesnt work, windows
// animates it from where it thinks it is, so the gap is inside of it
static Thickness Gap()
{
    Thickness t{ 0, 0, 12, 12 };
    RECT r{};
    MONITORINFO m{ sizeof(m) };
    if (!t_view.hwnd || !GetWindowRect(t_view.hwnd, &r) || r.right - r.left < 50 || !GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &m)) return t;
    auto side = [](bool touches) { return touches ? 12.0 : 0.0; };
    return { side(r.left <= m.rcWork.left + 2), side(r.top <= m.rcWork.top + 2), side(r.right >= m.rcWork.right - 2), side(r.bottom >= m.rcWork.bottom - 2) };
}

// 8px and the thin line, like every w11 flyout
static void Round(FrameworkElement const& e)
{
    CornerRadius r{ 12, 12, 12, 12 };
    Thickness line{ 1, 1, 1, 1 };
    Media::SolidColorBrush edge({ 0x28, 0x80, 0x80, 0x80 });
    if (auto gap = Gap(); e.Margin() != gap) e.Margin(gap);
    if (auto p = e.try_as<wuxc::StackPanel>())
    {
        if (p.CornerRadius() == r) return;
        p.CornerRadius(r);
        p.BorderThickness(line);
        p.BorderBrush(edge);
        Brush(p.Background());
    }
    else if (auto g = e.try_as<wuxc::Grid>())
    {
        if (g.CornerRadius() == r) return;
        g.CornerRadius(r);
        g.BorderThickness(line);
        g.BorderBrush(edge);
        Brush(g.Background());
    }
    else if (auto s = e.try_as<wuxc::ScrollViewer>())
    {
        s.Width(std::nan(""));
        if (!Media::VisualTreeHelper::GetChildrenCount(s)) return;
        auto b = Media::VisualTreeHelper::GetChild(s, 0).try_as<wuxc::Border>();
        auto in = b ? b.Child().try_as<wuxc::Grid>() : nullptr;
        if (!in) return;
        // the acrylic loses its blur in a rounded border, in a grid it doesnt
        if (in.Background() != s.Background())
        {
            in.Background(s.Background());
            b.Background(nullptr);
        }
        if (in.CornerRadius() == r) return;
        in.CornerRadius(r);
        in.BorderThickness(line);
        in.BorderBrush(edge);
        Brush(s.Background());
    }
}

// rounded and away from the edges, like everything in w11
static void Header(FrameworkElement const& e)
{
    if (!Media::VisualTreeHelper::GetChildrenCount(e)) return;
    auto root = Media::VisualTreeHelper::GetChild(e, 0).try_as<wuxc::Grid>();
    if (!root || root.CornerRadius().TopLeft == 4) return;
    root.CornerRadius({ 4, 4, 4, 4 });
    root.Margin({ 6, 6, 6, 4 });
    e.as<wuxc::Control>().BorderThickness({});
    for (auto const& c : root.Children())
    {
        if (auto i = c.try_as<wuxc::FontIcon>()) i.FontSize(12);
        else if (auto t = c.try_as<wuxc::TextBlock>()) t.FontSize(14);
    }
}

// mute, slider, number. the icon starts where the device name does and the number ends under the arrow
static void VolumeRow(wuxc::Grid const& row)
{
    if (row.Width() == 310) return;
    FrameworkElement mute{ nullptr }, slider{ nullptr }, number{ nullptr };
    for (auto const& c : row.Children())
    {
        if (c.try_as<wuxc::Slider>()) slider = c.as<FrameworkElement>();
        else if (c.try_as<wuxc::CheckBox>()) mute = c.as<FrameworkElement>();
        else if (c.try_as<wuxc::TextBlock>()) number = c.as<FrameworkElement>();
    }
    if (!mute || !slider || !number) return;
    auto cols = row.ColumnDefinitions();
    cols.Clear();
    for (double w : { 28.0, 0.0, 36.0 })
    {
        wuxc::ColumnDefinition d;
        d.Width(w ? GridLength{ w, GridUnitType::Pixel } : GridLength{ 1, GridUnitType::Star });
        cols.Append(d);
    }
    row.HorizontalAlignment(HorizontalAlignment::Center);
    row.Width(310);
    // the window is exactly 100 high, 12 are the gap. more than that gets cut off at the top
    row.Height(40);
    row.Margin({ 0, 0, 0, 2 });
    if (auto outer = Media::VisualTreeHelper::GetParent(Media::VisualTreeHelper::GetParent(row)).try_as<wuxc::StackPanel>())
    {
        outer.BorderThickness({});
        outer.Width(std::nan(""));
    }
    int at = 0;
    for (auto const& e : { mute, slider, number })
    {
        wuxc::Grid::SetColumn(e, at++);
        wuxc::Grid::SetColumnSpan(e, 1);
        e.VerticalAlignment(VerticalAlignment::Center);
        e.HorizontalAlignment(e == number ? HorizontalAlignment::Right : HorizontalAlignment::Stretch);
        e.Margin({});
        e.MinWidth(0);
        e.Width(std::nan(""));
    }
    auto t = number.as<wuxc::TextBlock>();
    t.FontSize(14);
    t.FontWeight(Windows::UI::Text::FontWeights::Normal());
    t.LineHeight(0);
    // digits sit low in their box
    t.Margin({ 0, 0, 0, 3 });
}

// whatever margins it has inside, the icon goes to the middle of the slider
static void Middle(FrameworkElement const& row, FrameworkElement const& e)
{
    if (!row.ActualHeight() || !e.ActualHeight()) return;
    double off = row.ActualHeight() / 2 - e.TransformToVisual(row).TransformPoint({ 0, (float)e.ActualHeight() / 2 }).Y;
    if (std::abs(off) < 0.6 || std::abs(off) > 30) return;
    auto t = e.RenderTransform().try_as<Media::TranslateTransform>();
    if (!t) { t = Media::TranslateTransform(); e.RenderTransform(t); }
    t.Y(t.Y() + off);
}

// windows draws the rows in two ways and picks one as it likes. either with 4x2 of space around the background inside of
// the row, or without any. true when its there
static bool Spaced(wuxc::ListViewItem const& item)
{
    if (!Media::VisualTreeHelper::GetChildrenCount(item)) return false;
    auto p = Media::VisualTreeHelper::GetChild(item, 0);
    for (int i = 0, n = Media::VisualTreeHelper::GetChildrenCount(p); i < n; i++)
        if (auto b = Media::VisualTreeHelper::GetChild(p, i).try_as<wuxc::Border>()) return b.Margin().Left == 4;
    return false;
}

static void Corner4(DependencyObject const& at, PCWSTR name)
{
    for (int i = 0, n = Media::VisualTreeHelper::GetChildrenCount(at); i < n; i++)
    {
        auto k = Media::VisualTreeHelper::GetChild(at, i);
        auto f = k.try_as<FrameworkElement>();
        if (!f) continue;
        if (f.Name() != name) { Corner4(k, name); continue; }
        if (auto b = k.try_as<wuxc::Border>()) b.CornerRadius({ 4, 4, 4, 4 });
        else if (auto c = k.try_as<wuxc::ContentPresenter>()) c.CornerRadius({ 4, 4, 4, 4 });
    }
}

// rows and links in the network flyout went from edge to edge. 6 on both sides, whats inside stays where it was
static void Network(FrameworkElement const& e)
{
    if (auto i = e.try_as<wuxc::ListViewItem>())
    {
        bool in = Spaced(i);
        i.Margin(in ? Thickness{ 2, 0, 2, 0 } : Thickness{ 6, 2, 6, 2 });
        i.Padding(in ? Thickness{ 14, 8, 14, 4 } : Thickness{ 10, 8, 10, 4 });
        i.CornerRadius({ 4, 4, 4, 4 });
        if (Media::VisualTreeHelper::GetChildrenCount(i))
            if (auto p = Media::VisualTreeHelper::GetChild(i, 0).try_as<wuxc::Primitives::ListViewItemPresenter>())
                if (p.SelectionIndicatorVisualEnabled()) p.SelectionIndicatorVisualEnabled(false);
        return;
    }
    auto name = e.Name();
    if (auto l = e.try_as<wuxc::HyperlinkButton>(); l && name == L"SettingsLink")
    {
        l.Margin({ 6, 5, 6, 12 });
        l.Padding({ 10, 6, 10, 7 });
        Corner4(l, L"ContentPresenter");
        return;
    }
    // the connected one at the top has no name, its the only button that is an item of a list
    if (auto b = e.try_as<wuxc::Button>(); b && name.empty())
    {
        DependencyObject up = b;
        for (int i = 0; i < 3 && up; i++) up = Media::VisualTreeHelper::GetParent(up);
        if (!up || !up.try_as<wuxc::ItemsPresenter>()) return;
        b.Margin({ 6, 0, 6, 0 });
        Corner4(b, L"Border");
    }
    else if (name == L"ContentPresenter")
    {
        auto border = Media::VisualTreeHelper::GetParent(e).try_as<wuxc::Border>();
        DependencyObject up = border;
        for (int i = 0; i < 2 && up; i++) up = Media::VisualTreeHelper::GetParent(up);
        auto b = up ? up.try_as<wuxc::Button>() : nullptr;
        if (border && border.Name() == L"Border" && b && b.Margin().Left == 6) e.Margin({ -6, 4, 0, -4 });
    }
}

// the pill at the selected device. xaml has one but forgets it every now and then, this ones ours
static void Pill(wuxc::ListViewItem const& item)
{
    namespace wuh = Windows::UI::Xaml::Hosting;
    if (!Media::VisualTreeHelper::GetChildrenCount(item)) return;
    auto p = Media::VisualTreeHelper::GetChild(item, 0).try_as<wuxc::Primitives::ListViewItemPresenter>();
    if (!p) return;
    auto color = p.SelectionIndicatorBrush().try_as<Media::SolidColorBrush>();
    if (!color) return;
    if (p.SelectionIndicatorVisualEnabled()) p.SelectionIndicatorVisualEnabled(false);

    auto pill = wuh::ElementCompositionPreview::GetElementChildVisual(item).try_as<Windows::UI::Composition::ShapeVisual>();
    if (!pill)
    {
        auto c = wuh::ElementCompositionPreview::GetElementVisual(item).Compositor();
        auto round = c.CreateRoundedRectangleGeometry();
        round.Size({ 3, 16 });
        round.CornerRadius({ 1.5f, 1.5f });
        auto shape = c.CreateSpriteShape(round);
        shape.FillBrush(c.CreateColorBrush(color.Color()));
        pill = c.CreateShapeVisual();
        pill.Size({ 3, 16 });
        pill.Shapes().Append(shape);
        pill.CenterPoint({ 1.5f, 8, 0 });
        pill.IsVisible(item.IsSelected());
        wuh::ElementCompositionPreview::SetElementChildVisual(item, pill);
        item.RegisterPropertyChangedCallback(wuxc::Primitives::SelectorItem::IsSelectedProperty(), [pill](DependencyObject const& who, auto&&)
        {
            bool on = who.as<wuxc::ListViewItem>().IsSelected();
            pill.IsVisible(on);
            if (!on) return;
            auto grow = pill.Compositor().CreateScalarKeyFrameAnimation();
            grow.InsertKeyFrame(0, 0);
            grow.InsertKeyFrame(1, 1, pill.Compositor().CreateCubicBezierEasingFunction({ 0, 0 }, { 0, 1 }));
            grow.Duration(std::chrono::milliseconds(167));
            pill.StartAnimation(L"Scale.Y", grow);
        });
    }
    pill.Offset({ Spaced(item) ? 4.f : 0.f, (float)(item.Height() - 16) / 2, 0 });
}

static int DayOf(Windows::Foundation::DateTime const& t)
{
    FILETIME f = winrt::clock::to_FILETIME(t);
    SYSTEMTIME u, l;
    if (!FileTimeToSystemTime(&f, &u) || !SystemTimeToTzSpecificLocalTime(nullptr, &u, &l)) return 0;
    return l.wYear * 10000 + l.wMonth * 100 + l.wDay;
}

static void Number(wuxc::CalendarViewDayItem const& item, bool on)
{
    for (int i = 0, n = Media::VisualTreeHelper::GetChildrenCount(item); i < n; i++)
        if (auto t = Media::VisualTreeHelper::GetChild(item, i).try_as<wuxc::TextBlock>()) t.Opacity(on ? 1 : 0);
    // this is what makes it look at the item again
    if (on) item.ClearValue(wuxc::Control::ForegroundProperty());
    else item.Foreground(Media::SolidColorBrush({ 0, 0, 0, 0 }));
}

// xaml only knows square days here, the round ones are ours. a full circle for today and a ring for the picked one
static void Day(wuxc::CalendarView const& c, wuxc::CalendarViewDayItem const& item)
{
    int day = DayOf(item.Date()), want = 0;
    if (day == DayOf(winrt::clock::now())) want = 1;
    else for (auto const& d : c.SelectedDates()) if (DayOf(d) == day) want = 2;

    if (want) item.ApplyTemplate();
    wuxc::Grid root{ nullptr };
    for (int i = 0, n = Media::VisualTreeHelper::GetChildrenCount(item); i < n && !root; i++) root = Media::VisualTreeHelper::GetChild(item, i).try_as<wuxc::Grid>();
    if (!root)
    {
        if (!want) return;
        // this one has nothing inside, so it gets something
        static thread_local wuxc::ControlTemplate empty{ nullptr };
        if (!empty) empty = Markup::XamlReader::Load(LR"(<ControlTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" TargetType="CalendarViewDayItem"><Grid /></ControlTemplate>)").as<wuxc::ControlTemplate>();
        if (item.Template() != empty) item.Template(empty);
        item.ApplyTemplate();
        for (int i = 0, n = Media::VisualTreeHelper::GetChildrenCount(item); i < n; i++)
        {
            auto k = Media::VisualTreeHelper::GetChild(item, i);
            if (!root) root = k.try_as<wuxc::Grid>();
        }
    }
    if (!root)
    {
        SetTimer(t_view.hwnd, Again, 15, nullptr);
        return;
    }
    auto name = L"Startify" + std::to_wstring(want ? day * 10 + want : 0);
    for (uint32_t i = root.Children().Size(); i-- > 0;)
    {
        auto e = root.Children().GetAt(i).try_as<FrameworkElement>();
        if (!e || !std::wstring_view(e.Name()).starts_with(L"Startify")) continue;
        if (e.Name() == name)
        {
            if (want && !e.ActualWidth()) item.UpdateLayout();
            return;
        }
        root.Children().RemoveAt(i);
        Number(item, true);
    }
    if (!want) return;

    bool light = c.ActualTheme() == ElementTheme::Light;
    Media::SolidColorBrush accent(Windows::UI::ViewManagement::UISettings().GetColorValue(light ? Windows::UI::ViewManagement::UIColorType::AccentDark1 : Windows::UI::ViewManagement::UIColorType::AccentLight2));
    wuxc::Grid badge;
    badge.Name(name);
    badge.IsHitTestVisible(false);
    Shapes::Ellipse circle;
    circle.Width(34);
    circle.Height(34);
    badge.Children().Append(circle);
    if (want == 2)
    {
        circle.Stroke(accent);
        circle.StrokeThickness(1);
    }
    else
    {
        circle.Fill(accent);
        // its own number would end up under or over the circle, depends on the windows
        wuxc::TextBlock number;
        number.Text(std::to_wstring(day % 100));
        number.FontFamily(c.DayItemFontFamily());
        number.FontSize(c.DayItemFontSize());
        number.Foreground(Media::SolidColorBrush(light ? Windows::UI::Colors::White() : Windows::UI::Colors::Black()));
        number.HorizontalAlignment(HorizontalAlignment::Center);
        number.VerticalAlignment(VerticalAlignment::Center);
        number.Margin({ 0, 0, 0, 2 });
        badge.Children().Append(number);
        Number(item, false);
    }
    root.Children().Append(badge);
    // with a fresh template it would sit there with no size
    item.InvalidateMeasure();
    root.InvalidateMeasure();
    // stays inside of what the day gives it, more gets cut off
    root.Width(34);
    root.Height(34);
    root.HorizontalAlignment(HorizontalAlignment::Center);
    root.VerticalAlignment(VerticalAlignment::Center);
    SetTimer(t_view.hwnd, Again, 30, nullptr);
}

static void Days(wuxc::CalendarView const& c, DependencyObject const& at)
{
    for (int i = 0, n = Media::VisualTreeHelper::GetChildrenCount(at); i < n; i++)
    {
        auto k = Media::VisualTreeHelper::GetChild(at, i);
        if (auto d = k.try_as<wuxc::CalendarViewDayItem>()) Day(c, d);
        else Days(c, k);
    }
}

// the small full triangles w11 has there
static void Arrows(DependencyObject const& at)
{
    for (int i = 0, n = Media::VisualTreeHelper::GetChildrenCount(at); i < n; i++)
    {
        auto c = Media::VisualTreeHelper::GetChild(at, i);
        if (auto b = c.try_as<wuxc::Button>())
        {
            bool up = b.Name() == L"PreviousButton";
            if (b.Name() == L"HeaderButton") b.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
            if (!up && b.Name() != L"NextButton") continue;
            if (b.FontSize() == 8 && b.Tag()) continue;
            b.FontFamily(Media::FontFamily(L"Segoe Fluent Icons"));
            b.FontSize(8);
            b.Content(box_value(up ? L"\xEDDB" : L"\xEDDC"));
            b.Tag(box_value(true));
        }
        else if (auto t = c.try_as<wuxc::TextBlock>())
        {
            if (std::wstring_view(t.Name()).starts_with(L"WeekDay")) t.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
        }
        else if (!c.try_as<wuxc::ScrollViewer>()) Arrows(c);
    }
}

// no focus frame until someone really uses the keyboard
static void Quiet(wuxc::Control const& c)
{
    if (t_view.keys || !c.UseSystemFocusVisuals()) return;
    c.UseSystemFocusVisuals(false);
    if (auto page = t_view.page.get()) page.PreviewKeyDown([w = make_weak(c)](auto&&, Input::KeyRoutedEventArgs const& a)
    {
        if (a.Key() != Windows::System::VirtualKey::Tab) return;
        t_view.keys = true;
        if (auto c = w.get()) c.UseSystemFocusVisuals(true);
    });
}

static void Calendar(wuxc::CalendarView const& c)
{
    if (t_view.calendar.get() != c)
    {
        t_view.calendar = make_weak(c);
        // no new style on it, whatever that touches it starts over in 1926
        Media::SolidColorBrush none({ 0, 0, 0, 0 });
        c.CalendarItemBorderBrush(none);
        c.CalendarItemBorderThickness({});
        c.HoverBorderBrush(none);
        c.PressedBorderBrush(none);
        c.SelectedBorderBrush(none);
        c.SelectedHoverBorderBrush(none);
        c.SelectedPressedBorderBrush(none);
        c.IsTodayHighlighted(false);
        c.Background(none);
        c.BorderThickness({});
        // has to fit with the gap, otherwise the whole thing scrolls
        c.Margin({ 6, 1, 6, 0 });
        c.CalendarViewDayItemChanging([](auto const& c, wuxc::CalendarViewDayItemChangingEventArgs const& a)
        {
            try { if (!a.InRecycleQueue()) Day(c, a.Item()); }
            catch (...) { Log(L"day: " + std::wstring(to_message())); }
        });
        c.SelectedDatesChanged([](auto const& c, auto&&)
        {
            try { Days(c, c); }
            catch (...) { Log(L"day: " + std::wstring(to_message())); }
        });
        Log(L"calendar ok");
    }
    Arrows(c);
    Days(c, c);
}

static void Font(FrameworkElement const& e)
{
    auto swap = [](auto const& t)
    {
        auto f = t.FontFamily();
        if (!f) return;
        if (f.Source() == L"Segoe UI") t.FontFamily(Media::FontFamily(L"Segoe UI Variable Text"));
        else if (f.Source() == L"Segoe MDL2 Assets") t.FontFamily(Media::FontFamily(L"Segoe Fluent Icons"));
    };
    if (auto t = e.try_as<wuxc::TextBlock>()) swap(t);
    else if (auto i = e.try_as<wuxc::FontIcon>()) swap(i);
}

// the number over the slider. square, and it likes to stay there after you let go
static void Tip(wuxc::Slider const& s)
{
    auto look = [](auto&& self, DependencyObject const& at) -> FrameworkElement
    {
        for (int i = 0, n = Media::VisualTreeHelper::GetChildrenCount(at); i < n; i++)
        {
            auto c = Media::VisualTreeHelper::GetChild(at, i);
            if (auto e = c.try_as<FrameworkElement>(); e && e.Name() == L"HorizontalThumb") return e;
            if (auto deep = self(self, c)) return deep;
        }
        return nullptr;
    };
    auto thumb = look(look, s);
    auto tip = thumb ? wuxc::ToolTipService::GetToolTip(thumb).try_as<wuxc::ToolTip>() : nullptr;
    if (!tip || tip.Tag()) return;
    tip.Tag(box_value(L"Startify"));
    bool winui = Use(tip, L"DefaultToolTipStyle");
    tip.CornerRadius({ 4, 4, 4, 4 });
    tip.Opened([winui, s = make_weak(s), thumb = make_weak(thumb), t = make_weak(tip)](auto&&, auto&&)
    {
        // the stock template doesnt look at the corners of the tooltip, its insides have their own
        if (auto tip = t.get(); tip && !winui)
        {
            static thread_local bool told;
            std::wstring seen;
            auto round = [&seen](auto&& self, DependencyObject const& at) -> void
            {
                CornerRadius r{ 4, 4, 4, 4 };
                seen += L" " + std::wstring(get_class_name(at));
                if (auto p = at.try_as<wuxc::ContentPresenter>()) p.CornerRadius(r);
                else if (auto b = at.try_as<wuxc::Border>()) b.CornerRadius(r);
                else if (auto g = at.try_as<wuxc::Grid>()) g.CornerRadius(r);
                for (int i = 0, n = Media::VisualTreeHelper::GetChildrenCount(at); i < n; i++) self(self, Media::VisualTreeHelper::GetChild(at, i));
            };
            try { round(round, tip); }
            catch (...) { Log(L"tooltip: " + std::wstring(to_message())); }
            if (!std::exchange(told, true)) Log(L"tooltip is" + seen);
        }
        static thread_local DispatcherTimer timer{ nullptr };
        if (timer) timer.Stop();
        timer = DispatcherTimer();
        timer.Interval(std::chrono::milliseconds(100));
        timer.Tick([s, thumb, t, idle = 0, last = -1.0](auto&& me, auto&&) mutable
        {
            auto stop = [&] { me.template as<DispatcherTimer>().Stop(); };
            try
            {
                auto slider = s.get();
                auto on = thumb.get();
                auto tip = t.get();
                if (!slider || !on || !tip || !tip.IsOpen()) { stop(); return; }
                auto held = slider.PointerCaptures();
                auto w = Windows::UI::Core::CoreWindow::GetForCurrentThread();
                auto p = w.PointerPosition();
                auto b = w.Bounds();
                auto r = on.TransformToVisual(nullptr).TransformBounds({ 0, 0, (float)on.ActualWidth(), (float)on.ActualHeight() });
                float x = p.X - b.X - r.X, y = p.Y - b.Y - r.Y;
                bool busy = (held && held.Size()) || slider.Value() != last || (x >= 0 && y >= 0 && x <= r.Width && y <= r.Height);
                last = slider.Value();
                idle = busy ? 0 : idle + 1;
                if (idle < 4) return;
                tip.IsOpen(false);
                stop();
            }
            catch (...) { stop(); }
        });
        timer.Start();
    });
}

// the old page keeps the colors it was made with, even when windows goes light in the meantime
static Media::Brush Shade(FrameworkElement const& e, Media::Brush const& b)
{
    auto a = b.try_as<Media::AcrylicBrush>();
    bool light = e.ActualTheme() == ElementTheme::Light;
    if (!a || (a.TintColor().G > 0x7f) == light) return b;
    Media::AcrylicBrush n;
    n.BackgroundSource(a.BackgroundSource());
    n.TintColor(light ? Windows::UI::Color{ 255, 0xf3, 0xf3, 0xf3 } : Windows::UI::Color{ 255, 0x20, 0x20, 0x20 });
    n.FallbackColor(light ? Windows::UI::Color{ 255, 0xee, 0xee, 0xee } : Windows::UI::Color{ 255, 0x20, 0x20, 0x20 });
    n.TintOpacity(0);
    n.TintLuminosityOpacity(light ? 0.9 : 0.96);
    return n;
}

// the action center. everything is in there, only the backgrounds stay hidden without its old switches
static bool Center(FrameworkElement const& e)
{
    bool docked = On(4);
    auto name = e.Name();
    std::wstring_view n = name;
    if (n.ends_with(L"BackgroundBorder"))
    {
        // hidden, and the one behind the notifications fades out and never comes back. one of our own goes behind all of it
        auto part = e.Parent().try_as<FrameworkElement>();
        auto g = part ? part.Parent().try_as<wuxc::Grid>() : nullptr;
        if (!g || name != L"NotificationCenterBackgroundBorder") return true;
        auto ours = g.Children().GetAt(0).as<FrameworkElement>();
        if (ours.Name() == L"Startify")
        {
            auto p = ours.as<wuxc::Grid>();
            auto now = Shade(e, p.Background());
            if (now == p.Background()) return true;
            p.Background(now);
            Log(L"other theme");
            Brush(now);
            return true;
        }
        Media::Brush back = e.as<wuxc::Border>().Background();
        Brush(back);
        for (auto const& k : g.Children())
            if (auto p = k.try_as<wuxc::Grid>(); p && p.Name() == L"ActionCenterBackground" && p.Background()) back = p.Background();
        wuxc::Grid b;
        b.Name(L"Startify");
        b.Background(Shade(e, back));
        if (!docked) b.CornerRadius({ 12, 12, 12, 12 });
        b.BorderThickness(docked ? Thickness{ 1, 0, 0, 0 } : Thickness{ 1, 1, 1, 1 });
        b.BorderBrush(Media::SolidColorBrush({ 0x28, 0x80, 0x80, 0x80 }));
        if (!docked) b.Margin({ 4, 12, 12, 12 });
        wuxc::Grid::SetRowSpan(b, 9);
        wuxc::Grid::SetColumnSpan(b, 9);
        g.Children().InsertAt(0, b);
        Brush(back);
        return true;
    }
    // 380 is what the tiles need, the window has 396
    if (name == L"NotificationCenterGrid") e.Margin(docked ? Thickness{ 8, 0, 8, 0 } : Thickness{ 4, 12, 12, 0 });
    else if (name == L"ControlCenterGrid") e.Margin(docked ? Thickness{ 8, 0, 8, 0 } : Thickness{ 4, 0, 12, 12 });
    // in line with the tiles
    else if (name == L"ExpandCollapseClearAllRegion" && docked) e.Margin({ 8, 0, 8, 0 });
    else if (name == L"ControlCenterView" && get_class_name(e) == L"ActionCenter.ControlCenterViewHost") e.Margin(docked ? Thickness{ 1, 0, -1, 13 } : Thickness{ 1, 0, -1, 5 });
    // a lighter square behind the tiles
    else if (name == L"L1Grid") e.as<wuxc::Panel>().Background(nullptr);
    else if (name == L"ScrollWrapperBorder") e.as<wuxc::Border>().Background(nullptr);
    // had its own space at the bottom, but only when expanded
    else if (name == L"GroupsGridView") e.Margin({});
    else if (name == L"NotificationCenterView")
    {
        // waits for an animation nobody starts anymore. setting the same thing twice does nothing
        e.Opacity(0.99);
        e.Opacity(1);
        e.Translation({ 0, 0, 1 });
        e.Translation({});
    }
    // "+1 more" wants to be in the fifth row of a grid without any
    else if (name == L"SeeMoreLessViewInstance")
    {
        if (auto g = e.Parent().try_as<wuxc::Grid>())
            while (g.RowDefinitions().Size() < 5)
            {
                wuxc::RowDefinition d;
                d.Height({ 1, GridUnitType::Auto });
                g.RowDefinitions().Append(d);
            }
        e.Margin({ -8, 6, 0, -8 });
    }
    // same gap as the tiles have
    else if (name == L"MainListView") e.Margin({ -12, 0, -12, 0 });
    else if (name == L"StandardHeroContainer")
    {
        e.Margin({ 4, 0, 4, 2 });
        e.as<wuxc::Grid>().CornerRadius({ 0, 0, 4, 4 });
    }
    return false;
}

// true when theres nothing for us further inside
static bool Dress(FrameworkElement const& e)
{
    if (t_view.kind == 4) return Center(e);
    auto name = e.Name();
    // the clock itself stays how it was
    if (t_view.kind != 2) Font(e);
    if (name == L"MainStackPanel" || name == L"TopScrollViewer" || name == L"NetworkFlyoutGrid") Round(e);

    if (auto s = e.try_as<wuxc::Slider>())
    {
        Use(s, L"DefaultSliderStyle");
        Quiet(s);
        Tip(s);
        return true;
    }
    if (name == L"ListHeaderToggleButton")
    {
        Header(e);
        return false;
    }
    if (name == L"SpeakerList")
    {
        auto list = e.as<wuxc::ListView>();
        list.Margin({ 6, 0, 6, 0 });
        auto had = list.ItemContainerStyle();
        if (auto s = Find(L"DefaultListViewItemStyle"); s && had && had != s && had.TargetType().Name == L"Windows.UI.Xaml.Controls.ListViewItem") list.ItemContainerStyle(s);
        return false;
    }
    if (auto c = e.try_as<wuxc::CalendarView>())
    {
        Calendar(c);
        return true;
    }
    if (name == L"DefaultClock") e.Margin({ 24, 10, 24, 8 });
    if (name == L"Date" && t_view.kind == 2) Quiet(e.as<wuxc::Control>());
    if (t_view.kind == 2 && (name == L"Time" || name == L"TimeMeridian")) e.as<wuxc::TextBlock>().FontWeight(Windows::UI::Text::FontWeights::SemiBold());
    if (t_view.kind == 3) Network(e);
    if (t_view.kind == 1)
    {
        // 44 for each is counted in, so the gap comes out of that
        if (auto i = e.try_as<wuxc::ListViewItem>())
        {
            i.MinHeight(0);
            bool in = Spaced(i);
            i.Height(in ? 44 : 40);
            i.Padding({ in ? 16. : 12., 0, 12, 0 });
            i.Margin(in ? Thickness{ -4, 0, -4, 0 } : Thickness{ 0, 2, 0, 2 });
            i.CornerRadius({ 4, 4, 4, 4 });
            Pill(i);
        }
        if (name == L"MuteToggle" || name == L"MuteToggleGridMargin")
        {
            e.MinHeight(0);
            e.Height(40);
            e.Margin({});
        }
        if (name == L"MutedGlyph" || name == L"UnmutedGlyph" || name == L"UnmutedGlyphBars")
        {
            e.as<wuxc::TextBlock>().FontSize(16);
            e.as<wuxc::TextBlock>().LineHeight(0);
            e.Margin({});
            e.HorizontalAlignment(HorizontalAlignment::Left);
            e.VerticalAlignment(VerticalAlignment::Center);
            DependencyObject row = e;
            while (row && !row.try_as<wuxc::CheckBox>()) row = Media::VisualTreeHelper::GetParent(row);
            if (row) Middle(row.as<FrameworkElement>(), e);
            // the muted one has no size until you mute it
            if (row && !e.Tag())
            {
                e.Tag(box_value(L"Startify"));
                e.SizeChanged([r = make_weak(row.as<FrameworkElement>())](auto&& who, auto&&)
                {
                    try { if (auto in = r.get()) Middle(in, who.template as<FrameworkElement>()); }
                    catch (...) {}
                });
            }
        }
        // there for the media controls, without them its just a line at the top
        if (name == L"ScrollBarSeparator")
            if (auto p = e.Parent().try_as<wuxc::StackPanel>())
                for (auto const& k : p.Children())
                    if (auto f = k.try_as<FrameworkElement>(); f && f.Name() == L"TransportControls") e.Height(f.ActualHeight() > 0 ? 1 : 0);
    }
    if (name == L"VolumeControlGrid") VolumeRow(e.as<wuxc::Grid>());
    return false;
}

static void Walk(DependencyObject const& at)
{
    if (auto e = at.try_as<FrameworkElement>())
    {
        try { if (Dress(e)) return; }
        catch (...) { Log(L"dress " + std::wstring(e.Name()) + L": " + std::wstring(to_message())); }
    }
    for (int i = 0, n = Media::VisualTreeHelper::GetChildrenCount(at); i < n; i++) Walk(Media::VisualTreeHelper::GetChild(at, i));
}

static void Cloak(HWND h, BOOL on)
{
    DwmSetWindowAttribute(h, DWMWA_CLOAK, &on, sizeof(on));
    t_view.hidden = on;
}

static std::wstring Cloaked(HWND h)
{
    DWORD c = 0;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &c, sizeof(c));
    return L", cloaked " + std::to_wstring(c);
}

static void DressAll();
static void Move(bool in);
static void Park();
static bool CanLeave(), Leaving();

static LRESULT CALLBACK Float(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR)
{
    if (msg == WM_TIMER && w == Again)
    {
        static thread_local int tries;
        KillTimer(h, w);
        if (++tries > 200) return 0;
        try { DressAll(); }
        catch (...) {}
        return 0;
    }
    if (msg == WM_TIMER && (w == Ready || w == Late))
    {
        KillTimer(h, w);
        RECT r{};
        GetWindowRect(h, &r);
        if (t_view.hidden && (w == Late || r.right - r.left > 50))
        {
            try { DressAll(); Park(); }
            catch (...) { Log(L"slide: " + std::wstring(to_message())); }
            SetTimer(h, Show, 16, nullptr);
            Log(L"parked" + Cloaked(h));
        }
        return 0;
    }
    if (msg == WM_TIMER && w == Show)
    {
        KillTimer(h, w);
        if (!t_view.hidden) return 0;
        KillTimer(h, Ready);
        KillTimer(h, Late);
        Cloak(h, FALSE);
        try { Move(true); }
        catch (...) { Log(L"slide: " + std::wstring(to_message())); }
        Log(L"shown");
        return 0;
    }
    if (msg == SLIDE_HAS) return CanLeave() || Leaving() ? SLIDE_YES : 0;
    // explorer wants to hide it
    if (msg == SLIDE_ASK)
    {
        bool can = CanLeave();
        Log(can ? L"slide, out" : L"slide, not now");
        if (!can) return 0;
        PostMessageW(h, SLIDE_GO, 0, 0);
        return SLIDE_YES;
    }
    if (msg == SLIDE_GO)
    {
        try { Move(false); }
        catch (...) { Log(L"slide: " + std::wstring(to_message())); }
        return 0;
    }
    static thread_local bool closing;
    if (msg == WM_CLOSE && Leaving() && !closing)
    {
        SetTimer(h, Gone, SLIDE_MS + 60, nullptr);
        return 0;
    }
    if (msg == WM_TIMER && w == Gone)
    {
        KillTimer(h, w);
        // it sends itself another one. and xaml puts everything back when it goes, nobody has to see that
        closing = true;
        Log(L"closed" + Cloaked(h));
        SetWindowPos(h, nullptr, -32000, -32000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return DefSubclassProc(h, WM_CLOSE, 0, 0);
    }
    LRESULT res = DefSubclassProc(h, msg, w, l);
    // some start at 1x1, wait for the real size
    if (msg == WM_WINDOWPOSCHANGED && t_view.hidden && t_view.dressed.get()) SetTimer(h, Ready, 10, nullptr);
    return res;
}

static void DressAll()
{
    t_view.queued = false;
    auto page = t_view.page.get();
    if (page && On(t_view.kind == 4 ? 2 : 1)) Walk(page);
}

static void Later()
{
    if (!t_view.kind || t_view.queued) return;
    auto page = t_view.page.get();
    if (!page) return;
    t_view.queued = true;
    page.Dispatcher().RunAsync(Windows::UI::Core::CoreDispatcherPriority::High, []
    {
        try { DressAll(); }
        catch (...) { Log(L"walk: " + std::wstring(to_message())); }
    });
}

static void Grab()
{
    auto core = Windows::UI::Core::CoreWindow::GetForCurrentThread();
    if (core) core.as<ICoreWindowInterop>()->get_WindowHandle(&t_view.hwnd);
    if (!t_view.hwnd) return;
    SetWindowSubclass(t_view.hwnd, Float, 1, 0);
    DWORD corners = DWMWCP_DONOTROUND, none = DWMWA_COLOR_NONE;
    // xaml does both, the window is bigger than what you see
    DwmSetWindowAttribute(t_view.hwnd, DWMWA_BORDER_COLOR, &none, sizeof(none));
    DwmSetWindowAttribute(t_view.hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
}

// its being made right now on this very thread, nobody has seen it yet
static void Flyout(FrameworkElement const& page);
static void Hide(FrameworkElement const& page, int kind)
{
    t_view.kind = kind;
    t_view.page = make_weak(page);
    Grab();
    if (!t_view.hwnd) return;
    Cloak(t_view.hwnd, TRUE);
    // whatever happens it cant stay like that
    SetTimer(t_view.hwnd, Late, 1000, nullptr);
    Log(L"hidden " + std::to_wstring(kind));
    try { Flyout(page); }
    catch (...) { Log(L"slide: " + std::wstring(to_message())); }
}

static void Setup(FrameworkElement const& page, int kind)
{
    if (auto old = t_view.dressed.get(); old == page) { DressAll(); return; }
    t_view.kind = kind;
    t_view.page = make_weak(page);
    page.Loaded([](auto&&, auto&&) { Later(); });
    if (!On(1)) return;
    if (kind != 2)
    {
        t_view.styles = get_activation_factory<Windows::Foundation::IActivationFactory>(L"Microsoft.UI.Xaml.Controls.XamlControlsResources").ActivateInstance<ResourceDictionary>();
        // winui has its own acrylic under the same names, a flat one. the one thats there stays
        Media::Brush back{ nullptr };
        auto look = [&back](auto&& self, DependencyObject const& at) -> void
        {
            auto e = at.try_as<FrameworkElement>();
            if (e && (e.Name() == L"MainStackPanel" || e.Name() == L"NetworkFlyoutGrid")) back = e.as<wuxc::Panel>().Background();
            for (int i = 0, n = Media::VisualTreeHelper::GetChildrenCount(at); i < n && !back; i++) self(self, Media::VisualTreeHelper::GetChild(at, i));
        };
        look(look, page);
        if (!back) if (auto c = page.try_as<wuxc::UserControl>()) if (auto p = c.Content().try_as<wuxc::Panel>()) back = p.Background();
        if (back)
            for (auto key : { L"SystemControlAcrylicAccentElementBrush", L"SystemControlAcrylicElementBrush" }) page.Resources().Insert(box_value(key), back);
        else Log(L"no background to keep");
        page.Resources().MergedDictionaries().Append(t_view.styles);
        Log(L"styles");
    }
    t_view.dressed = t_view.page;
    DressAll();
    Log(L"dressed");
    if (!t_view.hwnd) Grab();
    HWND h = t_view.hwnd;
    RECT r{};
    if (h)
    {
        GetWindowRect(h, &r);
        wchar_t text[200];
        swprintf_s(text, L"flyout %d: window %d,%d %dx%d, page %.0fx%.0f", kind, r.left, r.top, r.right - r.left, r.bottom - r.top,
            page.ActualWidth(), page.ActualHeight());
        Log(text);
    }
    else Log(L"flyout without a window");
}

// ---- sliding in and out. the new action center does that by itself, the old one left it to a shell thats gone
// and the w10 flyouts leave it to dwm, which still has the old animation.
// windows says when it should go, waits up to 2 seconds and wants to hear when its done

struct Slide
{
    weak_ref<FrameworkElement> what;
    void* shell = nullptr;
    bool leaving = false, out = false, asked = false;
    int turn = 0;
};
static thread_local Slide t_slide;

static bool CanLeave() { return t_view.kind && t_view.kind != 4 && !t_view.hidden && !t_slide.out && t_slide.what.get(); }
static bool Leaving() { return t_view.kind && t_view.kind != 4 && t_slide.out && !t_view.hidden; }

// the flyouts come out of the taskbar, wherever it is
static Windows::Foundation::Numerics::float3 Outside(FrameworkElement const& e)
{
    if (t_view.kind == 4) return { (float)(std::max)(e.ActualWidth(), 396.0), 0, 0 };
    float w = (float)e.ActualWidth(), h = (float)e.ActualHeight();
    MONITORINFO m{ sizeof(m) };
    if (GetMonitorInfoW(MonitorFromWindow(t_view.hwnd, MONITOR_DEFAULTTONEAREST), &m))
    {
        if (m.rcWork.top > m.rcMonitor.top) return { 0, -h, 0 };
        if (m.rcWork.left > m.rcMonitor.left) return { -w, 0, 0 };
        if (m.rcWork.right < m.rcMonitor.right) return { w, 0, 0 };
    }
    return { 0, h, 0 };
}

// out of the screen, without an animation
static void Park()
{
    auto e = t_slide.what.get();
    if (!e || !t_slide.out) return;
    e.UpdateLayout();
    Windows::UI::Xaml::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(e, true);
    Windows::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(e).Properties().InsertVector3(L"Translation", Outside(e));
}

static void Move(bool in)
{
    auto e = t_slide.what.get();
    if (!e || t_slide.out == !in) return;
    t_slide.out = !in;
    t_slide.leaving = !in;
    t_slide.asked = !in;
    int mine = ++t_slide.turn;
    auto done = [mine]
    {
        if (mine != t_slide.turn || !t_slide.leaving) return;
        t_slide.leaving = false;
        if (!t_slide.shell) return;
        HRESULT hr = (*(HRESULT(STDMETHODCALLTYPE***)(void*))t_slide.shell)[0xf8 / 8](t_slide.shell);
        if (FAILED(hr)) Log(L"slide, windows didnt like that");
    };
    Windows::UI::ViewManagement::UISettings settings;
    namespace wuh = Windows::UI::Xaml::Hosting;
    wuh::ElementCompositionPreview::SetIsTranslationEnabled(e, true);
    auto v = wuh::ElementCompositionPreview::GetElementVisual(e);
    auto c = v.Compositor();
    auto away = Outside(e);
    if (!settings.AnimationsEnabled())
    {
        v.Properties().InsertVector3(L"Translation", in ? Windows::Foundation::Numerics::float3{} : away);
        done();
        return;
    }
    auto a = c.CreateVector3KeyFrameAnimation();
    a.InsertKeyFrame(0, in ? away : Windows::Foundation::Numerics::float3{});
    a.InsertKeyFrame(1, in ? Windows::Foundation::Numerics::float3{} : away, in ? c.CreateCubicBezierEasingFunction({ 0, 0 }, { 0, 1 }) : c.CreateCubicBezierEasingFunction({ 0.7f, 0 }, { 1, 0.5f }));
    a.Duration(std::chrono::milliseconds(in ? 250 : 170));
    auto batch = c.CreateScopedBatch(Windows::UI::Composition::CompositionBatchTypes::Animation);
    v.Properties().StartAnimation(L"Translation", a);
    batch.End();
    batch.Completed([done](auto&&, auto&&) { done(); });
}

// windows calls this when the panel should go. it only has the one method that matters
struct GoAway : ::IUnknown
{
    std::atomic<ULONG> refs = 1;
    Windows::UI::Core::CoreDispatcher to{ nullptr };
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) noexcept override
    {
        // its own id is made out of names that arent public, so its whatever isnt a known other thing
        *out = nullptr;
        winrt::guid want = id;
        if (want == guid_of<::IMarshal>() || want == guid_of<Windows::Foundation::IInspectable>() || want == guid_of<impl::IWeakReferenceSource>()) return E_NOINTERFACE;
        *out = this;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() noexcept override { auto n = --refs; if (!n) delete this; return n; }
    virtual HRESULT STDMETHODCALLTYPE Invoke(void*, void*) noexcept
    {
        Log(L"slide, asked to go");
        try
        {
            if (to.HasThreadAccess()) Move(false);
            else to.RunAsync(Windows::UI::Core::CoreDispatcherPriority::High, [] { Move(false); });
        }
        catch (...) { Log(L"slide: " + std::wstring(to_message())); }
        return S_OK;
    }
};

// windows hides the flyouts at once and only then asks them to close. our dll in explorer holds the hiding back for a moment
// when we say so, and we hold the closing
static void Flyout(FrameworkElement const& page)
{
    t_slide = {};
    t_slide.what = make_weak(page);
    t_slide.out = true;
    // way out from the very first frame. windows doesnt care that we want the window cloaked and shows it half done
    Windows::UI::Xaml::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(page, true);
    Windows::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(page).Properties().InsertVector3(L"Translation", { 0, 5000, 0 });
    BOOL off = TRUE;
    DwmSetWindowAttribute(t_view.hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off));
}

static bool Inside(void* p, HMODULE m)
{
    HMODULE in{};
    return p && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)p, &in) && in == m;
}

static bool Readable(void* p)
{
    MEMORY_BASIC_INFORMATION i{};
    return p && !((ULONG_PTR)p & 7) && VirtualQuery(p, &i, sizeof(i)) && i.State == MEM_COMMIT && !(i.Protect & (PAGE_NOACCESS | PAGE_GUARD));
}

// what is it, if its anything at all
static bool NameOf(void* o, wchar_t* name, size_t size)
{
    void* i = nullptr;
    HSTRING s = nullptr;
    __try
    {
        static const GUID inspectable = { 0xaf86e2e0, 0xb12d, 0x4c6a, { 0x9c, 0x5a, 0xd7, 0xaa, 0x65, 0x10, 0x1e, 0x90 } };
        if (FAILED(((::IUnknown*)o)->QueryInterface(inspectable, &i)) || !i) return false;
        ((::IInspectable*)i)->GetRuntimeClassName(&s);
        ((::IInspectable*)i)->Release();
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (!s) return false;
    wcsncpy_s(name, size, WindowsGetStringRawBuffer(s, nullptr), _TRUNCATE);
    WindowsDeleteString(s);
    return true;
}

// the page keeps something called CorePage and that one knows the shell
static void Slides(FrameworkElement const& page)
{
    if (t_slide.what.get()) return;
    HMODULE dll = GetModuleHandleW(L"Windows.UI.ActionCenter.dll");
    auto base = (void**)get_abi(page.as<Windows::Foundation::IUnknown>());
    std::wstring names;
    if (!dll || !Inside(*base, dll)) { Log(L"slide, odd page"); return; }
    // what we get points somewhere into the page, not always at its start
    for (int i = 0x20 / 8; i < 0x400 / 8 && Readable(base + i); i++)
    {
        auto o = (void**)base[i];
        if (!Readable(o) || !Readable(o + 1) || !Inside(o[0], dll) || !Inside(o[1], dll)) continue;
        wchar_t name[100];
        if (!NameOf(o, name, 100)) continue;
        names += L" " + std::to_wstring(i * 8) + L" " + name;
        if (wcscmp(name, L"ActionCenter.CorePage")) continue;
        void* adapter = o + 1;
        t_slide.shell = (*(void*(STDMETHODCALLTYPE***)(void*))adapter)[0x58 / 8](adapter);
        break;
    }
    if (!t_slide.shell) { Log(L"slide, no shell," + names); return; }
    t_slide.what = make_weak(page);
    // starts outside
    Windows::UI::Xaml::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(page, true);
    Windows::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(page).Properties().InsertVector3(L"Translation", { 396, 0, 0 });
    t_slide.out = true;
    auto go = new GoAway;
    go->to = page.Dispatcher();
    INT64 token = 0;
    HRESULT hr = (*(HRESULT(STDMETHODCALLTYPE***)(void*, void*, INT64*))t_slide.shell)[0x150 / 8](t_slide.shell, go, &token);
    go->Release();
    wchar_t text[60];
    swprintf_s(text, L"slide 0x%08x", (unsigned)hr);
    Log(text);
    auto window = winrt::Windows::UI::Xaml::Window::Current();
    window.VisibilityChanged([](auto&&, auto&& e)
    {
        Log(e.Visible() ? L"slide, in" : L"slide, gone");
        try { Move(e.Visible()); }
        catch (...) { Log(L"slide: " + std::wstring(to_message())); }
    });
    window.Activated([](auto&&, auto&& e)
    {
        if (e.WindowActivationState() == Windows::UI::Core::CoreWindowActivationState::Deactivated) return;
        try { Move(true); }
        catch (...) {}
    });
}

// the panel stays around and gets faded again every time it opens
static void Awake()
{
    static thread_local DispatcherTimer timer{ nullptr };
    static thread_local int left;
    auto start = [] { left = 20; timer.Start(); };
    if (!timer)
    {
        timer = DispatcherTimer();
        timer.Interval(std::chrono::milliseconds(50));
        timer.Tick([](auto&&, auto&&)
        {
            if (--left <= 0) timer.Stop();
            try { DressAll(); }
            catch (...) {}
            // never leave it outside when nobody wanted that
            if (left < 18 && t_slide.out && !t_slide.asked) try { Move(true); } catch (...) {}
        });
        auto window = winrt::Windows::UI::Xaml::Window::Current();
        window.VisibilityChanged([start](auto&&, auto&&) { start(); });
        window.Activated([start](auto&&, auto&&) { start(); });
    }
    start();
}

// why it falls over, xaml only says that it did
static void Watch()
{
    static std::atomic<bool> once;
    auto app = Application::Current();
    if (!app || once.exchange(true)) return;
    app.UnhandledException([](auto&&, UnhandledExceptionEventArgs const& e)
    {
        wchar_t hr[20];
        swprintf_s(hr, L"0x%08x ", (unsigned)e.Exception().value);
        Log(L"unhandled " + std::wstring(hr) + std::wstring(e.Message()));
        if (On(2)) e.Handled(true);
    });
}

// what the quick actions need, on a pc nobody loads that anymore
static void Styles()
{
    static thread_local bool once;
    if (std::exchange(once, true) || !On(2)) return;
    auto all = Application::Current().Resources().MergedDictionaries();
    for (auto file : { L"QuickActions/QuickActionStyles.xaml", L"QuickActions/ControlCenter/ControlCenterStyles.xaml", L"QuickActions/QuickActionTemplates.Win11.xaml" })
    {
        try
        {
            ResourceDictionary d;
            d.Source(Windows::Foundation::Uri(L"ms-appx://Windows.UI.ShellCommon/" + std::wstring(file)));
            all.Append(d);
        }
        catch (...) { Log(L"styles, " + std::wstring(file) + L": " + std::wstring(to_message())); }
    }
    // these come from code, it looks for them by class
    try
    {
        auto types = get_activation_factory<Windows::Foundation::IActivationFactory>(L"QuickActions.quickactions_XamlTypeInfo.XamlMetaDataProvider").ActivateInstance<Markup::IXamlMetadataProvider>();
        for (auto name : { L"QuickActions.QuickActionTemplates", L"QuickActions.ControlCenter.ControlCenterTemplates" })
        {
            auto t = types.GetXamlType(name);
            if (!t) { Log(L"styles, no " + std::wstring(name)); continue; }
            try { all.Append(t.ActivateInstance().as<ResourceDictionary>()); }
            catch (...) { Log(L"styles, " + std::wstring(name) + L": " + std::wstring(to_message())); }
        }
    }
    catch (...) { Log(L"styles, templates: " + std::wstring(to_message())); }
    // this one is gone from windows, the code still asks for it
    try
    {
        Application::Current().Resources().Insert(box_value(L"FillAndFooterItemsPanelTemplate"), Markup::XamlReader::Load(
            LR"(<ItemsPanelTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"><StackPanel Orientation="Horizontal" /></ItemsPanelTemplate>)"));
    }
    catch (...) { Log(L"styles, footer: " + std::wstring(to_message())); }
    Log(L"styles for the old action center");
}

struct TypeName { PCWSTR name; int id; };
static void* (__cdecl* g_type)(TypeName const*);

struct Tap : implements<Tap, IObjectWithSite, IVisualTreeServiceCallback2, non_agile>
{
    com_ptr<IXamlDiagnostics> diag;
    com_ptr<IVisualTreeService> tree;

    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* site) noexcept override
    {
        if (!site) return S_OK;
        site->QueryInterface(IID_PPV_ARGS(diag.put()));
        site->QueryInterface(IID_PPV_ARGS(tree.put()));
        if (!diag || !tree) return E_NOINTERFACE;
        Log(L"xaml let us in");
        // from this thread it would wait for itself
        AddRef();
        HANDLE t = CreateThread(nullptr, 0, [](void* p) -> DWORD
        {
            auto me = (Tap*)p;
            HRESULT hr = me->tree->AdviseVisualTreeChange(static_cast<IVisualTreeServiceCallback2*>(me));
            wchar_t text[40];
            swprintf_s(text, L"advise 0x%08x", (unsigned)hr);
            Log(text);
            me->Release();
            return 0;
        }, this, 0, nullptr);
        if (t) CloseHandle(t);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetSite(REFIID, void** out) noexcept override
    {
        *out = nullptr;
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation r, VisualElement e, VisualMutationType type) noexcept override
    {
        try
        {
            if (type != Add) return S_OK;
            std::wstring_view what = e.Type ? e.Type : L"";
            if (what.ends_with(L"Page") || what.starts_with(L"QuickActions.ControlCenter")) Log(L"page " + std::wstring(what));
            if (what.ends_with(L"Page") || what == L"Windows.UI.Xaml.Window") try { Watch(); } catch (...) {}
            // the new one was already open before we got here. windows starts a fresh process by itself
            static const ULONGLONG since = GetTickCount64();
            if (what == L"ActionCenter.NotificationCenterPage" && On(2) && g_type && GetTickCount64() - since < 1500)
            {
                Log(L"too late for the old action center, once more");
                TerminateProcess(GetCurrentProcess(), 0);
            }
            if (what == L"ActionCenter.ActionCenterPage")
            {
                Windows::Foundation::IInspectable o{ nullptr };
                if (SUCCEEDED(diag->GetIInspectableFromHandle(e.Handle, reinterpret_cast<::IInspectable**>(put_abi(o)))) && o)
                {
                    t_view.kind = 4;
                    t_view.page = make_weak(o.as<FrameworkElement>());
                    o.as<FrameworkElement>().ActualThemeChanged([](auto&&, auto&&) { Later(); });
                    o.as<FrameworkElement>().Loaded([](auto&&, auto&&) { Later(); });
                    Later();
                    Awake();
                    try { Slides(t_view.page.get()); }
                    catch (...) { Log(L"slide: " + std::wstring(to_message())); }
                }
            }
            int kind = KindOf(e.Type);
            if (!kind)
            {
                // something new in a flyout we already know, live changes come on its own thread
                Later();
                return S_OK;
            }
            Windows::Foundation::IInspectable o{ nullptr };
            HRESULT hr = diag->GetIInspectableFromHandle(e.Handle, reinterpret_cast<::IInspectable**>(put_abi(o)));
            if (FAILED(hr) || !o) { Log(L"no object for the page, " + std::to_wstring(hr)); return S_OK; }
            auto element = o.try_as<FrameworkElement>();
            if (!element) return S_OK;
            // it may not have a parent yet
            auto go = [kind, w = make_weak(element)]
            {
                auto e = w.get();
                if (!e) return;
                try { Setup(e, kind); }
                catch (...) { Log(L"setup: " + std::wstring(to_message())); }
                // after the layout
                if (t_view.hidden) SetTimer(t_view.hwnd, Ready, 10, nullptr);
            };
            if (element.Dispatcher().HasThreadAccess() && On(1)) Hide(element, kind);
            else Log(L"already open");
            // the first round comes from another thread, only the dispatcher may be touched here
            element.Dispatcher().RunAsync(Windows::UI::Core::CoreDispatcherPriority::High, go);
        }
        catch (...) { Log(L"tree: " + std::wstring(to_message())); }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnElementStateChanged(InstanceHandle, VisualElementState, LPCWSTR) noexcept override { return S_OK; }
};

struct Factory : implements<Factory, IClassFactory, non_agile>
{
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid, void** out) noexcept override
    {
        *out = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        try { return make_self<Tap>()->QueryInterface(iid, out); }
        catch (...) { return to_hresult(); }
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) noexcept override { return S_OK; }
};

#pragma comment(linker, "/export:DllGetClassObject,PRIVATE")
#pragma comment(linker, "/export:DllCanUnloadNow,PRIVATE")

STDAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void** out)
{
    *out = nullptr;
    if (clsid != CLSID_Tap) return CLASS_E_CLASSNOTAVAILABLE;
    try { return make_self<Factory>()->QueryInterface(iid, out); }
    catch (...) { return to_hresult(); }
}

STDAPI DllCanUnloadNow() { return S_FALSE; }

// ---- the action center from 21996
// its all still in Windows.UI.ActionCenter.dll, notifications media and quick actions on one page, windows just makes
// the new one instead. so when it asks for that it gets the old one

static void (NTAPI* g_family)(ULONGLONG*, DWORD*, DWORD*);
// only for the action center. the network flyout has the same tiles on its own thread and falls over without their templates
static thread_local bool t_center;
static void NTAPI Family(ULONGLONG* version, DWORD* family, DWORD* form)
{
    g_family(version, family, form);
    if (family && t_center) *family = 10;
}

static void** Import(BYTE* dll, PCSTR from, PCSTR what)
{
    auto nt = (IMAGE_NT_HEADERS*)(dll + ((IMAGE_DOS_HEADER*)dll)->e_lfanew);
    auto import = (IMAGE_IMPORT_DESCRIPTOR*)(dll + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; import->Name; import++)
    {
        if (_stricmp((char*)dll + import->Name, from)) continue;
        auto names = (IMAGE_THUNK_DATA*)(dll + import->OriginalFirstThunk);
        auto calls = (IMAGE_THUNK_DATA*)(dll + import->FirstThunk);
        for (; names->u1.AddressOfData; names++, calls++)
            if (!IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal) && strstr(((IMAGE_IMPORT_BY_NAME*)(dll + names->u1.AddressOfData))->Name, what)) return (void**)&calls->u1.Function;
    }
    return nullptr;
}

static bool Replace(void** slot, void* with)
{
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    *slot = with;
    VirtualProtect(slot, sizeof(void*), old, &old);
    return true;
}

// it asks for the page by name right before making it, on the thread the page will live on. a good moment for the styles
static void* __cdecl PageType(TypeName const* t)
{
    static const TypeName old{ L"ActionCenter.ActionCenterPage", 0 };
    if (t && t->name && !t_view.kind && On(2) && !wcscmp(t->name, L"ActionCenter.NotificationCenterPage"))
    {
        t_center = true;
        try { Styles(); }
        catch (...) { Log(L"styles: " + std::wstring(to_message())); }
        // the old tiles have their own templates, the quick actions only use them when its not a pc
        static bool once;
        if (auto q = std::exchange(once, true) ? nullptr : (BYTE*)GetModuleHandleW(L"Windows.UI.QuickActions.dll"))
        {
            void** slot = Import(q, "ntdll.dll", "RtlGetDeviceFamilyInfoEnum");
            if (slot) g_family = (decltype(g_family))*slot;
            Log(slot && Replace(slot, (void*)Family) ? L"old quick actions on" : L"old quick actions, no way in");
        }
        return g_type(&old);
    }
    return g_type(t);
}

static void OldCenter(BYTE* dll)
{
    void** type = Import(dll, "wincorlib.dll", "__abi_make_type_id");
    if (type) g_type = (decltype(g_type))*type;
    Log(type && Replace(type, (void*)PageType) ? L"action center on" : L"action center, no way in");
}

static DWORD WINAPI WaitForCenter(void*)
{
    for (int i = 0; ; i++)
    {
        if (auto dll = (BYTE*)GetModuleHandleW(L"Windows.UI.ActionCenter.dll"))
        {
            OldCenter(dll);
            return 0;
        }
        Sleep(i < 5000 ? 1 : 200);
    }
}

// windows kills the process with this when something in there goes wrong, last chance to see where
static void WINAPI Fell(EXCEPTION_RECORD* r, CONTEXT*, DWORD)
{
    std::wstring s = L"fell over";
    wchar_t text[MAX_PATH + 40];
    for (DWORD i = 0; r && i < r->NumberParameters && i < 4; i++)
    {
        swprintf_s(text, L" %llx", (unsigned long long)r->ExceptionInformation[i]);
        s += text;
    }
    void* at[30];
    for (int i = 0, n = CaptureStackBackTrace(1, 30, at, nullptr); i < n; i++)
    {
        HMODULE m{};
        wchar_t path[MAX_PATH]{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)at[i], &m);
        if (m) GetModuleFileNameW(m, path, MAX_PATH);
        auto name = wcsrchr(path, L'\\');
        swprintf_s(text, L" %s+%llx", name ? name + 1 : L"?", (unsigned long long)at[i] - (unsigned long long)m);
        s += text;
    }
    Log(s);
    TerminateProcess(GetCurrentProcess(), r ? r->ExceptionCode : 0xc0000409);
}

static void Aborted(int) { Fell(nullptr, nullptr, 0); }

static void Catch()
{
    for (auto dll : { L"ucrtbase.dll", L"msvcrt.dll" })
        if (auto set = (void(*(__cdecl*)(int, void(__cdecl*)(int)))(int))GetProcAddress(GetModuleHandleW(dll), "signal")) set(22 /* SIGABRT */, Aborted);
    auto f = (BYTE*)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "RaiseFailFastException");
    DWORD old;
    if (!f || !VirtualProtect(f, 12, PAGE_EXECUTE_READWRITE, &old)) { Log(L"cant watch for crashes"); return; }
    // mov rax, Fell; jmp rax
    BYTE jump[12] = { 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0 };
    void* to = (void*)Fell;
    memcpy(jump + 2, &to, 8);
    memcpy(f, jump, 12);
    VirtualProtect(f, 12, old, &old);
    FlushInstructionCache(GetCurrentProcess(), f, 12);
}

static DWORD WINAPI Worker(void*)
{
    // where to log is in the title of startifys window
    wchar_t path[MAX_PATH]{};
    if (HWND m = Marker(); m && GetWindowTextW(m, path, MAX_PATH) && path[0])
    {
        g_what = path[0] - L'0';
        g_log = path + 1;
    }
    Log(L"hello from ShellExperienceHost");
    Catch();
    if (g_what & 2)
        if (HANDLE t = CreateThread(nullptr, 0, WaitForCenter, nullptr, 0, nullptr)) CloseHandle(t);

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(g_self, self, MAX_PATH);
    // xaml may not be up yet when we get here
    for (int round = 0; round < 60; round++, Sleep(1000))
    {
        HMODULE xaml = GetModuleHandleW(L"Windows.UI.Xaml.dll");
        auto init = xaml ? (decltype(&InitializeXamlDiagnosticsEx))GetProcAddress(xaml, "InitializeXamlDiagnosticsEx") : nullptr;
        HRESULT hr = E_NOTIMPL;
        // every number can be taken once, other tools use them too
        for (int i = 1; init && i < 1000; i++)
        {
            wchar_t name[40];
            wsprintfW(name, L"VisualDiagConnection%d", i);
            hr = init(name, GetCurrentProcessId(), L"", self, CLSID_Tap, nullptr);
            if (hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) break;
        }
        wchar_t text[60];
        swprintf_s(text, L"xaml diagnostics 0x%08x", (unsigned)hr);
        Log(text);
        if (SUCCEEDED(hr)) break;
    }
    return 0;
}

// startify hangs this on the threads of ShellExperienceHost, thats how we get loaded
extern "C" __declspec(dllexport) LRESULT CALLBACK StartifyFlyoutsHook(int code, WPARAM w, LPARAM l)
{
    static std::atomic<bool> once;
    // startify has the dll loaded too, nothing to do there
    if (Host() && !once.exchange(true))
    {
        HMODULE pinned;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)&g_self, &pinned);
        if (HANDLE t = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr)) CloseHandle(t);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void*)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_self = self;
        DisableThreadLibraryCalls(self);
    }
    return TRUE;
}
