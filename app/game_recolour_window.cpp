#include "game.hpp"
#include "game_shared.hpp"
#include "lot_life.hpp"
#include "object_recolour.hpp"

#include "content/downloads.hpp"
#include "content/material_shine.hpp"
#include "content/recolour_name.hpp"
#include "diag/log.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <format>
#include <utility>

// "Create a Recolor", opened from the Design tool. Not in the original game.
namespace app {

namespace {

constexpr const char* kFolder = "NeoTS2 Recolors";
constexpr std::string_view kModelEnding = "_cres";
constexpr std::uint32_t kCancelButton = 2;

bool viewKey(std::uint32_t key) {
    static constexpr std::array kKeys{command::kStartRotateLeft, command::kStartRotateRight, command::kZoomIn,     command::kZoomOut,
                                      command::kNextFloor,       command::kNextWallMode,     command::kTopDownView, command::kCeilingView,
                                      command::kLotDayNight,     command::kSaveCamera,       command::kRestoreCamera, command::kSnapToCamera};
    return std::ranges::find(kKeys, key) != kKeys.end();
}

ts2::render::Camera cameraOf(const ts2::scene::PictureView& view) {
    ts2::render::Camera camera;
    camera.eye = view.eye;
    camera.target = view.target;
    camera.up = view.up;
    camera.fovY = view.fovY;
    camera.nearPlane = view.nearPlane;
    camera.farPlane = view.farPlane;
    return camera;
}

ts2::tga::Pixels shrunk(const ts2::scene::Image& picture, unsigned times) {
    ts2::tga::Pixels out{picture.width / times, picture.height / times, {}};
    out.rgba.reserve(std::size_t{out.width} * out.height * 4);
    for (std::size_t y = 0; y < out.height; ++y) {
        for (std::size_t x = 0; x < out.width; ++x) {
            std::array<unsigned, 4> sum{};
            for (std::size_t i = 0; i < std::size_t{times} * times; ++i) {
                const std::uint8_t* p = &picture.rgba[((y * times + i / times) * picture.width + x * times + i % times) * 4];
                for (std::size_t k = 0; k < 3; ++k) {
                    sum[k] += unsigned{p[k]} * p[3];
                }
                sum[3] += p[3];
            }
            for (std::size_t k = 0; k < 3; ++k) {
                out.rgba.push_back(static_cast<std::uint8_t>(sum[3] > 0 ? (sum[k] + sum[3] / 2) / sum[3] : 0));
            }
            out.rgba.push_back(static_cast<std::uint8_t>(sum[3] / (times * times)));
        }
    }
    return out;
}

} // namespace

bool Game::readRecolour(std::uint32_t object) {
    auto& r = recolour_;
    try {
        r.shown = ObjectRecolour::of(*lotLife_, object, lot_, r.slots);
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("an object can't be recoloured: ") + ex.what());
        r.shown.reset();
    }
    renderer_.addMaterials(lot_);
    renderer_.addMeshes(lot_);
    if (!r.shown) {
        return false;
    }
    renderer_.setImages(lot_, r.shown->images(), false, true);
    return true;
}

RecolourWindow::Recolours Game::recolourList() {
    if (recolour_.direct) {
        return {};
    }
    auto list = lotUi_.designList(*lotLife_);
    return {std::move(list.strips), std::move(list.names), lotUi_.designPicks(), std::move(list.files)};
}

