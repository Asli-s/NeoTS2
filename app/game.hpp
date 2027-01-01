// The game's window. Game is defined in menu.cpp and the game_*.cpp files beside it.
#pragma once

#include "menu.hpp"
#include "baby_name_dialog.hpp"
#include "audio/system.hpp"
#include "effect_sounds.hpp"
#include "listeners.hpp"
#include "lifetime_benefits_dialog.hpp"
#include "skin_catalogs.hpp"
#include "aspiration_dialog.hpp"
#include "picture_window.hpp"
#include "price_dialog.hpp"
#include "major_dialog.hpp"
#include "purchase_dialog.hpp"
#include "gift_dialog.hpp"
#include "hire_dialog.hpp"
#include "leftovers_dialog.hpp"
#include "bug_box_dialog.hpp"
#include "naming_dialog.hpp"
#include "adopt_pet_dialog.hpp"
#include "cage_pet_dialog.hpp"
#include "custom_clothing_dialog.hpp"
#include "pet_look_dialog.hpp"
#include "register_breed_dialog.hpp"
#include "roommate_dialog.hpp"
#include "group_dialog.hpp"
#include "song_dialog.hpp"
#include "spellbook_dialog.hpp"
#include "novel_dialog.hpp"
#include "custom_picture_dialog.hpp"
#include "rack_dialog.hpp"
#include "stock_dialog.hpp"
#include "secondary_aspiration_dialog.hpp"
#include "family_tree_dialog.hpp"
#include "photo_album_dialogs.hpp"
#include "story_editor_dialog.hpp"
#include "phone_book_dialog.hpp"
#include "type_picker_dialog.hpp"
#include "sim_picker_dialog.hpp"
#include "trip_planner_dialog.hpp"
#include "vacation_benefits_dialog.hpp"
#include "vacation_mementos_dialog.hpp"
#include "destination_dialog.hpp"
#include "apartment_choice_dialog.hpp"
#include "college_dialogs.hpp"
#include "season_chooser.hpp"
#include "sub_hood_chooser.hpp"
#include "make_neighborhood.hpp"
#include "gift_codes_dialog.hpp"
#include "custom_stations_window.hpp"
#include "send_to_college_dialog.hpp"
#include "new_neighborhood_dialogs.hpp"
#include "first_load.hpp"
#include "change_appearance_dialog.hpp"
#include "face_edit.hpp"
#include "surgery_dialog.hpp"
#include "plan_outfit_dialog.hpp"
#include "business_outfit_dialog.hpp"
#include "buy_clothes_dialog.hpp"
#include "buy_collar_dialog.hpp"
#include "buy_jewelry_dialog.hpp"
#include "description_box.hpp"
#include "cheat_console.hpp"
#include "dialog_box.hpp"
#include "diagnostics.hpp"
#include "camera_height.hpp"
#include "click_gate.hpp"
#include "create_sim_family_tree.hpp"
#include "create_sim_make_child.hpp"
#include "create_sim_options.hpp"
#include "create_sim_collections.hpp"
#include "create_sim_window.hpp"
#include "turn_on_dialog.hpp"
#include "cursors.hpp"
#include "camera_angle.hpp"
#include "free_camera.hpp"
#include "neighborhood.hpp"
#include "lot_daylight.hpp"
#include "buy_hand.hpp"
#include "money_text.hpp"
#include "cost_labels.hpp"
#include "platform_area.hpp"
#include "content/awning_edit.hpp"
#include "wall_tool.hpp"
#include "floor_tool.hpp"
#include "loading_screen.hpp"
#include "lot_life.hpp"
#include "tv_stations.hpp"
#include "lot_light.hpp"
#include "lot_ui.hpp"
#include "pie_menu_ui.hpp"
#include "lot_view.hpp"
#include "neighborhood_ui.hpp"
#include "orbit.hpp"
#include "quit_box.hpp"
#include "saving_popup.hpp"
#include "script_window.hpp"
#include "story_album_dialog.hpp"
#include "ui/accelerators.hpp"
#include "welcome_dialog.hpp"
#include "portraits.hpp"

#include "content/cameras.hpp"
#include "content/stair_plan.hpp"
#include "content/cliff_paint.hpp"
#include "content/seabed_paint.hpp"
#include "content/paint_brush.hpp"
#include "content/terrain_brush.hpp"
#include "content/terrain_edit.hpp"
#include "content/wall_manager.hpp"
#include "sim/game_wide_save.hpp"
#include "sim/object_snow.hpp"
#include "sim/rooms.hpp"
#include "formats/cobject_record.hpp"
#include "formats/effects.hpp"
#include "formats/lot_records.hpp"
#include "ui/animated_bitmap.hpp"
#include "imposter_baker.hpp"
#include "decoration_tool.hpp"
#include "ground_edit_tool.hpp"
#include "move_lot_tool.hpp"
#include "package_breed_dialog.hpp"
#include "package_lot_dialog.hpp"
#include "lot_wall_rebuild.hpp"
#include "object_recolour.hpp"
#include "place_lot_dialog.hpp"
#include "recolour_window.hpp"
#include "render/frame_plan.hpp"
#include "scene/house_light.hpp"
#include "scene/imposters.hpp"
#include "scene/effect_collision.hpp"
#include "scene/model_particles.hpp"
#include "scene/pool_ripples.hpp"
#include "scene/object_effects.hpp"
#include "content/lighting_state.hpp"
#include "content/lot.hpp"
#include "content/lot_snapshots.hpp"
#include "content/material_scripts.hpp"
#include "content/neighborhood.hpp"
#include "content/ui_data.hpp"
#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "content/user_props.hpp"
#include "formats/reia.hpp"
#include "scene/assets.hpp"
#include "scene/builder.hpp"
#include "scene/model_detail.hpp"
#include "scene/sim_subdivide.hpp"
#include "scene/create_sim_camera.hpp"
#include "scene/edit_history.hpp"
#include "scene/edited_sim.hpp"
#include "sim/create_sim.hpp"
#include "scene/lot_scene.hpp"
#include "scene/lot_skirt.hpp"
#include "scene/lot_snow.hpp"
#include "scene/pick.hpp"
#include "scene/portrait.hpp"
#include "scene/prop_fade.hpp"
#include "scene/roof_plan.hpp"
#include "scene/season_dress.hpp"
#include "ui/fonts.hpp"
#include "ui/screen.hpp"

#include "platform/platform.hpp"
#include "window_size_keeper.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <vector>

namespace ts2::content {
class SaveWriter;
}
namespace ts2::dbpf {
struct PackageImage;
}
namespace ts2::sim {
struct LotCameraView;
struct LotSaveCounts;
struct NewCharacterFiles;
}

namespace app {

// Builds, on a thread of its own, the Sims of a neighborhood's households whose family picture is
// missing, so their pictures are ready before the family bin or a lot card opens.
struct FamilyPictureWorker;
std::shared_ptr<FamilyPictureWorker> startFamilyPictureWorker(const std::filesystem::path& install, const std::filesystem::path& folder,
                                                              std::vector<std::uint32_t> families);
// Nullopt when it holds none of them or can't be read.
std::optional<std::pair<std::filesystem::path, std::vector<std::uint8_t>>> withoutFamilyPictures(const std::filesystem::path& folder,
                                                                                                const std::vector<std::uint32_t>& families);

// The game in its window: the main menu, a neighborhood opened from it, and a lot entered from
// that neighborhood.
class Game {
public:
    Game(ts2::content::UiData& data, ts2::ui::Fonts& fonts, ts2::render::IRenderer& renderer, const std::filesystem::path& install,
         const MenuOptions& options);
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    // Shows the menu, or what the options ask for, until the window is closed or the picture taken.
    void run();

private:
    // A neighborhood built in the background, then shown: its scene, camera and panel.
    struct Built {
        ts2::scene::Scene scene;
        ts2::scene::NeighborhoodSceneStats stats;
        app::Orbit camera;
        std::optional<ts2::camera::Config> freeRig;  // its free camera's settings
        bool realisticSea = false;                   // the realistic sea it was built with
        bool realisticPonds = false;                 // and ponds
        std::optional<ts2::scene::HoodDrift> drift;
        ts2::scene::NeighborhoodPlumbobs plumbobs;
        app::NeighborhoodUi::Content panel;
        ts2::render::IRenderer::Prepared gpu;
        app::NeighborhoodTimes times;  // its look by day and by night
        std::unique_ptr<ts2::content::EffectsFiles> effects;  // what its decorations play
        std::optional<std::int32_t> id;                        // its neighborhood id
        std::uint32_t welcomePack = 0;  // the pack whose Welcome dialog its first load shows, 0 for none
        // On its first visit, its story album's pages, which then open (none: not its first visit).
        std::optional<std::vector<ts2::content::StoryPage>> storyAlbum;
        // The worker building its households' family pictures that are missing, started as it is built.
        std::shared_ptr<FamilyPictureWorker> pictures;
    };

    // What the ground around a lot is built from, kept so that a new View Distance can build it again
    // while the lot is open.
    struct SkirtSource {
        std::shared_ptr<ts2::scene::Assets> assets;
        const ts2::scene::Scene* hood = nullptr;  // the neighborhood's scene, open for as long as the lot is
        ts2::scene::LotFootprint footprint;
        std::string terrainType;
        std::map<std::string, std::string> roadTextures;
        std::shared_ptr<const ts2::scene::Heights> lotHeights;
        int groundLevel = 0;
        std::optional<ts2::content::WorldBounds> worldBounds;
        ts2::scene::LotGroundLook groundLook;
        bool poolStyleSea = false, smoothLotSkirts = false;
        int defaultMargin = 9;  // globalProps.xml's lotSkirtSizeIncrease
        app::SceneParts hoodParts;  // the neighborhood's when the lot was loaded, which come first in the lot's scene
    };

    // A lot's surroundings built again at another View Distance: the neighborhood's decorations and the
    // skirt, with the imposters of that area.
    struct SurroundingsBuilt {
        int margin = 0;  // its surroundingsKey
        ts2::scene::Scene decorations, skirt;
        bool sharesParts = false;  // see propsToAdd
        std::vector<ts2::scene::PaintedTerrain::ImposterPart> imposters;
    };

    // A neighbor's house built for lot view, with the reader of the game's files its builds use, as the
    // one the game runs on is used on the main thread meanwhile.
    struct NeighborBuilt {
        std::uint32_t id = 0;
        ts2::scene::Scene scene;
        std::vector<std::string> imageKeys;  // see SceneBuilder::imageKeys
        // For each of its images, the lot's image it uses instead (-1 for none), as the shared images
        // stood when it was built, and its images and meshes uploaded ahead with those left out.
        std::vector<int> imageAt;
        ts2::render::IRenderer::Addition gpu;
        std::shared_ptr<ts2::scene::Assets> assets;
        std::size_t worker = 0;  // the house worker that built it
        bool failed = false;  // its imposter stays, and it isn't tried again
        std::string state;  // the lighting state it was lit in
        ts2::scene::SeasonLook season;
        bool relight = false;  // built again only for its light (see relightNeighborHouse)
        ts2::scene::HouseLight light;
        bool lightKept = false;
        bool interior = false;  // only the objects inside its house (see addHouseInterior)
        app::LotShadowBand band;  // its sun shadow around its lot
        // For an interior built again: the lot's images its first build used.
        std::optional<std::vector<int>> imageAtBefore;
    };
    // Where a part of a neighbor's house went in the lot's scene. imageAt gives the lot's image used
    // for each of its images, -1 for none.
    struct HousePartPlace {
        std::size_t first = 0, count = 0, firstMesh = 0, meshes = 0, firstMaterial = 0, materials = 0, firstCube = 0, cubes = 0;
        std::vector<int> ownImages, imageAt;
    };

    // A lot built in the background, then shown.
    struct LotBuilt {
        ts2::scene::Scene lot;  // in its neighborhood when it has one
        app::LotView view;
        app::Orbit camera;
        ts2::render::IRenderer::Prepared gpu;
        std::shared_ptr<const app::RouteModelTable> routeModels;
        std::shared_ptr<ts2::content::Lot> content;  // the lot as loaded, for its walls to be changed
        // For lighting it again as its clock moves on.
        std::shared_ptr<app::LotLightBase> light;
        std::string lightState;
        ts2::scene::Transform place;
        std::optional<ts2::camera::Config> freeRig;  // the free camera's settings
        // The view the lot was saved with, in the game's coordinates, when the camera came from it.
        std::optional<ts2::savedcamera::ViewState> savedView;
        ts2::savedcamera::Angles savedAngles;  // the Live camera's, saved to keys
        std::array<std::optional<ts2::savedcamera::FreeState>, ts2::savedcamera::kSlots> savedFreeAngles;
        std::size_t decorations = 0;  // the scene's first instances: the neighborhood's plants and decorations
        std::size_t surroundings = 0;  // those and the skirt's instances after them
        std::shared_ptr<const SkirtSource> skirt;  // none for a lot shown without its neighborhood
        int margin = 0;                            // the skirt's View Distance, in tiles
        // The lot's own images by what they were made from (see SceneBuilder::imageKeys), from firstImage on.
        std::vector<std::string> imageKeys;
        std::size_t firstImage = 0;
        ts2::scene::SeasonLook season;       // what the lot and the land around it wear
        ts2::scene::SeasonDresses dresses;  // the plants' around it, when the neighborhood wears another
        // With Real Houses: the streets' shadow image and where it lies.
        int streetShadow = -1;
        app::StreetShadowArea streetArea;
    };

    // A neighborhood tile's moving picture.
    struct Playing {
        ts2::reia::Video video;
        ts2::tga::Pixels picture;
        std::size_t frame = 0;
        int window = -1;
    };

    // Whether a background job is still running (a finished one can be replaced without waiting).
    template <typename Job>
    static bool loading(const Job& job) {
        return job.valid() && job.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
    }

    // The ground around the lot `margin` tiles out, and that area.
    static std::pair<ts2::scene::Scene, ts2::scene::SkirtArea> makeSkirt(const SkirtSource& s, int margin);

    // The main menu.
    void setUpMenu();
    // Fits the menu's background picture to the screen.
    void fitBackdrop();
    // Plays the plumbob above the menu's logo from its first frame, and shows the frame it is on.
    void playPlumbob();
    void showPlumbob();
    void setUpTiles();
    void readVideos();
    void dropVideos();
    void countPages();
    void showPage();
    // The plus tile after the neighborhoods: the windows that make a custom neighborhood.
    // `type` is NewNeighborhoodDialogs::open's.
    void openNewNeighborhood(std::uint32_t type = 1);
    void newNeighborhoodAnswer(const app::NewNeighborhoodDialogs::Answer& answer);
    void refuseCity(bool notSmall);
    // Opens the neighborhood the windows asked for once it is made, or asks to leave the lot first.
    void finishNewNeighborhood();
    // Gives a neighborhood made in `folder` its place among the tiles. Returns its index in hoods_.
    std::size_t addNeighborhoodTile(const std::filesystem::path& folder);
    void removeNeighborhoodTile(std::size_t index);
    // The preview's Delete: a question, then the neighborhood goes with every place added to it. The one
    // that is open and the last one stay.
    void askToDeleteNeighborhood();
    void answerDeleteNeighborhood(bool yes);
    // The same for one added place, from its preview in a chooser.
    void askToDeletePlace(const app::CollegeDialogs::Answer& answer);
    void answerDeletePlace(const std::filesystem::path& place);
    std::string deletePlace(const std::filesystem::path& place);
    void showPreview();
    void leaveTileName(std::size_t tile);
    void leaveTileNames();
    void showOpenName(std::size_t index);
    void leavePreviewDescription();
    void saveNeighborhoodTexts();
    void playVideos();
    void menuClicked(int window, std::uint32_t id);

