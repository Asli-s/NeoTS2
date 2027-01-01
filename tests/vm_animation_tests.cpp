// Animation primitives: Animate Sim, Animate Overlay, Animate Object, overlay events and Animate Stop.
#include "test_support.hpp"

#include "content/animation_lists.hpp"
#include "sim/animation.hpp"
#include "sim/ground_click.hpp"
#include "sim/idle_spot.hpp"
#include "sim/route_portals.hpp"
#include "sim/walking.hpp"
#include "sim/path_passes.hpp"
#include "sim/route_world.hpp"
#include "sim/turn.hpp"
#include "sim/walk_path.hpp"
#include "sim/walk_plan.hpp"
#include <algorithm>
#include <limits>
#include <map>
#include <random>

namespace {

// Social animations (list 0x83) are named for me and the Sim my interaction is with. A teen or elder
// plays the adult's when there is none of its own (me first, then the partner, then both).
void socialAnimationsAreNamedForBothSims() {
    Instruction animate;
    animate.opcode = 0x006A;
    animate.trueTarget = T;
    animate.falseTarget = E;
    animate.operands[3] = 32;
    animate.operands[6] = 0x83;
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x83, {"soc-admire"});
    code.add(kObjectGroup, 0x1000, bhav({animate}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        if (name == "a2t-soc-admire" || name == "a2a-soc-admire") return 1000.0f;
        return std::nullopt;
    });
    auto person = [&](std::int16_t age) -> ts2::sim::SimObject& {
        auto& p = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
        p.personData[0x3A] = age;
        return p;
    };
    auto& adult = person(30);
    auto& teen = person(17);
    auto& elder = person(60);
    const auto& chair = world.create(kObjectGroup, typed(kChairGuid));
    Vm vm(code, {}, &world);
    auto play = [&](ts2::sim::SimObject& sim, const ts2::sim::SimObject& with) {
        sim.interactionPartner = with.id;
        sim.animation.reset();
        sim.thread = {};
        const Outcome outcome = vm.run(sim, kObjectGroup, 0x1000).outcome;
        return outcome == Outcome::Sleeping && sim.animation ? sim.animation->name : std::string("error");
    };
    CHECK(play(adult, teen) == "a2t-soc-admire");
    CHECK(play(elder, teen) == "a2t-soc-admire");   // e2t- missing: as an adult
    // Animate Sim plays on twice its priority's layer (low 0 .. highest 6, above that taken as highest).
    CHECK(adult.animation && adult.animation->layer == 0);
    for (const auto& [priority, layer] : {std::pair{2, 4}, std::pair{9, 6}}) {
        code.add(kObjectGroup, 0x1001, bhav({[&] { auto in = animate; in.operands[12] = static_cast<std::uint8_t>(priority); return in; }()}));
        adult.interactionPartner = teen.id;
        adult.thread = {};
        adult.animation.reset();
        Vm fresh(code, {}, &world);
        CHECK(fresh.run(adult, kObjectGroup, 0x1001).outcome == Outcome::Sleeping && adult.animation && adult.animation->layer == layer);
    }
    CHECK(play(teen, elder) == "a2a-soc-admire");   // t2e-, a2e-, t2a- missing: both as adults
    CHECK(play(adult, chair) == "error");           // not a person
    adult.interactionPartner = 0;
    CHECK(vm.run(adult, kObjectGroup, 0x1000).outcome == Outcome::Error);
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    CHECK(play(elder, adult) == "e2a-soc-admire");  // an elder's own when the game has it

    // Animate Overlay laid on another Sim names the clip for that Sim and its partner: a teen leading a
    // child's dance lays c2a- on the child (no c2t- clip, and a child never plays an adult's).
    Instruction overlay;
    overlay.opcode = 0x006B;
    overlay.trueTarget = T;
    overlay.falseTarget = E;
    const std::uint8_t bytes[] = {0, 0, 0, 32, 0, 0, owner::kMyData, 0x0B, 0, 0x83, 0xFF, 1, 0, 0, 0, 0x08};
    std::copy(std::begin(bytes), std::end(bytes), overlay.operands.begin());
    code.add(kObjectGroup, 0x1002, bhav({overlay}));
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        if (name == "c2a-soc-admire" || name == "a2c-soc-admire") return 1000.0f;
        return std::nullopt;
    });
    auto& child = person(8);
    child.interactionPartner = teen.id;
    teen.interactionPartner = child.id;
    teen.data[0x0B] = child.id;
    teen.thread = {};
    teen.thread.temps[6] = teen.id;  // byte 15 flag 0x08: the IK object is in temp 6
    Vm lay(code, {}, &world);
    CHECK(lay.run(teen, kObjectGroup, 0x1002).outcome == Outcome::True);
    CHECK(child.overlays.size() == 1 && child.overlays[0].name == "c2a-soc-admire" && child.overlays[0].ikTarget == teen.id);

    // Animate Stop by name names a social clip the same way, so it finds the overlay laid above.
    Instruction stop;
    stop.opcode = 0x006C;
    stop.trueTarget = T;
    stop.falseTarget = E;
    const std::uint8_t stopBytes[] = {0, 0, 0, owner::kMyData, 0x0B, 0, 0x83, 0, 0};
    std::copy(std::begin(stopBytes), std::end(stopBytes), stop.operands.begin());
    code.add(kObjectGroup, 0x1003, bhav({stop}));
    teen.thread = {};
    Vm stopper(code, {}, &world);
    CHECK(stopper.run(teen, kObjectGroup, 0x1003).outcome == Outcome::True);
    CHECK(child.overlays.empty());
}

// Animate Sim with byte 8 flag 0x02 starts where my last Animate Sim clip ends, with 0x08 where it
// began fading out, each only within 140 ms of now. Reading clips have no fades and follow on this
// way, so a late tick leaves no gap between them. Without the flags a clip starts now.
void animateSimFollowsOnAsTheClipBeforeEnds() {
    auto animate = [](std::uint16_t entry, std::uint8_t fades, std::uint8_t start, decltype(Instruction{}.trueTarget) next) {
        Instruction in;
        in.opcode = 0x006A;
        in.trueTarget = next;
        in.falseTarget = E;
        in.operands[0] = static_cast<std::uint8_t>(entry);
        in.operands[2] = fades;
        in.operands[3] = 32;
        in.operands[6] = 0x81;
        in.operands[8] = start;
        return in;
    };
    constexpr std::uint8_t kNoFades = 0xC0, kFades = 0x00, kAtEnd = 0x02, kAtFadeOut = 0x08;
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x81, {"a2o-book-read-scan", "a2o-book-read-turnPage"});
    code.add(kObjectGroup, 0x1000, bhav({animate(0, kNoFades, 0, 1), animate(1, kNoFades, kAtEnd, T)}));
    code.add(kObjectGroup, 0x1001, bhav({animate(0, kFades, 0, 1), animate(1, kFades, kAtFadeOut, T)}));
    code.add(kObjectGroup, 0x1002, bhav({animate(0, kNoFades, 0, 1), animate(1, kNoFades, 0, T)}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    double start = world.clockMs();
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::Sleeping);
    world.advanceClock(1030);  // the tick after the first clip ended at 1000 ms
    CHECK(vm.resume(sim).outcome == Outcome::Sleeping);
    CHECK(sim.animation && sim.animation->name == "a2o-book-read-turnPage" && sim.animation->startMs == start + 1000.0);
    // Starting it cleared the times, so only the clip just before ever counts.
    CHECK(!sim.lastClip);
    // One started more than 140 ms after that end starts now.
    world.advanceClock(1100);
    CHECK(vm.resume(sim).outcome == Outcome::True);
    world.advanceClock(200);
    sim.thread = {};
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::Sleeping);
    world.advanceClock(1030);
    CHECK(vm.resume(sim).outcome == Outcome::Sleeping);
    start = world.clockMs() - 1030;
    CHECK(sim.animation->startMs == start + 1000.0);
    world.advanceClock(1100);
    CHECK(vm.resume(sim).outcome == Outcome::True);
    // Flag 0x08 after a clip that fades out: where its fade out began.
    world.advanceClock(500);
    sim.thread = {};
    start = world.clockMs();
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::Sleeping);
    world.advanceClock(800);
    CHECK(vm.resume(sim).outcome == Outcome::Sleeping);
    CHECK(sim.animation->name == "a2o-book-read-turnPage" && std::fabs(sim.animation->startMs - (start + 1000.0 - sim.animation->fadeOutMs)) < 1e-6);
    // Without the flags the next clip starts at the tick's clock.
    world.advanceClock(1100);
    CHECK(vm.resume(sim).outcome == Outcome::True);
    world.advanceClock(500);
    sim.thread = {};
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::Sleeping);
    world.advanceClock(1030);
    CHECK(vm.resume(sim).outcome == Outcome::Sleeping && sim.animation->startMs == world.clockMs());
}

// Animate Sim: plays the named animation from the object's list (else the global one) and waits
// until it has played by the world's clock, at its speed. Animate Object, Overlay and Stop go on at once.
void animateSimWaitsForItsAnimation() {
    auto animate = [](std::uint16_t entry, std::uint8_t list, std::uint8_t speed) {
        Instruction in;
        in.opcode = 0x006A;
        in.trueTarget = T;
        in.falseTarget = E;
        in.operands[0] = static_cast<std::uint8_t>(entry);
        in.operands[3] = speed;
        in.operands[6] = list;
        return in;
    };
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x81, {"", "a2o-shower-getOut-E"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x81, {"a-noExpression", "a-blink", "a-idle-neutral-armsSide-wtC-breatheLoop"});
    Instruction getOut = animate(1, 0x81, 32);
    getOut.trueTarget = 1;
    code.add(kObjectGroup, 0x1000, bhav({
        getOut,
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 1, T, E),
    }));
    code.add(kObjectGroup, 0x1001, bhav({animate(2, 0x81, 64)}));
    Instruction overlay;
    overlay.opcode = 0x006B;
    overlay.trueTarget = T;
    overlay.falseTarget = E;
    overlay.operands[0] = 1;
    overlay.operands[3] = 32;
    overlay.operands[6] = 0x03;  // on "my object id"
    overlay.operands[7] = 0x0B;
    overlay.operands[9] = 0x81;
    code.add(kObjectGroup, 0x1002, bhav({overlay}));

    ts2::sim::World world;
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        if (name == "a2o-shower-getOut-E") return 1966.0f;
        if (name == "a-idle-neutral-armsSide-wtC-breatheLoop") return 3166.0f;
        return std::nullopt;
    });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);

    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::Sleeping);
    CHECK(sim.animation && sim.animation->name == "a2o-shower-getOut-E");
    CHECK(std::fabs(sim.animation->fadeInMs - ts2::sim::kAnimateFadeMs) < 1e-3f && std::fabs(sim.animation->fadeOutMs - ts2::sim::kAnimateFadeMs) < 1e-3f);
    world.advanceClock(1700);
    CHECK(vm.resume(sim).outcome == Outcome::Sleeping && sim.thread.temps[0] == 0);
    // It goes on once its clip starts fading out, and the clip fades on as the one ending.
    world.advanceClock(40);
    CHECK(vm.resume(sim).outcome == Outcome::True && sim.thread.temps[0] == 1 && !sim.animation);
    CHECK(sim.ending && sim.ending->name == "a2o-shower-getOut-E");

    // From the global list, at double speed: half as long.
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::Sleeping);
    CHECK(sim.animation && sim.animation->name == "a-idle-neutral-armsSide-wtC-breatheLoop");
    world.advanceClock(1600);
    CHECK(vm.resume(sim).outcome == Outcome::True);

    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::True);
    CHECK(sim.overlays.size() == 1 && sim.overlays[0].name == "a2o-shower-getOut-E" && sim.overlays[0].lengthMs == 1966.0f);
    // An entry without a kind is a normal animation, or a carry pose when its clip says so.
    CHECK(sim.overlays[0].category == ts2::content::animation_category::kNoCategory);
    world.setAnimationCarries([](const std::string& name) { return name == "a2o-shower-getOut-E"; });
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::True);
    CHECK(sim.overlays.back().category == ts2::content::animation_category::kCarry);
    world.setAnimationCarries([](const std::string&) { return false; });
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::True);
    CHECK(sim.overlays.back().category == ts2::content::animation_category::kNormal);
    sim.overlays.resize(1);
    CHECK(sim.overlays[0].plays == 1 && sim.overlays[0].weight == 0.0f && sim.overlays[0].priority == 0);

    // Played as many times as temp 1 says (-1: until stopped, so it never tells its events), at a
    // weight in hundredths and a priority.
    overlay.operands[2] = 0x20;
    overlay.operands[10] = 50;
    overlay.operands[11] = 9;
    code.add(kObjectGroup, 0x1003, bhav({overlay}));
    sim.thread.temps[1] = 2;
    CHECK(vm.run(sim, kObjectGroup, 0x1003).outcome == Outcome::True);
    CHECK(sim.overlays.back().plays == 2 && sim.overlays.back().lengthMs == 2 * 1966.0f && sim.overlays.back().weight == 0.5f &&
          sim.overlays.back().priority == 4);
    sim.thread.temps[1] = 0;
    CHECK(vm.run(sim, kObjectGroup, 0x1003).outcome == Outcome::Error);
    sim.thread.temps[1] = -1;
    CHECK(vm.run(sim, kObjectGroup, 0x1003).outcome == Outcome::True && sim.overlays.back().plays == -1);
    sim.overlays.erase(sim.overlays.begin(), sim.overlays.end() - 1);
    sim.overlays.back().eventTree = 0x1000;
    world.advanceClock(100000);
    ts2::sim::tellOverlayEvents(world, vm, sim.id, [](const ts2::sim::RunResult&) {});
    CHECK(sim.overlays.size() == 1 && !sim.overlays[0].blendingOut);
}