RecolourWindow::Source Game::recolourSource() {
    auto& r = recolour_;
    RecolourWindow::Source source;
    source.recolours = recolourList();
    source.unsaved = r.shown->wearsUnsaved();
    source.pictures = r.shown->partPictures(lot_, static_cast<unsigned>(std::ceil(static_cast<float>(RecolourWindow::pictureSide(r.shown->partCount())) *
                                                                                  std::max(1.0f, screen_.uiSize()))));
    source.colours = r.shown->colours();
    source.materials = r.shown->materialNumbers();
    source.shine = r.shown->shine();
    source.view = [this](unsigned width, unsigned height, float turn, float away) { return drawRecolour(width, height, turn, away); };
    source.paint = [this](std::size_t part, std::span<const std::optional<RecolourWindow::Rgb>> colours) {
        if (const int image = recolour_.shown->paint(lot_, part, colours); image >= 0) {
            renderer_.setImages(lot_, {image}, false, true);
        }
    };
    source.split = [this](std::size_t part, std::size_t count) { return recolour_.shown->split(part, count); };
    source.polish = [this](std::size_t part, const ts2::content::ShineChange& shine) {
        const auto changed = recolour_.shown->polish(*lotLife_, lot_, part, shine);
        renderer_.addMaterials(lot_);
        renderer_.changeMaterials(lot_, changed);
    };
    source.save = [this] {
        const auto& editing = recolour_.window.editing();
        if (!editing.empty() && !ts2::content::isUnsavedPlace(editing)) {
            recolour_.finish = true;
        } else if (!recolour_.naming.open(screen_, uiWidth_, uiHeight_, PlaceLotDialog::Kind::Rename, recolourName(), "Name this recolor")) {
            saveRecolour(recolourName());
        }
    };
    source.commandOf = [this](const ts2::platform::Event& e) {
        const auto binding = keyBinding(e);
        return binding ? binding->command : 0;
    };
    return source;
}

bool Game::canDesign(std::uint32_t object) {
    return lotLife_->designable(object) || (options_.colourWheel && lotLife_->recolourable(object));
}

bool Game::openRecolour(std::uint32_t object, bool direct) {
    auto& r = recolour_;
    if (!options_.colourWheel || !ts2::content::customContentAllowed() || !readRecolour(object)) {
        return false;
    }
    r.direct = direct;
    r.saved.clear();
    r.before = direct ? std::vector<std::string>() : lotUi_.designPicks();
    sendRecolour(true);
    if (!r.window.open(screen_, uiWidth_, uiHeight_, recolourSource())) {
        closeRecolour();
        return false;
    }
    lotUi_.designDialog().setHidden(screen_, true);
    endCameraDrag();
    cursors_.show(Cursors::kArrow);
    return true;
}

void Game::wearRecolour() {
    auto& r = recolour_;
    const auto wanted = r.window.asksToWear();
    if (!wanted) {
        return;
    }
    const std::uint32_t object = r.shown->object();
    const auto had = lotUi_.designPicks();
    sendRecolour(false);
    for (const auto* const picks : {&*wanted, &had}) {
        lotUi_.pickDesign(*lotLife_, *picks);
        previewDesign();
        if (readRecolour(object)) {
            sendRecolour(true);
            r.window.restart(screen_, recolourSource(), picks == &*wanted);
            return;
        }
    }
    closeRecolour();
    lotUi_.designDialog().setHidden(screen_, false);
}

void Game::sendRecolour(bool coloured) {
    const auto materials = recolour_.shown->materials(*lotLife_, lot_, coloured);
    renderer_.addMaterials(lot_);
    for (const auto& [instance, shown] : materials) {
        renderer_.setMaterials(instance, shown);
    }
}

void Game::updateRecolour() {
    auto& r = recolour_;
    if (!r.window.isOpen()) {
        return;
    }
    if (!lotLife_->changedMaterials().empty() || !lotLife_->changedInstances().empty()) {
        sendRecolour(true);
        r.window.showAgain();
    }
    if (!r.direct && lotUi_.takeColoursDrawn()) {
        r.window.listRecolours(screen_, recolourList());
    }
    r.window.update(screen_);
}

