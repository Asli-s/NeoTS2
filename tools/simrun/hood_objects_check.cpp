#include "hood_objects_check.hpp"

#include "content/neighborhood.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "sim/hood_objects.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace {

int milliseconds(std::chrono::steady_clock::time_point since) {
    return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - since).count());
}

void printDue(const char* when, const ts2::sim::HoodObjectsDue& due) {
    std::printf("%s: %zu Sims without a favorite hobby, badges %s, best friends %s\n", when, due.withoutHobby.size(), due.badges ? "due" : "done",
                due.bestFriends ? "due" : "done");
}

} // namespace

int checkHoodObjects(const char* install, const char* package, const char* newPackage) {
    const std::filesystem::path opened(package);
    if (newPackage != nullptr && std::filesystem::exists(newPackage)) {
        std::fprintf(stderr, "%s is there already\n", newPackage);
        return 1;
    }
    auto start = std::chrono::steady_clock::now();
    {
        ts2::dbpf::Package main{ts2::content::neighborhoodPackage(opened.parent_path())};
        printDue("before", ts2::sim::hoodObjectsDue(main));
    }
    std::printf("looked up in %d ms\n", milliseconds(start));

    constexpr std::uint32_t kSeed = 1;
    start = std::chrono::steady_clock::now();
    ts2::sim::HoodObjectsRun run;
    const std::optional<ts2::dbpf::PackageImage> image = ts2::sim::openHoodObjects(install, opened, kSeed, run);
    std::printf("%zu objects ran in %d ms: %d Sims got a favorite hobby, %d badges, %d best friends forever\n", run.objects, milliseconds(start),
                run.favoriteHobbies, run.badges, run.bestFriends);
    for (const std::string& problem : run.problems) {
        std::printf("problem: %s\n", problem.c_str());
    }
    if (!image) {
        std::printf("nothing to write\n");
        return run.problems.empty() ? 0 : 1;
    }
    if (newPackage == nullptr) {
        return run.problems.empty() ? 0 : 1;
    }
    const std::vector<std::uint8_t> bytes = ts2::dbpf::writeImage(*image);
    {
        std::ofstream out(newPackage, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!out) {
            std::fprintf(stderr, "%s can't be written\n", newPackage);
            return 1;
        }
    }
    ts2::dbpf::Package written{std::filesystem::path(newPackage)};
    printDue("after", ts2::sim::hoodObjectsDue(written));
    return run.problems.empty() ? 0 : 1;
}