// Animate Overlay list 0x80 reads my age's list in the global group only, else the adult list when
// my age's clip doesn't exist.
void animateOverlaySpecialListUsesTheGlobalAgeLists() {
    Instruction overlay;
    overlay.opcode = 0x006B;
    overlay.trueTarget = T;
    overlay.falseTarget = E;
    overlay.operands[3] = 1;
    overlay.operands[6] = 0x03;
    overlay.operands[7] = 0x0B;
    overlay.operands[9] = 0x80;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x81, {"a-blink"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x8A, {"t-blink"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x82, {"c-blink"});
    code.addStrings(kObjectGroup, 0x80, {"own-list"});
    code.add(kObjectGroup, 0x1000, bhav({overlay}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        if (name == "a-blink" || name == "t-blink") return 500.0f;
        return std::nullopt;
    });
    Vm vm(code, {}, &world);
    const auto plays = [&](std::int16_t age) {
        auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
        sim.personData[0x3A] = age;
        vm.run(sim, kObjectGroup, 0x1000);
        return sim.overlays.empty() ? std::string() : sim.overlays.back().name;
    };
    CHECK(plays(16) == "t-blink");
    CHECK(plays(5) == "a-blink");
    CHECK(plays(30) == "a-blink");
}

// Animate Overlay plays on the object its bytes 6-8 name: a bed's tree lays the bed's clip on the bed
// (here the stack object) while I keep none. Its event tree runs as the bed. No such object is an error.
void animateOverlayPlaysOnTheObjectItNames() {
    Instruction overlay;
    overlay.opcode = 0x006B;
    overlay.trueTarget = T;
    overlay.falseTarget = E;
    overlay.operands[3] = 32;
    overlay.operands[4] = 0x01;  // event tree 0x1001
    overlay.operands[5] = 0x10;
    overlay.operands[6] = 0x0A;  // the stack object
    overlay.operands[9] = 0x81;
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x86, {"o2a-dbl-bed-relax-loop-breathe"});
    code.add(kObjectGroup, 0x1000, bhav({overlay}));
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kMyData, 0x20, op::kAssign, owner::kLiteral, 1, T, E)}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1858.0f; });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& bed = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    sim.thread.stackObjectId = bed.id;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(sim.overlays.empty() && bed.overlays.size() == 1 && bed.overlays[0].name == "o2a-dbl-bed-relax-loop-breathe");
    CHECK(bed.overlays[0].stackObject == bed.id);
    world.advanceClock(1800);
    ts2::sim::tellOverlayEvents(world, vm, bed.id, [](const ts2::sim::RunResult&) {});
    CHECK(bed.data[0x20] == 1 && sim.data[0x20] == 0);
    sim.thread.stackObjectId = 0;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::Error);
}

// A pass between ticks leaves an overlay that has ended where it is, and the next tick ends it: the
// game ends an overlay in the frame its script goes on, so the overlay after it starts in that frame.
void onlyATickEndsAnOverlay() {
    ts2::sim::World world;
    MemoryCodeSource code;
    Vm vm(code, {}, &world);
    auto& baby = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    ts2::sim::PlayingOverlay feeding;
    feeding.name = "b2a-babybottle-feedee-loop1";
    feeding.startMs = world.clockMs();
    feeding.lengthMs = 2900;
    baby.overlays.push_back(feeding);
    const double past = world.clockMs() + 2910;
    ts2::sim::tellOverlayEvents(world, vm, baby.id, [](const ts2::sim::RunResult&) {}, past, false);
    CHECK(baby.overlays.size() == 1);
    ts2::sim::tellOverlayEvents(world, vm, baby.id, [](const ts2::sim::RunResult&) {}, past);
    CHECK(baby.overlays.empty());
}

// Look At starts a head look at the object it names and notes it in person data 0x29 to 0x2C at once.
// STOP before the head took it cancels it. A speed of 0 is an error.
void lookAtStartsAndStopsAHeadLook() {
    Instruction look;
    look.opcode = 0x006E;
    look.trueTarget = T;
    look.falseTarget = E;
    look.operands[1] = 0x0A;  // the stack object
    look.operands[4] = 22;    // 44 degrees a second each way
    look.operands[5] = 22;
    look.operands[6] = 0xFF;  // held until stopped
    look.operands[7] = 0xFF;
    look.operands[14] = 1;    // its targeting slot 0
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({look}));
    Instruction stop = look;
    stop.operands[0] = 0x01;
    code.add(kObjectGroup, 0x1001, bhav({stop}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& other = world.create(kObjectGroup, typed(0x52525252, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    sim.thread.stackObjectId = other.id;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    const auto& pd = sim.personData;
    CHECK(pd[0x29] == other.id && pd[0x2A] == 0x1000 && pd[0x2B] == 9901 && pd[0x2C] == -1);
    CHECK(sim.look.following() == 1 && sim.lookTargets.size() == 1 && sim.lookTargets[0].object == other.id);
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True);
    CHECK(sim.look.following() == 0);
    code.add(kObjectGroup, 0x1002, bhav({[&] { Instruction slow = look; slow.operands[4] = 0; return slow; }()}));
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::Error);
    // STOP doesn't read its target, so one naming a local the tree doesn't have still works, as the
    // chessboard's Practice/Join ends.
    Instruction stopOnLocal = stop;
    stopOnLocal.operands[1] = 0x19;
    stopOnLocal.operands[2] = 3;
    code.add(kObjectGroup, 0x1003, bhav({stopOnLocal}));
    CHECK(vm.run(sim, kObjectGroup, 0x1003).outcome == Outcome::True);
    stopOnLocal.operands[0] = 0;
    code.add(kObjectGroup, 0x1004, bhav({stopOnLocal}));
    CHECK(vm.run(sim, kObjectGroup, 0x1004).outcome == Outcome::Error);
}

void lookAtRefusesWhatTheHeadCannotReach() {
    Instruction look = primitiveCall(0x006E, T, F);
    look.operands[1] = 0x0A;
    look.operands[4] = look.operands[5] = 22;
    look.operands[14] = 1;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({look}));
    look.operands[0] = 0x40;
    code.add(kObjectGroup, 0x1001, bhav({look}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& other = world.create(kObjectGroup, typed(0x52525252, ts2::sim::kPersonType));
    std::optional<bool> reaches = false;
    ts2::sim::LookTarget asked;
    world.setLookReach([&](const ts2::sim::SimObject&, const ts2::sim::LookTarget& target) {
        asked = target;
        return reaches;
    });
    Vm vm(code, {}, &world);
    sim.thread.stackObjectId = other.id;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::False);
    CHECK(sim.lookTargets.empty() && sim.look.following() == 0 && sim.personData[0x29] == 0);
    CHECK(asked.object == other.id && asked.pointKind == 1);
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True && sim.lookTargets.size() == 1);
    reaches.reset();
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
}

void tooManyLooksAtOnceAreAnError() {
    Instruction stop = primitiveCall(0x006E, T, F);
    stop.operands[0] = 0x01;
    stop.operands[4] = stop.operands[5] = 22;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({stop}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    const auto calls = [&](int n) {
        while (n-- > 1) {
            CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
        }
        return vm.run(sim, kObjectGroup, 0x1000).outcome;
    };
    CHECK(calls(25) == Outcome::True);
    world.advanceClock(33);
    CHECK(calls(25) == Outcome::True);
    CHECK(calls(1) == Outcome::Error);
}

void lookAtRefusesAnotherRoom() {
    MemoryCodeSource code;
    for (const std::uint8_t flags : {std::uint8_t{0}, std::uint8_t{0x20}}) {
        Instruction look = primitiveCall(0x006E, T, F);
        look.operands[0] = flags;
        look.operands[1] = 0x0A;
        look.operands[4] = look.operands[5] = 22;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x1000 + flags), bhav({look}));
    }
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& other = world.create(kObjectGroup, typed(0x52525252, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    sim.thread.stackObjectId = other.id;
    sim.data[0x1D] = 2;
    other.data[0x1D] = 3;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::False && sim.look.following() == 0 && sim.lookTargets.empty());
    CHECK(vm.run(sim, kObjectGroup, 0x1020).outcome == Outcome::True && sim.look.following() == 1 && !sim.lookTargets[0].checksRoom);
    other.data[0x1D] = 2;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && sim.look.following() == 2);
}

// Animate Overlay byte 15 flag 0x01 flips the overlay by temp 3 in place of byte 2's flag, as a bed's
// clip follows the side the Sim gets in on.
void animateOverlayFlipsFromTemp3() {
    Instruction overlay;
    overlay.opcode = 0x006B;
    overlay.trueTarget = T;
    overlay.falseTarget = E;
    overlay.operands[2] = 0x01;
    overlay.operands[3] = 32;
    overlay.operands[6] = 0x03;  // my object id
    overlay.operands[7] = 0x0B;
    overlay.operands[9] = 0x81;
    overlay.operands[15] = 0x01;
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x81, {"o2a-dbl-bed-relax-getin-start"});
    code.add(kObjectGroup, 0x1000, bhav({overlay}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 3041.0f; });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    sim.thread.temps[3] = 0;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    sim.thread.temps[3] = 1;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(sim.overlays.size() == 2 && !sim.overlays[0].flipped && sim.overlays[1].flipped);
}

// Animate Overlay's object list 0x86 is read from my age's object list first, as a child's bed
// covers play the child clip, and from 0x86 itself when that entry names no animation.
void animateOverlayObjectListUsesTheAgeList() {
    Instruction overlay;
    overlay.opcode = 0x006B;
    overlay.trueTarget = T;
    overlay.falseTarget = E;
    overlay.operands[2] = 0x04;  // entry from param 0
    overlay.operands[3] = 32;
    overlay.operands[6] = 0x03;  // my object id
    overlay.operands[7] = 0x0B;
    overlay.operands[9] = 0x86;
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x86, {"o2a-doublebed-sheets-getin", "o2a-doublebed-sheets-getout-stop"});
    code.addStrings(kObjectGroup, 0x192, {"o2c-dbl-getin", "-"});
    code.add(kObjectGroup, 0x1000, bhav({overlay}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        if (name == "-") return std::nullopt;
        return 1000.0f;
    });
    Vm vm(code, {}, &world);
    const auto plays = [&](std::int16_t age, std::int16_t entry) {
        auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
        sim.personData[0x3A] = age;
        const std::array<std::int16_t, 4> args{entry, 0, 0, 0};
        vm.run(sim, kObjectGroup, 0x1000, args);
        return sim.overlays.empty() ? std::string() : sim.overlays.back().name;
    };
    CHECK(plays(5, 0) == "o2c-dbl-getin");
    CHECK(plays(5, 1) == "o2a-doublebed-sheets-getout-stop");
    CHECK(plays(30, 0) == "o2a-doublebed-sheets-getin");
}

