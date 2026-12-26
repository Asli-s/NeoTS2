#pragma once

#include "collection_windows.hpp"
#include "description_box.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <string>

namespace app {

class PackageBreedDialog : public CollectionWindow {
public:
    enum class Answer { None, Ok, Cancel };

    bool open(ts2::ui::Screen& screen);
    void close();
    const std::string& name() const { return name_.text(); }
    const std::string& description() const { return description_.text(); }

    Answer clicked(int window) const;
    Answer event(const ts2::platform::Event& e, int x, int y);
    void tick();

private:
    bool under(int box, int x, int y) const;

    DescriptionBox name_, description_;
};

} // namespace app
