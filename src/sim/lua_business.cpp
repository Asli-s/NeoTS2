// The scripts' side of owned businesses: nBusiness, BusinessInfo and the data objects it gives out.
// A setter changes the world's copy, which the next save writes.
#include "sim/lua_internals.hpp"

#include <cmath>

namespace ts2::sim::lua_detail {

namespace {

using business::Business;
using business::ProfitAndLoss;

void pushInt(lua_State* L, std::int32_t value) { lua_pushnumber(L, value); }

// Pushes a class instance for part `part` of lot `lot`'s business: a neighbor id, or a period.
void pushPart(lua_State* L, const char* className, std::int32_t lot, std::int32_t part) {
    new (lua_newuserdata(L, sizeof(Instance))) Instance{lot, false, part};
    luaL_getmetatable(L, className);
    lua_setmetatable(L, -2);
}

std::int32_t existingLot(lua_State* L, int argument) {
    const std::int32_t lot = argInt(L, argument);
    const World* world = call(L).world;
    if (world == nullptr || !world->placedLotType(lot)) {
        scriptCheckError(L, "Lot with id %d does not exist!", static_cast<int>(lot));
    }
    return lot;
}

// The instance a method is called on, which must be one of `className`.
const Instance& self(lua_State* L, const char* className) {
    if (!isClassUserdata(L, 1, className)) {
        scriptCheckError(L, "A %s method was called on something else!", className);
    }
    return *static_cast<const Instance*>(lua_touserdata(L, 1));
}

[[noreturn]] void missingBusiness(lua_State* L, std::int32_t lot) {
    scriptCheckError(L, "BusinessInfo does not exist for this lot: %d. You need to create it.", static_cast<int>(lot));
}

const Business& businessOf(lua_State* L, std::int32_t lot) {
    const World* world = call(L).world;
    const Business* found = world != nullptr ? world->business(lot) : nullptr;
    if (found == nullptr) {
        missingBusiness(L, lot);
    }
    return *found;
}

Business& changedBusinessOf(lua_State* L, std::int32_t lot) {
    World* world = call(L).world;
    Business* found = world != nullptr ? world->changeBusiness(lot) : nullptr;
    if (found == nullptr) {
        missingBusiness(L, lot);
    }
    return *found;
}

const Business& info(lua_State* L) { return businessOf(L, self(L, "BusinessInfo").id); }
Business& changedInfo(lua_State* L) { return changedBusinessOf(L, self(L, "BusinessInfo").id); }

// Reading and writing one whole-number field of the business.
template <std::int32_t Business::*Field>
int getField(lua_State* L) {
    pushInt(L, info(L).*Field);
    return 1;
}

template <std::int32_t Business::*Field>
int setField(lua_State* L) {
    const std::int32_t value = argInt(L, 2);
    changedInfo(L).*Field = value;
    return 0;
}

int getMultiplier(lua_State* L) {
    lua_pushnumber(L, info(L).wholesaleMultiplier);
    return 1;
}

int setMultiplier(lua_State* L) {
    const float value = singleOf(lua_tonumber(L, 2));
    if (std::isfinite(value)) {
        changedInfo(L).wholesaleMultiplier = value;
    }
    return 0;
}

int getFlags(lua_State* L) {
    lua_pushnumber(L, info(L).flags);
    return 1;
}

int setFlags(lua_State* L) {
    const std::uint32_t value = argUnsigned(L, 2);
    changedInfo(L).flags = value;
    return 0;
}

int getTotalProfit(lua_State* L) {
    pushInt(L, info(L).total(ProfitAndLoss::Total::Profit));
    return 1;
}

// Profit, income, expenses and hours over every period.
int getTotals(lua_State* L) {
    const Business& business = info(L);
    pushInt(L, business.total(ProfitAndLoss::Total::Profit));
    pushInt(L, business.total(ProfitAndLoss::Total::Income));
    pushInt(L, business.total(ProfitAndLoss::Total::Expenses));
    lua_pushnumber(L, business.hours());
    return 4;
}

constexpr const char* kAmountsClass = "ProfitAndLossData";
constexpr const char* kCustomerClass = "CustomerData";
constexpr const char* kEmployeeClass = "EmployeeData";

int getCurrentPnLData(lua_State* L) {
    const auto periods = info(L).periods.size();
    pushPart(L, kAmountsClass, self(L, "BusinessInfo").id, static_cast<std::int32_t>(periods) - 1);
    return 1;
}

// Every period from 1, the newest first.
int getAllPnLData(lua_State* L) {
    const auto periods = static_cast<std::int32_t>(info(L).periods.size());
    const std::int32_t lot = self(L, "BusinessInfo").id;
    lua_newtable(L);
    for (std::int32_t i = 0; i < periods; ++i) {
        pushPart(L, kAmountsClass, lot, periods - 1 - i);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

// What differs between customers and employees.
struct Customers {
    static constexpr const char* kClass = kCustomerClass;
    static constexpr const char* kMissing = "No customer data found for %d!";
    static constexpr const char* kGone = "Customer data for neighbor %d is no longer valid!";
    static constexpr auto kPeople = &Business::customers;
};

struct Employees {
    static constexpr const char* kClass = kEmployeeClass;
    static constexpr const char* kMissing = "No employee data found for %d!";
    static constexpr const char* kGone = "EmployeeData data for neighbor %d is no longer valid!";
    static constexpr auto kPeople = &Business::employees;
};

// A table of the data objects by neighbor id.
template <typename Kind>
int getAllData(lua_State* L) {
    const Business& business = info(L);
    const std::int32_t lot = self(L, "BusinessInfo").id;
    lua_newtable(L);
    for (const auto& [neighbor, person] : business.*Kind::kPeople) {
        pushPart(L, Kind::kClass, lot, neighbor);
        lua_rawseti(L, -2, neighbor);
    }
    return 1;
}

// The neighbor ids from 1, the lowest first.
template <typename Kind>
int getIds(lua_State* L) {
    const Business& business = info(L);
    lua_newtable(L);
    int n = 0;
    for (const auto& [neighbor, person] : business.*Kind::kPeople) {
        pushInt(L, neighbor);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

template <typename Kind>
int getDataById(lua_State* L) {
    const std::int16_t neighbor = argShort(L, 2);
    if (!(info(L).*Kind::kPeople).contains(neighbor)) {
        scriptCheckError(L, Kind::kMissing, static_cast<int>(neighbor));
    }
    pushPart(L, Kind::kClass, self(L, "BusinessInfo").id, neighbor);
    return 1;
}

template <typename Kind>
int isOne(lua_State* L) {
    const std::int16_t neighbor = argShort(L, 2);
    lua_pushboolean(L, (info(L).*Kind::kPeople).contains(neighbor));
    return 1;
}

// Gives the one already there too.
template <typename Kind>
int addOne(lua_State* L) {
    const std::int16_t neighbor = argShort(L, 2);
    (changedInfo(L).*Kind::kPeople).try_emplace(neighbor);
    pushPart(L, Kind::kClass, self(L, "BusinessInfo").id, neighbor);
    return 1;
}

template <typename Kind>
int removeOne(lua_State* L) {
    const std::int16_t neighbor = argShort(L, 2);
    const bool there = (info(L).*Kind::kPeople).contains(neighbor);
    if (there) {
        (changedInfo(L).*Kind::kPeople).erase(neighbor);
    }
    lua_pushboolean(L, there);
    return 1;
}

[[noreturn]] void missingPeriod(lua_State* L) { scriptCheckError(L, "The business no longer keeps this period!"); }

const ProfitAndLoss& period(lua_State* L) {
    const Instance& me = self(L, kAmountsClass);
    const auto& periods = businessOf(L, me.id).periods;
    if (me.kind < 0 || static_cast<std::size_t>(me.kind) >= periods.size()) {
        missingPeriod(L);
    }
    return periods[static_cast<std::size_t>(me.kind)];
}

ProfitAndLoss& changedPeriod(lua_State* L) {
    period(L);
    const Instance& me = self(L, kAmountsClass);
    return changedBusinessOf(L, me.id).periods[static_cast<std::size_t>(me.kind)];
}

int getHoursInPeriod(lua_State* L) {
    lua_pushnumber(L, period(L).hours);
    return 1;
}

int setHoursInPeriod(lua_State* L) {
    const std::uint32_t hours = argUnsigned(L, 2);
    changedPeriod(L).hours = hours;
    return 0;
}

int getAmount(lua_State* L) {
    pushInt(L, period(L).amount(argInt(L, 2)));
    return 1;
}

int setAmount(lua_State* L) {
    const std::int32_t category = argInt(L, 2), amount = argInt(L, 3);
    changedPeriod(L).set(category, amount);
    return 0;
}

int spendAmount(lua_State* L) {
    const std::int32_t category = argInt(L, 2), amount = argInt(L, 3);
    changedPeriod(L).add(category, amount);
    return 0;
}

int refundAmount(lua_State* L) {
    const std::int32_t category = argInt(L, 2);
    const std::uint32_t amount = static_cast<std::uint32_t>(argInt(L, 3));
    changedPeriod(L).add(category, static_cast<std::int32_t>(0u - amount));
    return 0;
}

template <ProfitAndLoss::Total Which>
int getTotal(lua_State* L) {
    pushInt(L, period(L).total(Which));
    return 1;
}

[[noreturn]] void cannotCreate(lua_State* L, const char* className) {
    scriptCheckError(L, "Cannot directly create a %s--use BusinessInfo class to access this wrapped class.", className);
}

// The customer or employee a data object stands for. Error once removed from the business.
template <typename Kind>
const auto& person(lua_State* L) {
    const Instance& me = self(L, Kind::kClass);
    const auto& people = businessOf(L, me.id).*Kind::kPeople;
    const auto it = people.find(static_cast<std::int16_t>(me.kind));
    if (it == people.end()) {
        scriptCheckError(L, Kind::kGone, static_cast<int>(me.kind));
    }
    return it->second;
}

template <typename Kind>
auto& changedPerson(lua_State* L) {
    person<Kind>(L);
    const Instance& me = self(L, Kind::kClass);
    return (changedBusinessOf(L, me.id).*Kind::kPeople).at(static_cast<std::int16_t>(me.kind));
}

template <typename Kind>
int getPersonId(lua_State* L) {
    person<Kind>(L);
    pushInt(L, self(L, Kind::kClass).kind);
    return 1;
}

template <typename Kind, auto Field>
int getPersonField(lua_State* L) {
    pushInt(L, person<Kind>(L).*Field);
    return 1;
}

template <typename Kind, auto Field>
int setPersonField(lua_State* L) {
    const std::int32_t value = argInt(L, 2);
    changedPerson<Kind>(L).*Field = value;
    return 0;
}

// The place in a customer's used list that argument 2 names, from 0.
template <business::UsedList business::Customer::*List>
std::size_t usedIndex(lua_State* L) {
    const std::int32_t index = argInt(L, 2);
    constexpr int kSize = static_cast<int>(business::UsedList::kSize);
    if (index < 0 || index >= kSize) {
        constexpr bool kObjects = List == &business::Customer::objects;
        scriptCheckError(L, kObjects ? "Index %d out of range [0-%d] for used object GUID." : "Index %d out of range [0-%d] for used service id.",
                         static_cast<int>(index), kSize);
    }
    return static_cast<std::size_t>(index);
}

template <business::UsedList business::Customer::*List>
int getUsed(lua_State* L) {
    const auto& list = person<Customers>(L).*List;
    pushInt(L, list.ids[usedIndex<List>(L)]);
    return 1;
}

template <business::UsedList business::Customer::*List>
int setUsed(lua_State* L) {
    const std::int32_t id = argInt(L, 3);
    auto& list = changedPerson<Customers>(L).*List;
    list.ids[usedIndex<List>(L)] = id;
    return 0;
}

template <business::UsedList business::Customer::*List>
int addUsed(lua_State* L) {
    const std::int32_t id = argInt(L, 2);
    (changedPerson<Customers>(L).*List).add(id);
    return 0;
}

// A table from 1, the last used first.
template <business::UsedList business::Customer::*List>
int returnUsed(lua_State* L) {
    const auto ids = (person<Customers>(L).*List).newestFirst();
    lua_newtable(L);
    int n = 0;
    for (const std::int32_t id : ids) {
        pushInt(L, id);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

} // namespace

// nBusiness.LotHasBusiness(lot id): whether the lot runs a business (only with Open for Business).
int lotHasBusiness(lua_State* L) {
    constexpr std::uint32_t kOpenForBusiness = 1u << 3;
    if ((runtime(L).installedPacks & kOpenForBusiness) == 0) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const std::int32_t lot = existingLot(L, 1);
    lua_pushboolean(L, call(L).world->business(lot) != nullptr);
    return 1;
}

int createBusiness(lua_State* L) {
    const std::int32_t lot = existingLot(L, 1);
    if (!call(L).world->createBusiness(lot)) {
        scriptCheckError(L, "A BusinessInfo is already created for lot %d!", static_cast<int>(lot));
    }
    lua_pushboolean(L, 1);
    return 1;
}

// Whether there was one to remove.
int removeBusiness(lua_State* L) {
    const std::int32_t lot = existingLot(L, 1);
    lua_pushboolean(L, call(L).world->removeBusiness(lot));
    return 1;
}

int newBusinessInfo(lua_State* L) {
    const std::int32_t lot = existingLot(L, 1);
    businessOf(L, lot);
    return pushInstance(L, "BusinessInfo", lot);
}

int newProfitAndLossData(lua_State* L) { cannotCreate(L, kAmountsClass); }
int newCustomerData(lua_State* L) { cannotCreate(L, kCustomerClass); }
int newEmployeeData(lua_State* L) { cannotCreate(L, kEmployeeClass); }

const std::vector<Function>& businessInfoMethods() {
    static const std::vector<Function> methods = {
        {"getRank", getField<&Business::rank>},
        {"setRank", setField<&Business::rank>},
        {"getHighestRank", getField<&Business::highestRank>},
        {"setHighestRank", setField<&Business::highestRank>},
        {"getRemoteIncomeDecay", getField<&Business::remoteIncomeDecay>},
        {"setRemoteIncomeDecay", setField<&Business::remoteIncomeDecay>},
        {"getCurrentPnLData", getCurrentPnLData},
        {"getAllPnLData", getAllPnLData},
        {"getTotalProfit", getTotalProfit},
        {"getTotals", getTotals},
        {"getAllCustomerData", getAllData<Customers>},
        {"getCustomerIds", getIds<Customers>},
        {"getCustomerDataById", getDataById<Customers>},
        {"isCustomer", isOne<Customers>},
        {"addCustomer", addOne<Customers>},
        {"removeCustomer", removeOne<Customers>},
        {"getAllEmployeeData", getAllData<Employees>},
        {"getEmployeeIds", getIds<Employees>},
        {"getEmployeeDataById", getDataById<Employees>},
        {"isEmployee", isOne<Employees>},
        {"addEmployee", addOne<Employees>},
        {"removeEmployee", removeOne<Employees>},
        {"getWholesaleMultiplier", getMultiplier},
        {"setWholesaleMultiplier", setMultiplier},
        {"getBusinessFlags", getFlags},
        {"setBusinessFlags", setFlags},
    };
    return methods;
}

const std::vector<Function>& profitAndLossMethods() {
    static const std::vector<Function> methods = {
        {"getHoursInPeriod", getHoursInPeriod},
        {"setHoursInPeriod", setHoursInPeriod},
        {"getAmount", getAmount},
        {"setAmount", setAmount},
        {"spendAmount", spendAmount},
        {"refundAmount", refundAmount},
        {"getTotalIncome", getTotal<ProfitAndLoss::Total::Income>},
        {"getTotalExpenses", getTotal<ProfitAndLoss::Total::Expenses>},
    };
    return methods;
}

const std::vector<Function>& customerMethods() {
    using business::Customer;
    static const std::vector<Function> methods = {
        {"getId", getPersonId<Customers>},
        {"getLoyalty", getPersonField<Customers, &Customer::loyalty>},
        {"setLoyalty", setPersonField<Customers, &Customer::loyalty>},
        {"getLoyaltyStars", getPersonField<Customers, &Customer::loyaltyStars>},
        {"setLoyaltyStars", setPersonField<Customers, &Customer::loyaltyStars>},
        {"getUsedObjectGUID", getUsed<&Customer::objects>},
        {"setUsedObjectGUID", setUsed<&Customer::objects>},
        {"addUsedObjectGUID", addUsed<&Customer::objects>},
        {"returnUsedObjectGUIDs", returnUsed<&Customer::objects>},
        {"getUsedServiceId", getUsed<&Customer::services>},
        {"setUsedServiceId", setUsed<&Customer::services>},
        {"addUsedServiceId", addUsed<&Customer::services>},
        {"returnUsedServiceIds", returnUsed<&Customer::services>},
    };
    return methods;
}

const std::vector<Function>& employeeMethods() {
    using business::Employee;
    static const std::vector<Function> methods = {
        {"getId", getPersonId<Employees>},
        {"getWageLevel", getPersonField<Employees, &Employee::wageLevel>},
        {"setWageLevel", setPersonField<Employees, &Employee::wageLevel>},
        {"getFairWage", getPersonField<Employees, &Employee::fairWage>},
        {"setFairWage", setPersonField<Employees, &Employee::fairWage>},
    };
    return methods;
}

} // namespace ts2::sim::lua_detail
