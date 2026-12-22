#include "audio/stitcher.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>

namespace ts2::audio {

namespace {

constexpr int kMaxPlayers = 8;
constexpr std::size_t kMaxKinds = 32;
constexpr std::size_t kPrefixLetters = 4;
constexpr std::size_t kMaxSections = 3;
// The next sections are picked, and their players told, this long before they start.
constexpr double kAheadMs = 300;

bool startsWith(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() && std::equal(prefix.begin(), prefix.end(), text.begin(), [](unsigned char a, unsigned char b) {
               return std::tolower(a) == std::tolower(b);
           });
}

} // namespace

Stitcher::Stitcher() {
    setKinds({});
}

void Stitcher::setKinds(std::string_view list) {
    kinds_.clear();
    const auto word = [&list] {
        const std::size_t comma = list.find(',');
        const std::string_view out = list.substr(0, comma);
        list = comma == std::string_view::npos ? std::string_view{} : list.substr(comma + 1);
        return out;
    };
    while (!list.empty() && kinds_.size() < kMaxKinds) {
        const std::string_view prefix = word(), number = word();
        int count = 0;
        std::from_chars(number.data(), number.data() + number.size(), count);
        if (prefix.size() >= kPrefixLetters && count > 0 && count <= kMaxPlayers) {
            Kind& kind = kinds_.emplace_back();
            kind.prefix = prefix.substr(0, kPrefixLetters);
            kind.players.resize(static_cast<std::size_t>(count));
        }
    }
    kinds_.emplace_back().players.resize(kMaxPlayers);
}

void Stitcher::follow(const Kind& kind) {
    const auto first = std::ranges::find_if(kind.players, [](const Player& p) { return p.object != 0; });
    if (first != kind.players.end()) {
        leader_ = first->object;
    }
}

void Stitcher::add(const std::string& track, std::int16_t object, SectionVoices& voices) {
    if (object == 0) {
        return;
    }
    Kind& kind = *std::ranges::find_if(kinds_, [&](const Kind& k) { return startsWith(track, k.prefix); });
    auto player = std::ranges::find(kind.players, object, &Player::object);
    if (player == kind.players.end()) {
        player = std::ranges::find(kind.players, std::int16_t{0}, &Player::object);
        if (player == kind.players.end()) {
            // With no part left the player is told at once, so its script goes on.
            cues_.push_back(object);
            return;
        }
        player->object = object;
    }
    player->sections.push_back(track);
    if (player->sections.size() > kMaxSections) {
        player->sections.pop_front();
    }
    follow(kind);
    if (!kind.running) {
        kind.running = true;
        prepare(kind, voices);
        change(kind, voices);
    }
}

void Stitcher::remove(std::int16_t object, SectionVoices& voices) {
    for (Kind& kind : kinds_) {
        const auto player = std::ranges::find(kind.players, object, &Player::object);
        if (object == 0 || player == kind.players.end()) {
            continue;
        }
        if (player->next != 0) {
            voices.stop(player->next);
        }
        // The other players' next sections may wait for this voice's end.
        if (player->voice != 0) {
            voices.silence(player->voice);
        }
        const std::uint32_t voice = player->voice;
        *player = Player{};
        follow(kind);
        if (std::ranges::all_of(kind.players, [](const Player& p) { return p.object == 0; })) {
            if (voice != 0) {
                voices.stop(voice);
            }
            reset(kind, voices);
        }
    }
}

void Stitcher::reset(Kind& kind, SectionVoices& voices) {
    for (Player& player : kind.players) {
        for (const std::uint32_t id : {player.voice, player.next}) {
            if (id != 0) {
                voices.stop(id);
            }
        }
        player = Player{};
    }
    kind.running = kind.prepared = false;
    kind.periodMs = kind.leftMs = 0;
}

void Stitcher::clear(SectionVoices& voices) {
    for (Kind& kind : kinds_) {
        reset(kind, voices);
    }
}

// Names such as "rock_piano_secta_c" end in the section's letter and the player's skill. Everyone
// plays the leader's section, each at their own skill. A synthesizer's music is left as it is.
std::string Stitcher::sameSection(std::int16_t object, const std::string& track) {
    if (startsWith(track, "synth") || track.size() < 3) {
        return track;
    }
    std::string out = track;
    char& section = out[out.size() - 3];
    const char skill = out.back();
    if (section < 'a' || section > 'c' || out[out.size() - 2] != '_' || skill < 'a' || skill > 'k') {
        return track;
    }
    if (object == leader_ || letter_ == 0) {
        letter_ = section;
    } else {
        section = letter_;
    }
    return out;
}

// Picks what each player plays next. A player with no section left is silent until they get one.
void Stitcher::prepare(Kind& kind, SectionVoices& voices) {
    const auto playing = std::ranges::find_if(kind.players, [](const Player& p) { return p.voice != 0; });
    const std::uint32_t after = playing != kind.players.end() ? playing->voice : 0;
    for (Player& player : kind.players) {
        if (player.object == 0) {
            continue;
        }
        if (!player.sections.empty()) {
            std::string track = sameSection(player.object, player.sections.front());
            player.sections.pop_front();
            if (after != 0) {
                player.next = voices.play(player.object, track, after);
            } else {
                player.held = std::move(track);
            }
        }
        const bool sounds = player.next != 0 || !player.held.empty();
        if (sounds != player.sounding) {
            player.sounding = sounds;
            cues_.push_back(player.object);
        }
    }
    kind.prepared = true;
}

// The sections of one period have ended and the next ones start.
void Stitcher::change(Kind& kind, SectionVoices& voices) {
    for (Player& player : kind.players) {
        player.voice = player.next;
        player.next = 0;
        if (!player.held.empty()) {
            player.voice = voices.play(player.object, player.held, 0);
            player.held.clear();
        }
    }
    kind.prepared = false;
    kind.leftMs = kind.periodMs;
}

void Stitcher::update(double elapsedMs, SectionVoices& voices) {
    for (Kind& kind : kinds_) {
        if (!kind.running) {
            continue;
        }
        std::optional<SectionVoices::Time> time;
        bool ended = false;
        for (const Player& player : kind.players) {
            if (player.voice != 0) {
                time = voices.time(player.voice);
                ended = !time;
                break;
            }
        }
        if (kind.periodMs <= 0) {
            if (time && time->lengthMs <= 0) {
                continue;
            }
            if (!time) {
                // The first section can't be played: nobody keeps waiting for it.
                for (const Player& player : kind.players) {
                    if (player.object != 0) {
                        cues_.push_back(player.object);
                    }
                }
                reset(kind, voices);
                continue;
            }
            kind.periodMs = time->lengthMs;
        }
        kind.leftMs = ended ? 0 : time ? time->leftMs : kind.leftMs - elapsedMs;
        if (kind.leftMs <= kAheadMs && !kind.prepared) {
            prepare(kind, voices);
        }
        if (ended || (!time && kind.leftMs <= 0)) {
            change(kind, voices);
        }
    }
}

std::vector<std::int16_t> Stitcher::takeCues() {
    std::vector<std::int16_t> out;
    out.swap(cues_);
    return out;
}

std::vector<std::int16_t> Stitcher::objects() const {
    std::vector<std::int16_t> out;
    for (const Kind& kind : kinds_) {
        for (const Player& player : kind.players) {
            if (player.object != 0) {
                out.push_back(player.object);
            }
        }
    }
    return out;
}

} // namespace ts2::audio
