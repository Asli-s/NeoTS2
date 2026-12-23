#pragma once

#include "formats/weather.hpp"

#include <cstdint>
#include <functional>
#include <string>

namespace ts2::scene {

// What of a neighborhood's weather the looks of plants and some outdoor objects follow (Seasons). The
// defaults are the looks of summer, which are the plain ones.
struct SeasonLook {
    int season = 1;            // 0 spring, 1 summer, 2 autumn, 3 winter
    bool snow = false;         // what lies on the ground is snow
    int accumulation = 0;      // how much lies there: 0 none, 1 some, 2 much

    bool operator==(const SeasonLook&) const = default;
};
// Keeps apart what is drawn and kept for one look from what is kept for another.
[[nodiscard]] inline std::int32_t seasonNumber(const SeasonLook& look) {
    return look.season * 10 + (look.snow ? look.accumulation : 0);
}
[[nodiscard]] SeasonLook seasonLook(const weather::Weather& weather);
// The state bits the season and the weather set for visual effects: what falls (bits 4 to 6: snow, rain, hail)
// and how heavily (7 to 9), an overcast sky (10), the season (12 to 15) and what lies on the ground (16 to 18).
// Without Seasons it is always summer.
[[nodiscard]] std::uint32_t weatherEffectState(const weather::Weather& weather, bool seasons);
// The season as an object under a roof or a floor wears it, without snow.
[[nodiscard]] inline SeasonLook underRoof(SeasonLook look) {
    look.snow = false;
    return look;
}

// The season's version of a model or material is another one of nearly the same name, with "SWX0" and a
// digit in it: 1 to 4 for spring to winter, 5 and 6 for winter with some and much snow. Deep snow falls
// back to some snow, snow to bare winter, and all to the plain name. `exists` says whether the game has a
// name. A name already holding a season's tag loses it first, as lots saved in another season keep theirs.

// A model's tag stands at the end ("treeOak01SWX03"), but before the "LOD90" of a far version.
[[nodiscard]] std::string seasonModelName(const std::string& name, const SeasonLook& look, const std::function<bool(const std::string&)>& exists);
// A material's stands at the end of its model's and its mesh group's names ("treeBaySWX03_treeSWX03_light").
[[nodiscard]] std::string seasonMaterialName(const std::string& name, const SeasonLook& look, const std::function<bool(const std::string&)>& exists);
// The model drawn over an object's own in much snow ("treeCactusSWX00", the snow on a cactus). Empty for none.
[[nodiscard]] std::string seasonExtraName(const std::string& name, const SeasonLook& look, const std::function<bool(const std::string&)>& exists);
[[nodiscard]] std::string withoutSeason(std::string name);
// A neighborhood ground paint's texture ("nh-temperate-wet-01-hsnow" in much snow, "-lsnow" in some), the
// plain name when there is no such texture.
[[nodiscard]] std::string seasonPaintName(const std::string& name, const SeasonLook& look, const std::function<bool(const std::string&)>& exists);

} // namespace ts2::scene
