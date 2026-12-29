#pragma once

#include <multiplayer/campaign/Scorecard.hpp>

namespace foundry::ui
{
    class PageSceneMade;
}

namespace multiplayer::ui
{
    /// Add the squad's K/D list to the native results movie, between the two moving rulers.
    /// @param page Page about to enter the scene stack.
    /// @param scores Authoritative totals and callsigns saved at completion.
    /// @param room Current room, for human seats and the local highlight.
    void MissionResults(foundry::ui::PageSceneMade& page, const campaign::Scorecard& scores, const Room& room);
}