    // The neighborhood.
    // A neighborhood to open in place of the main one: its package, such as <hood>_University, and name.
    struct CollegePick {
        std::filesystem::path package;
        std::string name;
    };
    // Builds the chosen neighborhood, or `college` of it, in the background. It shows once built.
    void openNeighborhood(std::optional<CollegePick> college = std::nullopt);
    void showNeighborhoodLoading();
    // A preview's sub-neighborhood button: the chooser of the chosen neighborhood's sub-neighborhoods
    // of `type` (2 colleges, 3 downtowns, 4 shopping districts, 5 vacation destinations).
    void openSubHoodChooser(std::uint32_t type);
    void subHoodAnswer(const app::SubHoodChooser::Answer& answer);
    // Opens a college of the open neighborhood (its <hood>_University package) in the neighborhood
    // view, as the college preview's Play does.
    void openCollege(const std::filesystem::path& package, const std::string& name);
    // Builds the neighborhood whose own package is `hoodPackage` in the background (see
    // scene::addNeighborhood). Its folder is the package's.
    // `entering` is false when the neighborhood already shown is only read again.
    std::future<Built> startNeighborhoodBuild(const std::filesystem::path& hoodPackage, bool entering = true);
    void showNeighborhood(Built built);
    // Builds the open neighborhood's scene again for a new Water choice, and swaps it in once built,
    // keeping the camera, the panels and the time of day.
    void refreshNeighborhood();
    void freeEmptyApartments();
    void showRefreshedNeighborhood(Built built);
    // Puts a new Water choice to work: around the open lot at once, in the neighborhood once it shows.
    void applySeaWater();
    // The key the surroundings of a View Distance built with or without the realistic sea are kept by.
    static int surroundingsKey(int margin, bool realisticSea) { return margin * 2 + (realisticSea ? 1 : 0); }
    void showChooser();
    bool chooserOpen() const { return (inNeighborhood_ || inLot_) && menu_ >= 0 && screen_.visible(menu_); }
    // A box or menu over the neighborhood that takes the mouse and keys: lots can't be clicked and
    // the camera only drifts behind it.
    bool neighborhoodCovered() const { return chooserOpen() || quitBox_.isOpen() || hoodFlight_; }
    // Whether the lot has something to save since it loaded or was saved. Buy and Build mode changes count
    // even when undone since.
    bool lotChanged() const {
        return lotRan_ || buyHand_.changedLot() || (lotLife_ && !createSim_ && shownView() != rememberedView_);
    }
    ts2::lotrecords::ViewRecord shownView() const { return {playerPaused_, lotView_.view.level - lotView_.ground, lotView_.wallMode()}; }
    void openQuitBox(bool askSave = false, bool leaving = false, bool newNeighborhood = false);
    void openQuitBoxWithoutSaving(std::uint32_t group, std::uint32_t text, bool leaving);
    void coverForQuitBox();
    // Quit and the options panel's Neighborhood button on a lot. Where the lot may not be saved, or
    // its scripts have turned lot changes off, they warn that its changes will be lost.
    void askToQuitLot();
    void askToLeaveLot();
    // The neighbor's house under the mouse, and the point hit. None when this lot hides it.
    struct NeighborLotHit {
        std::int32_t lot = 0;
        std::array<float, 3> point{};
    };
    std::optional<NeighborLotHit> neighborLotAt(float x, float y);
    bool clickNeighborLot(float x, float y);
    bool hidesNeighborLot(float x, float y, std::uint32_t lot, float distance) const;
    std::string gameName();
    void answerNeighborLot(std::uint32_t button);
    void closeNeighborLotAsk();
    void visitNeighborLot(std::int32_t lot, bool walks);
    void playNeighborLot(std::uint32_t lot, bool saves);
    void returnToMainNeighborhood();
    void askToCloseWindow();
    // Shows the naming dialog when the lot's scripts ask for Sims' names, and closes it when answered.
    void updateBabyNames();
    // Shows the game's "Object Error" dialog for the oldest script error the lot holds for it.
    void updateObjectErrors();
    void answerObjectError(std::uint32_t button);
    void resetObjectInError();
    void answerBabyNames(bool ok);
    // Shows the Personal Phonebook when a phone's script asks for a Sim, and closes it when answered.
    void updatePhoneBook();
    void answerPhoneBook(std::optional<std::int16_t> picked);
    void closePhoneBook();
    void updateTypePicker();
    bool openSitters(const ts2::sim::World::TypePickerRequest::Sitters& sitters);
    // The picture beside the picked sitter, none while it loads.
    std::optional<ts2::tga::Pixels> sitterPicture(const ts2::sim::World::TypePickerRequest::Sitters& sitters, std::uint32_t object);
    void answerTypePicker(std::optional<std::uint32_t> picked);
    void closeTypePicker();
    void updateDestination();
    void updateSimPicker();
    // A restaurant's menu in the Sim picker. False when its UI script is missing.
    bool openMenu(const ts2::sim::World::SimPickerRequest::Menu& menu);
    bool openGiveUpPets(const ts2::sim::World::SimPickerRequest& asked);
    void answerSimPicker(std::optional<std::vector<std::int16_t>> picked);
    void closeSimPicker();
    void updateTripPlan();
    void answerTripPlan(std::optional<app::TripPlannerDialog::Plan> plan);
    void closeTripPlan();
    // "Choose Vacation Benefits". Accept asks first when a benefit does nothing for its Sim.
    void updateVacationBenefits();
    void vacationBenefitsClicked(int window);
    void closeVacationBenefits();
    void updateVacationMementos();
    void updateAspiration();
    void updatePrice();
    bool priceEvent(const ts2::platform::Event& e, int x, int y);
    bool priceKeys(const ts2::platform::Event& e);
    bool collectionKeys(const ts2::platform::Event& e);
    void closePrice();
    void updateMajor();
    void majorClicked(int window);
    void closeMajor();
    void updatePurchase();
    bool purchaseEvent(const ts2::platform::Event& e, int x, int y);
    void closePurchase();
    void updateGift();
    bool giftEvent(const ts2::platform::Event& e, int x, int y);
    void closeGift();
    void updateHiring();
    bool hiringEvent(const ts2::platform::Event& e, int x, int y);
    bool hiringWheel(const ts2::platform::Event& e);
    void closeHiring();
    Applicant applicant(std::int16_t neighbor);
    // The leftovers window. The lot stays paused while it is open.
    void updateLeftovers();
    void leftoversClicked(int window);
    void closeLeftovers();
    // The window of a magazine or video game rack.
    void updateRack();
    bool rackEvent(const ts2::platform::Event& e, int x, int y);
    void closeRack();
    // The window that names a novel or sewn clothes.
    void updateNaming();
    bool namingEvent(const ts2::platform::Event& e, int x, int y);
    bool namingKeys(const ts2::platform::Event& e);
    void closeNaming();
    void updatePhotoOrder();
    bool photoOrderEvent(const ts2::platform::Event& e, int x, int y);
    void answerPhotoOrder(app::PhotoOrganizerDialog::Answer answer);
    std::optional<ts2::sim::World::PhotoOrder> orderPhotoAlbum();
    std::optional<ts2::sim::World::PhotoOrder> orderPhotoPrint();
    void closePhotoOrder();
    void updatePhotoAlbum();
    bool photoAlbumEvent(int x, int y);
    bool photoWindowKeys(const ts2::platform::Event& e);
    void closePhotoAlbum();
    std::optional<GroupDialog::Setup> groupSetup(const ts2::sim::SimGroups& groups);
    void updateGroups();
    bool groupsEvent(const ts2::platform::Event& e, int x, int y);
    bool groupsKeys(const ts2::platform::Event& e);
    void closeGroups();
    void updateCustomClothing();
    bool customClothingEvent(int x, int y);
    void closeCustomClothing();
    void updatePetLook();
    std::optional<PetLookDialog::Source> petLookSource(std::int16_t pet);
    OverlayRows::Source petOverlaySource(const ts2::scene::pet::Wearer& wearer, std::optional<std::uint32_t> household);
    std::optional<ts2::tga::Pixels> drawPetLookView(const ts2::sim::PetLook& look, unsigned width, unsigned height, float turn, float zoom);
    void answerPetLook(bool ok);
    void dropPetLookSim();
    void closePetLook();
    void updateBreed();
    bool breedEvent(const ts2::platform::Event& e, int x, int y);
    bool breedKeys(const ts2::platform::Event& e);
    void closeBreed();
    // The window that names a pet bought for a cage and picks its look.
    void updateCagePet();
    bool cagePetEvent(const ts2::platform::Event& e, int x, int y);
    bool cagePetKeys(const ts2::platform::Event& e);
    void closeCagePet();
    void updateRoommates();
    bool roommatesEvent(const ts2::platform::Event& e, int x, int y);
    bool roommatesWheel(const ts2::platform::Event& e);
    void closeRoommates();
    void updateAdoption();
    bool adoptionEvent(const ts2::platform::Event& e, int x, int y);
    bool adoptionKeys(const ts2::platform::Event& e);
    void closeAdoption();
    void updateCustomPicture();
    bool customPictureEvent(const ts2::platform::Event& e, int x, int y);
    bool customPictureKeys(const ts2::platform::Event& e);
    ts2::content::LotPicture customPictureMade(const std::string& material, bool draft);
    void closeCustomPicture();
    void updateNovel();
    bool novelEvent(int x, int y);
    void closeNovel();
    void updateBugBox();
    bool bugBoxEvent(int x, int y);
    void closeBugBox();
    bool changeProgressWindow(const ts2::sim::World::ProgressWindow& change);
    void closeProgressWindow();
    // Asks for the name of a song composed on the synthesizer.
    void updateSong();
    bool songEvent(const ts2::platform::Event& e, int x, int y);
    bool songKeys(const ts2::platform::Event& e);
    void closeSong();
    // Shows a witch's spell book when it is asked for. Closing it marks everything in it as seen.
    void updateSpellbook();
    bool spellbookEvent(int x, int y);
    void closeSpellbook();
    // The pictures a script asks for: one the player frames with a viewfinder, a portrait or a photo
    // booth's.
    void updateSnapshot();
    bool snapshotKey(const ts2::platform::Event& e);
    // The view inside the viewfinder's frame, without the plumbobs.
    std::optional<ts2::tga::Pixels> framedView();
    // Keeps a picture as a photo of the household's album, named after the kind of neighborhood.
    std::optional<ts2::sim::World::Snapshot> keepPhoto(const ts2::tga::Pixels& picture);
    std::optional<ts2::sim::World::Snapshot> makeSnapshot(const std::string& material, const ts2::tga::Pixels& image);
    std::optional<ts2::tga::Pixels> portraitOf(std::uint32_t guid, bool hateLetter);
    std::optional<ts2::tga::Pixels> photoBoothPicture(const ts2::sim::World::SnapshotRequest::Booth& booth);
    void closeSnapshot();
    // The player's own snapshot of the view for the household's story album, or the neighborhood's
    // where no household is played. The view flashes white meanwhile.
    void takeAlbumSnapshot();
    void finishSnapshot();
    void storeFamilySnapshot(std::uint32_t album, const std::optional<ts2::tga::Pixels>& family);
    std::uint32_t snapshotAlbum();
    static std::uint32_t uniqueNumber();
    void showSnapshotHelp(std::uint32_t album);
    void updateSnapshotFlash();
    void updateBusinessInfo();
    bool businessInfoEvent(int x, int y);
    void closeBusinessInfo();
    app::SpellbookDialog::Contents spellbookContents(const ts2::sim::InventoryToken& witch, std::int16_t asker, std::int16_t neighbor);
    void updateStock();
    bool stockEvent(const ts2::platform::Event& e, int x, int y);
    void closeStock();
    app::AspirationLists aspirationLists();
    void aspirationClicked(int window);
    void closeAspiration();
    std::vector<app::SimPickerDialog::Entry> simEntries(std::int16_t asker, const std::vector<std::int16_t>& neighbors);
    void destinationClicked(int window);
    std::optional<CollegePick> neighborhoodById(std::int32_t id) const;
    void leaveForNeighborhood(std::optional<CollegePick> other);
    void closeDestination();
    // Shows the appearance editor when a mirror's or dresser's script asks, and closes it when answered.
    void updateChangeAppearance();
    void answerChangeAppearance(bool ok);
    void closeChangeAppearance();
    // The same for the Home Plastic Surgery Kit's window (game_surgery.cpp).
    bool updateSurgery();
    void answerSurgery(bool ok);
    void closeSurgery();
    void dropSurgerySim();
    void dragSurgeryFace(const LotLife::AppearanceHairs& sim, const ts2::faceshape::FaceShape& start, const app::SurgeryDialog::Steps& steps);
    std::optional<ts2::tga::Pixels> drawSurgeryView(const LotLife::AppearanceHairs& sim, const app::SurgeryDialog::Shape& face, unsigned width,
                                                    unsigned height, float turn, float away);
    // Shows the outfit planner when a dresser's script asks, and closes it when answered.
    void updatePlanOutfit();
    void answerPlanOutfit(bool ok);
    void closePlanOutfit();
    // The same for Plan Business Outfit.
    void updateBusinessOutfit();
    void answerBusinessOutfit(bool ok);
    void closeBusinessOutfit();
    // The same for Buy Clothing at a clothing rack and Buy Jewelry at a jewelry counter.
    void updateBuyClothes();
    void answerBuyClothes(bool ok);
    void closeBuyClothes();
    app::ShopDialog& shopWindow();  // the open one of the three, closed when none is open
    app::ShopDialog::Goods shopGoods(const ts2::sim::World::BuyClothesRequest& asked, const LotLife::AppearanceHairs& buyer);
    app::BuyClothesDialog::Source buyClothesSource(const ts2::sim::World::BuyClothesRequest& asked);
    app::BuyJewelryDialog::Source buyJewelrySource(const ts2::sim::World::BuyClothesRequest& asked);
    app::BuyCollarDialog::Source buyCollarSource(const ts2::sim::World::BuyClothesRequest& asked);
    // A clothing piece's picture for the outfit planner, drawn as the game draws it on its Create-A-Sim
    // mannequin of the age and gender, over a clear background. Nullopt when it can't be drawn.
    std::optional<ts2::tga::Pixels> drawClothingPicture(std::uint32_t age, std::uint32_t gender, const ts2::scenegraph::Link& piece);
    // Read from the game's picture cache, else drawn and added to it.
    std::function<std::optional<ts2::tga::Pixels>(const ts2::scenegraph::Link& piece)> clothingPictures(std::uint32_t age, std::uint32_t gender);
    // The outfit planner's Sim view: the Sim wearing the outfit `planned`, turned `turn` radians.
    std::optional<ts2::tga::Pixels> drawPlanOutfitView(const LotLife::AppearanceHairs& sim,
                                                       const std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>& planned,
                                                       unsigned width, unsigned height, float turn);
    // A Sim built for a dialog's Sim view, kept hidden in the lot while the view shows it. Its hair
    // swings on a clock of its own, as the lot is paused.
    struct ViewSim {
        ts2::scene::Actor actor;
        ts2::scene::ViewHair hair;
        double frame = 0;  // the seconds the next picture moves the hair on
    };
    ViewSim keepViewSim(ts2::scene::Actor actor);
    void dropViewSim(const ViewSim& sim);
    // Notes how long the last frame took and tells whether the Sim's hair still swings.
    bool tickViewSim(ViewSim& sim);
    // Draws the selected Sim's head in the open pie menu.
    void updatePieHead();
    void dropPieHead();
    // Take the Sims kept for the appearance editor's and the outfit planner's view out of the lot.
    void dropAppearanceSim();
    void dropPlanOutfitSim();
    void dropBusinessOutfitSim();
    void dropBuyClothesSim();
    // The view's figure: a mannequin of the age and gender wearing `worn`, `hair` and the jewelry
    // `families`.
    struct ShopFigure {
        std::uint32_t age = 0, gender = 0;
        std::vector<ts2::scenegraph::Link> worn;
        std::optional<ts2::scenegraph::Link> hair;
        std::vector<std::string> families;
        bool operator==(const ShopFigure&) const = default;
    };
    std::optional<ts2::tga::Pixels> drawShopView(ShopFigure figure, unsigned width, unsigned height, float turn);
    std::optional<ts2::tga::Pixels> drawBusinessOutfitView(const LotLife::AppearanceHairs& sim,
                                                           const std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>& outfit,
                                                           unsigned width, unsigned height, float turn, float zoom);
    // A hair's picture for the appearance editor, drawn as the game draws it on its stock Sim of the
    // age and gender, over a clear background. Nullopt when it can't be drawn.
    std::optional<ts2::tga::Pixels> drawHairPicture(std::uint32_t age, std::uint32_t gender, const ts2::scenegraph::Link& hair);
    // The same for a face overlay family in a hair tone, on the stock Sim's bald head, seen by the
    // picture camera `shot` (see ts2::scene::overlayPictureShot).
    std::optional<ts2::tga::Pixels> drawOverlayPicture(std::uint32_t age, std::uint32_t gender, const std::string& family, const std::string& shot,
                                                       const std::string& hairTone);
    std::optional<ts2::tga::Pixels> drawHeadPicture(std::uint32_t age, const ts2::scene::MadeLook& look);
    std::optional<ts2::tga::Pixels> drawWholeSimPicture(std::uint32_t age, const ts2::scene::MadeLook& look);
    // Overlay pictures are read from the game's picture cache, else drawn and added to it.
    std::function<std::optional<ts2::tga::Pixels>(const app::OverlayRows::Choice&, const std::string& hairTone)> overlayPictures(std::uint32_t age,
                                                                                                                              std::uint32_t gender);
    app::OverlayRows::Source overlaySource(std::shared_ptr<const LotLife::AppearanceHairs> sim);
    // Draws a picture Sim (put in the lot by LotLife) with `view` and takes it out of the lot again.
    // `pose` is the picture's pose, the age's usual one when empty. The picture is `side` pixels square.
    std::optional<ts2::tga::Pixels> drawCasPicture(std::uint32_t age, const ts2::scene::Actor& actor, const ts2::scene::PictureView& view,
                                                   const std::string& pose = {}, unsigned side = ts2::scene::PictureView::kSize);
    // A pet collar's picture, on a plain pet of the collar's species.
    std::optional<ts2::tga::Pixels> drawCollarPicture(const ts2::scenegraph::Link& collar, unsigned side);
    std::function<std::optional<ts2::tga::Pixels>(const ts2::scenegraph::Link&)> collarPictures();
    std::function<std::optional<ts2::tga::Pixels>(const ts2::scenegraph::Link&)> markingPictures();
    std::optional<ts2::tga::Pixels> drawPetPicture(const std::optional<LotLife::CollarPicturePet>& pet, unsigned side = ts2::scene::PictureView::kSize);
    std::function<std::optional<ts2::tga::Pixels>(const std::string&)> petOptionPictures(std::uint32_t species, std::uint32_t option);
    std::function<std::optional<ts2::tga::Pixels>(const std::string&)> petShapePictures(std::uint32_t species, std::string region);
    // The catalog picture the game draws of object type `guid` when it has none of its own.
    std::optional<ts2::tga::Pixels> drawObjectPicture(std::uint32_t guid, std::uint32_t named = 0);
    // The picture of an object in archive `archive` of neighbor `owner`'s inventory (0 for the neighborhood's),
    // `side` pixels wide and high at 100% UI Size.
    std::optional<ts2::tga::Pixels> storedPicture(std::uint32_t guid, std::uint32_t archive, std::int16_t owner, std::uint32_t side);
    // The picture the game draws of a colour choice it hasn't cached: `model` drawn in the colours
    // given as (material, subset).
    std::optional<ts2::tga::Pixels> drawColourPicture(const std::string& model, const std::vector<std::pair<std::string, std::string>>& colours);
    std::optional<ts2::tga::Pixels> drawAwningPicture(const std::string& cap);
    std::optional<ts2::tga::Pixels> drawDormerPicture(const std::string& model);
    std::optional<ts2::tga::Pixels> drawPlatformPicture(std::int32_t key);
    // Draws a model LotLife put in the lot for a picture, then takes it out again.
    std::optional<ts2::tga::Pixels> drawPicture(const std::optional<LotLife::ObjectPicture>& picture);
    // Shows the game's message box (the newspaper's job offer among them) when a script asks, and
    // closes it when answered with the button pressed, counted from 0.
    void updateMessage();
    void answerMessage(std::uint8_t button);
    void closeMessage();
    std::optional<ts2::tga::Pixels> framedPicture(const std::optional<ts2::tga::Pixels>& picture);
    // Whether one of the game's dialogs is open over the lot or the neighborhood. The camera stays put meanwhile.
    bool dialogOpen() const {
        return quitBox_.isOpen() ||
               errorBox_.isOpen() ||
               flattenAsk_.isOpen() ||
               deleteHoodAsk_.isOpen() ||
               babyNames_.isOpen() ||
               phoneBook_.isOpen() ||
               typePicker_.isOpen() ||
               aspiration_.isOpen() ||
               price_.isOpen() ||
               major_.isOpen() ||
               purchase_.isOpen() ||
               gift_.isOpen() ||
               hire_.isOpen() ||
               jobOffer_.isOpen() ||
               leftovers_.isOpen() ||
               rack_.isOpen() ||
               naming_.isOpen() ||
               adoption_.isOpen() ||
               groupDialog_.isOpen() ||
               roommates_.isOpen() ||
               customClothing_.isOpen() ||
               petLook_.window.isOpen() ||
               breedDialog_.isOpen() ||
               cagePetDialog_.isOpen() ||
               photoOrganizer_.isOpen() ||
               photoAlbum_.isOpen() ||
               novel_.isOpen() ||
               customPicture_.isOpen() ||
               bugBox_.isOpen() ||
               song_.isOpen() ||
               spellbook_.isOpen() ||
               lotUi_.businessWindowOpen() ||
               stock_.isOpen() ||
               simPicker_.isOpen() ||
               tripPlanner_.isOpen() ||
               vacationBenefits_.isOpen() ||
               vacationMementos_.isOpen() ||
               destination_.isOpen() ||
               changeAppearance_.isOpen() ||
               surgery_.window.isOpen() ||
               planOutfit_.isOpen() ||
               businessOutfit_.window.isOpen() ||
               buyClothes_.window.isOpen() ||
               buyClothes_.jewelry.isOpen() ||
               buyClothes_.collars.isOpen() ||
               messageBox_.isOpen() ||
               neighborLotAsk_.isOpen() ||
               hoodMessage_.isOpen() ||
               savingPopup_.isOpen() ||
               (lotUi_.designDialog().isOpen() && !recolour_.window.isOpen()) ||
               lotUi_.collectionWindowOpen() ||
               lotUi_.customQuestionOpen() ||
               decorationDeleteAsk_.isOpen() ||
               lotUi_.businessPerks().isOpen() ||
               welcome_.isOpen() ||
               giftCodes_.isOpen() ||
               customStations_.isOpen() ||
               (recolour_.window.isOpen() && (recolour_.window.typing() || recolour_.naming.isOpen() || recolour_.ask.isOpen() || hoodMessage_.isOpen())) ||
               storyEditor_.isOpen() ||
               sendToCollege_.isOpen() ||
               storyAlbum_.isOpen() ||
               colleges_.isOpen() ||
               seasonChooser_.isOpen() ||
               lifetimeBenefits_.isOpen() ||
               secondaryAspiration_.isOpen() ||
               familyTree_.isOpen() ||
               placeLotDialog_.isOpen() ||
               moveInAsk_.isOpen() ||
               moveOutAsk_.isOpen() ||
               visitedLotAsk_.isOpen() ||
               movingOutPopup_.isOpen() ||
               moveHouseAsk_.isOpen() ||
               movingHousePopup_.isOpen() ||
               apartmentChoice_.isOpen() ||
               createSimAsk_.isOpen() ||
               createSimMessage_.isOpen() ||
               (createSim_ && createSim_->turnOns.isOpen());
    }
    // Typing goes on in the naming dialog after the cheat window closes over it.
    void keepBabyNameTyping() {
        if (!cheatConsole_.takesKeys() && babyNames_.isOpen()) {
            ts2::platform::startTextInput();
        }
    }
    void closeQuitBox();
    void closeChooser();
    void lotClicked(float x, float y);
    void showEmptyLotMessage(std::uint32_t lot);
    // The Bulldoze tool's click on a lot: the game's message why it can't be bulldozed, or its
    // question whether to bulldoze it.
    void bulldozeClicked(std::uint32_t lot);
    // The question answered: Yes bulldozes the lot behind the "Bulldozing Lot" box.
    void answerBulldoze(bool yes);
    // Bulldozes the lot the question was answered Yes for, once the box has been drawn.
    void runShownBulldoze();
    // A click on a lot while a household is chosen in the family bin: the question whether to move it
    // in, with the cost, or to combine it with the household living there, or the message why it
    // can't. In an apartment building the player first picks an empty apartment or a tenant to join.
    void moveInClicked(std::uint32_t lot);
    void showMoveInRefusal(ts2::sim::MoveInRefusal refusal, const std::string& moving, const std::string& livingThere);
    void askToMoveIn(std::uint32_t lot, const app::NeighborhoodUi::BinItem& family, const app::NeighborhoodUi::LotCard& card);
    void askToCombine(std::uint32_t lot, const app::NeighborhoodUi::BinItem& family, std::uint32_t with, const std::string& livingThere);
    void openMoveInAsk(const std::string& text);
    void apartmentAnswer(app::ApartmentChoiceDialog::Answer answer);
    void joinTenantClicked();
    // The question answered: Yes enters the lot with the household moving in, or combines the two
    // behind the "Combining Households" box. In a building it enters a new apartment.
    void answerMoveIn(bool yes);
    // Makes an apartment in a building for a household and saves it. Returns its lot, 0 when it failed.
    std::uint32_t makeApartment(std::uint32_t building, std::uint32_t family);
    // Combines the households the question was answered Yes for, once the box has been drawn.
    void runShownCombine();
    // The Move Family tool (see game_move_out.cpp): a click on a lot, the household chosen in an
    // apartment building's card, the question whether it moves out or the message why it can't, and
    // its move to the family bin behind the box that says so.
    std::filesystem::path lotPackage(std::uint32_t lot) const;  // its file in the open neighborhood
    std::string moveHouseRefusal(std::uint32_t lot) const;
    void moveHouseClicked(std::uint32_t lot);
    void answerMoveHouse(bool yes);
    void runShownMoveHouse();
    std::string moveHouse(std::uint32_t lot);
    void showMoveHouse(bool overPanels, std::uint32_t lot);
    void moveFamilyClicked(std::uint32_t lot);
    void moveTenantClicked();
    void askToMoveOut(const app::NeighborhoodUi::Resident& resident);
    void answerMoveOut(bool yes);
    void enterFromCard();
    void answerVisitedLot(bool yes);
    void runShownMoveOut();
    std::string moveOut(const app::NeighborhoodUi::Resident& resident);
    void showMoveFamily(bool overPanels, std::uint32_t lot);
    // Highlights a lot the tool can't be used on, 0 for none.
    void showRefusedLot(std::uint32_t lot);
    void changeFundsInNeighborhood(const ts2::sim::FundsChange& change);
    // A click while a sub-neighborhood chooser or its create dialog shows.
    void collegeClicked(int window);
    std::vector<app::CollegeDialogs::College> chooserColleges(std::uint32_t type);
    void collegeAnswer(const app::CollegeDialogs::Answer& answer);
    // Opens the chooser of the open neighborhood's sub-neighborhoods of `type` (2 colleges, 3 downtowns,
    // 4 shopping districts, 5 vacation destinations).
    void openCollegeChooser(std::uint32_t type = 2);
    void closeCollegeChooser();
    // The Season Chooser for the open neighborhood, from the top bar's season button.
    void openSeasonChooser();
    // The open neighborhood's story album, as its puck button and F4 open it.
    void openStoryAlbum();
    void seasonChooserClicked(int window);
    // Writes the seasons the Season Chooser picked into their neighborhood's identity record. The
    // game keeps them in memory until it next writes the neighborhood, as leaving it does.
    void saveSeasons();
    void changeNeighborhoodInfo(const std::filesystem::path& file, const std::function<void(ts2::lotrecords::NeighborhoodInfo&)>& change);
    void saveNight();
    // Asks for sub-neighborhoods of type makingType_: made at once, or on a lot once the player has said
    // whether to save it.
    void askForColleges(const std::vector<std::string>& ids);
    // Makes a sub-neighborhood of the open neighborhood from each template, in the create dialog of
    // makingType_. An empty id stands for customOrder_'s city.
    void makeColleges(const std::vector<std::string>& ids);
    void showNeighborhoodMaking(const std::string& name, std::uint32_t type);
    // Once a sub-neighborhood is made, makes the next one Play asked for. After the last, the top bar's
    // buttons show them and the last one made opens, or the lot they were asked from.
    void finishCollege();
    void makeNextCollege();
    app::FirstLoadTexts firstLoadTexts();
    // The lots bin's Move or Rotate Lot tool (game_move_lot.cpp). A release over a movable lot
    // picks it up, the carried lot follows the tile under the mouse, a press and drag turns it, and a
    // release places it where it fits.
    // `ray` is the camera's ray through the mouse, `under` the lot there (0 for none).
    void moveLotMouse(const ts2::platform::Event& e, float x, float y, const std::array<float, 3>& ray, std::uint32_t under);
    void loadLotRules();
    // The tool's cursor each frame over the neighborhood, `lot` the lot under the mouse (0 for none).
    void showMoveLot(bool overPanels, std::uint32_t lot);
    void pickUpLot(std::uint32_t lot);
    // Where the carried lot would go now: checks the spot, moves its imposter and shows its ghost.
    void carryLot();
    void putLotBack();
    // Turns the carried lot a quarter by the object tools' Rotate command ("," +1, "." -1), as the
    // game's lot tools do.
    void turnCarriedLot(int param);
    // Places the carried lot on another thread. finishLotPlacing then shows it placed and saves the
    // neighborhood on another thread.
    void placeCarriedLot();
    void finishLotPlacing();
    ts2::scene::PaintedTerrain groundToRepaint() const;
    bool canPickGround() const;
    void pickGroundMouse(const ts2::platform::Event& e, const std::array<float, 3>& ray, std::uint32_t lot, bool overPanels);
    // `key` is a Windows key code.
    bool pickedGroundKey(std::uint16_t key);
    void stepGroundEdits();
    void changeTerrainType(const std::string& name);
    int pickedGroundMaterial(const char* texture);
    void markPickedGround();
    // Writes the neighborhood's package as the tools last changed it, on another thread.
    void writeChangedHood();
    // Shows a placed lot in the neighborhood's scene without building it again (see the function).
    // False when the scene can't take the change in place.
    bool showPlacedLot(std::int32_t lot, app::MoveLotTool::Placed& placed);
    // Repaints a placing's ground and moves or removes its plants. False, with nothing changed, when
    // only a new build can show it.
    bool showPlacedGround(app::MoveLotTool::Placed& placed);
    // Adds a new lot to the neighborhood's scene in place, as the game does. False when only a new
    // build can show it.
    bool showNewLot(app::MoveLotTool::Placed& placed);
    // Moves a lot's imposter and its objects to `to`, from where they rest.
    void moveCarriedImposter(std::int32_t lot, const ts2::scene::Transform& to);
    // The same for a lot whose last move is `moved`, which becomes `to`.
    void moveImposter(std::int32_t lot, const ts2::scene::Transform& to, ts2::scene::Transform& moved);
    // Shows the placing ghost over `rect`: its house part, its road rows along `roadSides` and the
    // front arrow on the `facing` side, in the good or bad look.
    void showLotGhost(const ts2::sim::TileRect& rect, const std::array<bool, 4>& roadSides, std::uint8_t facing, bool ok);
    // The lots bin's placing of a new lot (game_place_lot.cpp): a house from the lot catalog or an
    // empty lot of a bin size follows the tile under the mouse, a press and drag turns it, and a
    // release where it fits asks for its name (and an empty lot's type) and places and saves it.
    void startPlacingLot(const app::NeighborhoodUi::PlaceChoice& choice);
    void placeLotMouse(const ts2::platform::Event& e, float x, float y, const std::array<float, 3>& ray, bool overPanels);
    // Where the carried new lot would go now: checks the spot and shows its ghost.
    void carryNewLot();
    // Lets go of the carried new lot (another tool was chosen, or it was placed).
    void stopPlacingLot();
    // Adds the carried house's imposter, from its catalog package, to the neighborhood's, or takes
    // it out again.
    void showNewLotImposter(bool show);
    void answerPlaceLotDialog(app::PlaceLotDialog::Answer answer);
    // The lot card's Rename Lot: asks for the open card's lot's new name, then saves it and shows it on the card.
    void startRenamingLot();
    void answerRenameLot(app::PlaceLotDialog::Answer answer);
    // The lot card's Package Lot: asks, then packs the open card's lot and its custom content into a
    // Sims2Pack file in the save folder's PackagedLots, on another thread.
    void startPackagingLot();
    void answerPackageLot(app::PackageLotDialog::Answer answer);
    void finishPackagingLot();
    // Places the dropped new lot under `name` and saves it on another thread, ending the tool.
    void savePlacedLot(const std::string& name, std::uint8_t type);
    // Checks the save of a placed new lot and shows the neighborhood with it.
    void finishNewLot();
    // Ends the saves of moved and placed lots, which write the neighborhood they read before.
    void endLotSaves();
    // No lot may be entered meanwhile, as the save would end over what was played.
    bool lotSaveRunning() const { return moveLot_.saved.valid() || moveLot_.writing.valid() || placeLot_.saved.valid(); }
    // A lot never entered gets built from its lot template as the game builds it on first entry, into
    // its own file so that it loads as any other lot. Leaving it unsaved puts the file back as it was.
    // False when such a lot couldn't be built, which has no ground to show.
    bool buildNeverEnteredLot(std::uint32_t id, const std::filesystem::path& file);
    // A beach lot that was placed or moved since it was last entered gets its beach made again where it
    // stands (see sim::reshapeMovedBeach), in its own file as above.
    void reshapeMovedBeach(std::uint32_t id, const std::filesystem::path& file);
    void restoreUnsavedNewLot();
    // The decorations bin's tool (game_decorations.cpp): the decoration `guid` is held and follows
    // the ground under the mouse, a press and drag turns it, and a release where it may stand places
    // it and holds a new copy. Where it may not, it shows red and a release tells why. With `guid` 0
    // it is the Hand Tool, which picks up placed ones.
    void startDecorating(std::uint32_t guid);
    void decorationMouse(const ts2::platform::Event& e, const std::array<float, 3>& ray, bool overPanels);
    // Decoration `guid`'s model, `name`, added to the neighborhood's scene the first time it is asked
    // for. Null when it can't be read.
    const app::DecorationTool::Model* decorationModel(std::uint32_t guid, const std::string& name);
    // The decorations bin picture of decoration `guid` with model `name`, drawn as the game draws one
    // its cache lacks and filed in the user folder's cache. Nullopt when it can't be drawn.
    std::optional<ts2::tga::Pixels> drawDecorationPicture(std::uint32_t guid, const std::string& name);
    // Adds a new copy of the chosen decoration to the neighborhood's scene and holds it.
    void holdDecoration();
    // The Hand Tool's placed plant or decoration under the mouse ray, -1 for none.
    int decorationUnderMouse(const std::array<float, 3>& ray);
    // Which list (true for the plants) and entry of the neighborhood's objects an instance draws.
    std::optional<std::pair<bool, std::size_t>> placedRecordOf(std::size_t instance);
    void pickUpDecoration(std::size_t instance);
    // Delete: removes a picked-up decoration from the neighborhood, or lets go of a held copy, and
    // the bin's decoration with it.
    void deleteHeldDecoration();
    // Moves the held decoration to the last ground point and turn, and shows whether it may stand there.
    void moveHeldDecoration();
    void placeHeldDecoration();
    // The Eyedropper: a click on a placed plant or decoration holds a new copy of it.
    void startEyedropper();
    // Tints the Eyedropper's plant or decoration under the mouse (-1 for none) and lets go of the last one.
    void eyedropDecoration(int instance);
    // Takes back the last placing or move (`back`), or does again the last one taken back.
    void stepDecorationHistory(bool back);
    // Shows the instance of a history step where `record` says, or hides it when `record` is null.
    void showPlantLook(std::size_t instance, const ts2::nhood::PlacedRecord& record);
    void showDecorationStep(std::size_t instance, const ts2::nhood::PlacedRecord* record);
    // Lets go of the held decoration: a new copy leaves the neighborhood, a picked-up one goes back.
    void stopDecorating();
    // Writes the decorations placed, moved and deleted since the last save into the neighborhood's
    // package. The game writes them when a lot is left and keeps them through Main Menu or another
    // neighborhood opening, so they are written then too. They are also written before a lot is
    // placed, moved or bulldozed, as those saves read and write the package.
    void saveDecorations();
    void saveCardTexts();
    // As in the original, it isn't saved on opening another neighborhood.
    struct HoodCameraView {
        ts2::camera::Config rig;
        ts2::savedcamera::ViewState state;
    };
    std::optional<HoodCameraView> hoodCameraToSave() const;
    void putHoodCamera(ts2::dbpf::PackageImage& hood) const;
    // Runs on another thread, so what reads or writes the package next calls waitForHoodCamera first.
    void saveHoodCamera();
    void waitForHoodCamera() const;
    std::shared_future<void> hoodCameraSaved_;
    void dropCardTexts();
    // Forgets the decorations' models, the neighborhood read and its unsaved decorations, when the
    // neighborhood's scene is built again or another opens. Changes whose save failed are kept for
    // the same neighborhood's next save.
    void forgetDecorating();
    // Shows the Bulldoze tool's highlight over `lot` (0 for none).
    void highlightLot(std::uint32_t lot);
    void showFriendArcs();
    // Outlines every lot the household chosen in the family bin can move into.
    void showMoveInOutlines();
    void addFriendMaterials();
    // Which of the neighborhood's instances show now. Hidden are the lot highlights not shown, effect
    // models no effect takes and a bulldozed lot's imposter objects.
    std::vector<std::uint8_t> hoodShown();
    // Shows the neighborhood's instances as hoodShown says.
    void showHoodInstances();
    void showLotCard(std::uint32_t lot, bool join = false);
    // Where a lot's centre is on screen, in UI units, at its height less 2 as the game projects it.
    std::optional<std::array<int, 2>> lotCentreOnUi(std::uint32_t lot) const;
    void showLotTag();
    void placePlumbobs(std::uint64_t now);

