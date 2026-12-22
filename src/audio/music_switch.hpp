#pragma once

// Which of the game's music plays: the neighborhood's, Create a Sim's, Buy or Build mode's, or in Live
// mode the lot's own stereos. Each kind is a group that keeps its place while another one plays.

namespace ts2::audio {

enum class Music { None, Neighborhood, CreateASim, Live, Build, Buy };

// Plays the groups for a MusicSwitch. Live is every stereo on the lot, the others are one song each.
class MusicGroups {
public:
    virtual ~MusicGroups() = default;
    // Fades the group's songs out and holds them there, and brings them back.
    virtual void hold(Music group) = 0;
    virtual void carryOn(Music group) = 0;
    // Fades the group's songs out and ends them.
    virtual void endGroup(Music group) = 0;
    // Starts the group's next song. Never asked of Live.
    virtual void playGroup(Music group) = 0;
    // Whether a song of the group plays and is not held.
    [[nodiscard]] virtual bool groupPlays(Music group) const = 0;
};

class MusicSwitch {
public:
    // The screen shown now. None is the Options screen, where the music rests. Entering the neighborhood
    // always starts a new song, and so does going from Live to Buy or Build. Between Buy and Build the
    // song plays on, and the other mode's music follows it.
    void enter(Music screen, MusicGroups& groups);
    // The lot has loaded: the loading screen's music ends and the stereos may play.
    void lotShown(MusicGroups& groups);
    // The current group's song has ended.
    void songEnded(MusicGroups& groups);

    [[nodiscard]] Music current() const { return current_; }

private:
    void change(Music to, MusicGroups& groups);
    void playNew(Music group, MusicGroups& groups);

    Music current_ = Music::None;
    Music next_ = Music::None;  // follows the current song
};

} // namespace ts2::audio