std::optional<ts2::tga::Pixels> Game::drawRecolour(unsigned width, unsigned height, float turn, float away) {
    const auto view = recolour_.shown->view(*lotLife_, lot_, width, height, turn, away);
    if (!view) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> visible(lot_.instances.size(), 0);
    const auto parts = lotLife_->drawnParts(recolour_.shown->object(), lot_);
    for (const auto& part : parts) {
        visible[part.instance] = 1;
        renderer_.setShapeColor(part.instance, std::nullopt);
        renderer_.setRefusedLook(part.instance, false);
    }
    renderer_.show(std::move(visible));
    constexpr unsigned kLargest = 700;
    const unsigned times = width * 3 <= kLargest ? 3 : 2;
    const auto image = renderer_.drawInstancesToImage(cameraOf(*view), width * times, height * times, view->lighting, true);
    renderer_.show(lotVisible_);
    for (const auto& part : parts) {
        renderer_.setShapeColor(part.instance, lot_.instances[part.instance].shapeColor);
        renderer_.setRefusedLook(part.instance, lot_.instances[part.instance].refusedLook);
    }
    return image ? std::optional(shrunk(*image, times)) : std::nullopt;
}

void Game::closeRecolour() {
    auto& r = recolour_;
    r.naming.close(screen_);
    r.ask.close(screen_);
    r.lotButton.reset();
    r.window.close(screen_);
    if (!r.shown) {
        return;
    }
    if (lotLife_) {
        sendRecolour(false);
        const auto images = r.shown->images();
        for (const int image : images) {
            lot_.images[static_cast<std::size_t>(image)] = {1, 1, {0, 0, 0, 0}, {}, 0, {}};
        }
        renderer_.setImages(lot_, images);
    }
    r.shown.reset();
}

std::string Game::recolourName() const {
    const auto& r = recolour_;
    const auto sale = lotLife_->handSale(r.shown->object());
    std::string item = sale ? ts2::content::recolourFileName(lotLife_->objectName(sale->guid)) : std::string();
    if (item.empty()) {
        const auto parts = lotLife_->drawnParts(r.shown->object(), lot_);
        std::string model = parts.empty() ? std::string() : parts.front().model;
        if (model.ends_with(kModelEnding)) {
            model.resize(model.size() - kModelEnding.size());
        }
        item = ts2::content::recolourFileName(model.substr(model.find('!') == std::string::npos ? 0 : model.find('!') + 1));
    }
    const auto& look = r.window.look();
    auto colour = r.shown->mainColour(look.colours);
    const auto part = static_cast<std::size_t>(std::ranges::find_if(look.shine, &ts2::content::ShineChange::any) - look.shine.begin());
    if (!colour && part < look.shine.size()) {
        return ts2::content::suggestedRecolourName(item, ts2::content::shineName(look.shine[part].on(r.shown->shine()[part].value_or(ts2::content::Shine{}))));
    }
    colour = colour ? colour : r.shown->unsavedColour();
    return ts2::content::suggestedRecolourName(item, colour ? ts2::content::colourName(*colour) : "Recolor");
}

bool Game::saveRecolour(const std::string& name) {
    auto& r = recolour_;
    try {
        const auto package = r.shown->package(r.window.look().colours, r.window.look().shine, false);
        const auto file = ts2::content::writeRecolourPackage(lotLife_->downloads() / kFolder, name, package);
        lotLife_->takeRecolour(file);
        r.saved.push_back(file);
        r.window.saved(screen_);
        if (!r.direct) {
            lotLife_->designRestore();
            lotUi_.relistDesign(*lotLife_);
            previewDesign();
            r.window.listRecolours(screen_, recolourList());
        }
        return true;
    } catch (const std::exception& ex) {
        showRecolourError(ex, "The recolor could not be saved in your Downloads folder.");
        return false;
    }
}