    // The lot.
    // With `moveIn`, a household from the family bin moves into the lot as it loads.
    void enterLot(std::uint32_t id, std::optional<app::MoveIn> moveIn = std::nullopt);
    // `neighborhoodPackage` is empty for a lot in its own neighborhood's folder.
    void buildLot(std::uint32_t id, const std::filesystem::path& file, std::optional<app::MoveIn> moveIn, const std::filesystem::path& neighborhoodPackage);
    void enterCreateSim();
    void startCreateSim();
    void updateCreateSimLoading(std::uint64_t now);
    void updateCreateSim(std::uint64_t now);
    // False for an effect that doesn't pick a camera.
    bool createSimEffect(const ts2::sim::EffectCommand& c);
    void moveCreateSimCamera(float milliseconds);
    std::optional<ts2::render::Camera> createSimView() const;
    void createSimEvent(const ts2::platform::Event& e);
    bool createSimCheatEvent(const ts2::platform::Event& e);
    void createSimClicked(int window);
    void askToQuitCreateSim();
    void answerCreateSimAsk(bool yes);
    bool askCreateSimItemDelete(int window);  // true when `window` is a delete button
    void deleteCreateSimItem();
    void dropCreateSimParts(const std::vector<ts2::scene::CatalogPart>& gone);
    void relistCreateSimPages(const std::filesystem::path& deleted);
    void askCreateSimCancel(bool sim);
    void openCreateSimFamilyTree();
    void closeCreateSimFamilyTree(bool accept);
    void cutCreateSimTies(std::int16_t neighbor);
    // `child` makes the Sim for Make a Child, which opens once it is made.
    void startCreateSimSim(bool child = false);
    void finishCreateSimSim();
    void startCreateSimPet(int species);
    std::optional<ts2::sim::CreateSimLot::Made> makeCreateSimPet(ts2::sim::MadePet& pet);
    void editCreateSimPet(const app::CreatePetPages::Click& click);
    void resizeCreateSimPet(int species);
    void replaceCreateSimPet(ts2::sim::MadePet pet, bool keepSign);
    void showCreateSimPet();
    void showCreateSimBreeds();
    void saveCreateSimPetLook(bool coat);
    void askDeleteCreateSimPetLook(bool coat);
    void deleteCreateSimPetLook();
    ts2::scene::pet::Breed* pickedOwnPetLook(bool coat);
    void openCreateSimPackageBreed();
    void answerCreateSimPackageBreed(app::PackageBreedDialog::Answer answer);
    void keepCreateSimBreedNames(bool typing);
    void relistCreateSimBreeds();
    void updateCreateSimCollections();
    void listCreateSimCollections();
    void relistCreateSimCollection(app::CreateSimWindow::StripPage page);
    const ts2::scene::BuyCollection* createSimCollection(app::CreateSimWindow::StripPage page);
    std::vector<ts2::scene::SimTemplate> createSimTemplates(app::CreateSimWindow::StripPage page);
    static void nameCreateSimTemplates(const std::vector<ts2::scene::SimTemplate>& templates, app::CreateSimHeadBin::Source& source);
    std::optional<ts2::scenegraph::Link> createSimPicked(app::CreateSimWindow::StripPage page);
    bool createSimStripClicked(int window);
    void createSimCollectionWindowClicked(int window);
    void askCreateSimCollection(bool deleting, std::uint64_t collection);
    void deleteCreateSimCollection();
    void takeFromCreateSimCollection();
    void collectCreateSimBreed(const std::filesystem::path& file);
    std::filesystem::path petLookFolder(bool coats) const;
    const std::string& playerGuid();
    void showCreateSimPetBody();
    void updateCreateSimPetBody();
    app::CreatePetBody::TileSources petTileSources(const ts2::scene::pet::Wearer& who);
    void takeCreateSimPetTiles(app::CreatePetBody& body);
    void changeCreateSimPetSteps(const std::vector<ts2::sim::PetStep>& steps);
    app::CreateSimHeadBin::Source createSimPetBin(bool coats, const ts2::scene::pet::Wearer& who);
    void keepCreateSimPetName();
    bool checkCreateSimPet();
    std::size_t createSimPets() const;
    void updateCreateSimSim();
    void editCreateSimSim(const app::CreateSimWindow::Click& click);
    void showCreateSimSim();
    void showCreateSimFace();
    void editCreateSimFace();
    void showCreateSimClothes();
    void showCreateSimHair();
    void editCreateSimHair();
    void showCreateSimFaceSliders();
    void showCreateSimFacePresets();
    void pickCreateSimFacePreset(const std::string& family, bool nudge = false);
    void editCreateSimFace(const FaceSliderComponent::Change& change);
    void dragCreateSimFace(const FaceSliderComponent::Change& change);
    void showCreateSimHeadBin();
    void editCreateSimHead(std::size_t head);
    void editCreateSimClothes(const app::CreateSimClothes::Click& click);
    // False when the Sim has that build already.
    bool setCreateSimBuild(bool fat);
    void redrawCreateSimSim(std::uint32_t changed);
    void redrawCreateSimSim(std::optional<ts2::sim::CreateSimEvent> event);
    void cancelCreateSimSim();
    void acceptCreateSimSim();
    void stopEditingCreateSim();
    void showCreateSimSimBin();
    void editCreateSimFromBin(std::size_t sim);
    void closeCreateSimSimBin(bool accept);
    void showCreateSimSkinBin();
    void editCreateSimSkin(std::size_t skin);
    void closeCreateSimSkinBin(bool accept);
    // Make a Child (game_create_sim_make_child.cpp).
    void openCreateSimMakeChild();
    void showCreateSimMakeChild();
    void makeCreateSimChild();
    void createSimMakeChildClicked(const app::CreateSimMakeChild::Click& click);
    void drawCreateSimChildView(app::CreateSimMakeChild::View view, bool rebuild);
    // `x`, `y` in UI units and `windowX`, `windowY` in window pixels. True when it took the event.
    bool createSimMakeChildMouse(const ts2::platform::Event& e, int x, int y, float windowX, float windowY);
    void closeCreateSimMakeChild();
    void chooseCreateSimGene(std::uint32_t gene, const std::string& colour);
    void chooseCreateSimGene(std::int16_t neighbor, std::uint32_t gene, const std::string& colour);
    void showCreateSimMembers();
    void editCreateSimMember(std::size_t index);
    void revertCreateSimMember();
    void askDeleteCreateSimMember(std::size_t index);
    void deleteCreateSimMember();
    void drawCreateSimPortrait();
    void keepCreateSimNames();
    void showCreateSimPerson();
    void editCreateSimPerson(const app::CreateSimWindow::Click& click);
    void pickCreateSimTurnOn(int number);
    void followCreateSimSliders();
    bool checkCreateSimSim();
    bool checkCreateSimFamily();
    void pickCreateSimFamily();
    void startCreateSimSave();
    // The camera flash of an accepted household, stepped each frame until it has faded.
    void startCreateSimFlash();
    void stepCreateSimFlash();
    void endCreateSimFlash();
    void finishCreateSimSave();
    struct MadeFamily {
        std::uint32_t family = 0;
        std::uint32_t album = 0;
        std::string name;
        bool college = false;
    };
    void openFamilyScreen(const MadeFamily& made);
    void updateFamilyScreen();
    std::optional<MadeFamily> madeFamily_;
    struct FamilyScreen {
        std::uint32_t family = 0;
        std::uint32_t album = 0;
        bool ready = false;
    };
    std::optional<FamilyScreen> familyScreen_;
    std::string saveCreateSimFamily();
    void closeCreateSimMessage();
    void closeCreateSim();
    // Writes the lot being played back to its package, as a save does. The message says why it
    // could not be written, and is empty when it was. Without `writeLot` only the neighborhood and
    // character files are written, as the game does when its family leaves a lot it may not save.
    std::string saveLot(bool writeLot = true);
    struct CharacterEdits;
    struct SavedArchives;
    std::optional<ts2::sim::LotCameraView> cameraToSave() const;
    int putBuildWork(ts2::dbpf::PackageImage& package) const;
    int addBuildingLots(ts2::content::SaveWriter& writer, const ts2::dbpf::PackageImage& loaded, const ts2::dbpf::PackageImage& saved) const;
    const std::vector<std::uint8_t>& packsRecord();  // empty when the game's name or version can't be read
    void putPacksRecord(ts2::dbpf::PackageImage& package);
    std::vector<std::uint8_t> withHoodInventories(std::vector<std::uint8_t> hoodImage, const ts2::sim::LotSaveCounts& counts,
                                                  SavedArchives& archives, std::int16_t place) const;
    static std::optional<std::vector<std::uint8_t>> withBio(std::span<const std::uint8_t> file, const std::string& text, CharacterEdits& edits);
    // False when a character file can't be read, which stops the save.
    bool addChangedLooks(CharacterEdits& edits, std::map<std::int16_t, std::string>& bios);
    void addBios(CharacterEdits& edits, const std::map<std::int16_t, std::string>& bios);
    void addNames(CharacterEdits& edits, const ts2::sim::NewCharacterFiles& made);
    void addInventories(CharacterEdits& edits, const ts2::sim::LotSaveCounts& counts, SavedArchives& archives);
    void addUnlinkedSims(CharacterEdits& edits);
    void dropSavedArchives(const SavedArchives& archives);
    void readCharactersAgain(const std::vector<std::filesystem::path>& files);
    // The effects each object plays now, for a save (see TypeOwners::runningEffects).
    std::function<std::vector<ts2::xobj::Effect>(std::int16_t)> runningEffectsOf();
    // Saves the lot with the game's "Saving Lot" box shown, then tells `after` why the save failed
    // (empty when it didn't). The save waits for a frame drawn with the box, so the box is seen.
    // `leaving` says the lot is left after it, which the lot's objects are told.
    void saveLotShown(std::function<void(const std::string& problem)> after, bool leaving = true, bool toNeighborhood = false);
    // Runs a save saveLotShown asked for once its box has been drawn.
    void runShownSave();
    // Where a Sim or an object is drawn on the lot, for its saved scene record (see TypeOwners::drawnPlace).
    std::optional<ts2::cobject::Place> drawnSimPlace(std::int16_t sim) const;
    // A Sim's skeleton joints as last posed, each relative to its parent joint (see TypeOwners::drawnJoints).
    std::optional<std::vector<ts2::cobject::PosedJoint>> drawnSimJoints(std::int16_t sim) const;
    void showLot(LotBuilt& built);
    void takeLotScene(LotBuilt& built);
    void forgetBuildWork();
    void connectBuyHand();
    void takeLotLight(LotBuilt& built);
    void takeSurroundings(const LotBuilt& built);
    void takeLotView(LotBuilt& built);
    void openLotPanels();
    void leaveLot();
    // Leaves the lot for the neighborhood, then for `hood` when it is another one.
    void leaveLotFor(std::optional<std::size_t> hood);
    // The game's request to go to a neighborhood from a lot (Neighborhood, Return, a pick in the
    // chooser): it asks to save first when the lot has something to save, and Cancel stays.
    // `hood` is the neighborhood to open (an index into hoods_), none for the one the lot is in.
    // `newNeighborhood` asks with the question for one about to be made.
    void askToLeave(std::optional<std::size_t> hood, bool newNeighborhood = false);
    // Acts on a script's Exit Lot (Generic Sims Call 0x00) once the tick is done.
    void updateExitLot();
    // Keeps the puck's Buy and Build buttons in step with the objects blocking Build/Buy, and the
    // options panel's Save and neighborhood options buttons with whether the lot may be saved.
    void updateBuildBuyBlock();
    // Follows Open for Business's build tools page: opens and closes its Buy mode, and picks its tool.
    void updateBuildShop();
    void openBuildTools();
    void closeBuildTools();
    void answerBusinessPerks(bool accepted);
    // The mouse with the For Sale tool. True when the event was the tool's alone.
    bool forSaleToolMouse(const ts2::platform::Event& e, float x, float y);
    void hoverForSale(std::uint32_t object, const std::array<float, 3>& point);
    void showSaleMark(const app::LotLife::SaleMark& mark, const std::array<float, 3>& point);
    std::optional<app::LotUi::Mode> shopFrom_;  // the mode the open page was opened in
    std::uint32_t saleHovered_ = 0;             // the object under the For Sale tool
    bool forSalePressed_ = false;
    bool buildBuyBlocked_ = false;
    // Acts on a script's ask to go to another lot (see World::requestTravel) once the tick is done.
    void updateTravel();
    std::optional<std::uint32_t> travelTo_;  // the lot a travel opens once the neighborhood shows
    std::optional<ts2::sim::World::LotTrip> travelTrip_;  // the trip that lot opens with
    // A trip that led to a neighborhood without naming a lot. The player picks one there, and it
    // goes on on that lot.
    struct Arrival {
        ts2::sim::World::LotTrip trip;
        std::int32_t neighborhood = 0;
        ts2::sim::World::ArrivalLots choice;
    };
    std::optional<Arrival> arrival_;
    const Arrival* arrival();
    bool arrivalLotRefused(std::uint32_t lot);
    void leaveFor(std::optional<std::size_t> hood);
    std::optional<std::size_t> leaveTo_;  // where the open leave question goes on Yes or No
    std::optional<CollegePick> leaveToCollege_;  // and the college of it to open, picked in a college chooser
    std::optional<app::NeighborhoodOrder> customOrder_;
    std::vector<std::string> collegesAfterLot_;  // the templates to make sub-neighborhoods of once the lot is left
    std::optional<std::uint32_t> lotAfterColleges_;  // and the lot to go back to once they are made
    std::size_t openHood_ = 0;            // the neighborhood shown, as an index into hoods_
    // The ids of the neighborhood shown and of the one shown before it, as the game keeps them for
    // global 0x2B. -1 until a neighborhood shows.
    std::int16_t currentHoodId_ = -1;
    std::int16_t lastHoodId_ = -1;
    // What a key gives by the game's key tables for where the player is: the lot's tables (the
    // object tools' first while they have the turn keys) or the neighborhood's, then the one shared
    // by most game modes. None for a key they don't bind.
    std::optional<ts2::ui::Accelerators::Binding> keyBinding(const ts2::platform::Event& e) const;
    // The controller, in game_gamepad.cpp.
    bool turnsHeld() const;
    void updateGamepad();
    void movePadPointer(const std::array<float, 2>& stick, float seconds);
    void gamepadButton(ts2::platform::PadButton button, bool down);
    void addPadClick(ts2::platform::Event& e) const;
    app::LotUi::Action lotKey(const ts2::ui::Accelerators::Binding& binding);
    void lotAction(app::LotUi::Action action);
    void trackSim(std::int16_t sim);
    bool centreOnSim(std::int16_t sim);
    void showSimStorey(const ts2::sim::SimObject& object);
    void followSimStorey();
    std::optional<ts2::render::Vec3> simRoot(std::int16_t sim, const char* joint = "root_trans") const;
    std::optional<ts2::scene::Picker::Hit> pickGround(float x, float y);
    app::LotLife::GroundMenu groundMenu(float x, float y);
    bool openGroundMenu(float x, float y);
    void clickWithoutActions(std::uint32_t object, float x, float y);
    void toggleFreeCamera();
    std::function<float(float, float, std::array<float, 4>&, unsigned&)> hoodFreeGround() const;
    std::function<void(app::Vec3&)> hoodFreeBounds() const;
    void freeCameraMouse(const ts2::platform::Event& e, float x, float y);
    void freeCameraLook();
    bool dialogHoldsFreeCamera();
    std::function<void(app::Vec3&)> keepNearLot(float inset) const;
    ts2::render::Camera viewCamera() const {
        if (const auto create = createSimView()) {
            return *create;
        }
        return cutsceneCamera_ ? *cutsceneCamera_ : hoodFlightCamera_ ? *hoodFlightCamera_ : playerCamera();
    }
    // Moved by a playing effect's shake. Clicks and saved views use viewCamera.
    ts2::render::Camera shakenCamera() const;
    ts2::render::Camera playerCamera() const { return freeCam_ ? freeCam_->camera() : orbit_.camera(); }
    // What a playing cutscene keeps: where its first Sim stood as it began, which its camera moves
    // around, the view and speed it took over from, and the fades it has still to start.
    struct CutsceneView {
        std::uint32_t number = 0;
        ts2::scene::Transform origin;
        int level = 0, wallMode = 0;
        ts2::sim::Speed speed{};
        std::int16_t heldSpeed = -1;
        bool paused = false;
        struct Fade {
            double atMs = 0;  // on the world's clock
            ts2::effects::CrossFade fade;
        };
        std::vector<Fade> fades;
        std::map<std::string, std::shared_ptr<ts2::scene::PlayingEffect>> effects{};
        double effectsMs = -1;
        bool pointerShown = false;  // for a dialog over the scene
    };
    // The game's cutscenes (game_cutscene.cpp).
    void giveCutscenes();
    void followCutscene(float realSeconds);
    bool startCutsceneView(const ts2::sim::Cutscene& cutscene);
    std::vector<CutsceneView::Fade> crossFadesOf(const ts2::sim::Cutscene& cutscene);
    void startCrossFades(double nowMs);
    bool startHoodFlight();
    void showHoodFlight();
    void endHoodFlight();
    void dropHoodFade();
    bool hoodFlightEvent(const ts2::platform::Event& e);
    void openFirstVisitWindows();
    void openFirstStoryAlbum();
    void playCameraEffects(const ts2::sim::Cutscene& cutscene, double nowMs);
    void showCrossFade(float realSeconds);
    // The picture-in-picture window (game_picture.cpp). It looks along `look` at the object from
    // `distance` tiles, or at `target` with no object.
    struct Picture {
        std::int16_t object = 0;
        ts2::render::Vec3 target{0, 0, 0}, look{0, 1, 0};
        float distance = 0, nearPlane = 0, farPlane = 0;
    };
    void updatePicture();
    // Clicks the next button a script pressed, as the game tips do.
    void pressScriptButtons();
    void followCameraCommand(const ts2::sim::CameraCommand& command);
    // Opens the window on the object. It closes instead when the option is off, the object isn't on
    // the lot or the player sees it already.
    void openPicture(std::int16_t object);
    void closePicture();
    void drawPicture();
    // The main view and the window's change places.
    void swapPicture();
    bool centreOnObject(std::int16_t id);
    // Where the object stands on its storey's floor, or what holds it does. None off the lot.
    std::optional<ts2::render::Vec3> pictureSpot(std::int16_t id) const;
    bool inViewAlready(std::int16_t id) const;
    std::optional<ts2::render::Camera> pictureCamera() const;
    // True when the window took the mouse.
    bool pictureMouse(const ts2::platform::Event& e, int x, int y);
    bool pictureClicked(int window);
    void dropCrossFade();
    void seeCutsceneRooms(const ts2::sim::Cutscene& cutscene);
    void endCutsceneView();
    ts2::scene::objectfade::View cutsceneFade(const ts2::sim::Cutscene& cutscene) const;
    std::vector<ts2::render::FilmCover> cutsceneCovers(const ts2::anim::Animation& clip, float ms);
    // Whether a cutscene has the screen: no panels, and no keys or mouse for the lot. A box the player
    // must answer still shows.
    bool watchingCutscene() const { return cutsceneView_ && !dialogOpen(); }
    // How the lot's objects fade near the camera in use, by its camera file.
    std::optional<ts2::scene::objectfade::View> objectFade() const;
    void showPieCursor();
    void lotMouse(const ts2::platform::Event& e, float x, float y);
    // The parts of lotMouse. Each returns whether it took the event.
    bool lotDialogMouse(const ts2::platform::Event& e, int ix, int iy);
    bool pieMenuMouse(const ts2::platform::Event& e, float x, float y);
    bool heldTurnMouse(const ts2::platform::Event& e, float x, float y);
    bool buildToolMouse(const ts2::platform::Event& e, float x, float y);
    // One Build tool: keeps its `mouse` while over the lot or `held`, and gives `button` its presses and releases.
    bool toolMouse(const ts2::platform::Event& e, float x, float y, std::optional<std::array<float, 2>>& mouse, bool held,
                   void (Game::*button)(bool down));
    bool designToolMouse(const ts2::platform::Event& e, float x, float y);
    void tellNotDesigned(const ts2::scene::Picker::Hit& hit, const std::array<float, 3>& ray, bool noFunds);
    bool pickToolMouse(const ts2::platform::Event& e, float x, float y);
    void handClick(float x, float y);
    // The mouse in a dialog with a Sim to turn. Gives OK or Cancel once clicked.
    template <typename Dialog>
    std::optional<bool> simViewMouse(Dialog& dialog, const ts2::platform::Event& e, int ix, int iy);
    // Gives the panels the mouse, and the window clicked if any.
    std::optional<int> clickAt(int x, int y);
    void cameraDrag(const ts2::platform::Event& e, float x, float y);
    bool selectPressedSim(const ts2::platform::Event& e, float x, float y);
    void centreOnClicked(float x, float y);
    void endCameraDrag();
    void updateLot(std::uint64_t now);
    // The parts of updateLot, in order. `shown` is the lot's instances shown this frame.
    void moveLotCamera(float dt);
    void updateHand(const std::vector<std::uint8_t>& shown);
    void hoverHand(const std::vector<std::uint8_t>& shown);
    void hoverTool(const std::vector<std::uint8_t>& shown, const std::array<float, 3>& eye, const std::array<float, 3>& ray);
    bool toolLights() const;
    void updateBuildTools(const std::vector<std::uint8_t>& shown);
    void updateHover(const std::vector<std::uint8_t>& shown, std::uint64_t now);
    void moveSpotTip(std::uint64_t now);
    // `picture` is the UI picture of a plant's mood, 0 for none.
    struct HoverTip {
        std::string text;
        std::uint32_t picture = 0;
    };
    HoverTip hoverTip(std::uint32_t object);
    void addPlantMood(HoverTip& tip, const ts2::sim::SimObject& plant, std::size_t healthAttribute);
    std::string doorTip(const ts2::sim::SimObject& door, std::string name);
    bool tipOverNeighborLot(float x, float y, std::uint64_t now);
    // These need the lot's Sims to be loaded.
    void updatePortraits(std::uint64_t now);
    void pauseWithoutSims();
    bool playableSimHere();
    void runLotLife(std::uint64_t now);
    void updateInventoryHand();
    void updateCatalogPicks();
    void followLotMode();
    void showLotPanels(std::uint64_t now);
    void updateLotRequests();
    void puckCamera();
    void updateEdgeScroll();
    void toggleNight();
    void startLotLife();
    // The app's one sound system: made with the menu, its packages indexed beside it.
    void ensureAudio();
    // For a picture of the audio options: waits until the sound packages are indexed, as the stations and songs come from them.
    void waitForAudioIndex();
    void onSoundEvent(const ts2::sim::SoundEvent& event);
    // An animation's sound mark on an object. Hidden objects make no sound.
    void onAnimationSound(std::int16_t object, const std::string& name);
    // Where an object's sounds play from: a Sim's root_rot joint, else the object's own place at
    // its storey's floor height. None for an object not on the lot.
    std::optional<ts2::audio::Vec3> soundPlace(std::int16_t object) const;
    std::optional<ts2::audio::Vec3> floorPlace(const ts2::sim::SimObject& object) const;
    void updateListeners();
    bool coveredFromView(std::int16_t object) const;
    // The press sound a UI button names (btnclicksnd). A button that names none is silent.
    void playPressSound(int window);
    // The sound a live-mode key plays: only the pause and speed keys make one.
    void playKeySound(app::LotUi::Action action, bool wasPaused);
    // Sells what Buy mode's hand holds, with the game's sale sound and money text.
    void sellHeld();
    void deleteInInventoryHand();
    // Opens the lifetime aspiration benefits dialog for the selected Sim, and gives its answer.
    void openLifetimeBenefits();
    void answerLifetimeBenefits(bool accepted);
    // Opens the secondary aspiration chooser over the benefits dialog, and gives its answer.
    void openSecondaryAspiration();
    // The Relationships panel's Family Tree for the selected Sim, and a click on it.
    void openFamilyTree();
    void familyTreeClicked(int window);
    void closeFamilyTree();
    void answerSecondaryAspiration(bool accepted);
    // Gives a click to the open benefits dialog or the chooser over it.
    void lifetimeBenefitsClicked(int window);
    // As in the game, the tool in use is cancelled first, even with nothing to undo.
    void undoHand(bool redo);
    // Escape in Buy and Build mode. Tools that act on a click give way to the hand, drawing tools only
    // drop their drag.
    void cancelTool();
    void cancelHand();
    void leaveTool();
    void cancelStairs();
    // The drawing tools do nothing until the left button is let go.
    bool toolCancelled_ = false;
    // The sound and money text of a purchase the hand made, or the error sound when it couldn't pay.
    void paidHand(const app::BuyHand::Paid& paid);
    // Leaving Buy mode or saving: the hand puts a lifted object down where it stands (back where it
    // was lifted from when it can't stand there), drops a catalog item not bought, and sold objects
    // are deleted for good. Going between Buy and Build mode keeps the undo history, which the two share,
    // and the sold objects with it. With `asEscape` (opening Options) the hand lets go as Esc does,
    // a lifted object going back where it was lifted from.
    void settleHand(bool keepHistory = false, bool asEscape = false);
    // One of Buy mode's tools (the Design tool, the eyedropper or the sledgehammer) takes the hand's
    // place, dropping a catalog item the hand holds. Not while the hand holds a lifted object, whose
    // panel hides the tool buttons.
    void pickBuyTool(app::LotUi::Tool tool);
    // The cursor of the Buy mode tool in use, the arrow for the hand.
    std::uint32_t buyToolCursor() const;
    // A left button let go over `object` on the lot with the eyedropper or the sledgehammer: the
    // eyedropper hands the hand a copy of it to buy, in its colours, and the sledgehammer sells it.
    void useBuyTool(std::uint32_t object);
    // The eyedropper let go over a staircase piece: Build mode's stairs tool takes its staircase.
    // False when `object` isn't one, or its staircase isn't in the catalog.
    bool eyedropStaircase(std::uint32_t object);
    // Sells `object` with undo as the sledgehammer does, refused while a Sim is in its slots.
    void smashObject(std::uint32_t object);
    // What the eyedropper or sledgehammer is over. The sledgehammer reaches a pool's bottom and sides
    // through its water and the grid on it.
    [[nodiscard]] std::optional<ts2::scene::Picker::Hit> pickForTool(const std::vector<std::uint8_t>& shown, const std::array<float, 3>& eye,
                                                                     const std::array<float, 3>& ray) const;
    // The sledgehammer in Build mode on a wall or floor at `point`, as the wall and floor tools take
    // them out, with their refund and undo: one tile's length of wall, or one tile's floor. A roof goes
    // as the Roof tool's Ctrl click takes it.
    void smashBuilt(const ts2::scene::Picker::Hit& hit, const std::array<float, 3>& point);
    void smashWall(const ts2::scene::WallInfo& wall, const std::array<float, 2>& at);
    // What the cheats ask of the lot (game_lot_cheats.cpp). Each change is one step for undo.
    void runLotCheat(const ts2::sim::LotRequest& request);
    // Lights the lot with `file` of the Lights folder over the game's settings, and saves its name with the lot.
    void changeLotLighting(const std::string& file);
    // Takes out every wall whose style is `wanted`, with its refund and what hangs on it. One in use, one the
    // wall tool may not take or one an awning needs stays.
    void demolishAll(const std::function<bool(std::uint32_t style)>& wanted);
    void smashAllAwnings();
    void smashAllOfType(std::uint32_t objectType);
    void slopeAllRoofs(float degrees);
    // Gives the roof under the mouse the slope of individualRoofSlopeAngle, if that cheat set one.
    void slopeRoofAtMouse();
    std::optional<float> pickedRoofDegrees_;
    bool roofSlopes_ = false;  // Ctrl and Alt are held, so a Roof tool click changes a slope
    // The fence or fence arch section whose rail or arch piece the pick hit at `point`, and its style
    // (a fence's GUID or an arch's id). None over anything else.
    struct FencePick {
        app::WallTool::Section section;
        std::uint32_t style = 0;
    };
    std::optional<FencePick> fenceAt(const ts2::scene::Picker::Hit& hit, const std::array<float, 3>& point);
    // Draws fence rail `instance` in the grey refused look the tools light objects with, and the rail lit
    // before as it was, none to light none.
    void lightRail(std::optional<std::size_t> instance);
    std::optional<std::size_t> railLit_;    // the rail the eyedropper or sledgehammer would take
    std::optional<std::size_t> railShown_;  // the rail drawn lit now
    // Takes out one section as the sledgehammer does a wall's, with the wall tool's demolish.
    void smashSection(const app::WallTool::Section& section, const std::array<float, 2>& at);
    // `level` is the floor grid's, `at` the route's x and y.
    void smashFloor(std::int32_t level, const std::array<float, 2>& at);
    // The tile the sledgehammer lights over a wall or floor hit at `point`: the wall's tile or the
    // floored tile, none over anything else.
    std::optional<ts2::render::TileHighlight> smashHighlight(const ts2::scene::Picker::Hit& hit, const std::array<float, 3>& point);
    // The catalog covering the eyedropper takes at `point`: the floor quarter's, or the covering of
    // the wall's side the point is on. Null over anything else.
    const ts2::content::Covering* eyedropCovering(const ts2::scene::Picker::Hit& hit, const std::array<float, 3>& point);
    // The eyedropper's name tip over what it would take, at `point`. Empty text takes it away.
    void showEyedropTip(const std::string& text, const std::array<float, 3>& point);
    // The sledgehammer on floor tile (x, y) of grid level `level` (game_platforms.cpp): a foundation or
    // deck holding it up, else a stage it is on, loses that tile as the platform tool takes it out.
    // False when none is there, for the plain floor smash.
    bool smashPlatform(std::int32_t level, std::int32_t x, std::int32_t y);
    // The same on a pool's bottom: the whole tile goes when the quarters in `mask` are the pool's, and all
    // of a round corner.
    bool smashPool(std::int32_t level, std::int32_t x, std::int32_t y, std::uint8_t mask);
    // The sledgehammer on a foundation's, deck's, stage's or pool's side: the platform's tile beside it goes.
    // False for any other wall.
    bool smashPlatformSide(const ts2::content::WallSegment& segment);
    // What keeps the sledgehammer off a pool's tile, as a placement error code: a Sim on it, or a part of a
    // multi-tile pool object. `storey` is the pool's own, one under the ground.
    std::optional<int> poolTileRefusal(int storey, std::int32_t x, std::int32_t y);
    // Shows why a platform's tile stays, or plays the sound of it going. `level` is where the message shows.
    void tellPlatformSmashed(std::optional<int> refused, std::int32_t x, std::int32_t y, int level);
    // Why stage tile (x, y) of storey `storey` (0 the ground) may not lose the quarters in `mask`
    // (game_platform_tool.cpp): its placement error, none when it may.
    std::optional<int> stageRemovalRefusal(int storey, std::int32_t x, std::int32_t y, std::uint8_t mask);
    // Undo puts the platform tile back (`in` false) and redo takes it out again.
    void togglePlatform(std::uint32_t id, bool in);
    // The platform tool builds `product` on `area` of storey `storey` (0 the ground, -1 for a pool), its top levelled
    // to `top` (game_platforms.cpp). `cost` is what the tool showed.
    // With `round` it is the round pool corner's product on that corner's tiles.
    void buildPlatform(std::int32_t product, const PlatformArea& area, int storey, float top, std::int32_t cost,
                       const ts2::content::CurvedPoolCorner* round = nullptr);
    // Its demolish takes every platform on an area of storey `storey`: the foundations and decks, or the
    // stages or pools when `taken` is one of those. The sledgehammer takes one tile with it. When the wall
    // checks keep a side nothing changes and their placement error comes back. With `round` the area is
    // that round pool corner, which goes too for a quarter of the money.
    std::optional<int> demolishPlatform(const PlatformArea& area, int storey, ts2::content::BuildScripts::Platform::Kind taken,
                                        const ts2::content::CurvedPoolCorner* round = nullptr);
    // Draws the pools' water and the ground with its holes again.
    void poolsChanged();
    // A texture by name as an image of the lot's scene, loaded once, -1 when missing.
    int selectionImage(const std::string& texture);
    std::map<std::string, int> selectionImages_;
    // The lit tile stays until the mouse moves or the tool changes.
    std::optional<ts2::render::TileHighlight> smashLit_;
    // The day/night button or L: the lot is lit as at night while its time of day is day or morning,
    // and as by day while it is evening or night. The clock sets the time of day from the hour again
    // as it runs, and so does leaving Buy or Build mode.
    void toggleDayNight();
    // The lot's cameras: the Live camera, the top-down view (the Build camera of BuildCamera.txt) and
    // the 45 degree view (the Ceiling camera of CeilingCamera.txt). Each keeps its own zoom and pitch.
    // The one turned on takes the point looked at and the facing from the one left, and the Build
    // camera zooms to its first level each time it comes on.
    enum class LotCamera { Live, TopDown, Ceiling };
    struct LotCameraState {
        std::optional<ts2::camera::Config> rig;
        float distance = 0, distanceGoal = 0, pitchBlend = 0, pitchBlendGoal = 0;
        float minDistance = 1, maxDistance = 300, pivotHeight = 0;
        bool used = false;
    };
    void setLotCamera(LotCamera camera);
    // The top-down or 45 degree button (or T or G): turns that view on, or back to the Live camera
    // when it is on.
    void toggleLotCamera(LotCamera camera);
    std::array<LotCameraState, 3> lotCameras_{};
    // The angles saved to keys. Each camera has its own.
    std::array<app::CameraAngles, 3> lotAngles_;  // by LotCamera
    app::CameraAngles hoodAngles_;
    std::filesystem::path hoodAnglesOf_;  // the neighborhood package they were saved in
    std::array<std::optional<app::FreeCamera::Angle>, ts2::savedcamera::kSlots> lotFreeAngles_, hoodFreeAngles_;
    // The angles saved since the lot was opened, which its save writes. Slot 0 of the free camera's is
    // where it was last turned off.
    std::array<bool, ts2::savedcamera::kSlots> liveAnglesNew_{}, lotFreeAnglesNew_{};
    // Does a key command that saves the camera's angle or goes back to a saved one. Returns whether it was one.
    bool cameraAngleKey(const ts2::ui::Accelerators::Binding& binding);
    void showAngleView(int storey, int wallMode);
    LotCamera lotCamera_ = LotCamera::Live;
    // The view Buy and Build mode show. Live mode puts the Live camera back and the view comes on
    // again on going back to Buy or Build.
    LotCamera buyCamera_ = LotCamera::Live;
    bool wasLiveMode_ = true;  // live mode was shown last frame
    bool wasBuyOrBuild_ = false;  // Buy or Build mode was shown last frame
    app::LotUi::Mode handMode_ = app::LotUi::Mode::Live;  // the lot mode the hand was last updated in
    std::uint32_t inventoryOffer_ = 0;  // the held object the inventory panel offers to take, or 0
    bool inventoryKey_ = false;         // I was pressed, to put the held object into the inventory
    // The Design tool's dialog answered: Accept gives the object the colours picked and takes the cost,
    // which undo gives back.
    void answerDesign(bool accepted);
    // A colour picked in the Design tool's dialog shows on the object at once, until the dialog closes.
    void previewDesign();
    // The puck's zoom buttons play once when pressed, its turn buttons loop while held.
    void playPuckSounds(bool zoomIn, bool zoomOut, bool turning);
    // Once a frame: the listener, pause and speed from the lot, then the sound system's update.
    void updateAudio();
    // Call it every frame, before a minimized game stops.
    void followWindowFocus();
    void followHeldSounds();
    void followMusic();
    // The birds, frogs, rain and wind of the lot shown (see ts2::audio::AmbiencePlayer).
    void updateAmbience();
    [[nodiscard]] std::shared_ptr<const ts2::audio::AmbienceSquares> ambienceSquares() const;
    // Where the neighborhood view is and what weather it has, none where the original is silent.
    std::optional<ts2::audio::AmbienceScene> neighborhoodAmbience();
    void drawHousehold(std::uint64_t now);
    void redrawPortrait(std::uint64_t now);
    void drawNeighborPortrait(std::uint64_t now);
    std::optional<ts2::tga::Pixels> drawSimPortrait(std::int16_t sim, std::mt19937& random, bool fromData = false);
    // Draws the portrait of a picture Sim put on the lot, then takes it out again.
    std::optional<ts2::tga::Pixels> drawPictureSimPortrait(const ts2::scene::Actor& actor, std::mt19937& random, bool hateLetter = false);
    // A neighbor's portrait as a save writes it, drawn from a copy in its everyday outfit. Nullopt
    // when it can't be drawn. With `hateLetter` in one of a hate letter's poses.
    std::optional<ts2::tga::Pixels> portraitToSave(std::int16_t neighbor, bool hateLetter = false);
    // The household's family picture, drawn as the game draws it at a save. Nullopt, with the reason
    // logged, when it can't be drawn.
    std::optional<ts2::tga::Pixels> drawFamilyPicture();
    // `facing` is the side the lot's road is on.
    std::vector<ts2::content::LotSnapshotFile> drawLotPictures(int facing);
    // The household's FamilyThumbnails package with its picture put in, for the save. Nullopt when
    // there is no picture or package to write.
    std::optional<std::pair<std::filesystem::path, std::vector<std::uint8_t>>> familyPictureFile();
    // Gives each neighborhood folder without a family pictures package an empty one, as the game does
    // at the main menu. The base game's neighborhoods ship without one.
    void makeFamilyPicturePackages();
    // Draws and saves the family picture of the household on a lot whose card opens without one, as
    // the game does when the card opens. Each household is tried once per neighborhood.
    void drawMissingFamilyPicture(std::uint32_t lot);
    // Draws and saves the family pictures the households in the open family bin are missing, and
    // gives them to their tiles. The game has them all drawn by the time the bin shows.
    void drawMissingBinPictures();
    // Draws the given households' missing family pictures (each tried once per neighborhood) and
    // saves them all in one write. Returns the pictures as saved.
    std::vector<std::pair<std::uint32_t, ts2::tga::Pixels>> drawMissingFamilyPictures(const std::vector<std::uint32_t>& families);
    // Drops the given households' pictures drawn in the open neighborhood but not saved yet, as they
    // show the households as they were.
    void forgetUnsavedFamilyPictures(const std::vector<std::uint32_t>& families);
    // Starts making the portraits of the Sims on the lot cards whose character files hold
    // none for their life stage, as the game draws them. A thread dresses them so that no card waits
    // for them, and nothing is saved.
    void startTenantPortraits();
    // Draws the portrait of one Sim the thread dressed and gives it to its card, which may be open.
    // Called each frame.
    void drawTenantPortrait();
    struct TenantPortraits;
    std::shared_ptr<TenantPortraits> tenantPortraits_;  // null until one is missing
    // A household's family picture drawn in the neighborhood view from its saved records. Nullopt,
    // with the reason logged, when it can't be drawn.
    std::optional<ts2::tga::Pixels> drawHoodFamilyPicture(std::uint32_t family);
    std::optional<ts2::tga::Pixels> drawNewFamilyPicture(std::uint32_t family);
    // Takes the worker building the open neighborhood's missing family pictures (null for none).
    void startFamilyPictures(std::shared_ptr<FamilyPictureWorker> worker);
    // Draws one household the worker built, kept until its picture is saved. Called each frame.
    void drawPreparedFamilyPicture();
    // Moves what the worker built into the neighborhood's scene once it is done, waiting for it
    // when `wait` is set.
    void takePreparedPictures(bool wait);
    // Lets go of the images the worker's Sims brought into the neighborhood's scene once every
    // household it built is drawn.
    void releasePreparedImages();
    struct HoodPictures;
    std::shared_ptr<HoodPictures> hoodPictures_;  // what drawing them needs, read on first use per neighborhood
    // Pictures drawn for a neighborhood's households and not saved yet, kept by its folder while
    // another neighborhood is open, so they aren't drawn again on coming back. Play drops them.
    std::map<std::filesystem::path, std::map<std::uint32_t, ts2::tga::Pixels>> unsavedHoodPictures_;
    // Keeps the shown neighborhood's unsaved pictures in unsavedHoodPictures_ before it goes.
    void keepUnsavedHoodPictures();
    // The households of the neighborhood in `folder` with a picture drawn and not saved yet, kept or
    // held by the one open. A college shares its main neighborhood's folder.
    std::set<std::uint32_t> unsavedPictureFamilies(const std::filesystem::path& folder) const;
    std::optional<ts2::tga::Pixels> drawSimView(const LotLife::AppearanceHairs& sim, const ts2::scene::AppearanceLook& look,
                                                unsigned width, unsigned height, float turn);
    app::JewelryPage::Source jewelrySource(std::shared_ptr<const LotLife::AppearanceHairs> sim);
    // Whether the catalog has clothes for the Sim in each of JewelryPage::kOutfits.
    std::array<bool, app::JewelryPage::kOutfitCount> outfitsWithClothes(const LotLife::AppearanceHairs& sim);
    void sendLotChanges();
    void release(const std::optional<app::ObjectMaterials::Freed>& freed);
    // TV stations: the lot's are set up as it starts, and play each frame (game_tv.cpp).
    void startTvStations();
    void updateTvStations();
    // The lot's instances shown this frame: those its view shows, less the neighborhood's
    // decorations when the Decorations option is off.
    std::vector<std::uint8_t> lotShown() const;
    std::vector<std::uint8_t> lotShown(const ts2::scene::View& view) const;
    // What blocks the sun for Sun Shadows at Realistic: the whole lot, whatever the view hides or fades.
    std::vector<std::uint8_t> sunCasters() const;
    // Shows or hides the neighbors' lots and the neighborhood's decorations around the lot at once,
    // as the game does when a Lot View Option changes.
    void applyLotViewOptions();
    std::filesystem::path imposterCache(const std::filesystem::path& hood, bool poolStylePonds) const;
    std::filesystem::path redrawnImposters(const std::filesystem::path& hood) const;
    std::filesystem::path houseLightFolder() const;
    void noteLotImposter(bool changed);
    void showRedrawnLot(app::ImposterBaker::Baked& baked);
    // Whether lots' ponds are drawn live over their imposters (see scene::addNeighborhoodPonds).
    static bool liveHoodPonds(bool sea, bool ponds) { return sea && ponds; }
    void startImposterBaker(bool high);
    void freeImposterBaker();
    void stepImposterBaker();
    void startNeighborHouses();
    void applyNeighborHouses();
    void showNeighborHouses();
    // The lots with an imposter within the View Distance that shows.
    std::set<std::uint32_t> lotsAround() const;
    // The boxes of other lots (x0, y0, x1, y1 in the world) a neighbor's house leaves its ground out of.
    std::vector<std::array<float, 4>> tilesTakenFrom(const ts2::scene::LotFootprint& house) const;
    void buildNextNeighborHouse();
    void buildNextNeighborHouse(std::size_t worker);
    void addNeighborHouse(NeighborBuilt built);
    void relightNeighborHouse(NeighborBuilt built);
    void addHouseInterior(NeighborBuilt built);
    HousePartPlace appendHousePart(NeighborBuilt& built, const ts2::scene::Transform& place, bool shareImages,
                                   std::vector<std::pair<std::size_t, std::size_t>>* lightMaps);
    void freeFarInteriors();
    void fadeNeighborHouses(const std::array<float, 3>& eye);
    // Shows the surroundings built for this View Distance, building them first when there are none.
    void showMargin(int margin);
    // Adds surroundings that finished building to the lot and shows them if they are still wanted.
    void addSurroundings(SurroundingsBuilt built);
    // Fades the neighborhood's props and the neighbors' lot imposters shown around the lot for the
    // camera at `eye` (in the lot's coordinates), as the game does each frame with the Fade Distance.
    void fadeProps(const std::array<float, 3>& eye);
    // Draws every neighbor's imposter as it is again.
    void unfadeImposters();

