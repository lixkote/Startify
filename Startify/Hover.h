#pragma once
#include "Surface.h"

namespace winrt::Startify::implementation { struct TileControl; }

// tile hover effects, every one is its own thing. water, glass, slime and the rainbow are in Surface
namespace st::hover
{
    using TileControl = winrt::Startify::implementation::TileControl;
    struct Fx;
    std::shared_ptr<Fx> MakeFx(TileControl& t);

    void Enter(TileControl& t, wf::Point p);
    void Move(TileControl& t, wf::Point p);
    void Leave(TileControl& t, wf::Point p);
    void Press(TileControl& t, bool down);
    void Reset(TileControl& t);
    Surface::Mode SurfaceMode();
    // what the rainbow ones should use here, alpha 0 = the rainbow itself
    winrt::Windows::UI::Color Tint(TileControl& t);

    // the ones that dont stay in one tile. p in board coordinates
    void Board(std::vector<TileControl*> const& all, mux::UIElement const& board, wf::Point p);
    void BoardLeave(std::vector<TileControl*> const& all);
}