void Game::showRecolourError(const std::exception& error, const std::string& text) {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kOkButton = 2;  // string id, leakcheck: ok
    ts2::diag::error(std::string("a recolour could not be saved: ") + error.what());
    hoodMessage_.open(screen_, uiWidth_, uiHeight_, "Create a Recolor", text, {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
}

std::filesystem::path Game::keepUnsavedRecolour() {
    auto& r = recolour_;
    try {
        const auto package = r.shown->package(r.window.look().colours, r.window.look().shine, true);
        const auto file = lotLife_->downloads().parent_path() / ts2::content::kUnsavedRecoloursFile;
        const std::uint32_t first = ts2::content::addUnsavedRecolour(file, package);
        lotLife_->takeRecolour(file);
        const auto made = lotLife_->offerUnsaved(r.shown->object(), first);
        return made ? ts2::content::recolourPlace(*made) : file;
    } catch (const std::exception& ex) {
        showRecolourError(ex, "The colors could not be kept in your The Sims 2 folder.");
        return {};
    }
}

std::filesystem::path Game::changeRecolour(const std::filesystem::path& file) {
    auto& r = recolour_;
    try {
        std::string token;
        for (const auto& material : ts2::content::packageRecolours(file)) {
            const std::string made = ts2::content::recolourToken(material.name);
            if (!made.empty() && std::ranges::find(r.window.look().worn, made, ts2::content::recolourToken) != r.window.look().worn.end()) {
                token = made;
                break;
            }
        }
        if (token.empty()) {
            throw std::runtime_error("the object wears no recolour of the file");
        }
        ts2::content::changeRecolourPackage(file, r.shown->package(r.window.look().colours, r.window.look().shine, false, token));
        lotLife_->takeRecolour(file);
        const auto changed = lotLife_->objectMaterials().readAgain("-" + token + "_", lot_);
        renderer_.addMaterials(lot_);
        renderer_.changeMaterials(lot_, changed);
        lotUi_.redrawColours(*lotLife_, file);
        return file;
    } catch (const std::exception& ex) {
        showRecolourError(ex, "The recolor could not be saved in your Downloads folder.");
        return {};
    }
}

void Game::answerRecolour(bool accepted) {
    auto& r = recolour_;
    const bool any = r.window.edited();
    std::filesystem::path file;
    const auto editing = r.window.editing();
    const bool unsaved = ts2::content::isUnsavedPlace(editing);
    if (accepted && any && r.window.changed()) {
        file = editing.empty() || unsaved ? keepUnsavedRecolour() : changeRecolour(editing);
        if (file.empty()) {
            return;
        }
    } else if (const auto worn = r.window.savedAs(); accepted && worn && *worn < r.saved.size()) {
        file = r.saved[*worn];
    }
    const bool take = !file.empty();
    const std::uint32_t object = r.shown->object();
    closeRecolour();
    if (!r.direct) {
        lotLife_->designRestore();
        if (!accepted) {
            lotUi_.pickDesign(*lotLife_, r.before);
        }
        lotUi_.checkDesignColours(*lotLife_);
        if (take || !r.saved.empty()) {
            lotUi_.refreshDesign(*lotLife_, file, kDesignCost);
        }
        if (take && unsaved) {
            lotUi_.replaceUnsaved(*lotLife_, editing, file);
        }
        lotUi_.designDialog().setHidden(screen_, false);
        previewDesign();
        return;
    }
    if (take) {
        const auto picked = lotUi_.designOf(*lotLife_, object, file);
        payDesign(object, lotUi_.designedColours(picked), lotUi_.designedColours(picked, true));
    }
    cursors_.show(buyToolCursor());
}

void Game::answerRecolourName(PlaceLotDialog::Answer answer) {
    auto& r = recolour_;
    if (answer == PlaceLotDialog::Answer::None) {
        return;
    }
    if (answer == PlaceLotDialog::Answer::Ok) {
        const std::string name = ts2::content::recolourFileName(r.naming.name());
        r.naming.close(screen_);
        saveRecolour(name.empty() ? recolourName() : name);
        return;
    }
    r.naming.close(screen_);
}

void Game::recolourNameEvent(const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    auto& naming = recolour_.naming;
    const bool left = e.button == ts2::platform::MouseButton::Left;
    switch (e.type) {
    case Type::KeyDown: answerRecolourName(naming.key(screen_, e)); return;
    case Type::Text: answerRecolourName(naming.type(screen_, e.text)); return;
    case Type::MouseDown:
        if (left && naming.mouseDown(screen_, x, y, ts2::platform::ticksNs() / 1'000'000, e.shift)) {
            return;
        }
        break;
    case Type::MouseMotion: naming.mouseMove(screen_, x, y); break;
    case Type::MouseUp:
        if (left) {
            naming.mouseUp(screen_, x, y);
        }
        break;
    default: break;
    }
    if (const auto clicked = clickAt(x, y)) {
        answerRecolourName(naming.clicked(screen_, *clicked));
    }
}

void Game::leaveRecolour(bool keep) {
    const bool direct = recolour_.direct;
    answerRecolour(keep);
    if (!recolour_.window.isOpen() && !direct) {
        answerDesign(keep);
    }
}

void Game::recolourAskEvent(const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    auto& r = recolour_;
    std::optional<std::uint32_t> answer;
    if (e.type == Type::KeyDown && !e.repeat) {
        answer = e.key == ts2::platform::Key::Return   ? std::optional(kYesButton)
                 : e.key == ts2::platform::Key::Escape ? std::optional(kCancelButton)
                                                       : std::nullopt;
    } else if (e.type == Type::MouseMotion || e.type == Type::MouseDown || e.type == Type::MouseUp) {
        const auto clicked = clickAt(x, y);
        answer = clicked ? r.ask.clicked(screen_, *clicked) : std::nullopt;
    }
    if (!answer) {
        return;
    }
    r.ask.close(screen_);
    auto press = std::exchange(r.asked, std::nullopt);
    if (*answer == kCancelButton) {
        r.next = 0;
        return;
    }
    leaveRecolour(*answer == kYesButton);
    if (r.window.isOpen()) {
        r.next = 0;
    } else if (press) {
        const bool scripted = std::exchange(scriptedMouse_, true);
        handleEvent(*press);
        press->type = Type::MouseUp;
        handleEvent(*press);
        scriptedMouse_ = scripted;
    }
}

Game::RecolourMouse Game::recolourMouse(const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    using Button = ts2::platform::MouseButton;
    auto& r = recolour_;
    if (r.window.holdsMouse()) {
        return RecolourMouse::Window;
    }
    if (r.lotButton) {
        if (e.type == Type::MouseUp && e.button == *r.lotButton) {
            r.lotButton.reset();
            return RecolourMouse::Lot;
        }
        return e.type == Type::MouseMotion ? RecolourMouse::Lot : RecolourMouse::Nobody;
    }
    if (e.type == Type::MouseUp || (e.type == Type::MouseMotion && e.held(Button::Left)) || r.window.over(screen_, x, y)) {
        return RecolourMouse::Window;
    }
    if (e.type == Type::MouseMotion) {
        return RecolourMouse::Lot;
    }
    if (e.type == Type::MouseWheel || e.button != Button::Left) {
        if (screen_.over(x, y)) {
            return RecolourMouse::Nobody;
        }
        if (e.type == Type::MouseDown) {
            r.window.stopTyping(screen_);
            r.lotButton = e.button;
        }
        return RecolourMouse::Lot;
    }
    r.window.stopTyping(screen_);
    return recolourPress(e, x, y);
}

Game::RecolourMouse Game::recolourPress(const ts2::platform::Event& e, int x, int y) {
    auto& r = recolour_;
    ts2::platform::Event press = e;
    if (!scriptedMouse_) {
        ts2::platform::mousePosition(press.x, press.y);
    }
    if (screen_.over(x, y)) {
        const auto button = screen_.buttonAt(x, y);
        if (!button) {
            return RecolourMouse::Nobody;
        }
        if (lotUi_.changesView(*button)) {
            r.lotButton = e.button;
            return RecolourMouse::Lot;
        }
    } else {
        const auto hit = lotPicker_.pick(lot_, lotVisible_, orbit_.camera().eye, screenRay(orbit_.camera(), width_, height_, press.x, press.y), &lotPose_);
        const std::uint32_t object = hit ? hit->object : 0;
        if (object != 0 && lotLife_->handLead(object) == lotLife_->handLead(r.shown->object())) {
            return RecolourMouse::Nobody;
        }
        if (object == 0 || !canDesign(object)) {
            r.lotButton = e.button;
            return RecolourMouse::Lot;
        }
        r.next = object;
    }
    if (!r.window.differs()) {
        leaveRecolour(false);
        return RecolourMouse::Lot;
    }
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kCancelText = 0x008E0002, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
    r.asked = press;
    r.ask.open(screen_, uiWidth_, uiHeight_, "Create a Recolor", "Do you want to keep the new colors on this object?",
               {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}, {kCancelButton, data_.text(kUiText, kCancelText)}});
    return RecolourMouse::Nobody;
}

bool Game::recolourEvent(const ts2::platform::Event& e) {
    using Type = ts2::platform::Event::Type;
    const bool mouse = e.type == Type::MouseMotion || e.type == Type::MouseDown || e.type == Type::MouseUp || e.type == Type::MouseWheel;
    auto& r = recolour_;
    if (!r.window.isOpen() || quitBox_.isOpen() || errorBox_.isOpen() || (!mouse && e.type != Type::KeyDown && e.type != Type::Text)) {
        return false;
    }
    if ((e.type == Type::MouseDown || e.type == Type::MouseUp) && e.button == ts2::platform::MouseButton::Left) {
        down_ = e.type == Type::MouseDown;
    }
    const auto [x, y] = scriptedMouse_ ? toUi(e.x, e.y) : mouseOnUi();
    if (mouse && (hoodMessage_.isOpen() || r.naming.isOpen() || r.ask.isOpen())) {
        cursors_.show(Cursors::kArrow);
    }
    if (hoodMessage_.isOpen()) {
        const bool answered = e.type == Type::KeyDown && !e.repeat && (e.key == ts2::platform::Key::Return || e.key == ts2::platform::Key::Escape);
        const auto clicked = mouse ? clickAt(x, y) : std::nullopt;
        if (answered || (clicked && hoodMessage_.clicked(screen_, *clicked))) {
            hoodMessage_.close(screen_);
        }
        return true;
    }
    if (r.naming.isOpen()) {
        recolourNameEvent(e, x, y);
        return true;
    }
    if (r.ask.isOpen()) {
        recolourAskEvent(e, x, y);
        return true;
    }
    if (e.type == Type::KeyDown && !r.window.typing()) {
        const auto binding = keyBinding(e);
        if (binding && viewKey(binding->command)) {
            return false;
        }
    }
    if (mouse) {
        const auto takes = recolourMouse(e, x, y);
        if (takes == RecolourMouse::Lot) {
            return false;
        }
        if (takes == RecolourMouse::Nobody) {
            down_ = down_ && r.lotButton.has_value();
            return true;
        }
        hoverAt_.reset();
        lotLife_->setDesignHovered(0);
    }
    std::optional<RecolourWindow::Answer> answer;
    if (!r.window.event(screen_, e, x, y) && mouse) {
        if (const auto clicked = clickAt(x, y)) {
            answer = r.window.clicked(screen_, *clicked);
        }
    }
    if (mouse) {
        constexpr std::array<std::uint32_t, 4> kCursors{Cursors::kArrow, Cursors::kSimsRotate, Cursors::kHandOpen, Cursors::kHandHolding};
        cursors_.show(kCursors[static_cast<std::size_t>(r.window.pointer(screen_, x, y))]);
    }
    answer = answer ? answer : r.window.takeAnswer();
    if (std::exchange(r.finish, false)) {
        answer = RecolourWindow::Answer::Accept;
    }
    if (answer) {
        answerRecolour(*answer == RecolourWindow::Answer::Accept);
    } else {
        wearRecolour();
    }
    return true;
}

} // namespace app
