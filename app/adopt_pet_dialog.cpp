#include "adopt_pet_dialog.hpp"

#include "content/ui_text.hpp"
#include "dialog_fills.hpp"
#include "names.hpp"
#include "pet_panel.hpp"
#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xFEED8005, kCellScript = 0xFEED8006, kImages = 0x499DB772;
constexpr std::uint32_t kOk = 0x11111111, kCancel = 0x22222222;
constexpr std::uint32_t kPets = 0xA000, kScrollBar = 0x1008, kName = 0xC001, kNameText = 1, kFee = 0xC002, kTraits = 0xD003;
constexpr std::array<std::uint32_t, 3> kKinds{0xB001, 0xB002, 0xB003};
constexpr std::uint32_t kBehaviorsButton = 0xB004, kCommandsButton = 0xB005, kBehaviorsPage = 0xD001, kCommandsPage = 0xD002;
constexpr std::uint32_t kNoCommands = 0xD0A1, kCommands = 0xD0A2;
constexpr std::uint32_t kCellPicture = 2, kCellButton = 3, kMale = 0xDD, kFemale = 0xEE, kCellShape = 0xA9B30285;
constexpr std::uint32_t kBarTrack = 0xCA200405, kBarThumb = 0xCA200400;
constexpr CommandList::Look kCommandLook{20, "PhoneBooksListBox"};

} // namespace

bool AdoptPetDialog::open(ts2::ui::Screen& screen, int width, int height, const std::vector<Pet>& pets, Sources sources) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    sources_ = std::move(sources);
    for (const Pet& pet : pets) {
        if (pet.species >= 1 && pet.species <= static_cast<int>(kinds_.size())) {
            kinds_[static_cast<std::size_t>(pet.species - 1)].pets.push_back(pet);
        }
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    shape_ = screen.data().image(kImages, kCellShape).value_or(ts2::tga::Pixels{});
    grid_ = screen.find(root_, kPets);
    cells_.attach(screen, grid_, kCellScript, CellList::Place::Centred);
    bar_ = GameScrollBar();
    bar_.attach(screen, screen.find(grid_, kScrollBar), kImages, kBarTrack, kBarThumb, true);
    const int name = screen.find(root_, kName);
    name_.attach(screen, name, screen.find(name, kNameText));
    const int fee = screen.find(root_, kFee);
    feeFormat_ = fee >= 0 ? screen.text(fee) : std::string();
    const int commands = screen.find(root_, kCommandsPage);
    commands_.attach(screen, screen.find(commands, kCommands), screen.find(commands, kNoCommands), kCommandLook);
    behaviors_ = BehaviorPage();
    const int behaviors = screen.find(root_, kBehaviorsPage);
    behaviors_.attach(screen, behaviors, behaviors);
    showPage(screen, false);
    for (std::size_t k = 0; k < kinds_.size(); ++k) {
        screen.setEnabled(screen.find(root_, kKinds[k]), !kinds_[k].pets.empty());
    }
    const auto first = std::ranges::find_if(kinds_, [](const Kind& kind) { return !kind.pets.empty(); });
    showKind(screen, first != kinds_.end() ? static_cast<std::size_t>(first - kinds_.begin()) : 0);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void AdoptPetDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    name_.unfocus(screen);
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = grid_ = -1;
    sources_ = {};
    kinds_ = {};
    learned_ = {};
    waiting_.clear();
}

const AdoptPetDialog::Pet* AdoptPetDialog::chosen() const {
    const Kind& kind = kinds_[kind_];
    return kind.chosen < kind.pets.size() ? &kind.pets[kind.chosen] : nullptr;
}

void AdoptPetDialog::showKind(ts2::ui::Screen& screen, std::size_t kind) {
    kind_ = kind;
    for (std::size_t k = 0; k < kKinds.size(); ++k) {
        screen.setChecked(screen.find(root_, kKinds[k]), k == kind);
    }
    cells_.showItem(kinds_[kind].chosen);
    showPets(screen);
    showPet(screen);
}

void AdoptPetDialog::showPets(ts2::ui::Screen& screen) {
    const Kind& kind = kinds_[kind_];
    waiting_.clear();
    cells_.show(kind.pets.size(), [&](int cell, std::size_t index) {
        const Pet& pet = kind.pets[index];
        const int picture = screen.find(cell, kCellPicture), button = screen.find(cell, kCellButton);
        const ts2::tga::Pixels* portrait = sources_.portrait(pet.neighbor);
        screen.setVisible(picture, portrait != nullptr);
        if (portrait == nullptr) {
            waiting_.push_back(pet.neighbor);
        } else if (shape_.width > 0) {
            screen.setImage(picture, ts2::ui::cutToShape(*portrait, shape_, screen.uiSize()));
        }
        screen.setVisible(screen.find(cell, kMale), !pet.female);
        screen.setVisible(screen.find(cell, kFemale), pet.female);
        screen.setTip(button, fullName(pet.first, pet.last));
        screen.setChecked(button, index == kind.chosen);
    });
    bar_.set(screen, static_cast<int>(cells_.pages()), 1, static_cast<int>(cells_.page()));
}

