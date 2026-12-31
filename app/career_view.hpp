#pragma once

#include "formats/tga.hpp"
#include "sim/code_source.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace app {

// The parts the Sims' and the pets' job panels share: a job's title, pay, hours, vacation and work
// days, its picture and the performance bar.
class CareerView {
protected:
    // An object's constant table (BCON) and string table, by its GUID.
    struct ObjectData {
        ts2::sim::CodeSource* code = nullptr;
        const ts2::sim::ObjectType* type = nullptr;
        int value(std::uint16_t table, std::size_t index) const;
        std::string text(std::uint16_t table, std::size_t index) const;
        // As a career, the line of the job title a Sim or pet has in it.
        std::size_t titleLine(std::span<const std::int16_t> personData) const;
        // The object's catalog name.
        std::string name() const;
    };
    // The career of a Sim or pet, without a type when it has no job.
    static ObjectData careerOf(std::span<const std::int16_t> personData, ts2::sim::CodeSource& code);

    struct PetJob {
        std::string species;   // "Dog" or "Cat", which goes into the title
        std::string commands;  // the commands its next promotion needs, empty for none
    };

    void attachView(ts2::ui::Screen& screen, int content);
    // `business` is the name of the lot whose Sim-owned business employs the Sim (person data 0xC3).
    void showJob(int page, std::span<const std::int16_t> personData, std::span<const std::int16_t> globals, const ObjectData& career,
                 const std::optional<std::string>& business, const PetJob* pet = nullptr);
    // The hours (in window `id`, its tip Live text 0x89 #`tip`) and days of a job level or a school
    // age, entry `entry` of the object's tables.
    void showTimes(int page, std::uint32_t id, std::size_t tip, const ObjectData& object, std::size_t entry, std::span<const std::int16_t> globals);
    void showPension(int page, std::span<const std::int16_t> personData);
    void showPerformance(int value, int min, int max);
    void setText(int page, std::uint32_t id, const std::string& text);
    // With `hideWithout` a window without a picture is hidden.
    void showIcon(int window, const ObjectData& object, std::uint32_t instance, bool hideWithout = true);
    std::string liveText(std::uint16_t table, std::size_t index);

    static constexpr std::uint32_t kPerformance = 0xA7;
    // A career's or school's picture is image 1 of its object's group.
    static constexpr std::uint32_t kPagePicture = 1;

    ts2::ui::Screen* screen_ = nullptr;
    int content_ = -1;

private:
    void showVacation(int page, std::span<const std::int16_t> personData, const std::optional<std::string>& business);
    void showDays(int page, int mask, std::span<const std::int16_t> globals);

    int performanceColumn_ = -1;
    ts2::tga::Pixels performanceFill_, performanceGradient_;
    // Career and school pictures by group and instance (nullopt: none), and what each icon shows.
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::optional<ts2::tga::Pixels>> pictures_;
    std::map<int, std::pair<std::uint32_t, std::uint32_t>> iconShown_;
};

} // namespace app
