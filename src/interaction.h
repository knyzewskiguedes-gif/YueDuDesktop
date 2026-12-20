#pragma once
#include <cstdint>
namespace reader {
struct HoverState {
    bool hidden=false;
    enum class Action { None, Show, Hide };
    Action tick(bool enabled,bool insideWindow,bool modal,bool minimized){
        if(!enabled){if(hidden){hidden=false;return Action::Show;}return Action::None;}
        if(modal||minimized)return Action::None;
        // The original window rectangle remains a wake region while the window is hidden.
        if(hidden){if(insideWindow){hidden=false;return Action::Show;}return Action::None;}
        if(insideWindow)return Action::None;
        hidden=true;return Action::Hide;
    }
};
}