void AdoptPetDialog::showPet(ts2::ui::Screen& screen) {
    const Pet* pet = chosen();
    const std::string first = pet != nullptr ? pet->first : std::string();
    name_.setName(screen, first);
    screen.setText(screen.find(root_, kFee), ts2::content::formatted(feeFormat_, {ts2::content::moneyText(pet != nullptr ? pet->fee : 0)}));
    PetPanel::showPersonality(screen, screen.find(root_, kTraits), pet != nullptr ? pet->personality : std::int16_t{0});
    learned_ = pet != nullptr ? sources_.learned(pet->neighbor) : Learned{};
    commands_.show(learned_.commands, first);
    behaviors_.show(learned_.behaviors, first, sources_.behavior);
}

void AdoptPetDialog::showPage(ts2::ui::Screen& screen, bool behaviors) {
    screen.setVisible(screen.find(root_, kBehaviorsPage), behaviors);
    screen.setVisible(screen.find(root_, kCommandsPage), !behaviors);
    screen.setChecked(screen.find(root_, kBehaviorsButton), behaviors);
    screen.setChecked(screen.find(root_, kCommandsButton), !behaviors);
}

bool AdoptPetDialog::clicked(ts2::ui::Screen& screen, int window, std::optional<Answer>& answer) {
    if (root_ < 0 || window < 0) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk || id == kCancel) {
        const Pet* pet = chosen();
        answer.reset();
        if (id == kOk && pet != nullptr) {
            const std::string name = name_.name();
            answer = Answer{pet->neighbor, name != pet->first ? name : std::string()};
        }
        return true;
    }
    if (id == kBehaviorsButton || id == kCommandsButton) {
        showPage(screen, id == kBehaviorsButton);
        return false;
    }
    if (const auto kind = std::ranges::find(kKinds, id); kind != kKinds.end()) {
        if (const auto picked = static_cast<std::size_t>(kind - kKinds.begin()); picked != kind_) {
            showKind(screen, picked);
        }
        return false;
    }
    if (behaviors_.clicked(window)) {
        behaviors_.show(learned_.behaviors, chosen() != nullptr ? chosen()->first : std::string(), sources_.behavior);
        return false;
    }
    if (const auto item = cells_.itemAt(window); item && id == kCellButton) {
        kinds_[kind_].chosen = *item;
        showPets(screen);
        showPet(screen);
    } else if (cells_.clicked(window)) {
        showPets(screen);
    }
    return false;
}

bool AdoptPetDialog::event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    const bool left = e.button == ts2::platform::MouseButton::Left;
    const std::uint64_t ms = ts2::platform::ticksNs() / 1'000'000;
    ListBoxRows& list = commands_.list();
    switch (e.type) {
    case Type::MouseDown:
        if (!left) {
            return false;
        }
        if (name_.under(screen, x, y)) {
            name_.mouseDown(screen, x, y, ms, e.shift);
            return true;
        }
        name_.unfocus(screen);
        return bar_.mouseDown(screen, x, y, ms) || list.mouseDown(x, y, ms);
    case Type::MouseMotion: {
        const bool held = name_.holdsMouse() || bar_.holdsMouse() || list.holdsMouse();
        name_.mouseMove(screen, x, y);
        bar_.mouseMove(screen, x, y);
        list.mouseMove(x, y);
        return held;
    }
    case Type::MouseUp: {
        const bool held = left && (name_.holdsMouse() || bar_.holdsMouse() || list.holdsMouse());
        if (held) {
            name_.mouseUp(screen, x, y);
            bar_.mouseUp(screen, x, y);
            list.mouseUp(x, y);
        }
        return held;
    }
    case Type::MouseWheel:
        return screen.visible(screen.find(root_, kCommandsPage)) && e.wheel != 0 && list.wheel(x, y, e.wheel < 0 ? -1 : 1);
    case Type::Text:
        if (name_.focused()) {
            name_.type(screen, e.text);
            return true;
        }
        return false;
    case Type::KeyDown:
        if (name_.focused()) {
            name_.key(screen, e.key, e.shift, e.ctrl);
            return true;
        }
        return false;
    default:
        return false;
    }
}

void AdoptPetDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (root_ < 0) {
        return;
    }
    name_.tick(screen, ms);
    bar_.tick(screen, ms);
    commands_.list().tick(ms);
    if (const auto page = static_cast<std::size_t>(std::max(0, bar_.value())); page != cells_.page() && page < cells_.pages()) {
        cells_.toPage(page);
        showPets(screen);
    } else if (std::ranges::any_of(waiting_, [&](std::int16_t pet) { return sources_.portrait(pet) != nullptr; })) {
        showPets(screen);
    }
    behaviors_.show(learned_.behaviors, chosen() != nullptr ? chosen()->first : std::string(), sources_.behavior);
    screen.setEnabled(screen.find(root_, kOk), chosen() != nullptr && !name_.name().empty());
}

} // namespace app
