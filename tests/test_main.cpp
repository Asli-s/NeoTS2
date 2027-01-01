// Runs every test file's tests. With an argument, only those whose names contain it. With
// "--group k/n", only every n-th test starting at the k-th (k from 1), so n processes can share the
// tests (ctest runs the groups side by side).
#include "test_support.hpp"

#include <charconv>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {

// A test that keeps asking for memory fails at this limit instead of using up the computer's.
bool limitMemory() {
    constexpr SIZE_T kMostBytes = SIZE_T{3} << 30;
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.ProcessMemoryLimit = kMostBytes;
    return job != nullptr && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits) != 0 &&
           AssignProcessToJobObject(job, GetCurrentProcess()) != 0;
}

} // namespace
#endif

#if defined(_MSC_VER) && defined(_DEBUG)
namespace {

const char* running = "";

// A debug check that fails is printed and ends the run. The box it opens otherwise waits for a click.
void printDebugErrors() {
    _set_error_mode(_OUT_TO_STDERR);
    _set_abort_behavior(0, _CALL_REPORTFAULT);
    for (const int kind : {_CRT_ASSERT, _CRT_ERROR}) {
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
    }
    _CrtSetReportHook([](int kind, char*, int*) {
        if (kind == _CRT_ASSERT || kind == _CRT_ERROR) {
            std::fflush(stdout);
            std::fprintf(stderr, "[FAIL] %s\n", running);
        }
        return 0;
    });
}

} // namespace
#endif

int main(int argc, char** argv) {
#ifdef _WIN32
    if (!limitMemory()) {
        std::printf("The tests run without a memory limit, as Windows refused it.\n");
    }
#endif
#if defined(_MSC_VER) && defined(_DEBUG)
    printDebugErrors();
#endif
    std::string_view filter;
    std::size_t group = 0, groups = 1;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--group" && i + 1 < argc) {
            const std::string_view value = argv[++i];
            const auto slash = value.find('/');
            const bool read = slash != std::string_view::npos &&
                              std::from_chars(value.data(), value.data() + slash, group).ec == std::errc{} &&
                              std::from_chars(value.data() + slash + 1, value.data() + value.size(), groups).ec == std::errc{};
            if (!read || groups == 0 || group == 0 || group > groups) {
                std::printf("--group needs k/n with 1 <= k <= n, not %.*s\n", static_cast<int>(value.size()), value.data());
                return 2;
            }
            --group;
        } else {
            filter = arg;
        }
    }
    std::vector<Test> tests;
    for (auto& t : vmCoreTests()) tests.push_back(t);
    for (auto& t : vmObjectTests()) tests.push_back(t);
    for (auto& t : vmInteractionTests()) tests.push_back(t);
    for (auto& t : vmScriptTests()) tests.push_back(t);
    for (auto& t : simulationTests()) tests.push_back(t);
    for (auto& t : routePlanningTests()) tests.push_back(t);
    for (auto& t : vmWalkingTests()) tests.push_back(t);
    for (auto& t : vmSetToNextTests()) tests.push_back(t);
    for (auto& t : vmAnimationTests()) tests.push_back(t);
    for (auto& t : formatTests()) tests.push_back(t);
    for (auto& t : modelAndImageTests()) tests.push_back(t);
    for (auto& t : sceneTests()) tests.push_back(t);
    for (auto& t : assetTests()) tests.push_back(t);
    for (auto& t : lightingTests()) tests.push_back(t);
    for (auto& t : renderPlanTests()) tests.push_back(t);
    for (auto& t : contentTests()) tests.push_back(t);
    for (auto& t : uiAndDiagTests()) tests.push_back(t);
#ifdef NEOTS2_TEXT_LAYOUT_TESTS
    for (auto& t : textLayoutTests()) tests.push_back(t);
#endif
    for (auto& t : pathsTests()) tests.push_back(t);
    for (auto& t : gamepadTests()) tests.push_back(t);
    for (auto& t : wallToolTests()) tests.push_back(t);
    for (auto& t : placementTests()) tests.push_back(t);
    for (auto& t : fuzzRegressionTests()) tests.push_back(t);
    for (auto& t : audioTests()) tests.push_back(t);
    for (auto& t : movieTests()) tests.push_back(t);
    for (auto& t : newNeighborhoodTests()) tests.push_back(t);
    for (auto& t : giftCodesTests()) tests.push_back(t);
    for (auto& t : meshPartsTests()) tests.push_back(t);
    for (auto& t : partColourTests()) tests.push_back(t);
    for (auto& t : recolourPackageTests()) tests.push_back(t);
    for (auto& t : colourWheelTests()) tests.push_back(t);
    for (auto& t : edgeScrollTests()) tests.push_back(t);
    for (auto& t : windowSizeTests()) tests.push_back(t);
    for (auto& t : moveInRulesTests()) tests.push_back(t);
    for (auto& t : sendToCollegeTests()) tests.push_back(t);
    for (auto& t : moveOutTests()) tests.push_back(t);
    for (auto& t : hoodObjectsTests()) tests.push_back(t);
    for (auto& t : deletePlaceTests()) tests.push_back(t);
    for (auto& t : effectMotionTests()) tests.push_back(t);
    for (auto& t : effectsScriptTests()) tests.push_back(t);
    for (auto& t : effectWeatherTests()) tests.push_back(t);
    for (auto& t : neighborhoodWeatherTests()) tests.push_back(t);

    std::size_t run = 0;
    for (std::size_t i = 0; i < tests.size(); ++i) {
        const auto& [name, test] = tests[i];
        if (i % groups != group || (!filter.empty() && std::string_view(name).find(filter) == std::string_view::npos)) {
            continue;
        }
        ++run;
        const int before = failures;
#if defined(_MSC_VER) && defined(_DEBUG)
        // In debug builds, memory a test leaves allocated is a failure. Scratch lists the engine keeps
        // between calls grow only the first time, so a test that leaves memory is run once more and
        // fails only if it leaves memory again.
        running = name;
        _CrtMemState start, end, change;
        auto leaks = [&] {
            _CrtMemCheckpoint(&start);
            test();
            _CrtMemCheckpoint(&end);
            return _CrtMemDifference(&change, &start, &end) && change.lCounts[_NORMAL_BLOCK] > 0;
        };
        if (leaks() && leaks()) {
            std::printf("  leaked %zu blocks, %zu bytes\n", change.lCounts[_NORMAL_BLOCK], change.lSizes[_NORMAL_BLOCK]);
            _CrtMemDumpAllObjectsSince(&start);
            ++failures;
        }
#else
        test();
#endif
        std::printf("%s %s\n", failures == before ? "[pass]" : "[FAIL]", name);
    }
    // A group counts only its own tests.
    std::printf("\n%zu tests, %d failed checks\n", groups == 1 ? tests.size() : run, failures);
    return failures == 0 ? 0 : 1;
}
