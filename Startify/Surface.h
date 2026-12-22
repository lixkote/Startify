#pragma once

namespace st
{
    // the tiles drawn once more through a shader: water, glass and slime.
    // only runs while something moves, the real tiles come back after that
    class Surface : public std::enable_shared_from_this<Surface>
    {
    public:
        enum class Mode { Off, Ripple, Glass, Slime, Rainbow };

        // panel sits right on top of the tiles, fade gets hidden while we draw, board is what we draw
        Surface(muxc::Grid const& panel, mux::UIElement const& fade, mux::UIElement const& board);
        ~Surface();
        std::function<void(std::vector<wf::Rect>&, std::vector<winrt::Windows::UI::Color>&)> tiles;     // where they are now, asked every frame
        std::function<bool()> lively;       // some gif is running, the picture has to keep up
        void Use(Mode m);
        void Move(wf::Point p);                 // dips, panel coordinates
        void Press(wf::Point p);
        void Hover(std::optional<wf::Rect> tile);
        void Release();
        void Leave();
        void Stop();

    private:
        struct Gpu;
        std::unique_ptr<Gpu> gpu;
        muxc::Grid panel;
        mux::UIElement fade, board;
        Mode mode = Mode::Off;
        winrt::event_token frame{};
        bool running = false, captured = false, inside = false, shown = false;
        int session = 0;
        ULONGLONG lastInput = 0;
        LONGLONG lastFrame = 0;
        float turn = 0;
        wf::Point light{};
        std::vector<wf::Rect> rects;
        std::vector<winrt::Windows::UI::Color> tints;    // alpha 0 = rainbow
        wf::Point mouse{ -1000, -1000 };

        // ripple: height and speed. slime: offsets and their speed
        int gw = 0, gh = 0;
        std::vector<float> h, v, hy, vy, mix;

        // water: every tile is a sheet of ice
        struct Floe { float lean[2]{}, spin[2]{}, off[2]{}, go[2]{}, sink = 0, dive = 0; };
        std::vector<Floe> floes;
        int over = -1;
        bool down = false;
        float owed = 0;

        // glass: where it is and a slower copy behind it
        float box[4]{}, tail[4]{}, want[4]{}, alpha = 0;

        void Start();
        void Tick();
        void Drop(wf::Point p, float radius, float power);
        void Drag(wf::Point p, float dx, float dy, wf::Rect const& tile);
        void FindTiles();
        int TileAt(wf::Point p) const;
        float StepWater(int steps);
        float StepIce(float dt);
        float StepSlime(float dt);
        winrt::fire_and_forget Capture();
    };
}
