// Character selection, customization, switching, inventory/equipment (SRS 3, 6.4, 13)
#include <algorithm>

#include "game/GameServer.h"

namespace vc::game {

json::object GameServer::opListModels(Ctx&, const json::object&) {
    json::array a;
    for (auto& m : world_.models) a.push_back(json::object{{"id", m.id}, {"gender", m.gender}, {"name", m.name}});
    json::object opts;
    for (auto& [k, v] : world_.appearanceOptions) {
        json::array l;
        for (auto& s : v) l.push_back(json::value(s));
        opts[k] = l;
    }
    return {{"models", a}, {"appearanceOptions", opts}, {"defaultAppearance", world_.defaultAppearance}};
}

void GameServer::broadcastAppearance(Player* p) {
    if (!p->city) return;
    json::object o{{"playerId", p->playerId}, {"userId", p->userId}, {"modelId", p->modelId}, {"appearance", p->appearance}};
    for (auto& [pid, q] : p->city->players)
        if (q != p && q->known.contains(p->playerId)) sendEvent(q, "appearance", o);
}

json::object GameServer::opSelectCharacter(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    auto id = ju::reqStr(req, "modelId", 1, 32);
    if (std::none_of(world_.models.begin(), world_.models.end(), [&](auto& m) { return m.id == id; }))
        throw ApiError("INVALID_MODEL", "unknown actor model");
    // Switching keeps level/EXP/inventory/achievements and position (SRS 3.3). Activities continue (visual change only).
    p.modelId = id;
    persistAppearance(&p);
    broadcastAppearance(&p);
    return {{"profile", profileJson(&p, true)}};
}

bool GameServer::ownsItemForSlot(Player* p, const std::string& itemId, const std::string& slot) {
    auto pc = product(itemId);
    if (!pc || pc->slot != slot) return false;
    auto it = p->inventory.find(itemId);
    return it != p->inventory.end() && it->second > 0;
}

json::object GameServer::opCustomize(Ctx& c, const json::object& req) {
    auto& p = requireCharacter(c);
    auto a = ju::obj(req, "appearance");
    if (!a) throw ApiError("BAD_REQUEST", "appearance object required");
    json::object next = p.appearance;
    for (auto& [k, v] : *a) {
        std::string key(k);
        if (key == "face" || key == "hair" || key == "hairColor" || key == "body") {
            if (!v.is_string()) throw ApiError("INVALID_APPEARANCE", key + " must be a string");
            auto& opts = world_.appearanceOptions[key];
            if (std::find(opts.begin(), opts.end(), std::string(v.as_string())) == opts.end())
                throw ApiError("INVALID_APPEARANCE", "invalid " + key);
            next[key] = v;
        } else if (key == "top" || key == "bottom" || key == "shoes") {
            if (!v.is_string()) throw ApiError("INVALID_APPEARANCE", key + " must be a string");
            std::string item(v.as_string());
            if (item != key + "_default" && !ownsItemForSlot(&p, item, key))
                throw ApiError("ITEM_NOT_OWNED", "item '" + item + "' is not owned or does not fit slot " + key);
            next[key] = v;
        } else if (key == "accessories") {
            if (!v.is_array() || v.as_array().size() > 4) throw ApiError("INVALID_APPEARANCE", "accessories must be an array (max 4)");
            std::set<std::string> seen;
            for (auto& e : v.as_array()) {
                if (!e.is_string()) throw ApiError("INVALID_APPEARANCE", "accessory ids must be strings");
                std::string item(e.as_string());
                if (!seen.insert(item).second) throw ApiError("INVALID_APPEARANCE", "duplicate accessory");
                if (!ownsItemForSlot(&p, item, "accessory")) throw ApiError("ITEM_NOT_OWNED", "accessory '" + item + "' is not owned");
            }
            next[key] = v;
        } else {
            throw ApiError("INVALID_APPEARANCE", "unknown appearance key '" + key + "'");
        }
    }
    p.appearance = next;
    persistAppearance(&p);
    broadcastAppearance(&p);
    return {{"appearance", p.appearance}};
}

json::object GameServer::opEquip(Ctx& c, const json::object& req) {
    auto& p = requireCharacter(c);
    auto itemId = ju::reqStr(req, "itemId", 1, 64);
    auto pc = product(itemId);
    if (!pc) throw ApiError("PRODUCT_NOT_FOUND");
    auto it = p.inventory.find(itemId);
    if (it == p.inventory.end() || it->second <= 0) throw ApiError("ITEM_NOT_OWNED");
    if (pc->slot == "top" || pc->slot == "bottom" || pc->slot == "shoes") {
        p.appearance[pc->slot] = itemId;
    } else if (pc->slot == "accessory") {
        json::array acc;
        if (auto a = p.appearance.if_contains("accessories"); a && a->is_array()) acc = a->as_array();
        bool present = std::any_of(acc.begin(), acc.end(), [&](auto& e) { return e.is_string() && e.as_string() == itemId; });
        if (!present) {
            if (acc.size() >= 4) throw ApiError("INVALID_APPEARANCE", "max 4 accessories");
            acc.push_back(json::value(itemId));
        }
        p.appearance["accessories"] = acc;
    } else {
        throw ApiError("INVALID_APPEARANCE", "item is not equippable");
    }
    persistAppearance(&p);
    broadcastAppearance(&p);
    return {{"appearance", p.appearance}};
}

json::object GameServer::opUnequip(Ctx& c, const json::object& req) {
    auto& p = requireCharacter(c);
    auto slot = ju::reqStr(req, "slot", 1, 32);
    if (slot == "top" || slot == "bottom" || slot == "shoes") {
        p.appearance[slot] = slot + "_default";
    } else if (slot == "accessory" || slot == "accessories") {
        auto itemId = ju::str(req, "itemId");
        json::array acc, kept;
        if (auto a = p.appearance.if_contains("accessories"); a && a->is_array()) acc = a->as_array();
        if (!itemId.empty())
            for (auto& e : acc) if (!(e.is_string() && e.as_string() == itemId)) kept.push_back(e);
        p.appearance["accessories"] = kept;
    } else {
        throw ApiError("INVALID_APPEARANCE", "unknown slot");
    }
    persistAppearance(&p);
    broadcastAppearance(&p);
    return {{"appearance", p.appearance}};
}

json::array GameServer::inventoryJson(Player* p) {
    json::array a;
    for (auto& [id, qty] : p->inventory) {
        auto pc = product(id);
        a.push_back(json::object{{"productId", id}, {"name", pc ? pc->name : id}, {"slot", pc ? pc->slot : ""}, {"qty", qty}});
    }
    return a;
}

json::object GameServer::opInventory(Ctx& c, const json::object&) {
    auto& p = requirePlayer(c);
    return {{"items", inventoryJson(&p)}, {"currency", p.currency}};
}

} // namespace vc::game