void anOverlayOnAnObjectIsNamedForTheSimInTemp5() {
    constexpr std::uint32_t kCallerGroup = 0x7F000B0B;
    Instruction overlay;
    overlay.opcode = 0x006B;
    overlay.trueTarget = T;
    overlay.falseTarget = E;
    overlay.operands[2] = 0x04;  // entry from param 0
    overlay.operands[3] = 32;
    overlay.operands[6] = 0x0A;  // the stack object
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x86, {"o-adult", "", ""});
    code.addStrings(kObjectGroup, 0x192, {"o-child", "", ""});
    code.addStrings(kSemiGroup, 0x86, {"", "o-semi-adult", ""});
    code.addStrings(kSemiGroup, 0x192, {"", "o-semi-child", ""});
    code.addStrings(kCallerGroup, 0x86, {"o-caller", "", ""});
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    auto& child = world.create(kCallerGroup, typed(0x51515151, ts2::sim::kPersonType));
    child.personData[0x3A] = 5;
    auto& bed = world.create(kObjectGroup, typed(kFridgeGuid));
    const auto plays = [&](std::int16_t entry, std::uint8_t flags, std::int16_t forSim, std::uint8_t list = 0x86) {
        overlay.operands[9] = list;
        overlay.operands[15] = flags;
        code.add(kCallerGroup, 0x1000, bhav({overlay}));
        child.thread.stackObjectId = bed.id;
        child.thread.temps[5] = forSim;
        bed.overlays.clear();
        const std::array<std::int16_t, 4> args{entry, 0, 0, 0};
        const auto result = Vm(code, {}, &world).run(child, kCallerGroup, 0x1000, args);
        return result.outcome != Outcome::True ? std::string("error") : bed.overlays.empty() ? std::string() : bed.overlays.back().name;
    };
    CHECK(plays(0, 0, child.id) == "o-adult");
    CHECK(plays(0, 0x04, child.id) == "o-child");
    CHECK(plays(0, 0x04, child.id, 0x81) == "o-child");
    CHECK(plays(1, 0, 0) == "o-semi-adult");
    CHECK(plays(1, 0x04, child.id) == "o-semi-child");
    CHECK(plays(0, 0x40, 0) == "o-caller");
    CHECK(plays(2, 0, 0) == "error");
    CHECK(plays(0, 0x04, bed.id) == "error");
    CHECK(plays(0, 0x04, 999) == "error");
    CHECK(plays(0, 0, 0, 0x80) == "error");
}

// Animate Sim list 0x80 names the clip as Animate Overlay's: my age's list in the global group.
void animateSimSpecialListUsesTheGlobalAgeLists() {
    Instruction animate;
    animate.opcode = 0x006A;
    animate.trueTarget = T;
    animate.falseTarget = E;
    animate.operands[0] = 1;
    animate.operands[3] = 32;
    animate.operands[6] = 0x80;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x81, {"a-noExpression", "a-sit-crossleg"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x82, {"a-noExpression", "c-sit-crossleg"});
    code.addStrings(kObjectGroup, 0x80, {"", "own-list"});
    code.add(kObjectGroup, 0x1000, bhav({animate}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 500.0f; });
    Vm vm(code, {}, &world);
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 8;
    vm.run(sim, kObjectGroup, 0x1000);
    CHECK(sim.animation && sim.animation->name == "c-sit-crossleg");
}

// Limb IK: a leg's and an arm's ends land on targets that are only animation channels, and an arm's
// hand takes the target's orientation.
void overlayEventsReachTheirTree() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kMyData, 0x21, op::kAdd, owner::kParam, 0, 1, E),
        expr(owner::kMyData, 0x22, op::kAdd, owner::kParam, 2, 2, E),
        expr(owner::kMyData, 0x20, op::kAdd, owner::kLiteral, 1, 3, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 50, T, E),
    }, 5));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    ts2::sim::PlayingOverlay overlay;
    overlay.name = "a-idle";
    overlay.lengthMs = 1000;
    overlay.startMs = world.clockMs();
    overlay.eventTree = 0x1001;
    overlay.codeOwner = kObjectGroup;
    sim.overlays.push_back(overlay);
    int stops = 0;
    const auto tell = [&] { ts2::sim::tellOverlayEvents(world, vm, sim.id, [&](const ts2::sim::RunResult&) { ++stops; }); };
    sim.thread.temps[0] = 7;
    world.advanceClock(700);
    tell();
    CHECK(sim.data[0x21] == 0 && sim.overlays.size() == 1);
    // Between ticks, at the animation clock's time.
    ts2::sim::tellOverlayEvents(world, vm, sim.id, [&](const ts2::sim::RunResult&) { ++stops; }, 770);
    CHECK(sim.data[0x21] == 9997 && sim.data[0x22] == 77 && sim.overlays[0].blendingOut);
    std::fill_n(sim.data.begin() + 0x20, 3, std::int16_t{0});
    sim.overlays[0].blendingOut = false;
    world.advanceClock(100);
    tell();
    CHECK(sim.data[0x21] == 9997 && sim.data[0x22] == 80 && sim.data[0x20] == 1 && sim.overlays[0].blendingOut);
    tell();
    CHECK(sim.data[0x21] == 9997);
    world.advanceClock(200);
    tell();
    CHECK(sim.data[0x21] == 9997 + 9998 + 9999 && sim.data[0x22] == 280 && sim.data[0x20] == 3 && sim.overlays.empty() && stops == 0);
    CHECK(sim.thread.temps[0] == 7);
}

void eventTreesHearThePlaysLeft() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kMyData, 0x20, op::kAssign, owner::kParam, 3, T, E)}, 5));
    code.add(kObjectGroup, 0x1002, bhav({expr(owner::kMyData, 0x20, op::kAssign, owner::kParam, 3, T, E)}, 5));
    ts2::sim::World world;
    world.setAnimationEvents([](const std::string&) -> const std::vector<ts2::sim::AnimationEvent>& {
        static const std::vector<ts2::sim::AnimationEvent> marks{{200, 601}};
        return marks;
    });
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    ts2::sim::PlayingOverlay overlay;
    overlay.name = "a-idle";
    overlay.startMs = world.clockMs();
    overlay.eventTree = 0x1001;
    overlay.codeOwner = kObjectGroup;
    overlay.plays = 3;
    overlay.lengthMs = 3000;
    sim.overlays.push_back(overlay);
    const auto left = [&](double afterMs) {
        world.advanceClock(afterMs);
        ts2::sim::tellOverlayEvents(world, vm, sim.id, [](const ts2::sim::RunResult&) {});
        return sim.data[0x20];
    };
    CHECK(left(300) == 3);
    CHECK(left(1000) == 2);
    CHECK(left(1000) == 1);
    CHECK(left(1000) == 1 && sim.overlays.empty());
    overlay.startMs = world.clockMs();
    overlay.plays = -1;
    sim.overlays.push_back(overlay);
    CHECK(left(300) == -1);
    CHECK(left(1000) == -1);
    sim.overlays.clear();

    ts2::sim::PlayingAnimation clip;
    clip.name = "o-spin";
    clip.startMs = world.clockMs();
    clip.loops = clip.tellsEnd = true;
    clip.plays = 2;
    clip.lengthMs = 2000;
    clip.eventTree = 0x1002;
    clip.eventCodeOwner = kObjectGroup;
    sim.animation = clip;
    const auto clipLeft = [&](double afterMs) {
        world.advanceClock(afterMs);
        ts2::sim::tellAnimateSimEvents(world, vm, sim.id, [](const ts2::sim::RunResult&) {}, world.clockMs());
        return sim.data[0x20];
    };
    CHECK(clipLeft(300) == 2);
    CHECK(clipLeft(1000) == 1);
}

// An overlay tells its clip's own events as it plays past them, again each play, and one restored
// from a save doesn't tell again what it told before the save.
void overlaysTellTheirClipsEvents() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kMyData, 0x21, op::kAdd, owner::kParam, 0, 1, E),
        expr(owner::kMyData, 0x20, op::kAdd, owner::kLiteral, 1, T, E),
    }, 5));
    ts2::sim::World world;
    world.setAnimationEvents([](const std::string& name) -> const std::vector<ts2::sim::AnimationEvent>& {
        static const std::vector<ts2::sim::AnimationEvent> carry{{200, 601}, {500, 602}}, none;
        return name == "c2o-carry" ? carry : none;
    });
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    ts2::sim::PlayingOverlay overlay;
    overlay.name = "c2o-carry";
    overlay.lengthMs = 1000;
    overlay.startMs = world.clockMs();
    overlay.eventTree = 0x1001;
    overlay.codeOwner = kObjectGroup;
    sim.overlays.push_back(overlay);
    const auto tell = [&] { ts2::sim::tellOverlayEvents(world, vm, sim.id, [](const ts2::sim::RunResult&) {}); };
    world.advanceClock(100);
    tell();
    CHECK(sim.data[0x20] == 0);
    world.advanceClock(150);
    tell();
    tell();
    CHECK(sim.data[0x21] == 601 && sim.data[0x20] == 1);
    world.advanceClock(550);
    tell();
    CHECK(sim.data[0x21] == 601 + 602 + 9997 && sim.data[0x20] == 3);
    // Played twice.
    std::fill_n(sim.data.begin() + 0x20, 3, std::int16_t{0});
    sim.overlays.clear();
    overlay.startMs = world.clockMs();
    overlay.plays = 2;
    overlay.lengthMs = 2000;
    sim.overlays.push_back(overlay);
    world.advanceClock(1300);
    tell();
    CHECK(sim.data[0x21] == 601 + 602 + 601 && sim.data[0x20] == 3);
    world.advanceClock(700);
    tell();
    CHECK(sim.data[0x21] == 2 * (601 + 602) + 9997 + 9998 + 9999 && sim.data[0x20] == 7 && sim.overlays.empty());
    // Played until stopped: no fades.
    std::fill_n(sim.data.begin() + 0x20, 3, std::int16_t{0});
    overlay.startMs = world.clockMs();
    overlay.plays = -1;
    overlay.lengthMs = std::numeric_limits<float>::infinity();
    sim.overlays.push_back(overlay);
    world.advanceClock(2400);
    tell();
    CHECK(sim.data[0x21] == 3 * 601 + 2 * 602 && sim.data[0x20] == 5 && sim.overlays.size() == 1);
    // Restored from a save in its third play, after that play's first mark: only the marks after it.
    std::fill_n(sim.data.begin() + 0x20, 3, std::int16_t{0});
    sim.overlays.clear();
    overlay.startMs = world.clockMs() - 2300;
    overlay.restoredAtMs = world.clockMs();
    sim.overlays.push_back(overlay);
    world.advanceClock(1000);
    tell();
    CHECK(sim.data[0x21] == 602 + 601 && sim.data[0x20] == 2);
    sim.overlays.clear();
    overlay.restoredAtMs.reset();
    overlay.lengthMs = 1000;
    // Restored from a save 300 ms in: its first mark was told before the save and isn't told again.
    std::fill_n(sim.data.begin() + 0x20, 3, std::int16_t{0});
    overlay.plays = 1;
    overlay.startMs = world.clockMs() - 300;
    overlay.restoredAtMs = world.clockMs();
    sim.overlays.push_back(overlay);
    world.advanceClock(300);
    tell();
    CHECK(sim.data[0x21] == 602 && sim.data[0x20] == 1);
}

