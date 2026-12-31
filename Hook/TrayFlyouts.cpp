// sits in ShellExperienceHost and gives the w10 tray flyouts w11 controls and corners.
// the windows stay the ones from windows, the styles come from the winui package that already lives in that process
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <ocidl.h>
#include <xamlom.h>
#include <corewindow.h>
#undef GetCurrentTime
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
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
enum : UINT_PTR { Ready = 0x5701, Late = 0x5702, Again = 0x5703 };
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
        if (!g || name != L"NotificationCenterBackgroundBorder" || g.Children().GetAt(0).as<FrameworkElement>().Name() == L"Startify") return true;
        Media::Brush back = e.as<wuxc::Border>().Background();
        Brush(back);
        for (auto const& k : g.Children())
            if (auto p = k.try_as<wuxc::Grid>(); p && p.Name() == L"ActionCenterBackground" && p.Background()) back = p.Background();
        wuxc::Grid b;
        b.Name(L"Startify");
        b.Background(back);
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
    if (t_view.kind == 1)
    {
        // 44 for each is counted in, so the gap comes out of that
        if (auto i = e.try_as<wuxc::ListViewItem>())
        {
            i.MinHeight(0);
            i.Height(40);
            i.Margin({ 0, 2, 0, 2 });
            i.CornerRadius({ 4, 4, 4, 4 });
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

static void DressAll();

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
            KillTimer(h, Late);
            try { DressAll(); }
            catch (...) {}
            Cloak(h, FALSE);
            Log(w == Late ? L"shown, too slow" : L"shown");
        }
        return 0;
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
            if (what == L"ActionCenter.ActionCenterPage")
            {
                Windows::Foundation::IInspectable o{ nullptr };
                if (SUCCEEDED(diag->GetIInspectableFromHandle(e.Handle, reinterpret_cast<::IInspectable**>(put_abi(o)))) && o)
                {
                    t_view.kind = 4;
                    t_view.page = make_weak(o.as<FrameworkElement>());
                    o.as<FrameworkElement>().Loaded([](auto&&, auto&&) { Later(); });
                    Later();
                    Awake();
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
static void NTAPI Family(ULONGLONG* version, DWORD* family, DWORD* form)
{
    g_family(version, family, form);
    if (family) *family = 10;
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
struct TypeName { PCWSTR name; int id; };
static void* (__cdecl* g_type)(TypeName const*);
static void* __cdecl PageType(TypeName const* t)
{
    static const TypeName old{ L"ActionCenter.ActionCenterPage", 0 };
    if (t && t->name && !t_view.kind && On(2) && !wcscmp(t->name, L"ActionCenter.NotificationCenterPage"))
    {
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