    // Every screen.
    // A neighborhood, a lot or the lot's Sims are still loading. The game covers this time with its
    // loading screens, which show the hourglass and take no clicks. The engine has only the
    // neighborhood's loading screen yet and keeps the last screen up for the others, so it shows the
    // hourglass and drops clicks itself.
    bool loadingScene() const { return building_.valid() || hoodShownNext_.has_value() || familyScreen_.has_value() || hoodMaking_.valid() || lotBuilding_.valid() || loading(lotSimBuilding_); }
    // Whether a worker reads the neighborhood's scene, a lot being built or a lot just left still
    // finishing its neighbors' houses. The main thread must not change the scene meanwhile.
    bool hoodSceneInUse() const { return lotBuilding_.valid() || loading(lotFreeing_); }
    bool blockedWhileLoading(const ts2::platform::Event& e);
    void tickGraphicsOptions(std::uint64_t ms);
    void applyGraphicsOptions();
    void applyEffectOptions();
    void applyDisplayOptions();
    void applyDisplay(const app::GraphicsOptionsPanel::Display& display);
    // Lays the game out again when the window's size has changed, or always when `force` is set.
    void takeWindowSize(bool force = false);
    void redrawWhileResized();
    void keepWindowSize(bool closing = false);
    void paceFrame();
    void applyFrameLimit();
    // The options panels and the boolProp cheat set the same properties, and the last change counts.
    bool sharedOption(std::string_view property, bool chosen);
    std::map<std::string, bool, std::less<>> panelChoices_;
    int sharedNumber(std::string_view property, int chosen, int least, int most);
    std::map<std::string, int, std::less<>> panelNumbers_;
    // The panel's Lot View Options with what was typed for them.
    app::GameOptionsPanel::LotView lotView(const app::GameOptionsPanel& panel);
    std::array<std::optional<ts2::sim::CheatProperties::Value>, 3> typedLotView_;
    void applyTypedOptions();
    bool simInBackground_ = false;
    bool waitForScreen_ = false;
    // Whether this pass draws nothing because the window isn't the one in use (In Background).
    // It then waits until the next frame is due, or the system has an event.
    bool restInBackground();
    app::GraphicsOptionsPanel& openGraphicsOptions() { return inLot_ ? lotUi_.graphicsOptions() : hoodUi_.graphicsOptions(); }
    app::AudioOptionsPanel& openAudioOptions() { return inLot_ ? lotUi_.audioOptions() : hoodUi_.audioOptions(); }
    void applyAudioOptions();
    bool showHeldFrame();
    std::uint64_t frameTime(std::uint64_t clock);
    std::uint64_t lastClock_ = 0;
    // How far frames end from whole refreshes on average, signed and unsigned, in refreshes.
    double beatDrift_ = 0, beatDistance_ = 0;
    std::uint64_t frameDueNs_ = 0;  // when the next frame may start under a frame rate limit
    int frameLimit_ = 0;
    // Under a frame rate limit that divides the screen's refresh rate, how many refreshes each frame
    // shows for. 0 when the limit is kept by the clock instead.
    int refreshesPerFrame_ = 0;
    // Whether each frame is held for its own refresh by the system's refresh count (see paceFrame).
    // `frameRefresh_` is the count the current frame began at, 0 before the first.
    bool heldFrames_ = false;
    std::uint64_t frameRefresh_ = 0;
    double refreshRate_ = 0;  // the screen's, when refreshesPerFrame_ was picked
    int clockRate_ = 0;       // frames a second the clock keeps to when not waiting for the screen, 0 for none
    int backgroundRate_ = 30;           // In Background's frames a second, 0 for no limit
    std::uint64_t backgroundDueNs_ = 0;  // when the next frame is drawn while in the background
    void startFromOptions();
    void handleEvent(const ts2::platform::Event& e);
    // The parts of handleEvent, in order. Each returns whether it took the event.
    bool openListEvent(const ts2::platform::Event& e);
    bool hoodPanelEvent(const ts2::platform::Event& e);
    bool optionsPanelEvent(const ts2::platform::Event& e);
    bool cheatConsoleEvent(const ts2::platform::Event& e);
    bool previewEvent(const ts2::platform::Event& e);
    bool newNeighborhoodEvent(const ts2::platform::Event& e);
    bool giftCodesEvent(const ts2::platform::Event& e);
    app::AudioOptionsPanel& shownAudioOptions();
    void updateCustomStations(std::uint64_t ms);
    void turnMusicOn();
    bool customStationsEvent(const ts2::platform::Event& e);
    // Objects with no choice of recolors count only with the color wheel turned on.
    bool canDesign(std::uint32_t object);
    bool openRecolour(std::uint32_t object, bool direct);
    bool readRecolour(std::uint32_t object);
    app::RecolourWindow::Source recolourSource();
    app::RecolourWindow::Recolours recolourList();
    void wearRecolour();
    void updateRecolour();
    void closeRecolour();
    bool recolourEvent(const ts2::platform::Event& e);
    enum class RecolourMouse { Window, Lot, Nobody };
    RecolourMouse recolourMouse(const ts2::platform::Event& e, int x, int y);
    RecolourMouse recolourPress(const ts2::platform::Event& e, int x, int y);
    void recolourAskEvent(const ts2::platform::Event& e, int x, int y);
    void leaveRecolour(bool keep);
    void recolourNameEvent(const ts2::platform::Event& e, int x, int y);
    void answerRecolourName(app::PlaceLotDialog::Answer answer);
    void answerRecolour(bool accepted);
    void sendRecolour(bool coloured);
    std::optional<ts2::tga::Pixels> drawRecolour(unsigned width, unsigned height, float turn, float away);
    std::string recolourName() const;
    bool saveRecolour(const std::string& name);
    std::filesystem::path keepUnsavedRecolour();
    std::filesystem::path changeRecolour(const std::filesystem::path& file);
    void showRecolourError(const std::exception& error, const std::string& text);
    void payDesign(std::uint32_t object, const std::vector<ts2::content::RecolourChoice>& colours, const std::vector<ts2::content::RecolourChoice>& replaced);
    void openStoryEditor();
    void closeStoryEditor();
    void saveAndCloseStoryEditor();
    void updateStoryEditor(std::uint64_t ms);
    bool storyEditorEvent(const ts2::platform::Event& e);
    void openSendToCollege();
    void updateSendToCollege(std::uint64_t ms);
    bool sendToCollegeEvent(const ts2::platform::Event& e);
    void sendToCollegeClicked(int window);
    std::string sendSimsToCollege(const std::vector<std::int16_t>& picked, const std::string& name);
    void showHoodMessage(const std::string& text);
    const std::string& mainHoodName() const;
    void updateGiftCodes(std::uint64_t ms);
    ts2::content::GiftRewards& giftRewards();
    void giveGiftRewards();
    bool collegePreviewEvent(const ts2::platform::Event& e);
    bool packageLotEvent(const ts2::platform::Event& e);
    bool placeLotDialogEvent(const ts2::platform::Event& e);
    bool bioEvent(const ts2::platform::Event& e);
    bool textBoxEvent(app::DescriptionBox& box, const ts2::platform::Event& e, int ux, int uy);
    bool tileNamesEvent(const ts2::platform::Event& e);
    bool babyNamesEvent(const ts2::platform::Event& e);
    void keyPressed(const ts2::platform::Event& e, const std::optional<ts2::ui::Accelerators::Binding>& binding);
    bool questionKey(const ts2::platform::Event& e);
    bool hoodKey(const ts2::platform::Event& e, const std::optional<ts2::ui::Accelerators::Binding>& binding);
    void lotKeyPressed(const ts2::platform::Event& e, const ts2::ui::Accelerators::Binding& binding);
    void toggleXRayCursor();
    void mouseEvent(const ts2::platform::Event& e);
    void windowClicked(int window);
    void showSprites(double seconds, bool scene);
    // A point of the window in the UI's pixels.
    // Clamped, as a point just in front of the camera projects far off the screen.
    std::array<int, 2> toUi(float x, float y) const {
        const auto ui = [&](float v) { return static_cast<int>(std::clamp(v / uiScale_, -1e6f, 1e6f)); };
        return {ui(x), ui(y)};
    }
    std::array<int, 2> mouseOnUi() const {
        float x = 0, y = 0;
        ts2::platform::mousePosition(x, y);
        return toUi(x, y);
    }
    void reportFrame(std::uint64_t now);
    void showLoadedNeighborhood();
    void showLoadedLot();
    void tickPanels(std::uint64_t now);
    void moveHoodCamera(std::uint64_t now);
    void updateNeighborhood(std::uint64_t now);
    void drawFrame();
    void showFilmEffects();
    template <typename T>
    std::optional<T> finished(std::future<T>& job, const char* what);