// Two overlays of the same clip started together each tell their own events.
void sameOverlaysTellTheirOwnEvents() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kMyData, 0x20, op::kAdd, owner::kLiteral, 1, T, E)}, 5));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    ts2::sim::PlayingOverlay overlay;
    overlay.name = "a-idle";
    overlay.lengthMs = 1000;
    overlay.startMs = world.clockMs();
    overlay.eventTree = 0x1001;
    overlay.codeOwner = kObjectGroup;
    sim.overlays = {overlay, overlay};
    world.advanceClock(800);
    ts2::sim::tellOverlayEvents(world, vm, sim.id, [](const ts2::sim::RunResult&) {});
    CHECK(sim.data[0x20] == 2 && sim.overlays.size() == 2 && sim.overlays[0].blendingOut && sim.overlays[1].blendingOut);
    world.advanceClock(200);
    ts2::sim::tellOverlayEvents(world, vm, sim.id, [](const ts2::sim::RunResult&) {});
    CHECK(sim.data[0x20] == 6 && sim.overlays.empty());
}

// Animate Sim's event tree hears each SimAntics event of its clip once its time has played, in
// order, with (event, the stack object it started with, percent played, 1, 0), then the clip's end:
// 9997 as it starts fading out, 9998 and 9999 at its end. The tree comes from the starting tree's
// code owner, and my temps are put back after it.
void animateSimEventsReachTheirTree() {
    Instruction animate;
    animate.opcode = 0x006A;
    animate.trueTarget = T;
    animate.falseTarget = E;
    animate.operands[3] = 32;
    animate.operands[4] = 0x01;
    animate.operands[5] = 0x10;
    animate.operands[6] = 0x81;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x81, {"a2o-book-get"});
    code.add(kObjectGroup, 0x1000, bhav({animate}));
    // Data 0x20 += event, data 0x21 = the stack object, data 0x22 = percent, and temp 5 = 7.
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kMyData, 0x20, op::kAdd, owner::kParam, 0, 1, E),
        expr(owner::kMyData, 0x21, op::kAssign, owner::kParam, 1, 2, E),
        expr(owner::kMyData, 0x22, op::kAssign, owner::kParam, 2, 3, E),
        expr(owner::kTemp, 5, op::kAssign, owner::kLiteral, 7, T, E),
    }, 5));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    world.setAnimationEvents([](const std::string& name) -> const std::vector<ts2::sim::AnimationEvent>& {
        static const std::vector<ts2::sim::AnimationEvent> book{{200, 2}, {600, 5}}, none;
        return name == "a2o-book-get" ? book : none;
    });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    const std::int16_t first = world.create(kObjectGroup, typed(kFridgeGuid)).id;
    const std::int16_t second = world.create(kObjectGroup, typed(kFridgeGuid)).id;
    sim.thread.stackObjectId = first;
    Vm vm(code, {}, &world);
    int stops = 0;
    const auto tell = [&] { ts2::sim::tellAnimateSimEvents(world, vm, sim.id, [&](const ts2::sim::RunResult&) { ++stops; }, world.clockMs()); };
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::Sleeping);
    sim.thread.stackObjectId = second;
    world.advanceClock(100);
    tell();
    CHECK(sim.data[0x20] == 0);
    world.advanceClock(150);
    tell();
    CHECK(sim.data[0x20] == 2 && sim.data[0x21] == first && sim.data[0x22] == 25 && sim.thread.temps[5] == 0);
    tell();
    CHECK(sim.data[0x20] == 2);
    world.advanceClock(800);
    tell();
    CHECK(sim.data[0x20] == 2 + 5 + 9997 + 9998 + 9999 && sim.data[0x22] == 100 && stops == 0);
    // The Animate Sim still ends with its clip.
    CHECK(vm.resume(sim).outcome == Outcome::True && !sim.animation);

    // Once the stack object the clip started with is deleted, its tree hears nothing more, its end
    // included.
    sim.data[0x20] = 0;
    sim.thread.stackObjectId = first;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::Sleeping);
    world.advanceClock(250);
    tell();
    CHECK(sim.data[0x20] == 2);
    world.remove(*world.find(first));
    world.advanceClock(800);
    tell();
    CHECK(sim.data[0x20] == 2 && stops == 0);
}

// Animate Sim clips' end events as the game tells them: a clip with no fade out (byte 2 flag 0x40)
// tells no 9997, only 9998 and 9999 at its end. A clip the next Animate Sim replaces while it fades
// out hears -1 then, after its 9997, and still 9998 and 9999 at its own end.
void animateSimEndEventsFollowTheFade() {
    Instruction first;
    first.opcode = 0x006A;
    first.trueTarget = 1;
    first.falseTarget = E;
    first.operands[3] = 32;
    first.operands[4] = 0x01;
    first.operands[5] = 0x10;
    first.operands[6] = 0x81;
    Instruction second = first;
    second.trueTarget = T;
    second.operands[0] = 1;
    second.operands[4] = 0;
    second.operands[5] = 0;
    Instruction noFade = first;
    noFade.trueTarget = T;
    noFade.operands[2] = 0x40;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x81, {"a2o-book-get", "a2o-book-put"});
    code.add(kObjectGroup, 0x1000, bhav({first, second}));
    code.add(kObjectGroup, 0x1002, bhav({noFade}));
    // Counts the events in my data 0x30 and shifts them through data 0x20-0x23, the latest at 0x20.
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kMyData, 0x30, op::kAdd, owner::kLiteral, 1, 1, E),
        expr(owner::kMyData, 0x23, op::kAssign, owner::kMyData, 0x22, 2, E),
        expr(owner::kMyData, 0x22, op::kAssign, owner::kMyData, 0x21, 3, E),
        expr(owner::kMyData, 0x21, op::kAssign, owner::kMyData, 0x20, 4, E),
        expr(owner::kMyData, 0x20, op::kAssign, owner::kParam, 0, T, E),
    }, 5));
    for (const bool replaced : {true, false}) {
        ts2::sim::World world;
        world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
        world.setAnimationEvents([](const std::string&) -> const std::vector<ts2::sim::AnimationEvent>& {
            static const std::vector<ts2::sim::AnimationEvent> none;
            return none;
        });
        auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
        Vm vm(code, {}, &world);
        const auto tell = [&] { ts2::sim::tellAnimateSimEvents(world, vm, sim.id, [](const ts2::sim::RunResult&) {}, world.clockMs()); };
        CHECK(vm.run(sim, kObjectGroup, replaced ? 0x1000 : 0x1002).outcome == Outcome::Sleeping);
        for (int step = 0; step < 40; ++step) {
            world.advanceClock(33);
            tell();
            vm.resume(sim);
        }
        if (replaced) {
            CHECK(sim.data[0x30] == 4 && sim.data[0x23] == 9997 && sim.data[0x22] == -1 && sim.data[0x21] == 9998 && sim.data[0x20] == 9999);
        } else {
            CHECK(sim.data[0x30] == 2 && sim.data[0x21] == 9998 && sim.data[0x20] == 9999);
        }
    }
}

void urgentInteractionsEndInterruptibleAnimations() {
    using ts2::sim::QueuedInteraction;
    const auto withPriority = [](std::int16_t priority) {
        QueuedInteraction q;
        q.priority = priority;
        return q;
    };
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x81, {"a2o-book-get"});
    for (const std::uint8_t flags : {std::uint8_t{0x00}, std::uint8_t{0x08}}) {
        Instruction animate = primitiveCall(0x006A, T, F);
        animate.operands[2] = flags;
        animate.operands[3] = 32;
        animate.operands[6] = 0x81;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x1000 + flags), bhav({animate}));
    }
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 2000.0f; });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& partner = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    const auto after = [&](std::uint16_t tree, int ms = 500) {
        sim.animation.reset();
        sim.ending.reset();
        sim.thread = {};
        CHECK(vm.run(sim, kObjectGroup, tree).outcome == Outcome::Sleeping);
        world.advanceClock(ms);
        return vm.resume(sim).outcome;
    };
    sim.running = withPriority(50);
    CHECK(after(0x1008) == Outcome::Sleeping);
    sim.queue.push_back(withPriority(50));
    CHECK(after(0x1008) == Outcome::Sleeping);
    sim.running->cancelled = true;
    CHECK(after(0x1008) == Outcome::Sleeping);
    sim.queue.front().priority = 51;
    CHECK(after(0x1000) == Outcome::Sleeping);
    CHECK(after(0x1008) == Outcome::False && !sim.animation && sim.ending && sim.ending->interrupted);
    CHECK(sim.ending && std::fabs(sim.ending->lengthMs - 733.33f) < 0.1f && sim.ending->fadingOut(world.clockMs()));
    CHECK(after(0x1008, 1900) == Outcome::False && sim.ending && !sim.ending->interrupted && sim.ending->lengthMs == 2000);
    CHECK(after(0x1000, 1900) == Outcome::True);
    sim.running->priority = 51;
    CHECK(after(0x1008) == Outcome::Sleeping);
    sim.queue.clear();
    CHECK(after(0x1008) == Outcome::False);
    sim.running->cancelled = false;
    CHECK(after(0x1008) == Outcome::Sleeping);
    sim.running->partner = partner.id;
    partner.running = withPriority(50);
    partner.running->cancelled = true;
    CHECK(after(0x1008) == Outcome::False);
}

// Animate Stop: by kind (overlays) and priority (layers 2p-2, 2p-1) at once, telling the overlay's event
void animateStopEndsOverlaysByKindAndPriority() {
    auto stop = [](std::uint8_t flags, std::uint8_t kind, std::uint8_t priority) {
        Instruction in;
        in.opcode = 0x006C;
        in.trueTarget = T;
        in.falseTarget = F;
        const std::uint8_t bytes[] = {0, 0, flags, owner::kMyData, 0x0B, 0, 0x86, kind, priority};
        std::copy(std::begin(bytes), std::end(bytes), in.operands.begin());
        return in;
    };
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({stop(0x40, 1, 1)}));
    code.add(kObjectGroup, 0x1001, bhav({stop(0x42, 3, 0)}));
    // Data 0x20 gets the event, data 0x21 counts them and data 0x22 gets the percent.
    code.add(kObjectGroup, 0x1234, bhav({
        expr(owner::kMyData, 0x20, op::kAssign, owner::kParam, 0, 1, E),
        expr(owner::kMyData, 0x21, op::kAdd, owner::kLiteral, 1, 2, E),
        expr(owner::kMyData, 0x22, op::kAssign, owner::kParam, 2, 3, E),
        expr(owner::kMyData, 0x23, op::kAdd, owner::kParam, 4, T, E),
    }, 5));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    for (const auto& [name, priority] : std::vector<std::pair<std::string, std::uint8_t>>{{"a-low", std::uint8_t{0}}, {"a-high", std::uint8_t{2}}}) {
        ts2::sim::PlayingOverlay overlay;
        overlay.name = name;
        overlay.priority = priority;
        overlay.lengthMs = 4000;
        overlay.eventTree = 0x1234;
        overlay.codeOwner = kObjectGroup;
        sim.overlays.push_back(overlay);
    }
    Vm vm(code, {}, &world);
    world.advanceClock(1000);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(sim.overlays.size() == 1 && sim.overlays[0].name == "a-high");
    CHECK(sim.data[0x20] == -1 && sim.data[0x21] == 1 && sim.data[0x22] == 25);
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True);
    CHECK(sim.data[0x21] == 1);
    CHECK(sim.overlays.size() == 1 && sim.overlays[0].stopped && std::fabs(sim.overlays[0].lengthMs - 1233.33f) < 0.1f);
    const auto tell = [&] { ts2::sim::tellOverlayEvents(world, vm, sim.id, [](const ts2::sim::RunResult&) {}); };
    tell();
    CHECK(sim.data[0x21] == 3 && sim.data[0x20] == 9997 && sim.data[0x22] == 25 && sim.data[0x23] == 3);
    world.advanceClock(300);
    tell();
    CHECK(sim.overlays.empty() && sim.data[0x21] == 4 && sim.data[0x20] == 9999 && sim.data[0x23] == 4);

    // By category (kind 5, idle): only the overlays whose entry says "(idle)" fade out.
    CHECK(ts2::content::animationCategory("a-idle-neutral-armsside-wtc-breatheloop(idle)") == 4);
    CHECK(ts2::content::animationCategory("a-idle-neutral-armsside-wtc-breatheloop") == 1);
    CHECK(ts2::content::animationCategory("c2o-VGS-carry(Carry)") == 3);
    CHECK(ts2::content::animationCategory("x(facial idle)") == 8 && ts2::content::animationCategory("x(nonsense)") == 0);
    code.add(kObjectGroup, 0x1002, bhav({stop(0x42, 5, 0)}));
    for (const auto& [name, category] : std::vector<std::pair<std::string, std::uint8_t>>{{"a-breathe", std::uint8_t{4}}, {"a-wave", std::uint8_t{1}}}) {
        ts2::sim::PlayingOverlay overlay;
        overlay.name = name;
        overlay.category = category;
        overlay.lengthMs = 3000;
        overlay.startMs = world.clockMs();
        sim.overlays.push_back(overlay);
    }
    Vm idleStop(code, {}, &world);
    world.advanceClock(42);
    CHECK(idleStop.run(sim, kObjectGroup, 0x1002).outcome == Outcome::True);
    CHECK(sim.overlays.size() == 2 && sim.overlays[0].stopped && !sim.overlays[1].stopped);
    // Stopped 42 ms into its 233.33 ms fade in, it falls from the share it had then.
    CHECK(sim.overlays[0].stoppedAt && std::fabs(*sim.overlays[0].stoppedAt - 42.0f / 233.33f) < 0.01f);
}

