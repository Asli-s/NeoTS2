#include "sim/stair_railing.hpp"

namespace ts2::sim {

namespace {

constexpr std::int16_t kNoRailing = 1, kFirstSide = 2, kSecondSide = 3, kBothSides = 4;

} // namespace

int railingSide(float pointerX, float pointerY, float objectX, float objectY, std::int16_t facing, bool typeTen) {
    bool second = false;
    switch (facing) {
    case 0: second = pointerX < objectX; break;
    case 2: second = pointerY < objectY; break;
    case 4: second = pointerX >= objectX; break;
    case 6: second = pointerY >= objectY; break;
    default: second = true; break;
    }
    return second != typeTen ? 1 : 0;
}

std::int16_t startingRailings(std::int16_t modelType, bool typeTen) {
    if (modelType != 0) {
        return modelType;
    }
    return typeTen ? kBothSides : kNoRailing;
}

std::int16_t withRailing(std::int16_t modelType, int side) {
    const std::int16_t own = side == 0 ? kFirstSide : kSecondSide;
    return modelType == kNoRailing || modelType == own ? own : kBothSides;
}

std::int16_t withoutRailing(std::int16_t modelType, int side) {
    const std::int16_t own = side == 0 ? kFirstSide : kSecondSide;
    if (modelType == kBothSides) {
        return side == 0 ? kSecondSide : kFirstSide;
    }
    return modelType == own ? kNoRailing : modelType;
}

} // namespace ts2::sim