    // The picture the options ask for.
    bool takePicture();
    void clickPanels();
    void leftClickPanel(int x, int y);

    ts2::content::UiData& data_;
    // The game's key tables: the neighborhood's, the lot's, the object tools' and the one shared by
    // most game modes.
    ts2::ui::Accelerators hoodKeys_, lotKeys_, objectKeys_, mostModesKeys_;
    ts2::render::IRenderer& renderer_;
    const std::filesystem::path install_;
    const MenuOptions& options_;
    std::unique_ptr<ts2::audio::System> audio_;
    app::EffectSounds effectSounds_{audio_};
    // What lies where on the lot, for the ambience, and the lot it was read from. Read again after Buy and Build mode.
    std::shared_ptr<const ts2::audio::AmbienceSquares> ambienceSquares_;
    std::shared_ptr<const ts2::content::Lot> ambienceLot_;
    // The same for the neighborhood shown, not read yet when empty.
    std::optional<std::shared_ptr<const ts2::audio::AmbienceSquares>> hoodSquares_;
    // The puck buttons held at the last frame, and the turn loop playing (0 none).
    bool puckZoomIn_ = false, puckZoomOut_ = false;
    std::uint32_t puckTurnSound_ = 0;
    std::map<int, std::uint32_t> heldSounds_;  // by window
    app::LotUi::Mode musicMode_ = app::LotUi::Mode::Live;  // the lot screen whose music plays
    app::Listeners listeners_;
    std::optional<const void*> listenersOf_;  // null for the neighborhood
    std::uint64_t listenersMovedNs_ = 0;
    int width_, height_;  // the window's, which the scene is drawn and picked at
    // The UI is laid out in pixels of its own, uiScale_ window pixels each, so it fills a screen
    // uiWidth_ x uiHeight_ of them (see MenuOptions::uiScale).
    float uiScale_;
    int uiPercent_ = 100;  // the UI Size asked for, which uiScale_ may lower to fit the window
    bool objectHiding_ = false;
    // Realistic ponds and sea, both from the Graphics options' Water (or --pool-style-ponds and
    // --pool-style-sea), read by the next lot or neighborhood built.
    bool realisticPonds_ = false, realisticSea_ = false, realisticSky_ = false, realisticShadows_ = false, lampShadows_ = false;
    bool hoodSea_ = false;                 // the realistic sea the neighborhood's scene was built with
    bool hoodPonds_ = false;               // and ponds, which its lots' ponds take with the sea
    // Whether the neighborhood's scene was built with other water than chosen now.
    bool hoodWaterStale() const { return hoodSea_ != realisticSea_ || hoodPonds_ != realisticPonds_; }
    bool apartmentsToFree_ = false;
    bool endingLotSaves_ = false;
    std::future<Built> hoodRefreshing_;    // the neighborhood's scene built again (see refreshNeighborhood)
    std::filesystem::path hoodRefreshPackage_;  // the package of the neighborhood being built again
    // A lot save or a lot placed from the lots bin wrote the neighborhood, so its family bin, lot
    // catalog and lot cards are read again.
    bool hoodSavedInLot_ = false;
    std::future<app::NeighborhoodUi::Content> householdsReading_;
    std::filesystem::path householdsPackage_;  // the package whose households are being read
    int uiWidth_, uiHeight_;
    ts2::ui::Screen screen_;
    int menu_ = -1;
    int menuX_ = 0, menuY_ = 0;  // where the menu is
    int preview_ = -1;
    std::uint32_t installedPacks_ = 0;     // as nGameState.IsEPInstalled tests them
    std::vector<std::string> subHoodTips_;  // the preview's sub-neighborhood buttons' tips, "%s" for the name
    app::DescriptionBox description_;       // the preview's description
    app::SubHoodChooser subHoods_;          // the chooser the preview's College button opens
    app::NewNeighborhoodDialogs newNeighborhood_;
    app::GiftCodesDialog giftCodes_;
    app::CustomStationsWindow customStations_;
    struct Recolour {
        app::RecolourWindow window;
        app::PlaceLotDialog naming;
        app::DialogBox ask;
        std::optional<ts2::platform::Event> asked;
        std::optional<ts2::platform::MouseButton> lotButton;
        std::uint32_t next = 0;
        std::optional<app::ObjectRecolour> shown;
        std::vector<int> slots;
        std::vector<std::filesystem::path> saved;
        std::vector<std::string> before;
        bool direct = false, finish = false;
    };
    Recolour recolour_;
    app::StoryEditorDialog storyEditor_;
    std::optional<bool> pausedBeforeStoryEditor_;
    struct CollegeTeens {
        std::filesystem::path neighborhood;  // the package they were read from
        std::vector<ts2::sim::CollegeBound> sims;
        std::vector<app::SendToCollegeDialog::Teen> teens;
    };
    app::SendToCollegeDialog sendToCollege_;
    std::future<CollegeTeens> collegeTeensReading_;
    std::vector<ts2::sim::CollegeBound> collegeSims_;
    std::shared_future<ts2::scene::OutfitCatalog> collegeOutfits_;
    std::optional<ts2::content::GiftRewards> giftRewards_;
    std::future<app::MadeNeighborhood> hoodMaking_;
    std::future<void> hoodRemoving_;

    // The main menu's neighborhood tiles, kPerPage to a page.
    std::vector<ts2::content::NeighborhoodEntry> hoods_;
    std::vector<int> tiles_;
    std::vector<app::DescriptionBox> tileNames_;  // each tile's name box
    // The plumbob above the menu's logo, a strip of frames played from when the menu is made.
    int plumbob_ = -1;
    std::optional<ts2::ui::AnimatedBitmap> plumbobFrames_;
    std::uint64_t plumbobStart_ = 0;  // in ms
    std::vector<std::shared_future<std::vector<std::uint8_t>>> videos_;
    std::vector<Playing> playing_;
    bool videosComing_ = false;  // read again, and the page starts once they are in
    int page_ = 0;
    int pages_ = 1;
    std::uint64_t pageShown_ = 0;

    // The game's 3D assets, read in the background from the start so a neighborhood opens quickly.
    std::shared_future<std::shared_ptr<ts2::scene::Assets>> assets_;
    app::KeptSkinCatalogs skinCatalogs_;
    std::future<Built> building_;
    std::optional<Built> hoodShownNext_;  // shown when the loading video has ended
    bool inNeighborhood_ = false;
    // The neighborhood kept while a lot is shown, to go back to it (its GPU scene too). Then the lot
    // being built, then shown.
    Built hood_;
    app::Orbit hoodOrbit_;
    std::optional<ts2::scene::HoodDrift> hoodDrift_;  // the camera's drift while mouse and keys rest
    app::QuitBox quitBox_;  // the game's "Are you sure you want to quit?" box
    app::SavingPopup savingPopup_;  // the game's "Saving Lot" box
    std::function<void(const std::string&)> afterShownSave_;  // see saveLotShown
    int shownSaveFrames_ = 0;  // frames until the shown save runs, 0 for none
    bool saveEndsLiveMode_ = false;
    app::BabyNameDialog babyNames_;  // the game's "Set Baby Name" dialog
    app::PhoneBookDialog phoneBook_;  // the game's Personal Phonebook
    app::LifetimeBenefitsDialog lifetimeBenefits_;
    app::SecondaryAspirationDialog secondaryAspiration_;
    app::FamilyTreeDialog familyTree_;
    std::map<int, std::optional<ts2::tga::Pixels>> lifetimePictures_;  // the dialog's benefit pictures by index
    std::vector<std::string> lifetimeBenefitLines_;  // STR# 0x95 of the benefits' controller
    app::TypePickerDialog typePicker_;  // the game's object type picker ("Call Sim Options")
    app::DestinationDialog destination_;  // "Where would you like to go?"
    app::DialogBox destinationNotice_;
    app::SimPickerDialog simPicker_;
    app::TripPlannerDialog tripPlanner_;
    app::VacationBenefitsDialog vacationBenefits_;
    app::VacationMementosDialog vacationMementos_;
    app::AspirationDialog aspiration_;
    std::optional<bool> pausedBeforeAspiration_;
    app::PriceDialog price_;
    std::optional<bool> pausedBeforePrice_;
    app::MajorDialog major_;
    std::optional<bool> pausedBeforeMajor_;
    app::PurchaseDialog purchase_;
    std::optional<bool> pausedBeforePurchase_;
    app::LeftoversDialog leftovers_;
    std::optional<bool> pausedBeforeLeftovers_;
    struct StoredPicture {
        bool tried = false;
        std::optional<ts2::tga::Pixels> picture;
    };
    std::vector<StoredPicture> leftoverPictures_;
    app::GiftDialog gift_;
    std::optional<bool> pausedBeforeGift_;
    std::vector<StoredPicture> giftPictures_;
    app::HireDialog hire_;
    app::JobOfferDialog jobOffer_;
    std::optional<bool> pausedBeforeHiring_;
    app::NamingDialog naming_;
    std::optional<bool> pausedBeforeNaming_;
    app::GroupDialog groupDialog_;
    std::optional<bool> pausedBeforeGroups_;
    app::CustomClothingDialog customClothing_;
    std::optional<bool> pausedBeforeCustomClothing_;
    struct PetLookShown {
        std::vector<ts2::propset::Property> look;
        ViewSim sim;
        std::string pose;
    };
    struct PetLook {
        app::PetLookDialog window;
        std::optional<bool> pausedBefore;
        std::optional<PetLookShown> shown;
    };
    PetLook petLook_;
    app::RegisterBreedDialog breedDialog_;
    std::optional<bool> pausedBeforeBreed_;
    app::CagePetDialog cagePetDialog_;
    std::optional<bool> pausedBeforeCagePet_;
    app::RoommateDialog roommates_;
    std::optional<bool> pausedBeforeRoommates_;
    app::AdoptPetDialog adoption_;
    std::optional<bool> pausedBeforeAdoption_;
    app::PhotoOrganizerDialog photoOrganizer_;
    std::optional<bool> pausedBeforePhotoOrder_;
    app::PhotoAlbumDialog photoAlbum_;
    std::optional<bool> pausedBeforePhotoAlbum_;
    app::CustomPictureDialog customPicture_;
    app::DialogBox customPictureInfo_;
    bool customPicturePauses_ = false;
    app::NovelDialog novel_;
    std::optional<bool> pausedBeforeNovel_;
    int viewfinder_ = -1;
    int snapshotFlash_ = -1;
    std::chrono::steady_clock::time_point snapshotFlashStart_;
    bool snapshotHelpSeen_ = false;  // the message comes at most once a run
    std::future<void> snapshotStoring_;
    app::BugBoxDialog bugBox_;
    std::optional<bool> pausedBeforeBugBox_;
    app::ScriptWindow progressWindow_;
    std::optional<bool> pausedBeforeProgress_;
    app::SongDialog song_;
    std::optional<bool> pausedBeforeSong_;
    app::SpellbookDialog spellbook_;
    std::optional<bool> pausedBeforeSpellbook_;
    std::optional<bool> pausedBeforeBusinessInfo_;
    app::RackDialog rack_;
    std::optional<bool> pausedBeforeRack_;
    app::StockDialog stock_;
    std::optional<bool> pausedBeforeStock_;
    std::vector<StoredPicture> stockPictures_;
    app::DialogBox vacationBenefitsAsk_;
    std::map<std::size_t, std::optional<ts2::tga::Pixels>> vacationBenefitPictures_;
    std::optional<bool> pausedBeforeVacationBenefits_;
    app::CollegeDialogs colleges_;      // the sub-neighborhood choosers and their create dialogs
    app::SeasonChooser seasonChooser_;
    struct UnsavedSeasons {
        std::filesystem::path package;  // the neighborhood's own package
        app::SeasonChooser::Seasons seasons{};
    };
    std::optional<UnsavedSeasons> unsavedSeasons_;
    std::optional<std::pair<std::filesystem::path, bool>> unsavedNight_;
    std::future<app::SubNeighborhoodsMade> collegeMaking_;
    std::uint32_t makingType_ = 2;
    std::filesystem::path collegeFolder_;     // the neighborhood they are made in
    std::vector<std::pair<std::string, std::string>> collegesToMake_;  // the templates still to make, id and name
    std::vector<std::filesystem::path> collegesBefore_;  // the pictures of its sub-neighborhoods of that type before the one being made
    std::optional<std::pair<std::filesystem::path, std::string>> madeCollege_;  // the last made, package and name
    app::ChangeAppearanceDialog changeAppearance_;  // the game's appearance editor (mirrors, dressers)
    app::PlanOutfitDialog planOutfit_;  // the game's outfit planner (dressers)
    ts2::sim::CheatProperties cheats_;  // what the cheat window's boolProp set
    app::CheatConsole cheatConsole_{cheats_};
    bool mouseShift_ = false;  // Shift held at the last mouse move or press
    app::DialogBox errorBox_;  // the game's "Object Error" dialog
    app::DialogBox neighborLotAsk_;
    struct NeighborLotAsked {
        enum class What : std::uint8_t { Told, Visit, Travel, Play, Save };
        std::int32_t lot = 0;
        What what = What::Told;
    };
    NeighborLotAsked neighborLotAsked_;
    app::DialogBox messageBox_;  // the game's message box that scripts ask with (Dialog types 0, 1, 2 and 4)
    app::DialogBox hoodMessage_;  // a message over the neighborhood, with OK
    app::LoadingScreen loadingScreen_;  // while a neighborhood loads
    app::WelcomeDialog welcome_;  // a pack's Welcome dialog after a neighborhood's first load
    app::StoryAlbumDialog storyAlbum_;  // the neighborhood's story album on its first visit
    // The pack whose Welcome dialog the next neighborhood shown opens, 0 for none. A first load's
    // last pack sub-neighborhood and one made in a create dialog set it. It lasts until the
    // game quits, as the game keeps it in a setting it doesn't save ("neighborhoodEPJustInstalled").
    std::uint32_t packJustInstalled_ = 0;
    app::DialogBox bulldozeAsk_;  // the Bulldoze tool's "Are you sure you want to bulldoze the lot" box
    app::SavingPopup bulldozingPopup_{app::SavingPopup::kBulldozingLot};  // shown while a lot is bulldozed
    std::uint32_t bulldozeLot_ = 0;  // the lot the open box or the shown bulldoze is for
    app::DialogBox moveOutAsk_;
    app::DialogBox visitedLotAsk_;
    std::uint32_t visitedLot_ = 0;
    app::DialogBox decorationDeleteAsk_;
    std::filesystem::path decorationToDelete_;  // the package the question is about
    app::SavingPopup movingOutPopup_{app::SavingPopup::kEvictingHousehold};
    std::optional<app::NeighborhoodUi::Resident> movingOut_;
    int moveOutFrames_ = 0;  // frames until the shown move runs, 0 for none
    app::DialogBox moveHouseAsk_;
    app::SavingPopup movingHousePopup_{app::SavingPopup::kMovingHouse};
    std::uint32_t houseMoving_ = 0;  // the lot the open question or the shown move is for
    int moveHouseFrames_ = 0;        // frames until the shown move runs, 0 for none
    struct {
        std::uint32_t lot = 0;
        bool movable = false;
    } moveHouseOver_;  // the lot under the mouse with the Move House tool
    app::DialogBox moveInAsk_;  // "Move %s family into this lot?" with the cost
    app::ApartmentChoiceDialog apartmentChoice_;
    std::uint32_t apartmentBuilding_ = 0;  // the building the open choice is for
    std::uint32_t moveInLot_ = 0;  // the lot the open move-in question is for
    app::MoveIn moveIn_;           // and the household and cost it asks about
    std::uint32_t combineWith_ = 0;  // the lot's household an open question would add the chosen one to
    app::SavingPopup combiningPopup_{app::SavingPopup::kCombiningHouseholds};
    std::uint32_t combineMoving_ = 0, combineLot_ = 0;  // the households the shown combine joins
    int combineFrames_ = 0;  // frames until the shown combine runs, 0 for none
    int bulldozeFrames_ = 0;  // frames until the shown bulldoze runs, 0 for none
    std::uint32_t bulldozedLot_ = 0;  // a lot bulldozed whose neighborhood is being read again without it
    std::uint32_t highlightedLot_ = 0;  // the lot whose highlight shows (under the mouse), 0 for none
    // One mesh laid over the neighborhood, named so that it isn't taken for another after the
    // neighborhood's scene is built again without it.
    struct HoodOverlay {
        const char* name = "";
        bool visible = false;
        int mesh = -1, instance = -1;
    };
    bool hoodOverlayMade(const HoodOverlay& overlay) const;
    // Shows `mesh` as the overlay, or hides it when the mesh is empty.
    void showHoodOverlay(HoodOverlay& overlay, ts2::scene::Mesh mesh);
    struct FriendArcs {
        std::optional<app::NeighborhoodUi::Friends> shown;
        int arcMaterial = -1, highlightMaterial = -1;
        HoodOverlay overlay{"friend arcs"};
    };
    FriendArcs friendArcs_;
    struct MoveInOutlines {
        std::vector<std::uint32_t> lots;
        int firstMaterial = -1;  // of the outline's pieces, which follow each other
        HoodOverlay overlay{"move-in outlines"};
    };
    MoveInOutlines moveInOutlines_;
    struct RefusedLot {
        std::uint32_t lot = 0;
        int material = -1;
        HoodOverlay overlay{"refused lot"};
    };
    RefusedLot refusedLot_;
    app::GroundEditTool groundEdit_;
    HoodOverlay pickedGround_{"picked ground"};
    app::MoveLotTool moveLot_;
    app::PlaceLotTool placeLot_;
    app::DecorationTool decorating_;
    app::PlaceLotDialog placeLotDialog_;
    app::PackageLotDialog packageLotDialog_;
    std::uint32_t packagingLot_ = 0;
    struct PackagedLot {
        std::filesystem::path file;
        std::string problem;
    };
    std::future<PackagedLot> packaging_;
    // Closing the app stops a packing at work. It is after packaging_, whose end waits for the thread.
    struct PackagingStop {
        std::shared_ptr<std::atomic<bool>> flag = std::make_shared<std::atomic<bool>>(false);
        ~PackagingStop() { *flag = true; }
    } packagingStop_;
    std::uint32_t renamingLot_ = 0;  // the lot placeLotDialog_ asks a new name for, 0 when a new lot's
    // The next id a new lot may take (see sim::newLotId). The game starts it at 1 each run.
    std::int32_t nextLotId_ = 1;
    // The file of the lot being played as it was before entering it built it or its beach, until it is saved.
    std::optional<std::vector<std::uint8_t>> unsavedNewLot_;
    bool builtNewLot_ = false;  // entering it built it from its lot template
    // The installed packs record every lot save writes, made at the first save.
    std::vector<std::uint8_t> installedPacksRecord_;
    std::optional<bool> pausedBeforeErrorBox_;  // the game stops while it is open
    std::optional<bool> pausedBeforeBabyNames_;  // the game pauses while it is open
    std::optional<bool> pausedBeforePhoneBook_;  // and while the Personal Phonebook is open
    std::optional<bool> pausedBeforeLifetimeBenefits_;
    std::optional<bool> pausedBeforeFamilyTree_;  // and while the Family Tree is open
    std::optional<bool> pausedBeforeTypePicker_;  // and the object type picker
    std::optional<bool> pausedBeforeDestination_;  // and the destination box
    std::optional<bool> pausedBeforeChangeAppearance_;  // and the appearance editor
    std::optional<std::int16_t> changeAppearanceSim_;   // the Sim the open appearance editor shows
    std::optional<bool> pausedBeforePlanOutfit_;        // and the outfit planner
    std::optional<std::int16_t> planOutfitSim_;          // the Sim the open outfit planner shows
    std::optional<bool> pausedBeforeSimPicker_;         // and the Sim picker
    std::optional<bool> pausedBeforeTripPlan_;
    struct PlanOutfitShown {
        std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>> outfit;
        ViewSim sim;
    };
    std::optional<PlanOutfitShown> planOutfitShown_;
    struct BusinessOutfit {
        app::BusinessOutfitDialog window;
        std::optional<std::int16_t> sim;
        std::optional<bool> pausedBefore;
        std::optional<PlanOutfitShown> shown;
    };
    BusinessOutfit businessOutfit_;
    struct BuyClothesShown {
        ShopFigure figure;
        ViewSim sim;
    };
    struct BuyClothes {
        app::BuyClothesDialog window;
        app::BuyJewelryDialog jewelry;
        app::BuyCollarDialog collars;
        std::optional<std::int16_t> sim;  // the Sim the open one is for
        std::optional<bool> pausedBefore;
        std::optional<BuyClothesShown> shown;
    };
    BuyClothes buyClothes_;
    struct AppearanceShown {
        ts2::scene::AppearanceLook look;
        ViewSim sim;
    };
    std::optional<AppearanceShown> appearanceShown_;
    struct Surgery {
        app::SurgeryDialog window;
        std::optional<std::int16_t> sim;
        std::optional<bool> pausedBefore;
        std::optional<ViewSim> shown;
        app::SurgeryDialog::Shape shownFace;  // the face `shown` was built with
        std::optional<app::FaceDrag> drag;
    };
    Surgery surgery_;
    // The head in the open pie menu, built anew for each ring and page it shows.
    struct PieHead {
        ViewSim sim;
        std::int16_t id = 0;
        unsigned page = 0;
        std::string pose;
        std::span<const std::string_view> faces;
        ts2::scene::PieHeadKind kind;
        ts2::scene::PieHeadView view;
    };
    std::optional<PieHead> pieHead_;
    std::mt19937 pieFaceRandom_{std::random_device{}()};
    std::uint64_t viewSimTickedAt_ = 0;  // ns
    std::optional<bool> pausedBeforeMessage_;  // and the message box
    std::optional<bool> pausedBeforeNeighborLot_;
    std::uint64_t messageAskedAt_ = 0;  // when the shown message box began waiting for its picture (ns)
    std::uint64_t messageTimeoutNs_ = 0;  // when the open message box presses its last button, 0 for never
    // Whose request the open message box shows, and its text.
    std::int16_t messageAsker_ = 0;
    std::string messageText_;
    // Whether the lot was paused before the quit box paused it. None when the box didn't pause it
    // (no lot running when it opened).
    std::optional<bool> pausedBeforeQuitBox_;
    bool lotRan_ = false;  // time has run unpaused on this lot
    bool playerPaused_ = false;  // not by a dialog or Buy mode
    ts2::lotrecords::ViewRecord rememberedView_;
    std::future<LotBuilt> lotBuilding_;
    struct CreateSim {
        bool college = false;
        std::optional<std::int16_t> family;
        std::uint32_t album = 0;
        bool closing = false;  // loaded, and the loading video plays its end
        bool failed = false;   // its lot or scripts could not load, and it is being left
        app::CreateSimWindow window;
        ts2::scene::CreateSimCamera camera;
        std::map<std::string, std::optional<ts2::camera::Config>> cameras;  // read when first asked for
        struct Asked {
            std::string camera;
            std::int16_t object = 0;
            std::string bone;
        };
        std::optional<Asked> asked;  // the view the scripts want next