void stoppedOverlaysTellTheirMarksAndEnd() {
    Instruction stop;
    stop.opcode = 0x006C;
    stop.trueTarget = T;
    stop.falseTarget = F;
    const std::uint8_t bytes[] = {0, 0, 0x42, owner::kMyData, 0x0B, 0, 0x86, 3, 0};
    std::copy(std::begin(bytes), std::end(bytes), stop.operands.begin());
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({stop}));
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kMyData, 0x21, op::kAdd, owner::kParam, 0, 1, E),
        expr(owner::kMyData, 0x20, op::kAdd, owner::kLiteral, 1, 2, E),
        expr(owner::kMyData, 0x22, op::kAdd, owner::kParam, 4, T, E),
    }, 5));
    ts2::sim::World world;
    world.setAnimationEvents([](const std::string&) -> const std::vector<ts2::sim::AnimationEvent>& {
        static const std::vector<ts2::sim::AnimationEvent> marks{{200, 601}, {950, 602}};
        return marks;
    });
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& other = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    ts2::sim::PlayingOverlay overlay;
    overlay.name = "a-idle";
    overlay.lengthMs = 1000;
    overlay.plays = -1;
    overlay.eventTree = 0x1001;
    overlay.codeOwner = kObjectGroup;
    overlay.stackObject = other.id;
    const auto start = [&] {
        sim.overlays.clear();
        overlay.startMs = world.clockMs();
        sim.overlays.push_back(overlay);
    };
    const auto tell = [&] {
        std::fill_n(sim.data.begin() + 0x20, 3, std::int16_t{0});
        ts2::sim::tellOverlayEvents(world, vm, sim.id, [](const ts2::sim::RunResult&) {});
    };
    const auto stopNow = [&] { return vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True; };
    start();
    world.advanceClock(900);
    tell();
    CHECK(sim.data[0x21] == 601 && sim.data[0x22] == 0);
    CHECK(stopNow());
    tell();
    CHECK(sim.data[0x21] == 9997 - 1 && sim.data[0x22] == 2);
    world.advanceClock(300);
    tell();
    CHECK(sim.data[0x20] == 3 && sim.data[0x22] == 3 && sim.overlays.empty());
    CHECK(sim.data[0x21] == static_cast<std::int16_t>(602 + 9998 + 9999));
    start();
    CHECK(stopNow());
    tell();
    CHECK(sim.data[0x20] == 2 && sim.data[0x21] == 9998 && sim.overlays.empty());
    start();
    world.advanceClock(500);
    tell();
    CHECK(stopNow());
    world.remove(other);
    tell();
    CHECK(sim.data[0x20] == 0 && sim.overlays.size() == 1);
}

