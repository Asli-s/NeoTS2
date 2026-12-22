#include "audio/music_switch.hpp"

#include <initializer_list>

namespace ts2::audio {

void MusicSwitch::change(Music to, MusicGroups& groups) {
    next_ = Music::None;
    // With no screen of its own the group stays the current one, so coming back carries it on.
    if (to == Music::None) {
        if (current_ != Music::None) {
            groups.hold(current_);
        }
        return;
    }
    if (current_ != to && current_ != Music::None) {
        groups.hold(current_);
    }
    current_ = to;
    groups.carryOn(to);
}

void MusicSwitch::playNew(Music group, MusicGroups& groups) {
    change(group, groups);
    groups.endGroup(group);
    groups.playGroup(group);
}

void MusicSwitch::enter(Music screen, MusicGroups& groups) {
    switch (screen) {
    case Music::None:
    case Music::Live: change(screen, groups); break;
    case Music::Neighborhood:
        for (const Music group : {Music::CreateASim, Music::Live, Music::Build, Music::Buy}) {
            groups.endGroup(group);
        }
        playNew(screen, groups);
        break;
    case Music::CreateASim:
        change(screen, groups);
        if (!groups.groupPlays(screen)) {
            groups.playGroup(screen);
        }
        break;
    case Music::Build:
    case Music::Buy:
        if (current_ == Music::Live) {
            playNew(screen, groups);
            break;
        }
        next_ = screen;
        if (!groups.groupPlays(current_)) {
            songEnded(groups);
        }
        break;
    }
}

void MusicSwitch::lotShown(MusicGroups& groups) {
    groups.endGroup(current_);
    change(Music::Live, groups);
}

void MusicSwitch::songEnded(MusicGroups& groups) {
    if (next_ != Music::None) {
        playNew(next_, groups);
    } else if (current_ != Music::None && current_ != Music::Live) {
        groups.playGroup(current_);
    }
}

} // namespace ts2::audio