        struct SimState {
            ts2::scene::EditedSim look;
            ts2::sim::MadePerson person;
            bool fromParents = false;  // made by Make a Child
            std::optional<ts2::sim::MadePet> pet;
        };
        // The Sims accepted so far, as they were accepted.
        struct Member {
            ts2::sim::CreateSimLot::Made sim;
            SimState state;
            std::optional<ts2::tga::Pixels> portrait;
            bool portraitDue = false;
        };
        std::vector<Member> members;
        // Sims whose bodies are being built again, and what that changes, to tell the scripts.
        struct Rebuilding {
            ts2::sim::CreateSimLot::Made sim;
            int age = 0, gender = 0;
            std::vector<ts2::sim::CreateSimEvent> events;
        };
        std::vector<Rebuilding> rebuilding;

        // The Sim being edited.
        struct Editing {
            ts2::sim::CreateSimLot::Made sim;
            SimState now;
            ts2::scene::EditHistory<SimState> history;
            std::optional<std::size_t> member;  // its place in the household, none for a new Sim
            bool traitsMoved = false;           // a slider changed it since it was last let go
            bool resized = false;
        };
        std::optional<Editing> editing;
        app::CreateSimMakeChild makeChild;
        bool childWanted = false;
        std::uint32_t childMixes = 0;
        // Make a Child while it is open. Views and turns are father, mother, child.
        struct MakingChild {
            std::size_t father = 0, mother = 0;
            std::array<std::optional<ViewSim>, 3> views;
            std::array<float, 3> turns{};
            std::optional<std::pair<std::size_t, int>> drag;
            std::pair<float, float> dragFrom{};
            bool drawGender = true;
        };
        std::optional<MakingChild> makingChild;
        std::optional<ts2::scene::EditedSim> making;  // a new Sim whose body is being built
        std::optional<ts2::sim::CreateSimLot::Made> leaving;  // a cancelled or deleted Sim the scripts still send away
        ts2::sim::CreateSimEvents events;
        app::TurnOnDialog turnOns;
        app::CreateSimFamilyTree familyTree;
        app::CreateSimCollections collections;
        app::PackageBreedDialog packageBreed;
        std::filesystem::path breedToPackage;
        std::size_t turnOnSlot = 0;  // the slot it chooses for
        ts2::sim::MadeSimProblem problem = ts2::sim::MadeSimProblem::None;  // what the open message asks to put right
        bool petNameAsked = false;
        enum class Asking { CancelHousehold, CancelSim, DeleteSim, DeleteItem, DeletePetLook, DeleteCollection, TakeFromCollection } asking = Asking::CancelHousehold;
        std::size_t deleting = 0;
        std::filesystem::path itemToDelete;
        int turning = 0;         // the turn button held, as CreateSimWindow::turning tells it
        std::optional<float> dragX;  // where the mouse last turned the Sim
        std::pair<float, float> dragFrom{};  // where the turning drag began, in window pixels
        std::optional<app::FaceDrag> faceDrag;
        bool dragged = false;        // the scripts haven't heard of the mouse's last turn
        std::optional<std::chrono::steady_clock::time_point> saving;
        int flash = -1;  // the flash's white window, -1 for none
        std::optional<std::tuple<std::uint32_t, std::uint32_t, std::string, std::string>> faceListsFor;
        std::optional<std::pair<std::uint32_t, std::uint32_t>> clothesListsFor;
        std::optional<std::tuple<std::uint32_t, std::uint32_t, std::string, ts2::scene::HairSlots>> hairShownFor;
        std::optional<std::tuple<std::uint32_t, std::uint32_t, std::string>> headsFor;
        std::vector<ts2::scene::SimTemplate> heads;
        std::optional<std::pair<std::uint32_t, std::uint32_t>> simBinFor;  // the age and gender listed
        std::vector<ts2::scene::SimTemplate> simBinSims;
        std::optional<std::array<std::uint32_t, 3>> breedsFor;
        std::vector<ts2::scene::pet::Breed> breeds;
        std::vector<ts2::scene::pet::Breed> coats;
        std::string breedPicked, coatPicked;
        std::map<std::pair<std::array<std::uint32_t, 4>, std::string>, std::optional<ts2::tga::Pixels>> petBinPictures;
        std::map<std::pair<std::uint32_t, std::string>, std::function<std::optional<ts2::tga::Pixels>(const std::string&)>> shapePictures;
        std::optional<ts2::sim::PetLook> coatBefore;
        bool coatTried = false;
        bool simBinPicked = false;  // a pick since the bin opened, for Cancel to take back
        std::optional<std::pair<std::uint32_t, std::uint32_t>> skinBinFor;
        std::vector<ts2::scene::CatalogPart> skinBinTones;
        std::string skinBinStart;  // the skin when the panel opened, for Cancel to put back
    };
    std::mt19937 createSimRandom_{std::random_device{}()};
    ts2::scene::OutfitRandom lookRandom_{static_cast<std::uint32_t>(std::random_device{}())};  // for looks made in Create a Sim
    std::optional<CreateSim> createSim_;  // set from opening Create a Sim until it is left
    app::DialogBox createSimMessage_;     // what is missing before a Sim can be accepted
    app::DialogBox createSimAsk_;         // "Cancel this family and return to the neighborhood?"
    app::CreateSimOptions createSimOptions_{screen_};
    void askCreateSim(CreateSim::Asking asking, std::uint32_t texts, std::uint32_t title, std::uint32_t question);
    void loadCreateSimOptions();
    void createSimOptionChanged(app::CreateSimOptions::Result result);
    void applyCustomContent();
    bool customContentListed_ = true;
    ts2::scene::Scene lot_;
    std::shared_ptr<const app::RouteModelTable> lotRouteModels_;
    bool inLot_ = false;
    app::LotView lotView_;
    // The lot's Sims, run by their own scripts and posed each frame (from when the lot was shown,
    // without a simulation).
    std::uint64_t lotShown_ = 0;
    // Real seconds the lot has run unpaused: the pool water's clock, as the game's.
    double lotRealSeconds_ = 0;
    std::future<LoadedSimulation> lotSimBuilding_;  // built beside the lot's scene
    std::unique_ptr<app::LotLife> lotLife_;
    // The game-wide inventory (the Game Tips flags), read as the game starts and written as it quits.
    std::optional<ts2::sim::GameWideStore> gameWide_;
    std::shared_ptr<const ts2::content::Broadcasts> broadcasts_;  // read on the first lot
    std::unique_ptr<app::TvStations> tvStations_;
    float tvVolume_ = 1;
    std::int64_t tvClockMs_ = 0;  // the lot's speed clock when the stations last moved
    // What plays visual effects on the lot, kept while the lot is open. The file stays for the next lot.
    std::unique_ptr<ts2::content::EffectsFiles> effectsFiles_;
    std::unique_ptr<ts2::scene::EffectPlayer> lotEffectPlayer_;
    std::unique_ptr<ts2::scene::EffectPlayer> hoodEffectPlayer_;  // the neighborhood's decorations' effects
    struct PlayingDecoration {
        std::vector<std::shared_ptr<ts2::scene::PlayingEffect>> effects;
        ts2::scene::Transform at;
        bool shown = false;
    };
    std::vector<PlayingDecoration> playingDecorations_;
    bool effectCubesShown_ = false;
    ts2::scene::EffectSurfaces lotEffectSurfaces_;                 // the floors and walls the lot's effects meet
    ts2::scene::EffectTerrain lotEffectTerrain_;
    std::optional<ts2::sim::LandingSpots> landingSpots_;  // where rain lands, picked with the first splash and again once the lot changed
    // Whether the camera is outside, as of the place it was last asked for.
    struct CameraShelter {
        std::array<float, 3> eye{};
        bool outside = true;
    };
    std::optional<CameraShelter> cameraShelter_;
    bool cameraOutside();
    ts2::sim::LandingSpots& landingSpots();
    ts2::scene::EffectTerrain hoodEffectTerrain_;                  // the ground and water they meet
    std::map<std::string, int> hoodEffectImages_;  // their textures by name: index into the neighborhood's images
    std::unique_ptr<ts2::scene::ObjectEffects> lotEffects_;
    std::shared_ptr<ts2::scene::PlayingEffect> lotSkyEffect_;  // the sun, moon and stars over the lot, and its weather
    std::shared_ptr<ts2::scene::PlayingEffect> hoodWeatherEffect_;
    std::map<std::string, std::optional<ts2::scene::SpriteMaterial>> effectMaterials_;
    std::map<std::string, int> effectImages_;  // the scene's image of each effect texture, negative for none
    // Pictures waiting for a Sim's portrait, and a want's badge to go on it.
    struct EffectPortrait {
        std::int16_t neighbor = 0;
        ts2::tga::Pixels badge;
    };
    std::map<std::string, EffectPortrait> effectPortraits_;
    double lotEffectsSeconds_ = 0;
    std::vector<ts2::scene::ParticleVertex> effectVertices_;
    std::vector<ts2::render::ParticleBatch> effectBatches_;
    ts2::scene::ModelParticles modelParticles_;  // the instances the lot's model particles are drawn by
    std::vector<ts2::scene::ModelParticles::Placed> modelParticlePlaces_;
    void placeModelParticles();
    struct PoolRipplesShown {
        ts2::scene::PoolRipples ripples;
        std::size_t mesh = 0;  // the pool water's
    };
    std::optional<PoolRipplesShown> poolRipples_;  // from a lot's first splash on
    void updatePoolRipples(float seconds);
    void writePoolRipples();
    void endPoolRipples();
    void startLotEffects();
    void startLotSky();
    void updateLotEffects(float realSeconds);
    // Snow and hail on the lot and the land around it (game_snow.cpp): what was last drawn, the lot's
    // own instances and what they are drawn with.
    struct LotSnowShown {
        ts2::scene::SnowState around, onLot;
        std::optional<ts2::scene::SnowState> onRoofs;  // none after they were drawn again
        std::size_t skirtParts = 0;  // the parts of the land around it, which come in one at a time
        std::vector<std::size_t> instances, roofInstances;
        // Where snow reaches while it lies on the objects, and where each placed object was when last looked at.
        std::optional<ts2::sim::SnowReach> reach;
        struct ObjectPlace {
            std::int32_t x = 0, y = 0, level = 0;
            std::int16_t id = 0, container = 0;
            bool lies = false;
            bool operator==(const ObjectPlace&) const = default;
        };
        std::vector<ObjectPlace> objects;
        bool objectsSnowy = false;  // some may show snow
        bool pondsFrozen = false;   // as shown, with this many parts around the lot
        std::size_t pondParts = 0;
        std::optional<ts2::scene::SnowImages> images;
        int thinMaterial = -1, deepMaterial = -1, byCursorMaterial = -1, roofMaterial = -1;
        std::optional<std::size_t> byCursor;  // the place in `instances` of deep snow's see-through part
    } snow_;
    void updateLotSnow();
    // The plants around the lot in the lot's season (see dressForSeason). A look worn before is kept, as
    // snow comes and goes, and a new one is built on another thread.
    struct DressesBuilt {
        ts2::scene::SeasonLook look;
        ts2::scene::Scene scene;
        ts2::scene::SeasonDresses dresses;
        ts2::render::IRenderer::Addition gpu;
    };
    struct AroundDressed {
        ts2::scene::SeasonLook look;
        std::size_t parts = 0;  // the parts of the land around it, as LotSnowShown::skirtParts counts them
        std::map<std::int32_t, ts2::scene::SeasonDresses> known;  // by seasonNumber
        std::future<DressesBuilt> building;
    } aroundDressed_;
    ts2::scene::SeasonLook lotSeason() const;
    void dressAroundLot();
    void layLotSnow(const ts2::scene::SnowState& state);
    void clearSnowByCursor(std::optional<std::array<float, 3>> ground);
    std::optional<std::array<float, 3>> openGround(const std::vector<std::uint8_t>& shown, const std::array<float, 3>& ray) const;
    void layRoofSnow(const ts2::scene::SnowState& state);
    void updateObjectSnow(bool lies);
    void updatePondIce(bool frozen);
    void layFenceSnow();
    struct SnowPiece {
        ts2::scene::Primitive surface;
        ts2::scene::Instance instance;
    };
    void showSnow(std::vector<SnowPiece> pieces, std::vector<std::size_t>& instances, const char* name, ts2::scene::Part part);
    const ts2::scene::SnowImages& snowImages();
    void startHoodEffects();
    void playHoodDecorations();
    void startDecorationEffects(std::size_t decoration);
    void addPlayingDecoration(std::size_t instance, const std::string& model);
    void dropPlayingDecoration(std::size_t instance);
    void followHoodDecorations();
    void followEffectCubes();
    void updateHoodEffectState();
    void updateHoodEffects(float realSeconds);
    void placeEffectModels();
    void stopLotEffects();
    void updateLotEffectConditions();
    void doEffectCommand(const ts2::sim::EffectCommand& c);
    bool makeEffectPicture(const ts2::sim::EffectCommand& c);
    std::string makeEffectScore(int score);
    std::string makeEffectWant(const ts2::swaf::Want& want);
    ts2::scene::ObjectEffects::PlaceOf effectPlaces();
    std::unique_ptr<app::LotDaylight> lotDaylight_;
    app::LotLightOptions lotLight_;  // as last given to the lot's light
    bool householdShown_ = false;
    bool hadSelectableSims_ = false;
    std::optional<std::int16_t> portraitRedraw_;  // a Sim whose portrait is drawn again once it is redressed
    bool portraitFromData_ = false;  // that portrait is drawn from its saved outfits, as Plan Outfit leaves them before they are worn
    std::vector<std::int16_t> householdDrawn_;  // whose portraits the household shows
    // A lot left behind: its scene and simulation are freed in the background, its GPU textures a
    // few a frame (SDL destroys what is given back in the next frame, which took 50 ms for all).
    std::future<void> lotFreeing_;
    ts2::render::IRenderer::Prepared lotLeft_;
    // The neighborhood isn't drawn on a lot, so its GPU copy is freed the same way while the lot
    // shows (half a GB with much custom content). Leaving the lot uploads it again from hood_.scene
    // first, with the lot paused, and then leaves for leavingFor_.
    ts2::render::IRenderer::Prepared hoodLeft_;
    std::future<ts2::render::IRenderer::Prepared> hoodPreparing_;
    std::optional<std::optional<std::size_t>> leavingFor_;
    ts2::scene::ScenePose lotPose_;
    std::int16_t trackedSim_ = 0;  // the Sim the camera tracks while orbit_ has a subject
    std::vector<std::uint8_t> lotVisible_;  // the lot's instances shown this frame, for RayTrace
    // The ground, neighbors' lots and decorations around the lot for each View Distance built while
    // it is open (in tiles): the scene's instances [first, first + count), the first `decorations` of
    // them the neighborhood's, and the imposters that go with them. Only the one for
    // `margin_` shows. The game builds them anew on each change. Keeping them keeps the lot's own
    // instances where the Sims' code knows them.
    struct Surroundings {
        std::size_t first = 0, count = 0, decorations = 0;
        std::vector<ts2::scene::PaintedTerrain::ImposterPart> imposters;
        bool seaHazesGround = false;  // see PaintedTerrain::seaHazesGround
        // The boxes of the neighborhood's props in the lot's coordinates, for the Fade Distance.
        // Worked out when first needed.
        std::vector<std::optional<ts2::scene::propfade::Box>> propBoxes;
        // The neighbors' lot imposters' boxes, by lot id, likewise.
        std::optional<std::map<std::uint32_t, ts2::scene::propfade::Box>> imposterBoxes;
    };
    std::map<std::uint32_t, float> imposterAlphas_;  // the neighbors' imposters drawn faded, by lot id
    std::map<int, Surroundings> surroundings_;  // by surroundingsKey
    int margin_ = 0;                            // the key of those shown
    std::shared_ptr<const SkirtSource> skirtSource_;
    std::future<SurroundingsBuilt> surroundingsBuilding_;
    // The neighbors around the lot drawn as real houses, with the Lot Imposters setting: the scene's
    // instances [first, first + count), kept after the lot's own so that the Sims' code still knows those.
    struct NeighborHouse {
        std::uint32_t id = 0;
        std::size_t first = 0, count = 0;
        ts2::scene::LotFootprint footprint;
        std::string state;  // the lighting state its light maps are lit in
        // The seasons its two parts were first built in. They are built again in the same ones, as plants
        // take other pictures in another season and the images would no longer line up.
        ts2::scene::SeasonLook season, interiorSeason;
        app::LotShadowBand band;  // its sun shadow around its lot, in that state
        bool keptLightFits = true;
        // Its light maps and incidence maps: their places in HouseLight::maps and in the lot's scene.
        std::vector<std::pair<std::size_t, std::size_t>> lightMaps;
        std::array<float, 4> ground{};  // its lot less its road rows, in the neighborhood: x0, x1, y0, y1
        ts2::scene::propfade::Box box;  // in the lot's coordinates, for the Fade Distance
        float alpha = 1;
        // Its interior is built when the camera comes near, freed when it goes far, and built again
        // into the same places when it comes back.
        enum class Interior : std::uint8_t { None, Building, Shown, Freed, Failed };
        Interior interior = Interior::None;
        HousePartPlace interiorPlace;
        float interiorShown = 0;  // how far the interior has faded in, 0 to 1
        std::uint64_t interiorAddedNs = 0;
    };
    std::vector<NeighborHouse> neighborHouses_;
    std::set<std::uint32_t> housesShown_;  // by lot id: those within the View Distance, with Real Houses on
    std::deque<NeighborBuilt> housesWaiting_;  // built, waiting to be added
    bool houseAddedThisFrame_ = false;
    std::optional<std::array<float, 2>> houseFocus_;  // the camera's look-at point last frame, in lot coordinates
    // Tiles along the ground from the camera's look-at point to a house: its interior is built within
    // the first and freed past the second.
    static constexpr float kInteriorReach = 40, kInteriorLeave = 70;
    NeighborHouse* interiorToBuild(const std::function<bool(std::uint32_t)>& building);
    void refillHouseInterior(NeighborHouse& house, NeighborBuilt built);
    std::vector<std::array<float, 4>> neighborGrounds_;  // the `ground` of each shown
    std::vector<ts2::scene::LotFootprint> neighborsToBuild_;  // the farthest first
    // With the neighborhood's sun and Real Houses: the building heights of the shown lot and its
    // neighbors (see LotCasters). Null otherwise.
    std::shared_ptr<app::LotCasters> lotCasters_;
    // The neighbors' sun shadows around the lot (see street_shadow.hpp): its image in the scene
    // (-1 for none) and where it lies.
    int streetShadow_ = -1;
    app::StreetShadowArea streetArea_;
    // Redraws it from the houses shown, after one was added or lit again.
    void redrawStreetShadow();
    // Houses are built two at a time. Each worker has its own copy of the game's packages, opened
    // while the lot loads as opening takes a second, and builds one house at a time.
    struct HouseWorker {
        std::future<NeighborBuilt> building;
        std::uint32_t lot = 0;  // the lot it is building
        std::shared_ptr<ts2::scene::Assets> assets;
        std::future<std::shared_ptr<ts2::scene::Assets>> opening;
    };
    static constexpr std::size_t kHouseWorkers = 2;
    // In bytes.
    static constexpr std::uintmax_t kMostHouseLight = std::uintmax_t{1} << 30;
    std::array<HouseWorker, kHouseWorkers> houseWorkers_;
    // The lot's and the houses' images by what they were made from, for the next house to use
    // instead of its own copy (see SceneBuilder::imageKeys).
    std::map<std::string, int> sharedImages_;
    app::GameOptionsPanel::LotView lotViewOptions_;  // the Lot View Options as they stand
    // The open neighborhood's High lot imposters being drawn, or the game's own pictures being put
    // back, and which of the two its imposters are or are becoming.
    std::unique_ptr<app::ImposterBaker> imposterBaker_;
    std::vector<std::future<void>> imposterBakersFreeing_;
    bool highImposters_ = false;
    bool imposterToRedraw_ = false;  // a lot was saved whose imposter isn't drawn yet
    // Whether the neighborhood view's imposters are High: with Lot Imposters High, or with Real
    // Houses, whose real neighbors would stand out among the game's own pictures.
    bool hoodHighImposters() {
        const auto view = lotView(hoodUi_.gameOptions());
        return view.highImposters || view.realHouses;
    }
    // The object under the mouse, highlighted while the selected Sim could use it (0: none).
    ts2::scene::Picker lotPicker_;
    app::BuyHand buyHand_;
    app::MoneyText moneyText_;
    std::vector<app::MoneyText> movedMoney_;
    void showMovedMoney(double seconds);
    // Build mode's wall tool (see WallTool). Each frame it finds the corner under the mouse and puts
    // its marker effect there. A left press starts a drag at that corner, and while the button is held
    // the walls planned stand on the lot with their price and size beside the mouse. Letting go builds
    // them, when the household can pay.
    // `ray` is the camera's ray through the mouse, while it is over the lot.
    void updateWallTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray);
    void wallButton(bool down);
    // The octagonal room's keys call this without the button too. The room then only shows.
    void pressWallCorner();
    void dropShownRoom();
    bool wallKey(const ts2::ui::Accelerators::Binding& binding);
    [[nodiscard]] bool wallToolOn() const;
    [[nodiscard]] int chosenWallEntry() const;
    void startWallTool();
    // `mode` shows at once, whatever modifier keys are held, until they change.
    void setWallBase(app::WallTool::Mode mode);
    void followWallKeys();
    void stopWallTool();
    // Starts the marker effect `name` at the corner, in place of the one shown.
    void showWallMarker(const std::string& name);
    std::optional<std::array<float, 2>> wallMouse_;  // the mouse in the window, while it is over the lot
    std::array<float, 2> wallPoint_{};               // the mouse on the lot, in tiles
    std::optional<app::WallTool::Corner> wallCorner_, wallStart_;
    bool wallPressed_ = false;
    std::optional<app::WallTool::Plan> wallOctagon_;  // the octagonal room planned at the last press
    int wallOctagonSize_ = app::WallTool::kSmallestOctagon;
    int wallOctagonTurn_ = 0;  // the octagonal room's turn in eighths, 0, 2, 4 or 6
    app::WallTool::Mode wallMode_ = app::WallTool::Mode::Wall;
    app::WallTool::Mode wallBase_ = app::WallTool::Mode::Wall;  // the mode without modifier keys
    int wallEntry_ = 0;
    std::array<bool, 3> wallKeys_{};  // Ctrl, Shift and Alt
    bool wallRests_ = false;
    bool wallTurnKeys_ = false;       // "," and "." turn the octagonal room instead of the camera
    app::WallTool::Mode wallPlanMode_ = app::WallTool::Mode::Wall;  // the mode the walls planned were planned in
    std::shared_ptr<ts2::scene::PlayingEffect> wallMarker_;
    std::string wallMarkerName_;
    std::vector<std::shared_ptr<ts2::scene::PlayingEffect>> wallPoofs_;  // kept until they finish
    // The lot's walls as the game's wall manager keeps them, made on the first change, and the walls
    // the tool shows planned: the game puts them in as walls and takes them out again as the plan changes.
    std::shared_ptr<ts2::content::Lot> lotContent_;
    std::unique_ptr<ts2::content::WallManager> wallManager_;
    std::unique_ptr<ts2::scene::SceneBuilder> wallBuilder_;  // see redrawLotWalls
    std::unique_ptr<ts2::scene::SceneBuilder> floorBuilder_;  // see floorsChanged
    // Each fence's height for its posts, measured once a lot from its post model (see fenceHeight).
    std::map<std::uint32_t, float> fenceHeights_;
    std::unique_ptr<ts2::scene::SceneBuilder> fenceModels_;
    // A wall as the tool put it in, to be taken out and put back as it was.
    struct PlacedWall {
        ts2::content::WallSegment segment;
        std::uint32_t style = 0;
        std::string left, right;  // its patterns
    };
    std::vector<PlacedWall> wallPlanned_;
    std::vector<ts2::fencepostlayer::Post> wallPlanPosts_;  // the fence posts the planned walls put up
    // The posts the planned walls and the demolish plan made another fence's, before and after.
    std::vector<std::pair<ts2::fencepostlayer::Post, ts2::fencepostlayer::Post>> wallPlanPostsChanged_, wallDemolishPostsChanged_;
    // The fence posts the demolish plan put up and took down.
    std::vector<ts2::fencepostlayer::Post> wallDemolishPosts_, wallDemolishPostsRemoved_;
    std::vector<ts2::content::WallSegment> wallPlanWanted_;
    // The ground the plan levelled, put back before the next plan, and whether the plan passed.
    ts2::content::TerrainChanges wallPlanGround_;
    bool wallPlanOk_ = true;
    // The walls each release built and the ground they levelled, by the id the undo history keeps.
    struct BuiltWalls {
        std::vector<PlacedWall> walls;
        ts2::content::TerrainChanges ground;
        bool removed = false;  // walls a demolish took out, rather than walls built
        // The objects hung on them that went with them, by the object (a multi-tile object's lead),
        // with what each sold for.
        std::vector<std::pair<std::uint32_t, std::int32_t>> sold;
        std::vector<ts2::fencepostlayer::Post> posts;  // the fence posts the change put up
        std::vector<ts2::fencepostlayer::Post> postsRemoved;  // and those it took down
        // Posts it made another fence's, before and after.
        std::vector<std::pair<ts2::fencepostlayer::Post, ts2::fencepostlayer::Post>> postsChanged;
        std::vector<ts2::content::WallSegment> shaft;  // the sides of an elevator's shaft
        std::vector<ts2::content::FloorQuarter> floorsBefore, floorsAfter;
    };
    std::vector<std::pair<std::uint32_t, std::int32_t>> wallDemolishSold_;
    bool wallDemolishOk_ = true;
    // Why the game won't take out the wall on a section, as placement error codes: a Sim beside it,
    // or an object hung on it that is in use. The objects it would take with it go in `hung`.
    std::vector<int> demolishRefusals(const ts2::content::WallSegment& section, std::vector<std::uint32_t>& hung);
    // A style's kind and rules for the wall checks.
    static ts2::content::WallRules wallRules(const ts2::scene::Assets& assets, const ts2::content::BuildScripts& scripts, std::uint32_t style);
    // Sells an object hung on a wall that comes out, put aside so an undo can bring it back. Gives what
    // it sold for, none when it couldn't be put aside.
    std::optional<std::int32_t> sellWithWall(std::uint32_t object);
    // The walls a demolish drag has taken out, put back before its next plan.
    std::vector<PlacedWall> wallDemolished_;
    std::vector<ts2::content::WallSegment> wallDemolishWanted_;
    std::int32_t wallRefund_ = 0;
    // Takes out the walls standing on a demolish plan's sections, in place of the ones taken out before.
    void showDemolishPlan(const std::vector<app::WallTool::Section>& sections);
    // With `each` a wall that must stay only keeps itself, not the whole plan, and nothing says why.
    void planDemolish(const std::vector<ts2::content::WallSegment>& wanted, bool each);
    std::vector<BuiltWalls> wallsBuilt_;
    // A platform tile the sledgehammer took out, or a box the platform tool built, to be undone and
    // done again.
    struct SmashedPlatform {
        struct Region {
            std::int32_t level = 0, x = 0, y = 0, quarter = 0, before = -1, after = -1;
        };
        std::vector<Region> regions;
        // The ground quarters a pool opened or gave back, by their place in the surface grid.
        struct Surface {
            std::int32_t level = 0, x = 0, y = 0, quarter = 0;
            std::uint8_t before = 1, after = 1;
        };
        std::vector<Surface> surfaces;
        std::vector<ts2::content::FloorQuarter> floorsBefore, floorsAfter;
        std::vector<PlacedWall> wallsRemoved, wallsAdded;
        std::vector<PlacedWall> stageSidesRemoved, stageSidesAdded;
        // Objects hung on the walls taken out, and deck columns taken down, with what each sold for.
        std::vector<std::pair<std::uint32_t, std::int32_t>> sold;
        std::vector<std::uint32_t> columns;  // the deck columns put up
        ts2::content::TerrainChanges heights;
        std::optional<ts2::content::CurvedPoolCorner> roundAdded, roundRemoved;  // the round pool corner
    };
    std::vector<SmashedPlatform> platformsSmashed_;
    // The first deck support column (an object of OBJD type 5) on floor tile (x, y) of `storey` (0 the
    // ground storey), if any.
    std::optional<std::uint32_t> columnOn(std::int32_t x, std::int32_t y, std::int32_t storey);
    // After an area of grid level `level` with outline `edges` was taken out of a deck: each deck
    // beside it laid out with corner columns has its columns taken down along its outline and put up
    // again on its corners.
    void relayColumns(const std::vector<ts2::content::WallSegment>& edges, std::int32_t level, SmashedPlatform& smashed);
    // The walls the tool plans in `mode` from the drag's start to the mouse.
    app::WallTool::Plan wallPlan(app::WallTool::Mode mode) const;
    // Puts the walls of a plan in place of the ones planned before, and draws the lot's walls again.
    void showPlannedWalls(const app::WallTool::Plan& plan);
    // Puts in a plan's walls from the corner `from`, levelling the ground along them. False, with none
    // put in, when one of them is refused.
    bool layWallPlan(const app::WallTool::Plan& plan, const app::WallTool::Corner& from, std::uint32_t style,
                     std::vector<ts2::content::TerrainRefusal>& refusals);
    // Moves the planned walls and their ground to the undo history's list. Returns their id there.
    std::uint32_t keepWallPlan();
    // See BuyHand::LotPlan.
    app::BuyHand::LotPlan handPlan();
    bool planHand(std::uint32_t object, const app::LotLife::HandSpot& spot);
    void refuseHandPlan();
    void dropHandPlan();
    // By the catalog item of the mantle or hearth.
    struct ChimneyObjects {
        std::uint32_t chimney = 0, top = 0, topFootprint = 0, foundation = 0;
    };
    std::optional<std::map<std::uint32_t, ChimneyObjects>> chimneyObjects_;
    void readChimneyObjects();
    // Null for a fireplace whose chimney fireplaces.txt doesn't give. A stove has no foundation.
    const ChimneyObjects* chimneyObjects(std::uint32_t mantle);
    app::ChimneyHand::Planner chimneyPlanner();
    std::optional<app::ChimneyHand::Plan> planChimney(std::uint32_t mantle, const app::LotLife::HandSpot& spot, bool hearth, bool joins);
    // The floors the held object's spot changed, each quarter once.
    struct HandFloors {
        std::vector<ts2::content::FloorQuarter> before, after;
        bool raised = false;  // a storey went up over a column
        bool operator==(const HandFloors&) const = default;
    };
    HandFloors handFloors_;
    // `floors` says whether any part changes its floor.
    void planUnderParts(std::uint32_t object, const std::vector<ts2::sim::PartSpot>& parts, bool floors);
    void planHandFloor(const ts2::sim::SimObject& part, const ts2::sim::PartSpot& spot, const ts2::sim::FloorRules& rules);
    void setHandFloor(const ts2::sim::FloorTile& tile, const std::string& pattern);
    // Whether the storey over a part goes up to a full storey: over object type 10, and over a column (type 5)
    // whose model has no "post_trans" node.
    bool raisesStorey(const ts2::sim::SimObject* part);
    void raiseOverColumn(std::uint32_t object, const ts2::sim::PartSpot& spot, ts2::content::TerrainEdit& edit);
    void handPlanShown(bool walls, bool ground, const HandFloors& last);
    // Makes the lot's wall manager on first use, told the build catalog's fences and the lot's fence posts.
    void startWallManager();
    // How tall a fence or half wall stands for its posts: the top of its post model, or of its rail
    // model when it has no post, as for its sun shadow.
    float fenceHeight(std::uint32_t style, const ts2::scene::Assets::Fence& fence);
    // Takes the planned walls and the posts they put up out again.
    void takeOutPlannedWalls();
    // The objects on a lot tile, for the game's terrain check (wall graph axes, levels as walls count them).
    std::vector<ts2::content::TerrainObject> terrainObjects(std::int32_t x, std::int32_t y, std::int32_t level);
    // Whether a model's node tree has a node named "post_trans", cached by model.
    bool modelHasPostTrans(const std::string& model);
    bool hasPostTrans(const ts2::sim::SimObject& object);
    // See TerrainObject::belowExempt.
    bool exemptUnderFloor(const ts2::sim::SimObject& object);
    std::map<std::string, bool> postTransModels_;
    // Moves the ground drawing (see moveGround), and paints new cliffs and pond beds.
    void groundChanged();
    // Moves the lot's ground drawing to its heights again.
    void moveGround();
    // Draws the ground and ponds again after the water on these tiles changed (x and y in the lot's grids).
    void pondsChanged(const std::vector<std::array<std::int32_t, 2>>& tiles);
    ts2::content::SeabedPaint seabedPaint_;
    ts2::content::CliffPaint cliffPaint_;
    std::unique_ptr<ts2::scene::SceneBuilder> groundBuilder_;  // kept for the lot, so the textures are read once
    std::unique_ptr<ts2::scene::SceneBuilder> poolBuilder_;    // the same for the pools' water
    bool groundPaintsWhole_ = false;  // drawn for a brush at work (see ts2::scene::rebuildLotGround)
    // Cuts the ground open over the lot's dirt piles again when one came, went or changed its size.
    void updateGroundHoles();
    std::vector<app::LotLife::DirtPile> dirtPiles_;     // as last cut
    const ts2::scene::LotGround* groundCut_ = nullptr;  // the ground they were cut in
    std::map<int, ts2::scene::Image> dirtPileMasks_;    // by the pile's graphic
    // Built walls or levelled ground stay or go (a release, undo or redo): Sims and objects stand on
    // the heights as they are now, and the simulation takes the lot's walls and ground again.
    void lotShapeChanged();
    void takeLotHeights();
    // A tool's press opens the storey above the one it is on: the view can go up to it and the tools
    // build on it. The view stays where it is.
    void openStoreysTo(std::int32_t level);
    // The storey a roof on `level` stands on, one above the highest building opens when need be. The
    // view goes up to it.
    void openStoreyForRoof(std::int32_t level);
    // Whether a scene instance's object stands (true), is put aside by a sale that can be undone
    // (false) or is gone for good (none). Instances that aren't objects stand.
    std::optional<bool> instanceStands(std::size_t instance);
    // Letting go of the button: builds the walls planned or, short of money, takes them out.
    void placeWalls();
    // Keeps the walls the demolish plan took out, with their refund and undo. False when it took none
    // out or was refused.
    bool keepDemolished();
    // A release that kept its plan puffs dust at the drag's start and says so.
    void finishRelease();
    // Whether Build mode builds without charging: on a lot with no family and no Sim selected.
    bool buildFree();
    // Undo takes out the walls built with `id` (`in` false) and redo puts them back.
    void toggleBuiltWalls(std::uint32_t id, bool in);
    // Builds or takes out the walls round an elevator's shaft (see BuyHand::setShaft).
    std::optional<std::uint32_t> changeShaft(std::uint32_t object, bool stands);
    // Writes the wall manager's changes to the lot and draws its walls again.
    void wallsChanged(bool roofsToo = false);
    // Draws the lot's walls again after the wall manager changed them.
    void redrawLotWalls(bool roofsToo = false);
    // Sends parts of the lot drawn again to the renderer and the mouse picker.
    void uploadParts(app::WallUploads up);
    // Draws the lot's floors again after its floor grid changed, and gives the simulation and the light
    // the lot again.
    void floorsChanged();
    // Only draws the floors again (see floorsChanged), for the floor tool's plan as it changes. Only
    // the grid levels in `levels` when it isn't empty.
    void redrawFloors(const std::set<std::int32_t>& levels = {});
    // Draws the storeys' grids again after walls or columns changed what holds floors up.
    void supportChanged();
    // The columns standing on the lot now, by grid level and tile.
    std::vector<ts2::sim::FloorSupport::ColumnTile> liveColumns();
    // Tells the pieces of the object in the hand, which hold no floor up.
    app::HeldTest heldPieces();
    // Carrying a column opens the storey over it, and the pirate ship the two its upper parts stand on.
    void openStoreysOverColumn();
    // In Build mode, draws the grids again when a column was placed, moved or taken away.
    void checkColumns();
    std::vector<ts2::sim::FloorSupport::ColumnTile> supportColumns_;  // the columns the grids were drawn for
    // Build mode's floor tool (game_floors.cpp): the quarters under the mouse, or those a drag from
    // where the button went down covers, shown laid (or taken up with Ctrl) with their price and size
    // until the button comes up, which pays for them.
    void updateFloorTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray);
    void floorButton(bool down);
    // Keeps the floor plan shown, the last of floorsLaid_, paying `cost` (negative gives money back),
    // with `sound` (none when null) and the buy or sell sound.
    void keepFloorPlan(std::int32_t cost, const char* sound);
    void stopFloorTool();
    // Takes back what the Build tools only planned.
    void stopPlans();
    // Shows `plan` laid in place of the last plan shown, which goes back to what it covered.
    void showFloorPlan(const std::vector<ts2::content::FloorQuarter>& plan);
    // Undo takes out the floors laid with `id` (`in` false) and redo lays them again.
    void toggleFloors(std::uint32_t id, bool in);
    std::optional<std::array<float, 2>> floorMouse_;  // the mouse in the window, while it is over the lot
    std::optional<app::FloorSpot> floorHover_, floorStart_;
    std::vector<ts2::content::FloorQuarter> floorPlan_, floorPlanWas_;  // the plan shown and what it covered
    float floorPlanCost_ = 0;
    bool floorTipShown_ = false;  // the floor tool's refusal shows by the mouse
    std::string floorPlanKey_;  // what the plan shown was worked out for, to work it out again only on a change
    std::optional<ts2::sim::FloorSupport> floorSupport_;  // where floors may go, for the stroke being planned
    // Where floors may go, for the storeys' grids drawn while the tool is used. Kept until floors are laid,
    // taken up again or brought back, or the tool stops, as working it out takes a while.
    std::optional<ts2::sim::FloorSupport> gridSupport_;
    // What stands on each tile, for the floor checks.
    ts2::sim::FloorObjects floorObjects();
    // `objects` and `support` must outlive the rules.
    ts2::sim::FloorRules floorRules(const ts2::sim::FloorObjects& objects, const ts2::sim::FloorSupport* support);
    // The ground storey's floored quarters on tiles whose corners aren't in one plane, as the ground was
    // last drawn under them. Only there does the drawn ground need keeping under the floor.
    std::vector<std::uint64_t> twistedFloors_;
    // The grid levels of the plan shown, drawn again when it changes.
    std::set<std::int32_t> floorPlanLevels_;
    std::vector<std::uint64_t> twistedFloors() const;
    // The quarter tile toggles (Ctrl+F), one for the floor tool and one for the hand, each flipped
    // while its own tool is in use. The floor tool lays one quarter at a time. The hand snaps objects
    // to quarter tiles once the setQuarterTilePlacement cheat is on.
    bool quarterTiles_ = false;
    bool handQuarterTiles_ = false;
    // What each floor stroke laid and what was there, by the id the history holds.
    struct LaidFloors {
        std::vector<ts2::content::FloorQuarter> before, after;
        // The corners the floors laid levelled, as they were and as they became.
        std::vector<ts2::content::CornerHeight> heightsBefore, heightsAfter;
        // The ground the stroke levelled.
        ts2::content::TerrainChanges ground;
    };
    std::vector<LaidFloors> floorsLaid_;
    // Where the mouse ray meets storey `storey` (1 the ground) in route x and y, through the plane of the
    // tile reached, starting from tile centre `near` and tried again a few times, as a storey stands
    // higher over a foundation than past it.
    std::optional<std::array<float, 2>> storeyPoint(int storey, const std::array<float, 3>& ray, std::array<float, 2> near) const;
    // Build mode's wall paint tool (game_paint.cpp): the wall side under the mouse, shown with the chosen
    // covering and its price until the button comes up, which pays.
    // Ctrl puts the wall style's own pattern back, Shift takes the sides round the room that have the
    // side's covering, and a drag adds each side the mouse passes.
    void updatePaintTool(const std::optional<std::array<float, 3>>& ray);
    void paintButton(bool down);
    void stopPaintTool();
    // Undo puts back the coverings painted over with `id` (`in` false) and redo paints them again.
    void togglePaint(std::uint32_t id, bool in);
    // Build mode's stairs tool (game_stairs.cpp): the lot as its planner asks about it, levelling corners
    // through `edit`, the point under the mouse, and a click building a staircase down from there.
    ts2::content::StairWorld stairWorld(ts2::content::TerrainEdit& edit);
    void updateStairsTool(const std::optional<std::array<float, 3>>& ray);
    void stairsButton(bool down);
    std::optional<std::array<float, 2>> stairsMouse_;  // the mouse in the window, while it is over the lot
    std::optional<ts2::content::StairPoint> stairsHover_, stairsPress_;
    bool stairsHeld_ = false;
    bool stairsLevelled_ = false;  // a staircase moved ground corners, which the save writes
    std::optional<ts2::content::StairProduct> stairProduct();
    void previewStairs(const ts2::content::StairPoint& point);
    void hideStairsPreview();
    bool stairsMouseMoved_ = false;  // the mouse moved, or the tool was picked, since the last frame
    std::chrono::steady_clock::time_point stairsMovedAt_;
    bool stairsPreviewDue_ = false;
    std::optional<ts2::content::StairTile> stairsEndTile_;  // the last preview's, for its sound
    app::CostLabels stairsLabels_;
    // Build mode's platform tool (game_platform_tool.cpp), which draws foundations and decks: the tile
    // corner under the mouse, a press starting a box there, the box the drag makes with its price, and
    // the box built on release. With Ctrl held at the press the box takes platforms out instead.
    void updatePlatformTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray);
    void platformButton(bool down);
    void stopPlatformTool();
    void showPlatformMarker(const std::string& name);
    // The round pool corner tool (game_round_corner_tool.cpp), which is the platform tool's with its product
    // picked: the marker at the tile corner under the mouse, whose turn a drag or the turn keys pick, and
    // the corner built or with Ctrl taken out on release.
    [[nodiscard]] bool roundCornerPicked() const;
    void turnRoundCorner(int quarters);
    void aimRoundCorner(const std::array<float, 2>& at, int level);
    void showRoundCorner();
    void roundCornerButton(bool down);
    // Why it can't be built on `level` (0 the ground storey), and the height its rim would be at.
    std::optional<ts2::content::TerrainRefusal> roundCornerRefusal(const ts2::content::CurvedPoolCorner& corner, int level, float& rim);
    // What keeps one of its tiles from being taken out (see poolTileRefusal).
    std::optional<int> roundCornerStays(const ts2::content::CurvedPoolCorner& corner);
    // Works out whether the box from the press to the corner under the mouse can go, and its price.
    void planPlatform();
    std::optional<std::array<float, 2>> platformMouse_;  // the mouse in the window, while it is over the lot
    struct PlatformCorner {
        std::int32_t x = 0, y = 0;  // in the lot's object axes
        int level = 0;              // 0 the ground storey
        bool operator==(const PlatformCorner&) const = default;
    };
    std::optional<PlatformCorner> platformCorner_, platformStart_;
    int roundCornerTurn_ = 2;  // the direction of the next round corner, see CurvedPoolCorner
    std::optional<std::array<float, 2>> roundCornerMouse_;  // where the mouse last turned it
    bool roundCornerDragged_ = false;
    struct RoundCornerShown {
        PlatformCorner corner;
        int turn = 0;
        bool demolish = false;
        bool operator==(const RoundCornerShown&) const = default;
    };
    std::optional<RoundCornerShown> roundCornerShown_;
    bool platformDemolish_ = false;  // the tool's mode, which only changes while no drag is under way
    float platformTarget_ = 0;  // the height the box's top is levelled to
    std::optional<PlatformCorner> platformPlanned_;  // the corner the plan shown was made for
    std::optional<app::PlatformArea> platformArea_;  // what the plan shown covers, none when it has no area
    bool platformPlaceable_ = false;
    std::int32_t platformCost_ = 0;
    std::string platformSize_;  // the drag's size, as "2 x 3"
    bool platformTipShown_ = false;
    std::shared_ptr<ts2::scene::PlayingEffect> platformMarker_;
    std::string platformMarkerName_;
    app::CostLabels platformLabels_;
    // Build mode's garden plot tool (game_garden_plots.cpp): the tile corner under the mouse, a press
    // starting a rectangle there, and plots bought for its tiles, or taken away with Ctrl, on release.
    static constexpr std::uint32_t kGardenPlotGuid = 0xD216BAAE;
    void updatePlotTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray);
    void plotButton(bool down);
    void stopPlotTool();
    void endPlotDrag();
    void showPlotMarker(const std::string& name);
    std::array<float, 3> plotScenePoint(const PlatformCorner& corner) const;
    // Works out which plots the rectangle from the press to the corner under the mouse adds or takes
    // away, and the price.
    void planPlots();
    void planNewPlots(const std::set<std::array<std::int32_t, 2>>& planted, const std::array<std::int32_t, 2>& low,
                      const std::array<std::int32_t, 2>& high, int storey);
    // Puts back the plots hidden while a Ctrl drag covers them.
    void showHiddenPlots();
    std::optional<std::array<float, 2>> plotMouse_;  // the mouse in the window, while it is over the lot
    std::optional<PlatformCorner> plotCorner_, plotStart_;
    std::optional<PlatformCorner> plotPlanned_;  // the corner the plan was made for
    bool plotRemove_ = false;                    // the tool's mode, which a drag keeps
    bool plotPlaceable_ = false;
    std::int32_t plotCost_ = 0;
    std::vector<LotLife::HandSpot> plotSpots_;  // where the plan puts new plots
    std::vector<std::uint32_t> plotsHidden_;
    bool plotTipShown_ = false;
    std::shared_ptr<ts2::scene::PlayingEffect> plotMarker_;
    std::string plotMarkerName_;
    app::CostLabels plotLabels_;
    // Build mode's awning tool (game_awning_tool.cpp): the tile corner under the mouse, a press starting a
    // rectangle there whose awnings are shown as the drag goes, and the release that keeps them. With Ctrl
    // held at the press it takes awnings away.
    struct AwningsBuilt {
        std::vector<ts2::content::AwningChange> tiles;
        ts2::content::TerrainChanges ground;
    };
    void updateAwningTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray);
    void awningButton(bool down);
    void stopAwningTool();
    void showAwningMarker(const std::string& name);
    void hideAwningTip();
    // Shows the plan from the press to the corner under the mouse in place of the last one.
    void planAwnings();
    // Puts the plan for the tiles from `low` up to `high` (in the floor grid's axes) on the lot, with its
    // price. False when it may not go there. The ground levelled so far is then left to be taken back.
    bool layAwningPlan(const std::array<std::int32_t, 2>& low, std::array<std::int32_t, 2> high, int storey);
    bool levelForAwnings(ts2::content::TerrainEdit& terrain, const std::array<std::int32_t, 2>& low, const std::array<std::int32_t, 2>& high, int storey);
    bool awningPostsFree(const std::vector<ts2::content::AwningChange>& changes, const ts2::content::TerrainEdit& terrain);
    std::int32_t awningsCost(const std::vector<ts2::content::AwningChange>& changes);
    void takeBackAwningPlan();
    // Ends the drag, with its plan built and paid for or taken back.
    void endAwningDrag(bool keep);
    void keepAwnings(AwningsBuilt built, std::int32_t cost);
    void showAwningRefusal(int code, const PlatformCorner& at);
    // Undo takes back the awnings built or taken away with `id` (`in` false) and redo does it again.
    void toggleAwnings(std::uint32_t id, bool in);
    // The sledgehammer on the awning over a point of grid level `level`.
    void smashAwning(std::int32_t level, const std::array<float, 2>& at);
    // The awnings.txt id of the awning the pick hit at `point`, none over anything else.
    std::optional<std::int32_t> awningAt(const ts2::scene::Picker::Hit& hit, const std::array<float, 3>& point);
    // The lot's awning grid, made when it has none. Null when the lot has no floors either.
    ts2::array3d::Array3D* awningGrid();
    ts2::content::AwningEdit awningEdit(ts2::array3d::Array3D& grid);
    // Gives the lot's awnings the shapes its walls ask for now. With `planning`, for walls being planned,
    // false when they leave one without a shape that had one before.
    bool awningsStillFit(bool planning);
    // Notes the awnings without a shape before the first plan of walls.
    void noteAwnings();
    std::optional<std::set<ts2::content::AwningTileKey>> awningMisfits_;
    std::vector<AwningsBuilt> awningsBuilt_;  // by the id the undo history keeps
    AwningsBuilt awningPlan_;
    std::optional<std::array<float, 2>> awningMouse_;  // the mouse in the window, while it is over the lot
    std::optional<PlatformCorner> awningCorner_, awningStart_;
    std::optional<PlatformCorner> awningPlanned_;  // the corner the plan was made for
    bool awningRemove_ = false;                    // the tool's mode, which a drag keeps
    bool awningPlaceable_ = false, awningTipShown_ = false;
    std::int32_t awningCost_ = 0;
    std::string awningSize_;
    std::shared_ptr<ts2::scene::PlayingEffect> awningMarker_;
    std::string awningMarkerName_;
    app::CostLabels awningLabels_;
    // Build mode's Roof tool (game_roof_tool.cpp): a press starts a roof at the corner under the mouse,
    // the drag shows it with its price, and the release builds it with the attic walls its open ends
    // need. With Ctrl held at the press the release takes down the roof under the mouse.
    struct RoofChange {
        struct Wall {
            PlacedWall wall;
            bool added = false;
        };
        std::vector<ts2::roofs::Roof> before, after;  // all the lot's roofs
        std::vector<Wall> walls;                      // attic walls put up and taken out, in order
        std::vector<ts2::content::FloorQuarter> floorsBefore, floorsAfter;
        // Objects hung on the walls taken out, with what each sold for.
        std::vector<std::pair<std::uint32_t, std::int32_t>> sold;
        // The lot's roof pattern before and after, when the change is one of pattern.
        std::optional<std::pair<std::uint32_t, std::uint32_t>> pattern;
    };
    std::vector<RoofChange> roofsBuilt_;  // by the id the undo history keeps
    void updateRoofTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray);
    void roofButton(bool down);
    void stopRoofTool();
    // The dormers (see scene::dormerRoof): the one picked follows the mouse, turned by quarters.
    [[nodiscard]] bool dormerPicked() const;
    void updateDormer(const app::LotUi::RoofChoice& choice);
    void hideDormer();
    void turnDormer(int quarters);
    void dormerButton(bool down, const app::LotUi::RoofChoice& choice);
    void placeDormer(const PlatformCorner& corner, const app::LotUi::RoofChoice& choice);
    // Walls up with the roofs while a tool that needs them is in use, then the player's own view again.
    void updateToolView();
    void endRoofDrag();
    void showRoofMarker(const std::string& name);
    void showRoofError(int code, const std::array<float, 3>& at);
    std::array<float, 3> roofScenePoint(const PlatformCorner& corner) const;
    // The wall checks, with what holds up each tile. Nothing is levelled, so `unused` stays empty.
    ts2::content::TerrainEdit roofTerrain(ts2::content::TerrainChanges& unused);
    // Works out the roof from the press to the corner under the mouse and its price. False when it
    // can't go, after saying why. On `release` it is also tested against the objects under it.
    bool planRoof(bool release);
    bool roofClearsObjects(const ts2::scene::LotRoof& roof, const ts2::scene::RoofHeights& roofs, const ts2::content::TerrainEdit& edit);
    // `change` holds what was built for the roof before it.
    void buildRoof(ts2::roofs::Roof roof, std::int32_t cost, RoofChange change);
    // Lays the floor on top of a mansard roof.
    std::string flatTopPattern() const;
    void layFlatTop(const ts2::scene::RoofGrid& roof, RoofChange& change);
    // Where the mouse meets a roof, in the wall graph's axes with the height, and that roof's storey.
    std::optional<std::array<float, 3>> roofPointAtMouse(int& level) const;
    // The roof of `roofs` under the mouse, with the point it is at there, or null.
    const ts2::scene::LotRoof* roofAtMouse(const ts2::scene::RoofHeights& roofs, std::array<float, 3>& point) const;
    void demolishRoofAtMouse();
    // The roof pattern tool: puts a pattern on every roof of the lot, and on those still to come.
    void setRoofPattern(std::uint32_t pattern);
    std::uint32_t roofPattern_ = 0;
    // The roof angle tool: a click gives the roof under the mouse the angle its slider shows.
    void updateRoofAngleTool(const std::optional<std::array<float, 3>>& ray);
    void roofAngleButton(bool down);
    bool roofAnglePressed_ = false;
    void closeRoofEnds(const std::vector<ts2::content::WallSegment>& ends, RoofChange& change);
    // Takes roofs out of the lot with their attic walls, and adds what they give back to `refund`. When a
    // wall can't go, all of them stay and the placement error is returned.
    std::optional<int> takeOutRoofs(const ts2::scene::RoofHeights& roofs, const std::vector<std::uint32_t>& ids, RoofChange& change, std::int32_t& refund);
    // Auto Roof: covers the lot's open storeys with roofs or floors (a scene::AutoRoof number), first
    // taking out the roofs there unless `keep`. 0 only takes them out.
    void buildAutoRoof(std::uint32_t kind, bool keep);
    void clearRoofs(RoofChange& change, std::int32_t& refund);
    std::int64_t roofStorey(std::uint32_t kind, std::int32_t level, RoofChange& change);
    // Lays floor over the open tiles of a storey and returns its price.
    float floorStorey(std::int32_t level, RoofChange& change);
    void putRoofChange(const RoofChange& change, bool in);
    void takeOutAtticWall(const ts2::content::WallSegment& edge, RoofChange& change);
    void keepRoofChange(RoofChange change, std::int32_t cost);
    // Undo puts the roofs back as they were (`in` false) and redo changes them again.
    void toggleRoofs(std::uint32_t id, bool in);
    void roofsChanged();
    void startRoofBuilder();
    void redrawLotRoofs();
    void showRoofPreview(const std::optional<ts2::roofs::Roof>& roof);
    std::unique_ptr<ts2::scene::SceneBuilder> roofBuilder_;
    std::optional<std::array<float, 2>> roofMouse_;  // the mouse in the window, while it is over the lot
    std::array<float, 3> roofRay_{};                 // the way it points
    std::optional<PlatformCorner> roofCorner_, roofStart_, roofPlanned_;
    struct DormerShown {
        PlatformCorner corner;
        int turn = 0;
        std::uint32_t style = 0;
        bool operator==(const DormerShown&) const = default;
    };
    std::optional<DormerShown> dormerShown_;
    int dormerTurn_ = 0;                    // in quarters
    std::array<float, 2> dormerPress_{};    // where the button went down in the window
    bool dormerTurned_ = false;             // since the button went down
    bool roofDemolish_ = false, roofPlaceable_ = false, roofTipShown_ = false, roofPreviewShown_ = false;
    std::optional<ts2::roofs::Roof> roofPlan_;
    std::int32_t roofCost_ = 0;
    // The wall mode the tool in use asked for, and the one to go back to.
    struct ToolView {
        int mode = 0, before = 0;
    };
    std::optional<ToolView> toolView_;
    std::shared_ptr<ts2::scene::PlayingEffect> roofMarker_;
    std::string roofMarkerName_;
    app::CostLabels roofLabels_;
    // Build mode's level terrain tool (game_level_tool.cpp): the tile under the mouse lit, a press
    // starting a box there with its anchor corner, the box the drag makes lit tile by tile with its
    // price, and the box levelled to the anchor's height on release.
    void updateLevelTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray);
    void levelButton(bool down);
    void stopLevelTool();
    ts2::content::TerrainEdit levelEdit(ts2::content::TerrainChanges& changes);
    ts2::content::TerrainCorner levelCorner(std::int32_t x, std::int32_t y, int level) const;
    // Lights the tiles from `from` to `to`, with `checked` red where a corner can't go to the target.
    void lightLevelTiles(const PlatformCorner& from, const PlatformCorner& to, bool checked);
    void placeLevelAnchor(const std::array<float, 2>& at);
    std::int32_t levelCost(const PlatformCorner& from, const PlatformCorner& to);
    void applyLevel(const PlatformCorner& from, const PlatformCorner& to, std::int32_t cost);
    // Pays for corners the tools moved and keeps them as one undo step.
    void keepLevelled(ts2::content::TerrainChanges changes, std::int32_t cost);
    // Terrain's Flatten Lot button asks first, and yes puts the whole lot at street level as one step.
    void askFlattenLot();
    void answerFlattenLot(bool yes);
    std::string cantAffordText();
    app::DialogBox flattenAsk_;
    app::DialogBox deleteHoodAsk_;
    std::filesystem::path placeToDelete_;  // empty when the question is about a whole neighborhood
    // Undo puts the levelled corners back (`in` false) and redo levels them again.
    void toggleLevelled(std::uint32_t id, bool in);
    void terrainLevelled();
    std::optional<std::array<float, 2>> levelScreenMouse_;  // the mouse in the window, while it is over the lot
    std::optional<std::array<float, 2>> levelMouse_;        // the mouse in route x and y
    // Tiles in the lot's object axes, on a storey (0 the ground): under the mouse, where the drag
    // started and the box's far end.
    std::optional<PlatformCorner> levelHover_, levelStart_, levelEnd_;
    float levelTarget_ = 0;  // the anchor corner's height, which the box levels to
    std::int32_t levelCost_ = 0;
    std::string levelSize_;
    std::shared_ptr<ts2::scene::PlayingEffect> levelAnchor_, levelMarker_;
    app::CostLabels levelLabels_;
    // Each stroke's corners or paints, by the id the history holds.
    struct TerrainStroke {
        ts2::content::TerrainChanges corners;
        ts2::content::PaintChanges paints;
    };
    std::vector<TerrainStroke> levelled_;
    // Build mode's sculpt brush tool (game_sculpt_tool.cpp): Elevation's raise, lower and smooth brushes
    // and the water tool.
    // While the button is held the brush works on the ground round the mouse every tenth of a second,
    // and the stroke is paid and kept in the history on release. Shift swaps raise and lower.
    void updateSculptTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray);
    void sculptButton(bool down);
    void stopSculptTool();
    void sculptDab();
    // Shows placement error `code` at a point in the terrain grid's x and y.
    void sculptTip(int code, const std::array<float, 2>& at);
    void showTerrainTip(int code, const std::array<float, 2>& at, int storey);
    // A point of the scene in the terrain grid's x and y.
    std::array<float, 2> terrainPoint(const std::array<float, 3>& point) const;
    std::optional<std::array<float, 2>> sculptScreenMouse_;  // the mouse in the window, while it is over the lot
    std::optional<std::array<float, 2>> sculptPoint_;        // the mouse in the terrain grid's x and y
    int sculptStorey_ = 1;
    bool sculptPicked_ = false;   // a tool was just picked in Elevation, which sets the brush size back to small
    bool sculptHeld_ = false;
    bool sculptNothing_ = false;  // the last dab changed nothing
    bool sculptTipShown_ = false;
    int sculptSize_ = 0;          // small, medium or large
    std::optional<ts2::content::BuildScripts::SculptBrush> sculptBrush_;  // the brush at work, after the Shift swap
    std::uint64_t sculptNextDab_ = 0;
    double sculptUnits_ = 0;  // the world units the stroke has moved corners by, or the corners the water tool dug
    std::int32_t sculptCost_ = 0;
    ts2::content::TerrainChanges sculptChanges_;
    std::map<std::uint32_t, std::optional<ts2::content::BrushImage>> sculptProfiles_;  // by IMG instance, once read
    std::shared_ptr<ts2::scene::PlayingEffect> sculptMarker_;
    std::string sculptMarkerName_;
    std::uint32_t sculptSound_ = 0;
    // Build mode's terrain paint tool (game_ground_paint_tool.cpp). While the button is held the paint
    // chosen in Terrain's Grass goes on the ground round the mouse, or with Ctrl every paint there but
    // the cliff wears off. The stroke is paid and kept in the history on release.
    void updateGroundPaintTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray);
    void groundPaintButton(bool down);
    void askCustomDelete();
    bool customDeleteMouse(int x, int y);
    bool customDeleteKeys(const ts2::platform::Event& e);
    void customDeleteAnswered(bool coloursChanged);
    // A custom decoration of the neighborhood can always be deleted.
    void askDecorationDelete();
    void answerDecorationDelete(bool yes);
    void groundPaintDab();
    void stopGroundPaintTool();
    // Draws the changed paints and updates the sounds of steps on them.
    void groundPainted();
    struct GroundPaintTool {
        std::optional<std::array<float, 2>> mouse;  // in the window, while it is over the lot
        std::optional<std::array<float, 2>> point;  // in the terrain grid's x and y
        int storey = 1;
        bool picked = false;  // a paint was just picked, which sets the brush size back to small
        bool held = false;
        bool tipShown = false;
        int size = 0;  // small, medium or large
        std::uint64_t nextDab = 0;
        double units = 0;  // the paint points the stroke has worked on
        std::int32_t cost = 0;
        ts2::content::PaintChanges changes;
        std::optional<ts2::content::BrushImage> brush;
        std::shared_ptr<ts2::scene::PlayingEffect> marker;
        std::string markerName;
        std::uint32_t sound = 0;
    };
    GroundPaintTool groundPaint_;
    // The staircases built, for undo: their pieces and the ground corners they levelled.
    struct BuiltStairs {
        std::vector<std::uint32_t> pieces;
        ts2::content::TerrainChanges levelled;
        bool removed = false;  // the change took the staircase away
        std::int32_t number = -1;  // its number and entry in the lot's staircase list, which undo puts back or takes away
        std::vector<std::int16_t> listed;
    };
    // The staircase-list record of the staircase number `number`, or an empty one when it has none.
    BuiltStairs listedStairs(std::int32_t number);
    // Takes away the whole staircase `object` is a piece of and gives back what its steps are worth. When one
    // piece can't be deleted, all of it stays, and only the sledgehammer says why. False when `object` isn't a
    // stair piece.
    bool deleteStaircase(std::uint32_t object, bool stairsTool);
    // Why the staircase can't be deleted. Of several refusals the one with the lowest code is told. `pieces` are
    // tested when the staircase has no entry in the list.
    std::optional<app::LotLife::HandRefusal> staircaseRefusal(std::int32_t number, const std::vector<std::uint32_t>& pieces);
    void sayStaircaseStays(const app::LotLife::HandRefusal& refusal);
    std::optional<std::int32_t> stairsPressedNumber_;  // the staircase a Ctrl press of the stairs tool was on
    std::uint32_t stairsPressedObject_ = 0;
    std::optional<std::array<float, 3>> stairsRay_;  // the mouse's last ray over the lot
    std::vector<BuiltStairs> stairsBuilt_;
    void toggleStairs(std::uint32_t id, bool in);
    std::vector<std::uint32_t> staircasePieces(std::int32_t number);
    // Gives the change's id in stairsBuilt_.
    std::uint32_t takeStaircase(std::int32_t number, const std::vector<std::uint32_t>& pieces);

    // Build mode's stair railing tool (game_railing_tool.cpp).
    struct RailingChange {
        std::int16_t piece = 0;
        std::int16_t before = 0, after = 0;  // model types (see sim/stair_railing.hpp)
    };
    void updateRailingTool(const std::optional<std::array<float, 3>>& ray);
    void railingButton(bool down);
    void stopRailingTool();
    void planRailings();
    void dropRailingPlan();
    std::int32_t railingPlanCost() const;
    void toggleRailings(std::uint32_t id, bool in);
    std::optional<std::array<float, 2>> railingMouse_;
    std::optional<std::array<float, 3>> railingRay_;
    bool railingHeld_ = false;
    bool railingDue_ = false;
    bool railingRemoves_ = false;
    int railingKeys_ = 0;
    std::vector<RailingChange> railingPlan_;
    std::string railingPlanKey_;
    std::vector<std::vector<RailingChange>> railingsDone_;
    app::CostLabels railingLabels_;

    // The pirate ship's decks and stairs (game_ship_decks.cpp).
    struct ShipDeckStep {
        enum class Kind { Floors, Stairs, Surface } kind = Kind::Floors;
        std::uint32_t id = 0;
        // A tile of the surface grid (level, x, y) and the quarters undo or redo puts back.
        std::array<std::int32_t, 3> tile{};
        std::array<std::uint8_t, 4> surface{};
    };
    bool isShip(std::uint32_t object) const;
    std::vector<std::vector<ShipDeckStep>> shipDecks_;
    std::optional<std::uint32_t> changeShipDecks(std::uint32_t object, bool stands);
    void toggleShipDecks(std::uint32_t id, bool in);
    void layShipDecks(std::uint32_t object, std::vector<ShipDeckStep>& steps);
    void clearShipDecks(std::uint32_t object, std::vector<ShipDeckStep>& steps);
    void buildShipStairs(std::uint32_t object, std::uint32_t top, std::uint32_t bottom, bool toTileEdge, std::vector<ShipDeckStep>& steps);
    void takeShipStairs(std::uint32_t object, std::uint32_t top, std::vector<ShipDeckStep>& steps);
    struct PaintedSide {
        ts2::content::WallSegment side;  // the painted side is the one leftQuarter names
        std::string before, after;
        bool stage = false;  // a platform's side
    };
    void paintSide(const PaintedSide& side, const std::string& pattern);
    std::optional<std::string> sidePatternOf(const ts2::sim::WallPiece& side) const;
    // Paints one side for the plan, as the game's plan takes it. False when it can't be painted or has
    // the pattern already.
    bool planPaint(const ts2::sim::WallPiece& side, const std::string& pattern);
    // The wall side whose face the mouse ray meets first, turned so the face is on its right. None on a
    // wall's top or off the walls.
    std::optional<ts2::sim::WallPiece> wallFaceAt(const std::array<float, 3>& ray);
    struct WallSide {
        ts2::sim::WallPiece piece;  // turned so the side is on its right
        std::string pattern;
    };
    // The wall side a hit is on. A platform's side has the type 301, but a wall or fence on its edge,
    // other than a half wall, is named in its place.
    std::optional<WallSide> wallSideOf(const ts2::scene::Picker::Hit& hit, const std::array<float, 3>& point) const;
    std::optional<std::array<float, 2>> paintMouse_;  // the mouse in the window, while it is over the lot
    std::optional<ts2::sim::WallPiece> paintHover_;
    bool paintHeld_ = false;
    std::vector<PaintedSide> paintPlan_;  // shown painted on the walls
    std::int32_t paintPlanCost_ = 0;
    std::string paintPlanKey_;  // what the plan shown was worked out for
    std::string paintPlanMode_;  // the Ctrl and Shift state and covering it was worked out with
    std::string paintSoundSide_;
    // Made when first needed after the walls change.
    struct PaintOutlines {
        ts2::sim::WallOutline walls, platforms;
    };
    std::optional<PaintOutlines> paintOutline_;
    std::vector<std::vector<PaintedSide>> paintsDone_;  // by the id the history holds
    // After the hand moved, put down, bought, sold or moved back objects: each door and window whose cuts
    // aren't where it stands cuts the wall faces where it stands now instead (none while a sale puts it
    // aside or while the hand holds it where it can't go), and the walls are drawn again.
    void recutWalls();
    std::optional<std::map<std::string, std::vector<ts2::scene::WallMask>>> wallMasks_;  // see recutWalls, by model
    std::set<std::string> noNamedMasks_;  // models with no wall mask found by name either
    bool recutPending_ = false;  // recutWalls once the lot's scene shows the hand's change
    bool carriedLastFrame_ = false;  // the hand held something last frame
    // The wall faces each door and window cut at the last recutWalls, by object id: its instance,
    // model (lower case) and the walls it cut.
    struct Cuts {
        std::size_t instance = 0;
        std::string model;
        std::vector<int> walls;
    };
    std::map<std::uint32_t, Cuts> cutsOf_;
    // The doorways of the doors and gates standing in the simulation, where fences leave out their
    // rails, none before the walls were first cut.
    std::optional<std::vector<ts2::scene::Doorway>> liveDoorways_;
    app::CostLabels wallLabels_;
    std::array<int, 2> lotMouseUi_{};  // where the mouse last was over the lot, in UI pixels
    // Buy mode's drag turn: where the button went down while the hand held an object, the cursor of
    // the quarter dragged toward, and the floor point the held object was last moved to.
    std::optional<std::array<float, 2>> buyDragFrom_;
    std::optional<std::uint32_t> buyDragCursor_;
    std::array<float, 3> buyFloor_{};
    // The press lifted the held object and hasn't turned it yet: letting go then keeps holding it.
    bool buyDragLifted_ = false;
    // Where the hand grabbed what it lifted, from the held object's origin in the scene, and how far
    // on screen that origin is from the grabbed point, so the grabbed point stays under the mouse. A
    // catalog item has none.
    std::optional<std::array<float, 3>> buyGrab_;
    std::array<float, 2> buyGrabScreen_{};
    void dragTurnHand(float x, float y);
    std::uint32_t buyHovered_ = 0;  // the object under Buy mode's hand that it could lift
    app::LotUi::Tool buyTool_ = app::LotUi::Tool::Hand;  // Buy mode's tool in use
    std::uint32_t designPressed_ = 0;  // the object the Design tool's press was on
    std::uint32_t designObject_ = 0;   // the object the Design tool's dialog is for
    static constexpr std::int32_t kDesignCost = 15;
    std::uint32_t hovered_ = 0;
    bool hoveredSim_ = false;  // the game never highlights a Sim
    std::array<float, 3> hoveredPoint_{};  // where the mouse's ray hit it, in the scene
    std::optional<std::array<float, 2>> hoverAt_;  // where the mouse moved to since the last frame
    // The tip over something in the world: the object the mouse last came to (with a tip or not), where the
    // ray hit it in the scene and when its tip showed (ns).
    std::uint32_t spotTipObject_ = 0;
    std::array<float, 3> spotTipPoint_{};
    std::optional<std::uint64_t> spotTipShown_;
    // The balloon over a spot of the lot (Screen::setWorldTip): the scene point it points at and when
    // it showed (ns).
    std::array<float, 3> worldTipPoint_{};
    std::optional<std::uint64_t> worldTipShown_;
    std::string eyedropTip_;  // the name the eyedropper's tip shows, empty while it shows none
    void showWorldTip(const std::string& text, const std::array<float, 3>& point);
    void refusedHand(const app::BuyHand::Paid& paid);
    void hideWorldTip();
    // The balloon hides 3 s after it showed and points at its spot as the camera moves.
    void moveWorldTip(std::uint64_t now);
    // The live-mode panels over the lot. The options menu pauses the game while it's open.
    app::LotUi lotUi_;
    // The pie menu of the object clicked. The object stays highlighted while it is open.
    app::PieMenuUi pieMenu_;
    std::uint32_t pieObject_ = 0;
    bool pausedBeforeOptions_ = false, pausedBeforeRewards_ = false;
    float downX_ = 0, downY_ = 0;
    std::optional<std::array<float, 2>> dragFrom_;  // where a camera drag (right button) started
    bool dragMoved_ = false;          // it went past the 8 pixels, so its release is no click
    int pressMark_ = -1;              // the square at that point
    // A middle-button turn of the camera: where it started in the window, and the picture there.
    std::optional<std::array<float, 2>> turnFrom_;
    int turnMark_ = -1;
    // The cursors for what the mouse was last over, on the lot and on the neighborhood.
    std::uint32_t liveCursor_ = app::Cursors::kArrow;
    std::uint32_t hoodCursor_ = app::Cursors::kArrow;
    // A lot clicked once on the neighborhood: its card opens unless a second click comes in time.
    std::uint32_t clickedLot_ = 0;
    std::uint64_t clickedAt_ = 0;
    app::Orbit orbit_;
    // The game's Camera Rotation option set to Sims 1 Style, which turns the middle-button drag and
    // comma and period the other way.
    bool sims1Turn_ = false;
    app::CameraHeight cameraHeight_;
    // The free camera while it is on (Tab), and its settings.
    std::optional<app::FreeCamera> freeCam_;
    std::optional<CutsceneView> cutsceneView_;
    app::PictureWindow pictureWindow_;
    std::optional<Picture> picture_;
    // The fade showing, which goes on after its scene, with how far it is and the drawn clock it last saw.
    std::optional<ts2::effects::CrossFade> crossFade_;
    double crossFadeSeconds_ = 0, crossFadeClock_ = 0;
    std::optional<ts2::render::Camera> cutsceneCamera_;
    std::shared_ptr<ts2::scene::PlayingEffect> hoodFlight_;
    std::optional<ts2::render::Camera> hoodFlightCamera_;
    std::optional<ts2::platform::MouseButton> flightClick_;
    bool pointerInside_ = false;
    bool hoodViewHeld_ = false;
    bool hoodFromLot_ = false;
    std::optional<ts2::render::FilmEffects> cutsceneFilm_;
    std::map<std::string, std::shared_ptr<const ts2::tga::Pixels>> cutscenePictures_;
    double filmSeconds_ = 0;
    std::uint64_t filmClockNs_ = 0;
    std::shared_ptr<const ts2::scene::Rig> cutsceneRig_;
    std::map<std::string, std::shared_ptr<const ts2::cinematic::Scene>> cutsceneScenes_;  // null: none of that name
    std::optional<ts2::camera::Config> freeRig_;
    // The neighborhood's free camera settings, and its own camera while the free camera is on.
    std::optional<ts2::camera::Config> hoodFreeRig_;
    std::optional<app::Orbit> hoodOrbitBefore_;
    std::optional<std::array<float, 2>> freeMouse_;  // where the pointer moved to since the last frame
    ts2::scene::Transform lotPlace_;  // where the lot shown stands in its neighborhood
    // The saved view the lot camera started from, and the target and yaw it became in the
    // neighborhood. While the camera is still there a save writes the view's own values, which the
    // move into the neighborhood and back would round.
    struct LoadedView {
        ts2::savedcamera::ViewState saved;
        app::Vec3 target{};
        float yaw = 0;
    };
    std::optional<LoadedView> loadedView_;
    app::NeighborhoodUi hoodUi_;
    app::Cursors cursors_{install_, data_};
    std::string openName_;
    std::filesystem::path openFolder_;
    // The open neighborhood's own package: the main neighborhood's, or a college's in its folder.
    std::filesystem::path openPackage_;
    std::filesystem::path lotFile_;  // the package of the lot being played
    bool lotSaved_ = false;  // the lot has been saved once for --save-lot
    std::size_t chosen_ = 0;
    // A neighborhood tile clicked once, waiting for a second click, and when.
    std::optional<std::size_t> clickedTile_;
    std::uint64_t tileClickedAt_ = 0;

    // Textures added or changed go to the GPU when a sprite draws them, and the others a few a
    // frame: panels load many pictures they keep hidden, and making a GPU texture for each at
    // once took a third of a second.
    std::vector<ts2::scene::Image> staged_;
    std::size_t pixelsKeptFrom_ = 0;  // the first lot image that may still keep pixels already on the GPU
    std::set<int> unsent_;
    // When the neighborhood and lot being loaded were asked for, for their load times in the log.
    std::uint64_t hoodLoadStarted_ = 0, lotLoadStarted_ = 0;
    std::uint64_t hoodShownAt_ = 0;  // when the neighborhood was shown, the plumbobs' clock
    std::vector<std::pair<std::size_t, ts2::scene::Transform>> plumbobPlaces_;
    std::vector<ts2::scene::EffectModels::Placed> effectModelPlaces_;
    std::uint32_t enteredLot_ = 0;

    bool running_ = true;
    bool down_ = false;
    app::ClickGate loadingGate_;  // drops clicks while a scene loads (see loadingScene)
    std::uint64_t lastFrame_ = 0;
    std::uint64_t lastSlowFrame_ = 0, lastTimings_ = 0;  // 0: no slow frame yet
    // The slow steps of showing a lot (the lot, its simulation, the household's portraits) take a
    // frame each, so no frame waits for two. A picture being taken waits for all.
    bool stepTaken_ = false;
    bool windowShown_ = false;  // the window, made hidden, is shown after the first frame
    bool wasInFront_ = false;
    app::WindowSizeKeeper windowSize_;
    std::uint64_t resizeDrawn_ = 0;
    bool polling_ = false;
    bool largePanels_ = false;
    // A picture's clicks are made once, then the lot plays on for --run seconds.
    bool uiClicked_ = false;
    std::size_t timedClicksDone_ = 0;  // how many of MenuOptions::timedClicks were made
    std::size_t timedMouseDone_ = 0;   // the same for MenuOptions::timedMouse
    bool scriptedMouse_ = false;       // the event being handled is one of those
    bool groundClicked_ = false;
    bool menuChoiceMade_ = false;  // the --choose menu choice is made
    bool lotHovered_ = false;
    std::uint8_t mouseHeld_ = 0;  // one bit for each MouseButton held
    std::optional<int> rightClicked_;  // the button this event right-clicked
    std::uint64_t padTime_ = 0;  // when updateGamepad last ran
    std::array<float, 2> padPointerRest_{0, 0};  // the part of a pixel the pointer still has to move
    bool padClicking_ = false;  // the controller holds the left mouse button
    std::optional<ts2::ui::Accelerators::Binding> padCommand_;  // what the controller's button does, while it is handled
    std::optional<std::uint64_t> runStarted_;
};

} // namespace app