// Animate Stop by name finds the clip as the start does: a teen's entry naming a clip the game
// doesn't have falls back to the adult list, so the adult clip a teen was given stops.
void animateStopByNameFallsBackToTheAdultClip() {
    Instruction stop;
    stop.opcode = 0x006C;
    stop.trueTarget = T;
    stop.falseTarget = F;
    const std::uint8_t bytes[] = {0, 0, 0x40, owner::kMyData, 0x0B, 0, 0x81, 0, 0};
    std::copy(std::begin(bytes), std::end(bytes), stop.operands.begin());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x81, {"a-idle-breatheLoop50"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x8A, {"t-idle-breatheLoop50"});
    code.add(kObjectGroup, 0x1000, bhav({stop}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        if (name == "a-idle-breatheLoop50") return 1000.0f;
        return std::nullopt;
    });
    auto& teen = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    teen.personData[0x3A] = 17;
    ts2::sim::PlayingOverlay overlay;
    overlay.name = "a-idle-breatheLoop50";
    overlay.priority = 1;
    overlay.lengthMs = 3000;
    teen.overlays.push_back(overlay);
    Vm vm(code, {}, &world);
    CHECK(vm.run(teen, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(teen.overlays.empty());
}

// Animate Stop list 0x80 names the clip as Animate Overlay names it, for me: an adult putting a
// toddler down stops the carry pose it laid on the toddler. Only a Sim's animations stop this way.
void animateStopSpecialListNamesTheClipForMe() {
    Instruction stop;
    stop.opcode = 0x006C;
    stop.trueTarget = T;
    stop.falseTarget = E;
    const std::uint8_t bytes[] = {0, 0, 0, owner::kStackObjectId, 0, 0, 0x80, 0, 0};
    std::copy(std::begin(bytes), std::end(bytes), stop.operands.begin());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x81, {"p2a-carry"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x89, {"p-other"});
    code.addStrings(kObjectGroup, 0x80, {"own-list"});
    code.add(kObjectGroup, 0x1000, bhav({stop}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    auto& adult = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    adult.personData[0x3A] = 30;
    auto& toddler = world.create(kObjectGroup, typed(0x51515152, ts2::sim::kPersonType));
    toddler.personData[0x3A] = 2;
    ts2::sim::PlayingOverlay overlay;
    overlay.name = "p2a-carry";
    overlay.priority = 2;
    overlay.plays = -1;
    toddler.overlays.push_back(overlay);
    Vm vm(code, {}, &world);
    adult.thread.stackObjectId = toddler.id;
    CHECK(vm.run(adult, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(toddler.overlays.empty());
    auto& chair = world.create(kObjectGroup, typed(kFridgeGuid));
    adult.thread.stackObjectId = chair.id;
    CHECK(vm.run(adult, kObjectGroup, 0x1000).outcome == Outcome::Error);
}

// Animate Object plays its clip once, or temp 1 times with byte 2 flag 0x20, where -1 (the
// plumbob's Main) keeps it playing until Animate Stop gives it the time it played. A count of 0 or
// below -1 is an error.
void animateObjectPlaysUntilStopped() {
    auto animate = [](std::uint8_t flags) {
        Instruction in;
        in.opcode = 0x0069;
        in.trueTarget = T;
        in.falseTarget = E;
        const std::uint8_t bytes[] = {0x01, 0x00, flags, 0x20, 0x00, 0x00, owner::kMyData, 0x0B, 0x00, 0x00, 0x10};
        std::copy(std::begin(bytes), std::end(bytes), in.operands.begin());
        return in;
    };
    Instruction stop;
    stop.opcode = 0x006C;
    stop.trueTarget = T;
    stop.falseTarget = E;
    const std::uint8_t stopBytes[] = {0x01, 0x00, 0x00, owner::kMyData, 0x0B, 0x00, 0x86, 0x00};
    std::copy(std::begin(stopBytes), std::end(stopBytes), stop.operands.begin());
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x86, {"o-spin-pose", "o-spin"});
    code.add(kObjectGroup, 0x1000, bhav({animate(0x20)}));
    code.add(kObjectGroup, 0x1001, bhav({animate(0x00)}));
    code.add(kObjectGroup, 0x1002, bhav({stop}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        return name == "o-spin" ? std::optional<float>(2316.0f) : std::nullopt;
    });
    auto& bob = world.create(kObjectGroup, definition("Bob", 0));
    Vm vm(code, {}, &world);
    CHECK(vm.run(bob, kObjectGroup, 0x1001).outcome == Outcome::True);
    CHECK(bob.animation && bob.animation->name == "o-spin" && !bob.animation->loops && bob.animation->speed == 1.0f);
    bob.thread.temps[1] = -1;
    CHECK(vm.run(bob, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(bob.animation && bob.animation->loops);
    world.advanceClock(5000);
    CHECK(bob.animation && !bob.animation->finished(world.clockMs()));
    CHECK(vm.run(bob, kObjectGroup, 0x1002).outcome == Outcome::True);
    CHECK(bob.animation && bob.animation->finished(world.clockMs()) && std::fabs(bob.animation->lengthMs - 5000.0f) < 1.0f);
    const float stopped = bob.animation->lengthMs;
    world.advanceClock(1000);
    CHECK(vm.run(bob, kObjectGroup, 0x1002).outcome == Outcome::True);
    CHECK(bob.animation && bob.animation->lengthMs == stopped);
    bob.thread.temps[1] = 3;
    CHECK(vm.run(bob, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(bob.animation && bob.animation->loops && std::fabs(bob.animation->lengthMs - 3 * 2316.0f) < 1.0f);
    for (const std::int16_t bad : {std::int16_t{0}, std::int16_t{-2}}) {
        bob.thread.temps[1] = bad;
        const RunResult r = vm.run(bob, kObjectGroup, 0x1000);
        CHECK(r.outcome == Outcome::Error && r.reason == "Invalid number of loops");
    }
}

// Animate Object byte 10 flags 0x04 and 0x08 only choose the start time, from the running object's
// last Animate Sim clip. The clip plays with flag 0x40 (not known yet) and 0x80 (not hurryable) too.
// "Read - Loop Reading" starts a book's page clips with byte 10 0xF6.
void animateObjectAtAKeptTimePlays() {
    auto animate = [](std::uint8_t more) {
        Instruction in;
        in.opcode = 0x0069;
        in.trueTarget = T;
        in.falseTarget = E;
        const std::uint8_t bytes[] = {0x01, 0x00, 0x00, 0x20, 0x00, 0x00, owner::kMyData, 0x0B, 0x00, 0x00, more};
        std::copy(std::begin(bytes), std::end(bytes), in.operands.begin());
        return in;
    };
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x86, {"o-book-carry", "o-book-read"});
    code.add(kObjectGroup, 0x1000, bhav({animate(0x04)}));
    code.add(kObjectGroup, 0x1001, bhav({animate(0x08)}));
    code.add(kObjectGroup, 0x1002, bhav({animate(0xF4)}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    auto& book = world.create(kObjectGroup, definition("Book", 0));
    Vm vm(code, {}, &world);
    // Unset, the clip starts now.
    for (const std::uint16_t tree : {std::uint16_t{0x1000}, std::uint16_t{0x1001}, std::uint16_t{0x1002}}) {
        book.animation.reset();
        CHECK(vm.run(book, kObjectGroup, tree).outcome == Outcome::True);
        CHECK(book.animation && book.animation->name == "o-book-read" && book.animation->startMs == world.clockMs());
    }
    // Flag 0x04 starts it where the running object's last Animate Sim clip ends, 0x08 where that one
    // began fading out, each only within 140 ms of now.
    const double now = world.clockMs();
    book.lastClip = ts2::sim::SimObject::LastClip{now + 100, now - 133, {}};
    const std::pair<std::uint16_t, double> starts[] = {{std::uint16_t{0x1000}, now + 100}, {std::uint16_t{0x1001}, now - 133}, {std::uint16_t{0x1002}, now + 100}};
    for (const auto& [tree, at] : starts) {
        book.animation.reset();
        CHECK(vm.run(book, kObjectGroup, tree).outcome == Outcome::True && book.animation->startMs == at);
    }
    book.lastClip = ts2::sim::SimObject::LastClip{now + 150, now - 150, {}};
    for (const std::uint16_t tree : {std::uint16_t{0x1000}, std::uint16_t{0x1001}}) {
        book.animation.reset();
        CHECK(vm.run(book, kObjectGroup, tree).outcome == Outcome::True && book.animation->startMs == now);
    }
}

// Object data 0x55, Hurry Speed: percent faster above 0, slower by the same share below.
void hurrySpeedGivesARate() {
    using ts2::sim::hurriedRate;
    CHECK(!hurriedRate(0));
    CHECK(hurriedRate(200) == 3.0f && hurriedRate(50) == 1.5f && hurriedRate(-100) == 0.5f);
    for (const int extreme : {-32768, 32767}) {
        const auto rate = hurriedRate(static_cast<std::int16_t>(extreme));
        CHECK(rate && std::isfinite(*rate) && *rate > 0);
    }
}

void hurriedClipsPlayOnFromTheirFrame() {
    const auto near = [](double a, double b) { return std::abs(a - b) < 0.01; };
    ts2::sim::PlayingAnimation clip;
    clip.startMs = 1000;
    clip.lengthMs = 4000;
    clip.fadeInMs = clip.fadeOutMs = 200;
    const auto frame = [](const auto& c, double now) { return (now - c.clipStartMs()) * c.speed; };

    auto fixed = clip;  // a walk or a clip marked not hurryable
    ts2::sim::hurryClip(fixed, 3, 2000);
    CHECK(fixed.speed == 1 && fixed.lengthMs == 4000 && !fixed.pace.fromMs);

    clip.pace.hurryRate = 1;
    auto fast = clip;
    ts2::sim::hurryClip(fast, 3, 2000);
    CHECK(near(fast.speed, 3) && near(fast.lengthMs, 2000) && fast.startMs == 1000 && fast.pace.fadesPast == 0);
    CHECK(near(frame(fast, 2000), 1000) && near(frame(fast, 3000), 4000));
    const auto once = fast;
    ts2::sim::hurryClip(fast, 3, 2500);  // at that rate already
    CHECK(fast.lengthMs == once.lengthMs && fast.pace.fromMs == once.pace.fromMs);
    ts2::sim::hurryClip(fast, 0.5f, 2500);  // 2500 ms into the clip, 1500 left at half speed
    CHECK(near(fast.speed, 0.5) && near(fast.lengthMs, 1500 + 3000) && near(frame(fast, 2500), 2500));

    auto ended = clip;
    ts2::sim::hurryClip(ended, 3, 5000);
    CHECK(ended.speed == 1 && ended.lengthMs == 4000);

    auto brief = clip;
    brief.lengthMs = 900;
    ts2::sim::hurryClip(brief, 3, 1000);
    CHECK(brief.pace.fadesPast == 0.5f && near(brief.lengthMs, 300 + 100));
    ts2::sim::hurryClip(brief, 9, 1000);
    CHECK(brief.pace.fadesPast == 1 && near(brief.lengthMs, 100 + 200));

    auto loop = clip;
    loop.lengthMs = std::numeric_limits<float>::infinity();
    ts2::sim::hurryClip(loop, 3, 2000);
    CHECK(near(loop.speed, 3) && std::isinf(loop.lengthMs) && near(frame(loop, 2000), 1000));
    ts2::sim::PlayingOverlay overlay;
    overlay.plays = -1;
    overlay.lengthMs = 500;
    overlay.pace.hurryRate = 1;
    ts2::sim::hurryClip(overlay, 2, 3000);
    CHECK(near(overlay.speed, 2) && overlay.lengthMs == 500 && near(frame(overlay, 3000), 3000));
}

void hurrySpeedChangesWhatAnObjectPlays() {
    constexpr std::size_t kHurrySpeed = 0x55;
    const auto primitive = [](std::uint16_t opcode, std::initializer_list<std::uint8_t> bytes) {
        Instruction in;
        in.opcode = opcode;
        in.trueTarget = T;
        in.falseTarget = E;
        std::copy(bytes.begin(), bytes.end(), in.operands.begin());
        return in;
    };
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x86, {"o-spin"});
    const auto object = [&](std::uint8_t flags) {
        return primitive(0x0069, {0x00, 0x00, 0x00, 0x20, 0x00, 0x00, owner::kMyData, 0x0B, 0x00, 0x00, flags});
    };
    const auto overlay = [&](std::uint8_t flags) {
        return primitive(0x006B, {0x00, 0x00, 0x00, 0x20, 0x00, 0x00, owner::kMyData, 0x0B, 0x00, 0x86, 0x64, 0x00, flags});
    };
    code.add(kObjectGroup, 0x1000, bhav({object(0x00)}));
    code.add(kObjectGroup, 0x1001, bhav({object(0x80)}));
    code.add(kObjectGroup, 0x1002, bhav({overlay(0x00)}));
    code.add(kObjectGroup, 0x1003, bhav({overlay(0x01)}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 3000.0f; });
    auto& spinner = world.create(kObjectGroup, definition("Spinner", 0));
    Vm vm(code, {}, &world);
    spinner.data[kHurrySpeed] = 200;
    CHECK(vm.run(spinner, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(vm.run(spinner, kObjectGroup, 0x1002).outcome == Outcome::True);
    CHECK(vm.run(spinner, kObjectGroup, 0x1003).outcome == Outcome::True);
    CHECK(spinner.animation && spinner.animation->speed == 1 && spinner.overlays.size() == 2);
    ts2::sim::hurryAnimations(spinner, world.clockMs());
    CHECK(spinner.animation->speed == 3 && std::abs(spinner.animation->lengthMs - 1000) < 0.01f);
    CHECK(spinner.overlays[0].speed == 3 && spinner.overlays[1].speed == 1);
    spinner.data[kHurrySpeed] = 0;
    ts2::sim::hurryAnimations(spinner, world.clockMs());
    CHECK(spinner.animation->speed == 3);
    spinner.data[kHurrySpeed] = 200;
    CHECK(vm.run(spinner, kObjectGroup, 0x1001).outcome == Outcome::True);
    ts2::sim::hurryAnimations(spinner, world.clockMs());
    CHECK(spinner.animation->speed == 1);
}

// Animate Overlay byte 15 flags 0x10 and 0x20 start the overlay where the running object's last
// Animate Sim clip ends or began fading out, within 140 ms of now, as Animate Object's start bits do.
// A changing table's powder loops lay the baby's clip with byte 15 0x10.
void animateOverlayAtAKeptTimeStarts() {
    auto overlay = [](std::uint8_t flags) {
        Instruction in;
        in.opcode = 0x006B;
        in.trueTarget = T;
        in.falseTarget = E;
        const std::uint8_t bytes[] = {0x00, 0x00, 0x00, 0x20, 0x00, 0x00, owner::kMyData, 0x0B, 0x00, 0x86, 0xFF, 0x00, 0x00, 0x00, 0x00, flags};
        std::copy(std::begin(bytes), std::end(bytes), in.operands.begin());
        return in;
    };
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x86, {"o-table-powder"});
    code.add(kObjectGroup, 0x1000, bhav({overlay(0x00)}));
    code.add(kObjectGroup, 0x1001, bhav({overlay(0x10)}));
    code.add(kObjectGroup, 0x1002, bhav({overlay(0x20)}));
    code.add(kObjectGroup, 0x1003, bhav({overlay(0x30)}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    auto& table = world.create(kObjectGroup, definition("Table", 0));
    Vm vm(code, {}, &world);
    const double now = world.clockMs();
    table.lastClip = ts2::sim::SimObject::LastClip{now + 100, now - 133, {}};
    const std::pair<std::uint16_t, double> starts[] = {
        {std::uint16_t{0x1000}, now}, {std::uint16_t{0x1001}, now + 100}, {std::uint16_t{0x1002}, now - 133}, {std::uint16_t{0x1003}, now - 133}};
    for (const auto& [tree, at] : starts) {
        table.overlays.clear();
        CHECK(vm.run(table, kObjectGroup, tree).outcome == Outcome::True && table.overlays.size() == 1 && table.overlays.front().startMs == at);
    }
    table.lastClip = ts2::sim::SimObject::LastClip{now + 150, now - 150, {}};
    table.overlays.clear();
    CHECK(vm.run(table, kObjectGroup, 0x1001).outcome == Outcome::True && table.overlays.front().startMs == now);
}

// A clip Animate Object goes over plays on under the new one. One that has already ended, as a
// skill meter's fill pose of no length has, leaves an earlier clip still playing there: the
// meter's level-up flip turns all the way round under the poses that follow it.
void animateObjectKeepsAnEarlierClipStillPlaying() {
    auto animate = [](std::uint8_t entry) {
        Instruction in;
        in.opcode = 0x0069;
        in.trueTarget = T;
        in.falseTarget = E;
        const std::uint8_t bytes[] = {entry, 0x00, 0x00, 0x20, 0x00, 0x00, owner::kMyData, 0x0B, 0x00, 0x00, 0x10};
        std::copy(std::begin(bytes), std::end(bytes), in.operands.begin());
        return in;
    };
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x86, {"o-meter-flip", "o-meter-pose-5", "o-meter-pose-10"});
    code.add(kObjectGroup, 0x1000, bhav({animate(0)}));
    code.add(kObjectGroup, 0x1001, bhav({animate(1)}));
    code.add(kObjectGroup, 0x1002, bhav({animate(2)}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> { return name == "o-meter-flip" ? 866.0f : 0.0f; });
    auto& meter = world.create(kObjectGroup, definition("Meter", 0));
    Vm vm(code, {}, &world);
    CHECK(vm.run(meter, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(vm.run(meter, kObjectGroup, 0x1001).outcome == Outcome::True);
    CHECK(meter.ending && meter.ending->name == "o-meter-flip" && meter.animation->name == "o-meter-pose-5");
    world.advanceClock(300);
    CHECK(vm.run(meter, kObjectGroup, 0x1002).outcome == Outcome::True);
    CHECK(meter.ending && meter.ending->name == "o-meter-flip" && meter.animation->name == "o-meter-pose-10");
    // Once the flip has ended, the next clip goes over the latest as before.
    world.advanceClock(600);
    CHECK(vm.run(meter, kObjectGroup, 0x1001).outcome == Outcome::True);
    CHECK(meter.ending && meter.ending->name == "o-meter-pose-10" && meter.animation->name == "o-meter-pose-5");
}

// Animate Object's event tree (bytes 4-5) hears the clip's own events, then 9998 and 9999 at its end,
// run on the object that plays it, and 9997 before them when the clip fades out. A clip Animate Stop
// ends tells nothing more.
void animateObjectEventsReachTheirTree() {
    Instruction animate;
    animate.opcode = 0x0069;
    animate.trueTarget = T;
    animate.falseTarget = E;
    const std::uint8_t bytes[] = {0x01, 0x00, 0xC0, 0x20, 0x01, 0x10, owner::kMyData, 0x0B, 0x00, 0x00, 0x00};
    std::copy(std::begin(bytes), std::end(bytes), animate.operands.begin());
    Instruction stop;
    stop.opcode = 0x006C;
    stop.trueTarget = T;
    stop.falseTarget = E;
    const std::uint8_t stopBytes[] = {0x01, 0x00, 0x00, owner::kMyData, 0x0B, 0x00, 0x86, 0x00};
    std::copy(std::begin(stopBytes), std::end(stopBytes), stop.operands.begin());
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x86, {"o-pose", "o-drive"});
    code.add(kObjectGroup, 0x1000, bhav({animate}));
    // Data 0x20 += event, data 0x21 counts the events, data 0x22 = percent.
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kMyData, 0x20, op::kAdd, owner::kParam, 0, 1, E),
        expr(owner::kMyData, 0x21, op::kAdd, owner::kLiteral, 1, 2, E),
        expr(owner::kMyData, 0x22, op::kAssign, owner::kParam, 2, T, E),
    }, 5));
    code.add(kObjectGroup, 0x1002, bhav({stop}));
    animate.operands[2] = 0;
    code.add(kObjectGroup, 0x1003, bhav({animate}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    world.setAnimationEvents([](const std::string& name) -> const std::vector<ts2::sim::AnimationEvent>& {
        static const std::vector<ts2::sim::AnimationEvent> drive{{300, 5}}, none;
        return name == "o-drive" ? drive : none;
    });
    auto& car = world.create(kObjectGroup, definition("Car", 0));
    Vm vm(code, {}, &world);
    const auto tell = [&] { ts2::sim::tellAnimateSimEvents(world, vm, car.id, [](const ts2::sim::RunResult&) {}, world.clockMs()); };
    CHECK(vm.run(car, kObjectGroup, 0x1000).outcome == Outcome::True);
    world.advanceClock(400);
    tell();
    CHECK(car.data[0x20] == 5 && car.data[0x21] == 1);
    world.advanceClock(600);
    tell();
    CHECK(car.data[0x20] == 5 + 9998 + 9999 && car.data[0x21] == 3 && car.data[0x22] == 100);
    tell();
    CHECK(car.data[0x21] == 3);
    CHECK(vm.run(car, kObjectGroup, 0x1000).outcome == Outcome::True);
    world.advanceClock(500);
    tell();
    CHECK(car.data[0x21] == 4);
    CHECK(vm.run(car, kObjectGroup, 0x1002).outcome == Outcome::True);
    world.advanceClock(1000);
    tell();
    CHECK(car.data[0x21] == 4);

    car.data[0x20] = 0;
    CHECK(vm.run(car, kObjectGroup, 0x1003).outcome == Outcome::True);
    world.advanceClock(900);
    tell();
    CHECK(car.data[0x20] == 5 + 9997);
    world.advanceClock(100);
    tell();
    CHECK(car.data[0x20] == 5 + 9997 + 9998 + 9999);
}

void animateStartsAtAnEvent() {
    static constexpr float kLength = 2608;
    const auto primitive = [](std::uint16_t opcode, std::initializer_list<std::uint8_t> bytes) {
        Instruction in;
        in.opcode = opcode;
        in.trueTarget = T;
        in.falseTarget = E;
        std::copy(bytes.begin(), bytes.end(), in.operands.begin());
        return in;
    };
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x86, {"o-fill"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x81, {"o-fill"});
    code.add(kObjectGroup, 0x1000, bhav({primitive(0x0069, {0, 0, 0x10, 0xE0, 0x01, 0x10, owner::kMyData, 0x0B, 0})}));
    code.add(kObjectGroup, 0x1002, bhav({primitive(0x0069, {0, 0, 0x10, 0x20, 0x01, 0x10, owner::kMyData, 0x0B, 0})}));
    code.add(kObjectGroup, 0x1003, bhav({primitive(0x006B, {0, 0, 0x12, 0x20, 0x01, 0x10, owner::kMyData, 0x0B, 0, 0x86, 0x64})}));
    code.add(kObjectGroup, 0x1004, bhav({primitive(0x006A, {0, 0, 0x10, 0x20, 0x01, 0x10, 0x81})}));
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kMyData, 0x20, op::kAssign, owner::kParam, 0, 1, E),
        expr(owner::kMyData, 0x21, op::kAdd, owner::kLiteral, 1, T, E),
    }, 5));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return kLength; });
    world.setAnimationEvents([](const std::string&) -> const std::vector<ts2::sim::AnimationEvent>& {
        static const std::vector<ts2::sim::AnimationEvent> events{{641, 101}, {1308, 102}, {1941, 103}};
        return events;
    });
    auto& pot = world.create(kObjectGroup, definition("Pot", 0));
    Vm vm(code, {}, &world);
    const auto near = [](double a, double b) { return std::fabs(a - b) < 0.01; };
    const auto tell = [&] {
        const auto ignore = [](const ts2::sim::RunResult&) {};
        ts2::sim::tellAnimateSimEvents(world, vm, pot.id, ignore, world.clockMs());
        ts2::sim::tellOverlayEvents(world, vm, pot.id, ignore, world.clockMs());
    };

    pot.thread.temps[0] = 102;
    CHECK(vm.run(pot, kObjectGroup, 0x1000).outcome == Outcome::True && pot.animation);
    CHECK(near(pot.animation->lengthMs, 1308) && near(world.clockMs() - pot.animation->clipStartMs(), kLength - 1308));
    CHECK(pot.animation->startMs == world.clockMs() && pot.animation->eventsTold == 1);
    tell();
    CHECK(pot.data[0x20] == 102 && pot.data[0x21] == 1);
    world.advanceClock(600);
    tell();
    CHECK(pot.data[0x21] == 1);
    world.advanceClock(70);
    tell();
    CHECK(pot.data[0x20] == 101 && pot.data[0x21] == 2);

    pot.thread.temps[0] = 101;
    CHECK(vm.run(pot, kObjectGroup, 0x1000).outcome == Outcome::True && pot.animation->eventsTold == 3);
    pot.thread.temps[0] = 7;
    CHECK(vm.run(pot, kObjectGroup, 0x1000).outcome == Outcome::True && pot.animation->eventsTold == 0 && pot.animation->lengthMs == kLength);
    pot.thread.temps[0] = 103;
    CHECK(vm.run(pot, kObjectGroup, 0x1002).outcome == Outcome::True && near(pot.animation->lengthMs, kLength - 1941));
    CHECK(near(world.clockMs() - pot.animation->clipStartMs(), 1941));

    pot.thread.temps[2] = -64;
    CHECK(vm.run(pot, kObjectGroup, 0x1003).outcome == Outcome::True && pot.overlays.size() == 1);
    CHECK(pot.overlays.front().speed == -2 && near(pot.overlays.front().lengthMs, 1941 / 2.0));
    pot.thread.temps[2] = 0;
    CHECK(vm.run(pot, kObjectGroup, 0x1003).outcome == Outcome::Error);

    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 30;
    sim.thread.temps[0] = 102;
    CHECK(vm.run(sim, kObjectGroup, 0x1004).outcome == Outcome::Sleeping && sim.animation && near(sim.animation->lengthMs, 1300));
}

void clipsPlayedBackwardsTellTheirEventsFromTheEnd() {
    Instruction animate;
    animate.opcode = 0x0069;
    animate.trueTarget = T;
    animate.falseTarget = E;
    const std::uint8_t bytes[] = {0x00, 0x00, 0xC0, 0xE0, 0x01, 0x10, owner::kMyData, 0x0B, 0x00, 0x00, 0x00};
    std::copy(std::begin(bytes), std::end(bytes), animate.operands.begin());
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x86, {"o-lid"});
    code.add(kObjectGroup, 0x1000, bhav({animate}));
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kMyData, 0x20, op::kAssign, owner::kParam, 0, T, E)}, 5));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    world.setAnimationEvents([](const std::string&) -> const std::vector<ts2::sim::AnimationEvent>& {
        static const std::vector<ts2::sim::AnimationEvent> events{{100, 1}, {700, 2}};
        return events;
    });
    auto& lid = world.create(kObjectGroup, definition("Lid", 0));
    Vm vm(code, {}, &world);
    CHECK(vm.run(lid, kObjectGroup, 0x1000).outcome == Outcome::True);
    const std::pair<int, int> told[] = {{250, 0}, {100, 2}, {500, 2}, {100, 1}};
    for (const auto& [ms, event] : told) {
        world.advanceClock(ms);
        ts2::sim::tellAnimateSimEvents(world, vm, lid.id, [](const ts2::sim::RunResult&) {}, world.clockMs());
        CHECK(lid.data[0x20] == event);
    }
}

