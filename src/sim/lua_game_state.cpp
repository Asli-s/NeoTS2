#include "sim/lua_internals.hpp"

namespace ts2::sim::lua_detail {

LuaRuntime& runtime(lua_State* L) {
    lua_pushlightuserdata(L, &kRuntimeKey);
    lua_rawget(L, LUA_REGISTRYINDEX);
    auto* r = static_cast<LuaRuntime*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return *r;
}

namespace {

int installedPacksOrStop(lua_State* L, std::uint32_t& mask) {
    mask = runtime(L).installedPacks;
    if (mask == 0) {
        return stopUnsupported(L, "nGameState.IsEPInstalled without the install");
    }
    return 0;
}

} // namespace

// nMessaging.PostMessage(id, values...): the game builds a message from the id and up to four
// booleans, numbers or one string (a second string is error 0x9B) and posts it to its message server.
// The objects that subscribed to it hear it, and so do the game's own windows, which isn't done here.
int postMessage(lua_State* L) {
    const std::uint32_t message = argUnsigned(L, 1);
    World::MessageValues values{};
    constexpr int kMaxValues = 4;
    bool hasString = false;
    for (int i = 2; i <= std::min(lua_gettop(L), 1 + kMaxValues); ++i) {
        if (lua_type(L, i) != LUA_TSTRING) {
            values[static_cast<std::size_t>(i - 2)] = lua_isboolean(L, i) ? static_cast<std::int16_t>(lua_toboolean(L, i)) : argShort(L, i);
            continue;
        }
        if (hasString) {
            return gameError(L, kErrorScriptCheck, "Trying to set more than one string value in message!");
        }
        hasString = true;
    }
    if (World* world = call(L).world; world != nullptr && !world->postMessage(message, values)) {
        return scriptCheckError(L, "Too many messages.");
    }
    return 0;
}

// nUI.AddActionString(text, param0, param1, param2, param3): offers a line to the pie menu that runs
// the tested interaction with those params. It does nothing outside a check tree that offers lines.
// Returns whether the line was offered, as the game's does.
int addActionString(lua_State* L) {
    const char* text = lua_tostring(L, 1);
    const auto& offer = call(L).offerAction;
    const bool offered = text != nullptr && offer;
    if (offered) {
        offer(text, {argShort(L, 2), argShort(L, 3), argShort(L, 4), argShort(L, 5)});
    }
    lua_pushboolean(L, offered);
    return 1;
}

// nUI.InvalidateSimThumbnail(GUID): a Sim's pictures are made again, as when it turns into a vampire.
// The game returns true when it dropped the ones the neighborhood keeps. The engine keeps none there,
// so it returns false. The trees that call it go on the same way either way.
int invalidateSimThumbnail(lua_State* L) {
    const auto guid = static_cast<std::uint32_t>(argInt(L, 1));
    if (World* world = call(L).world; world != nullptr && guid != 0) {
        world->askNewPicture(guid);
    }
    lua_pushboolean(L, 0);
    return 1;
}

// nMessaging.SubscribeMessage(object id, message id, tree name): the object's tree of that name is
// to run when the message is posted. Subscribing again replaces the name. UnsubscribeMessage does
// the same in the game, so a script that unsubscribes subscribes again.
int subscribeMessage(lua_State* L) {
    const std::int32_t id = argInt(L, 1);
    const auto message = static_cast<std::uint32_t>(argInt(L, 2));
    if (lua_type(L, 3) != LUA_TSTRING) {
        // The original reads the missing name and crashes.
        return scriptCheckError(L, "SubscribeMessage needs a tree name.");
    }
    const std::string_view tree(lua_tostring(L, 3), lua_strlen(L, 3));
    ScriptCall& c = call(L);
    const bool known = id >= 1 && id <= INT16_MAX && c.world != nullptr &&
                       c.world->find(static_cast<std::int16_t>(id)) != nullptr;
    if (!known) {
        return scriptCheckError(L, "Could not find object: %d", static_cast<int>(id));
    }
    if (!c.world->messageSubscriptions().subscribe(message, static_cast<std::int16_t>(id), tree)) {
        return scriptCheckError(L, "Too many message subscriptions.");
    }
    return 0;
}

// nGameState.GetProperty(name): the property's value, nil when it isn't set.
int getProperty(lua_State* L) {
    const char* name = lua_tostring(L, 1);
    auto& properties = runtime(L).properties;
    const auto it = name ? properties.find(name) : properties.end();
    if (it == properties.end()) {
        lua_pushnil(L);
        return 1;
    }
    if (const auto* b = std::get_if<bool>(&it->second)) lua_pushboolean(L, *b);
    else if (const auto* i = std::get_if<std::int32_t>(&it->second)) lua_pushnumber(L, *i);
    else if (const auto* u = std::get_if<std::uint32_t>(&it->second)) lua_pushnumber(L, *u);
    else if (const auto* f = std::get_if<float>(&it->second)) lua_pushnumber(L, *f);
    else lua_pushstring(L, std::get<std::string>(it->second).c_str());
    return 1;
}

// nGameState.SetProperty(name, value): a boolean or string as such. A number keeps the type of the
// property it replaces (float or unsigned), and is otherwise a whole number.
int setProperty(lua_State* L) {
    if (lua_gettop(L) != 2) {
        return gameError(L, kErrorScriptCheck, "Invalid number of parameters to nGameState.SetProperty()!");
    }
    if (!lua_isstring(L, 1) || (lua_type(L, 2) != LUA_TBOOLEAN && lua_type(L, 2) != LUA_TNUMBER &&
                                lua_type(L, 2) != LUA_TSTRING)) {
        return gameError(L, kErrorScriptCheck, "Could not retrieve valid type for value!");
    }
    LuaRuntime::Property value;
    auto& properties = runtime(L).properties;
    const std::string name = lua_tostring(L, 1);
    switch (lua_type(L, 2)) {
    case LUA_TBOOLEAN:
        value = lua_toboolean(L, 2) != 0;
        break;
    case LUA_TSTRING:
        value = std::string(lua_tostring(L, 2));
        break;
    default: {
        const lua_Number n = lua_tonumber(L, 2);
        const auto it = properties.find(name);
        if (it != properties.end() && std::holds_alternative<float>(it->second)) {
            value = singleOf(n);
        } else if (it != properties.end() && std::holds_alternative<std::uint32_t>(it->second)) {
            value = static_cast<std::uint32_t>(wholeNumber(n));
        } else {
            value = static_cast<std::int32_t>(wholeNumber(n));
        }
    }
    }
    properties[name] = std::move(value);
    return 0;
}

// nGameState.IsEPInstalled(n): whether bit n of the installed packs is set.
int isEpInstalled(lua_State* L) {
    std::uint32_t mask = 0;
    installedPacksOrStop(L, mask);
    const std::uint32_t bit = 1u << (argUnsigned(L, 1) & 0x1F);
    lua_pushboolean(L, (mask & bit) == bit);
    return 1;
}

// nGameState.GetLotTripInfo(): whether a trip is on (either of the record's two flags), the trip's
// home neighborhood and its home lot (see World::LotTrip). Outside a lot, no trip.
int getLotTripInfo(lua_State* L) {
    const World* world = call(L).world;
    const World::LotTrip trip = world != nullptr ? world->lotTrip() : World::LotTrip{};
    lua_pushboolean(L, trip.onTrip || trip.ownsLot);
    lua_pushnumber(L, trip.homeNeighborhood);
    lua_pushnumber(L, trip.homeLot);
    return 3;
}

// nGameState.GetTransitionsEnabled() and GetSaveLotEnabled() (see World::transitionsEnabled and
// World::saveLotEnabled). False outside a lot.
int getTransitionsEnabled(lua_State* L) {
    const World* world = call(L).world;
    lua_pushboolean(L, world != nullptr && world->transitionsEnabled());
    return 1;
}

int getSaveLotEnabled(lua_State* L) {
    const World* world = call(L).world;
    lua_pushboolean(L, world != nullptr && world->saveLotEnabled());
    return 1;
}

// nGameState.GetCurrentState(): the game's state as a number. Scripts only run on a lot, so it is the
// one for a lot that is loading or the one for a lot being played.
int getCurrentState(lua_State* L) {
    constexpr std::int32_t kLoadingLot = 0x2C1805B0, kPlayingLot = 0x0BEA28C2;
    const World* world = call(L).world;
    lua_pushnumber(L, world != nullptr && world->loadingLot() ? kLoadingLot : kPlayingLot);
    return 1;
}

// nUI.ShowTextNotification(style, text, [pictureGuid], [extra], [timeout], [priority]): shows a text
// notification, tokens filled in as the Dialog primitive does. The picture is the one the text names
// unless an object type is given. The game always gives -1 back, never the notification's id.
int showTextNotification(lua_State* L) {
    const ScriptCall& c = call(L);
    const int args = lua_gettop(L);
    if (const char* text = lua_tostring(L, 2); text != nullptr && c.showText) {
        const auto smallNumber = [&](int i) { return static_cast<std::uint8_t>(args >= i ? std::clamp<std::int32_t>(argInt(L, i), 0, 255) : 0); };
        c.showText({argUnsigned(L, 1), std::string(text, lua_strlen(L, 2)), args >= 3 ? argUnsigned(L, 3) : 0,
                    args >= 4 ? argShort(L, 4) : std::int16_t{0}, smallNumber(5), smallNumber(6)});
    }
    lua_pushnumber(L, -1);
    return 1;
}

// nUI.OpenProgressDialog(windowId, [pauses]), CloseProgressDialog() and
// ShowProgressDialogControl(controlId, shown): the one window a script may put up while it works. The
// game says true for the first two whatever happens, and for the last unless an open window has no such
// control.
int openProgressDialog(lua_State* L) {
    const World* world = call(L).world;
    if (world != nullptr && world->progressWindows()) {
        world->progressWindows()({World::ProgressWindow::Do::Open, argUnsigned(L, 1), lua_toboolean(L, 2) != 0});
    }
    lua_pushboolean(L, true);
    return 1;
}
int closeProgressDialog(lua_State* L) {
    const World* world = call(L).world;
    if (world != nullptr && world->progressWindows()) {
        world->progressWindows()({World::ProgressWindow::Do::Close, 0, false});
    }
    lua_pushboolean(L, true);
    return 1;
}
int showProgressDialogControl(lua_State* L) {
    const World* world = call(L).world;
    const bool found = world == nullptr || !world->progressWindows() ||
                       world->progressWindows()({World::ProgressWindow::Do::ShowControl, argUnsigned(L, 1), lua_toboolean(L, 2) != 0});
    lua_pushboolean(L, found);
    return 1;
}

int getInstalledEps(lua_State* L) {
    std::uint32_t mask = 0;
    installedPacksOrStop(L, mask);
    pushUnsigned(L, mask);
    return 1;
}

// nUI.UpdateSimChooserUI, nUI.UpdateSkewerAndPortrait and nWorld.SetLotImposterDirty ask the game to
// draw a screen or the lot's picture again. Our screens follow the Sims, so this only answers true.
// The lot's picture isn't drawn again yet.
int refreshScreens(lua_State* L) {
    lua_pushboolean(L, 1);
    return 1;
}

// nUI.DebugTNS is always -1.
int debugNotificationType(lua_State* L) {
    lua_pushnumber(L, -1);
    return 1;
}

} // namespace ts2::sim::lua_detail