void animateStopNamesTheObjectsOwnClip() {
    constexpr std::uint32_t kMugCode = 0x7F000123;
    const auto stop = [](std::uint8_t flags) {
        Instruction in;
        in.opcode = 0x006C;
        in.trueTarget = T;
        in.falseTarget = E;
        const std::uint8_t bytes[] = {0x00, 0x00, flags, owner::kStackObjectId, 0x00, 0x00, 0x86, 0x00};
        std::copy(std::begin(bytes), std::end(bytes), in.operands.begin());
        return in;
    };
    MemoryCodeSource code;
    code.addStrings(kMugCode, 0x86, {"o2a-mug-carry"});
    code.addStrings(kMugCode, 0x192, {"o2c-mug-carry"});
    code.addStrings(kObjectGroup, 0x86, {"o-other"});
    code.add(kObjectGroup, 0x1000, bhav({stop(0x00)}));
    code.add(kObjectGroup, 0x1001, bhav({stop(0x10)}));
    ts2::sim::World world;
    auto& child = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    child.personData[0x3A] = 8;
    auto& mug = world.create(kMugCode, typed(kChairGuid));
    for (const char* name : {"o2a-mug-carry", "o2c-mug-carry"}) {
        ts2::sim::PlayingOverlay overlay;
        overlay.name = name;
        overlay.plays = -1;
        mug.overlays.push_back(overlay);
    }
    Vm vm(code, {}, &world);
    child.thread.stackObjectId = mug.id;
    child.thread.temps[5] = child.id;
    CHECK(vm.run(child, kObjectGroup, 0x1001).outcome == Outcome::True);
    CHECK(mug.overlays.size() == 1 && mug.overlays.front().name == "o2a-mug-carry");
    CHECK(vm.run(child, kObjectGroup, 0x1000).outcome == Outcome::True && mug.overlays.empty());
    child.thread.temps[5] = mug.id;
    CHECK(vm.run(child, kObjectGroup, 0x1001).outcome == Outcome::Error);
}

// Animate Object byte 10 flag 0x02 reads the entry from the list for the age of the Sim in temp 5
// (a dining chair sliding as a child sits), else from the object list, flag 0x20 from the running tree's lists instead of the
// object's, and flag 0x01 takes the flip from temp 3.
void animateObjectReadsTheSimsList() {
    constexpr std::uint32_t kChairCode = 0x7F000123;
    auto animate = [](std::uint8_t flags) {
        Instruction in;
        in.opcode = 0x0069;
        in.trueTarget = T;
        in.falseTarget = E;
        const std::uint8_t bytes[] = {0x00, 0x00, 0x00, 0x20, 0x00, 0x00, owner::kStackObjectId, 0x00, 0x00, 0x00, flags};
        std::copy(std::begin(bytes), std::end(bytes), in.operands.begin());
        return in;
    };
    MemoryCodeSource code;
    code.addStrings(kChairCode, 0x86, {"o2a-chair-getIn"});
    code.addStrings(kChairCode, 0x192, {"o2c-chair-getIn"});
    code.addStrings(kObjectGroup, 0x86, {"o-tree-list"});
    code.add(kObjectGroup, 0x1000, bhav({animate(0x13)}));
    code.add(kObjectGroup, 0x1001, bhav({animate(0x20)}));
    code.add(kObjectGroup, 0x1002, bhav({animate(0x02)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& chair = world.create(kChairCode, typed(kChairGuid));
    Vm vm(code, {}, &world);
    sim.thread.temps[5] = sim.id;
    sim.thread.temps[3] = 1;
    sim.thread.stackObjectId = chair.id;
    sim.personData[0x3A] = 8;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(chair.animation && chair.animation->name == "o2c-chair-getIn" && chair.animation->flipped && !chair.animation->loops);
    sim.personData[0x3A] = 30;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && chair.animation->name == "o2a-chair-getIn");
    sim.personData[0x3A] = 17;  // no teen list: the object list
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && chair.animation->name == "o2a-chair-getIn");
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True && chair.animation->name == "o-tree-list" && !chair.animation->flipped);
    sim.thread.temps[5] = chair.id;
    const RunResult notASim = vm.run(sim, kObjectGroup, 0x1002);
    CHECK(notASim.outcome == Outcome::Error && notASim.reason == "Object referred to must be a person.");
}

// A lot saved while a Sim waited in Animate Sim: the saved clip carries on at its saved rate from
// where it got to, not at the speed temp 2 holds now, and events it had played are not told again.
// Another clip starts as its operands say.
void animateSimCarriesOnTheSavedClip() {
    Instruction animate;
    animate.opcode = 0x006A;
    animate.trueTarget = T;
    animate.falseTarget = E;
    animate.operands[2] = 0x02;  // speed from temp 2
    animate.operands[4] = 0x01;
    animate.operands[5] = 0x10;
    animate.operands[6] = 0x81;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x81, {"a-soc-talkListen-side-loop150-agree-wow"});
    code.add(kObjectGroup, 0x1000, bhav({animate}));
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kMyData, 0x20, op::kAdd, owner::kParam, 0, T, E)}, 1));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 4350.0f; });
    world.setAnimationEvents([](const std::string&) -> const std::vector<ts2::sim::AnimationEvent>& {
        static const std::vector<ts2::sim::AnimationEvent> events{{1000, 2}, {3000, 5}};
        return events;
    });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.thread.temps[2] = 3;
    sim.resumedClip = ts2::sim::SimObject::ResumedClip{"a-soc-talkListen-side-loop150-AGREE-wow", 1.0f, 2000};
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::Sleeping && !sim.resumedClip);
    CHECK(sim.animation && sim.animation->speed == 1.0f && sim.animation->lengthMs == 4350.0f && sim.animation->startMs == -2000.0);
    world.advanceClock(1100);
    ts2::sim::tellAnimateSimEvents(world, vm, sim.id, [](const ts2::sim::RunResult&) {}, world.clockMs());
    CHECK(sim.data[0x20] == 5);
    world.advanceClock(1250);
    CHECK(vm.resume(sim).outcome == Outcome::True);

    sim.thread = {};
    sim.thread.temps[2] = 16;
    sim.resumedClip = ts2::sim::SimObject::ResumedClip{"a-other", 1.0f, 2000};
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::Sleeping && !sim.resumedClip);
    CHECK(sim.animation && sim.animation->speed == 0.5f && sim.animation->startMs == world.clockMs());

    for (const bool backwards : {false, true}) {
        sim.thread = {};
        sim.animation.reset();
        ts2::sim::SimObject::ResumedClip hurried{"a-soc-talkListen-side-loop150-agree-wow", backwards ? -3.0f : 3.0f, 1500};
        hurried.hurryRate = 3;
        hurried.atMs = backwards ? 1500.0f : 2850.0f;  // 1500 ms left either way
        sim.resumedClip = hurried;
        CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::Sleeping && sim.animation);
        const auto& a = *sim.animation;
        CHECK(a.startMs == world.clockMs() - 1500 && std::fabs(a.lengthMs - 2000) < 0.01f);
        CHECK(std::fabs((world.clockMs() - a.clipStartMs()) * 3 - 2850) < 0.01 && std::fabs(a.fadeInMs - 233.333f) < 0.01f);
        CHECK(a.eventsTold == 1);
    }

    sim.thread = {};
    sim.animation.reset();
    ts2::sim::SimObject::ResumedClip partway{"a-soc-talkListen-side-loop150-agree-wow", 1.0f, 100};
    partway.atMs = 3000.0f;
    sim.resumedClip = partway;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::Sleeping && sim.animation);
    CHECK(sim.animation && sim.animation->lengthMs == 1450.0f && world.clockMs() - sim.animation->clipStartMs() == 3000.0);
}

// Animate Sim byte 8 flag 0x04 turns the clip by temp 4 eighths of a turn. 4 and 180 are both half a turn.
void animateSimTurnsTheClipByTemp4() {
    const auto animate = [](std::uint8_t more) {
        Instruction in;
        in.opcode = 0x006A;
        in.trueTarget = T;
        in.falseTarget = E;
        in.operands[3] = 32;
        in.operands[6] = 0x81;
        in.operands[8] = more;
        return in;
    };
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x81, {"a2o-toiletStall-getOut"});
    code.add(kObjectGroup, 0x1000, bhav({animate(0x04)}));
    code.add(kObjectGroup, 0x1001, bhav({animate(0x00)}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 4000.0f; });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    const auto turnOf = [&](std::uint16_t tree, std::int16_t steps, std::optional<float> saved = std::nullopt) {
        sim.thread = {};
        sim.animation.reset();
        sim.thread.temps[4] = steps;
        if (saved) {
            sim.resumedClip = ts2::sim::SimObject::ResumedClip{"a2o-toiletStall-getOut", 1.0f, 500};
            sim.resumedClip->turn = *saved;
        }
        CHECK(vm.run(sim, kObjectGroup, tree).outcome == Outcome::Sleeping && sim.animation);
        return sim.animation ? sim.animation->turn : 100.0f;
    };
    constexpr float kPi = 3.14159265f;
    CHECK(std::fabs(turnOf(0x1000, 1) + kPi / 4) < 1e-5f && std::fabs(turnOf(0x1000, 4) + kPi) < 1e-5f);
    CHECK(std::fabs(std::cos(turnOf(0x1000, 180)) + 1) < 1e-5f);
    CHECK(turnOf(0x1000, 0) == 0 && turnOf(0x1001, 4) == 0);
    CHECK(turnOf(0x1000, 0, 1.5f) == 1.5f);
}

// Animate Sim byte 13: weight in hundredths, outside 1 to 100 the whole weight.
void animateSimWeighsTheClipByByte13() {
    const auto weightOf = [](std::uint8_t byte) {
        std::array<std::uint8_t, 16> operands{};
        operands[13] = byte;
        return ts2::sim::animateOperands(operands).weight;
    };
    CHECK(std::fabs(weightOf(1) - 0.01f) < 1e-6f && std::fabs(weightOf(50) - 0.5f) < 1e-6f);
    CHECK(weightOf(100) == 1 && weightOf(101) == 1 && weightOf(0) == 1 && weightOf(0xFF) == 1);
}

// An Animate Sim clip fades in and out over 233.33 ms each, both shortened alike to fit a shorter
// clip, and a fade of a millisecond or less is none.
void animateFadesFitTheClip() {
    const auto both = ts2::sim::animateFades(150, true, true);
    CHECK(std::fabs(both.inMs - 74.9925f) < 1e-3f && std::fabs(both.outMs - 74.9925f) < 1e-3f);
    const auto outOnly = ts2::sim::animateFades(150, false, true);
    CHECK(outOnly.inMs == 0 && std::fabs(outOnly.outMs - 149.985f) < 1e-3f);
    const auto tiny = ts2::sim::animateFades(1.5f, true, true);
    CHECK(tiny.inMs == 0 && tiny.outMs == 0);
    const auto none = ts2::sim::animateFades(1000, false, false);
    CHECK(none.inMs == 0 && none.outMs == 0);
}

// An empty entry is an error. A name the game has no clip for plays nothing and Animate Sim is true
// at once (Hang Out's "-" pose changes). My age's list falls back to the adult one when its entry
// names no clip.
void animateSimWithoutAClipGoesOn() {
    auto animate = [](std::uint8_t entry) {
        Instruction in;
        in.opcode = 0x006A;
        in.trueTarget = T;
        in.falseTarget = E;
        in.operands[0] = entry;
        in.operands[3] = 32;
        in.operands[6] = 0x81;
        return in;
    };
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x81, {"", "-", "a-sit-crossleg"});
    code.addStrings(kObjectGroup, 0x8A, {"", "-", "-"});
    for (std::uint8_t entry = 0; entry < 3; ++entry) {
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x1000 + entry), bhav({animate(entry)}));
    }
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        return name == "a-sit-crossleg" ? std::optional<float>{2000.0f} : std::nullopt;
    });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);

    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::Error);
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True && !sim.animation);
    sim.personData[0x3A] = 17;
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True && !sim.animation);
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::Sleeping && sim.animation && sim.animation->name == "a-sit-crossleg");
}

// Animate Sim's byte 8 flag 0x01 takes the flip from temp 3 instead of byte 2 (the living chair's
// entry, as the game's sit tree plays it).
void animateSimFlipsFromTemp3() {
    const std::uint8_t entry[] = {0x00, 0x00, 0x04, 0x20, 0x46, 0x20, 0x81, 0x01, 0x01, 0x0A, 0x00, 0x00, 0x01, 0xFF, 0x00, 0x00};
    const auto a = ts2::sim::animateOperands(entry);
    CHECK(a.flipFromTemp && !a.flipped && a.entryFromParam && a.priority == 1);
}

} // namespace

std::vector<Test> vmAnimationTests() {
    return {
        {"Animate Overlay list 0x80 uses the global age lists", animateOverlaySpecialListUsesTheGlobalAgeLists},
        {"Animate Overlay plays on the object it names", animateOverlayPlaysOnTheObjectItNames},
        {"only a tick ends an overlay", onlyATickEndsAnOverlay},
        {"Animate Overlay flips from temp 3", animateOverlayFlipsFromTemp3},
        {"Look At starts and stops a head look", lookAtStartsAndStopsAHeadLook},
        {"Look At refuses another room", lookAtRefusesAnotherRoom},
        {"Look At refuses what the head can't reach", lookAtRefusesWhatTheHeadCannotReach},
        {"Too many Look Ats at once are an error", tooManyLooksAtOnceAreAnError},
        {"urgent interactions end interruptible animations", urgentInteractionsEndInterruptibleAnimations},
        {"Animate Overlay object list uses the age list", animateOverlayObjectListUsesTheAgeList},
        {"an overlay on an object is named for the Sim in temp 5", anOverlayOnAnObjectIsNamedForTheSimInTemp5},
        {"Animate Sim list 0x80 uses the global age lists", animateSimSpecialListUsesTheGlobalAgeLists},
        {"social animations are named for both Sims", socialAnimationsAreNamedForBothSims},
        {"Animate Sim waits for its animation", animateSimWaitsForItsAnimation},
        {"Animate Sim without a clip goes on", animateSimWithoutAClipGoesOn},
        {"Overlay events reach their tree", overlayEventsReachTheirTree},
        {"event trees hear the plays left", eventTreesHearThePlaysLeft},
        {"Overlays tell their clips' events", overlaysTellTheirClipsEvents},
        {"Same overlays tell their own events", sameOverlaysTellTheirOwnEvents},
        {"Animate Sim events reach their tree", animateSimEventsReachTheirTree},
        {"Animate Sim end events follow the fade", animateSimEndEventsFollowTheFade},
        {"Animate Stop ends overlays by kind and priority", animateStopEndsOverlaysByKindAndPriority},
        {"stopped overlays tell their marks and end", stoppedOverlaysTellTheirMarksAndEnd},
        {"Animate Stop by name falls back to the adult clip", animateStopByNameFallsBackToTheAdultClip},
        {"Animate Stop list 0x80 names the clip for me", animateStopSpecialListNamesTheClipForMe},
        {"Animate Sim flips from temp 3", animateSimFlipsFromTemp3},
        {"Animate Sim clips fade to fit", animateFadesFitTheClip},
        {"Animate Sim turns the clip by temp 4", animateSimTurnsTheClipByTemp4},
        {"Animate Sim weighs the clip by byte 13", animateSimWeighsTheClipByByte13},
        {"Animate Sim carries on the saved clip", animateSimCarriesOnTheSavedClip},
        {"Animate Object plays once, a count from temp 1, or until stopped", animateObjectPlaysUntilStopped},
        {"Animate Object keeps an earlier clip still playing", animateObjectKeepsAnEarlierClipStillPlaying},
        {"Animate Object at a kept time plays", animateObjectAtAKeptTimePlays},
        {"Hurry Speed gives a rate", hurrySpeedGivesARate},
        {"Hurried clips play on from their frame", hurriedClipsPlayOnFromTheirFrame},
        {"Hurry Speed changes what an object plays", hurrySpeedChangesWhatAnObjectPlays},
        {"Animate Overlay starts at a kept time", animateOverlayAtAKeptTimeStarts},
        {"Animate Sim follows on as the clip before ends", animateSimFollowsOnAsTheClipBeforeEnds},
        {"Animate Object events reach their tree", animateObjectEventsReachTheirTree},
        {"Animate Object reads the Sim's list", animateObjectReadsTheSimsList},
        {"Animate starts at an event", animateStartsAtAnEvent},
        {"clips played backwards tell their events from the end", clipsPlayedBackwardsTellTheirEventsFromTheEnd},
        {"Animate Stop names the object's own clip", animateStopNamesTheObjectsOwnClip},
    };
}
