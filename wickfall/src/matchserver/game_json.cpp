#include "matchserver/game_json.hpp"

#include <algorithm>

#include "game/loot.hpp"
#include "net/json_writer.hpp"
#include "net/messages.hpp"

namespace wf {
namespace {

// Known from the moment opponents are drawn.
void writeOpponent(JsonWriter& w, const Match& match, int seat) {
  int opponent = -1;
  const auto consider = [&](const Pairing& pairing) {
    if (pairing.seat0 == seat) opponent = pairing.seat1;
    if (pairing.seat1 == seat && !pairing.echo) opponent = pairing.seat0;
  };
  for (const auto& c : match.combatSetups()) consider(c.pairing);
  for (const auto& b : match.battles()) consider(b.pairing);
  w.key("opponent");
  if (opponent < 0)
    w.value(nullptr);
  else
    w.value(opponent);
}

JsonWriter& beginUnit(JsonWriter& w, const Unit& u) {
  return w.beginObject().field("uid", u.uid).field("def", u.def).field("star", u.star);
}

const Battle* findBattle(const Match& match, int seat) {
  if (match.phase() != Phase::Combat) return nullptr;
  for (const auto& b : match.battles())
    if (b.pairing.seat0 == seat || (b.pairing.seat1 == seat && !b.pairing.echo)) return &b;
  return nullptr;
}

json::value itemOrNull(int def) { return def == kNoItem ? json::value(nullptr) : json::value(def); }

JsonWriter& writeItem(JsonWriter& w, int def) {
  w.key("item");
  return def == kNoItem ? w.value(nullptr) : w.value(def);
}

json::array deployedJson(const std::vector<Deployed>& crew) {
  json::array out;
  for (const auto& d : crew)
    out.push_back(json::object{{"def", d.def}, {"star", d.star}, {"col", d.col}, {"row", d.row}, {"item", itemOrNull(d.item)}});
  return out;
}

// [tick, type, source, target, amount, crit], and for a status [..., kind, strength].
// Then how far that goes and, if it reaches the end, how it ended.
void writeEvents(JsonWriter& w, const CombatResult& result, int from, int until) {
  const auto later = [](int tick, const CombatEvent& e) { return tick < e.tick; };
  const auto begin = from <= 0 ? result.events.begin()
                               : std::upper_bound(result.events.begin(), result.events.end(), from, later);
  const auto end = std::upper_bound(begin, result.events.end(), until, later);
  w.key("events").beginArray();
  for (auto e = begin; e != end; ++e) {
    w.beginArray().value(e->tick).value(eventName(e->type)).value(e->source).value(e->target).value(e->amount).value(e->crit);
    if (e->type == EventType::Status) w.value(statusName(e->status)).value(e->strength);
    w.endArray();
  }
  w.endArray();
  const bool complete = until >= result.ticks;
  w.field("known_ticks", complete ? result.ticks : until).field("complete", complete);
  if (complete) w.field("ticks", result.ticks).field("winner", result.winner);
}

}  // namespace

// What everyone may see. Oil, shops and benches stay private.
void writePlayers(JsonWriter& w, const Match& match) {
  w.key("players").beginArray();
  for (int s = 0; s < static_cast<int>(match.players().size()); ++s) {
    const Player& p = match.player(s);
    w.beginObject()
        .field("seat", s)
        .field("name", std::string_view(p.name()))
        .field("bot", p.isBot())
        .field("health", p.health())
        .field("level", p.economy().level())
        .field("streak", p.economy().streak())
        .field("place", p.place)
        .endObject();
  }
  w.endArray();
}

std::string_view eventName(EventType t) {
  switch (t) {
    case EventType::Move: return "move";
    case EventType::Leap: return "leap";
    case EventType::Attack: return "attack";
    case EventType::Cast: return "cast";
    case EventType::Damage: return "damage";
    case EventType::Heal: return "heal";
    case EventType::Ward: return "ward";
    case EventType::Status: return "status";
    case EventType::Death: return "death";
    case EventType::Summon: return "summon";
    case EventType::Revive: return "revive";
    case EventType::Item: return "item";
  }
  return "";
}

std::string_view phaseName(Phase p) {
  switch (p) {
    case Phase::Preparation: return "preparation";
    case Phase::CombatInit: return "combat_init";
    case Phase::Combat: return "combat";
    case Phase::Settlement: return "settlement";
    case Phase::Finished: return "finished";
  }
  return "";
}

std::string matchStateJson(const Match& match, int seat, milliseconds phaseLeft, int follows) {
  JsonWriter w(900);
  w.beginObject()
      .field("msg", wire::MatchState)
      .field("round", match.round())
      .field("phase", phaseName(match.phase()))
      .field("ends_in_ms", phaseLeft.count())
      .field("loot", isLootRound(match.round()))
      .field("follows", follows)
      .field("seat", seat);
  writeOpponent(w, match, seat);
  writePlayers(w, match);
  w.endObject();
  return w.take();
}

std::string playerStateJson(const Match& match, int seat) {
  const Player& p = match.player(seat);
  const Economy& economy = p.economy();
  JsonWriter w(1000);
  w.beginObject()
      .field("msg", wire::PlayerState)
      .field("health", p.health())
      .field("oil", economy.oil())
      .field("level", economy.level())
      .field("places", p.places())
      .field("xp", economy.xp())
      .field("xp_needed", Economy::xpToNext(economy.level()))
      .field("ready", p.ready);
  w.key("bench").beginArray();
  for (const auto& u : p.roster().bench()) {
    if (u)
      beginUnit(w, *u).endObject();
    else
      w.value(nullptr);
  }
  w.endArray().key("board").beginArray();
  for (int i = 0; i < kHalfCells; ++i)
    if (const auto& u = p.roster().board()[static_cast<std::size_t>(i)])
      beginUnit(w, *u).field("col", i % kCols).field("row", i / kCols).endObject();
  w.endArray().key("traits").beginObject();
  const auto levels = traitLevels(p.crew());
  for (int t = 0; t < kTraits; ++t)
    if (levels[static_cast<std::size_t>(t)] > 0) w.field(traitDef(t).name, levels[static_cast<std::size_t>(t)]);
  w.endObject().key("items").beginArray();
  for (const OwnedItem& o : p.items().all()) {
    w.beginObject().field("id", o.id).field("def", o.def).key("on");
    if (o.wearer == 0) w.value(nullptr);
    else w.value(o.wearer);
    w.endObject();
  }
  w.endArray().key("choices").beginArray();
  for (const int def : p.loot()) w.value(def);
  w.endArray().endObject();
  return w.take();
}

std::string shopStateJson(const Match& match, int seat) {
  const Player& p = match.player(seat);
  JsonWriter w(128);
  w.beginObject()
      .field("msg", wire::ShopState)
      .field("locked", p.shop().locked)
      .field("free_reroll", p.economy().freeReroll());
  w.key("offers").beginArray();
  for (const int def : p.shop().offers()) {
    if (def < 0)
      w.value(nullptr);
    else
      w.value(def);
  }
  w.endArray().endObject();
  return w.take();
}

std::string spectatorStateJson(const Match& match, int seat, milliseconds phaseLeft) {
  JsonWriter w(1200);
  w.beginObject()
      .field("msg", wire::SpectatorState)
      .field("round", match.round())
      .field("phase", phaseName(match.phase()))
      .field("ends_in_ms", phaseLeft.count())
      .field("loot", isLootRound(match.round()))
      .field("watching", seat);
  writeOpponent(w, match, seat);
  w.key("crew").beginArray();
  for (const auto& d : match.player(seat).crew())
    writeItem(w.beginObject().field("def", d.def).field("star", d.star).field("col", d.col).field("row", d.row), d.item).endObject();
  w.endArray();
  writePlayers(w, match);
  w.endObject();
  return w.take();
}

bool inBattle(const Match& match, int seat) { return findBattle(match, seat) != nullptr; }

void writeFighters(JsonWriter& w, const CombatResult& result) {
  w.key("fighters").beginArray();
  for (const auto& f : result.fighters)
    writeItem(w.beginObject(), f.item)
        .field("side", f.side)
        .field("def", f.def)
        .field("star", f.star)
        .field("col", f.cell % kCols)
        .field("row", f.cell / kCols)
        .field("hp", f.maxHp)
        .field("ward", f.ward)
        .field("creature", f.creature)
        .endObject();
  w.endArray();
}

std::string combatStartJson(const Match& match, int seat, const BattleWindow& window) {
  const Battle& battle = *findBattle(match, seat);
  const CombatResult& result = battle.result;
  const bool first = battle.pairing.seat0 == seat;
  JsonWriter w(512 + 64 * result.fighters.size() + 40 * result.events.size());
  w.beginObject()
      .field("msg", wire::CombatStart)
      .field("round", match.round())
      .field("seat", seat)
      .field("side", first ? 0 : 1)
      .field("loot", battle.pairing.loot())
      .field("echo", battle.pairing.echo)
      .field("tick_ms", 1000 / kTicksPerSecond)
      .field("move_ticks", kMoveTicks)
      .field("elapsed_ms", window.elapsed.count());
  w.key("opponent");
  if (battle.pairing.loot()) w.value(nullptr);
  else w.value(first ? battle.pairing.seat1 : battle.pairing.seat0);
  writeFighters(w, result);
  writeEvents(w, result, 0, window.until);
  w.endObject();
  return w.take();
}

bool battleContinues(const Match& match, int seat, const BattleWindow& window) {
  const Battle* battle = findBattle(match, seat);
  return battle != nullptr && battle->result.ticks > window.from;
}

std::string combatEventJson(const Match& match, int seat, const BattleWindow& window) {
  JsonWriter w(2048);
  w.beginObject()
      .field("msg", wire::CombatEvent)
      .field("round", match.round())
      .field("seat", seat)
      .field("elapsed_ms", window.elapsed.count());
  writeEvents(w, findBattle(match, seat)->result, window.from, window.until);
  w.endObject();
  return w.take();
}

json::object roundResultJson(const Settlement& s) {
  return {{"msg", wire::RoundResult},
          {"round", s.round},
          {"opponent", s.opponent < 0 ? json::value(nullptr) : json::value(s.opponent)},
          {"loot", s.opponent < 0},
          {"echo", s.echo},
          {"outcome", s.outcome > 0 ? "win" : s.outcome < 0 ? "loss" : "draw"},
          {"damage", s.damage},
          {"income", json::object{{"base", s.income.base},
                                  {"interest", s.income.interest},
                                  {"streak", s.income.streak},
                                  {"victory", s.income.victory},
                                  {"items", s.income.items},
                                  {"total", s.income.total()}}},
          {"place", s.place}};
}

json::object crewJson(const Match& match, int seat) {
  return {{"seat", seat}, {"crew", deployedJson(match.player(seat).crew())}};
}

json::array standingsJson(const Match& match, bool details) {
  json::array standings;
  for (int seat = 0; seat < static_cast<int>(match.players().size()); ++seat) {
    const Player& p = match.player(seat);
    json::object entry{{"seat", seat}, {"name", p.name()}, {"place", p.place}};
    if (details) {
      const PlayerResult& r = match.result(seat);
      entry["won"] = r.won;
      entry["lost"] = r.lost;
      entry["drawn"] = r.drawn;
      entry["last_round"] = r.lastRound;
      entry["level"] = r.level;
      entry["crew"] = deployedJson(r.crew);
    }
    standings.push_back(std::move(entry));
  }
  return standings;
}

json::object catalogJson() {
  const auto sideJson = [](const Ability& a) -> json::value {
    if (!a.side) return nullptr;
    return json::object{{"kind", statusName(a.side->kind)},
                        {"buff", isBuff(a.side->kind)},
                        {"strength", a.side->strength},
                        {"seconds", a.side->seconds}};
  };
  json::array unitList;
  const auto add = [&](const UnitDef& u) {
    const Ability& a = u.ability;
    json::array traits;
    for (Trait t : u.traits)
      if (t != Trait::None) traits.push_back(json::value(traitDef(traitIndex(t)).name));
    json::value ability = nullptr;
    if (a.kind != AbilityKind::None)
      ability = json::object{{"name", a.name},
                             {"kind", abilityName(a.kind)},
                             {"power", json::array{a.power[0], a.power[1], a.power[2]}},
                             {"radius", a.shape.radius},
                             {"count", a.shape.count},
                             {"seconds", a.shape.seconds},
                             {"cooldown", a.shape.cooldown},
                             {"creature", a.shape.creature < 0 ? json::value(nullptr) : json::value(a.shape.creature)},
                             {"side_effect", sideJson(a)}};
    unitList.push_back(json::object{{"def", u.id},
                                    {"name", u.name},
                                    {"traits", std::move(traits)},
                                    {"tier", u.tier},
                                    {"hp", u.hp},
                                    {"attack", u.attack},
                                    {"armor", u.armor},
                                    {"resist", u.resist},
                                    {"attack_ticks", u.attackTicks},
                                    {"range", u.range},
                                    {"mana", u.manaMax},
                                    {"ability", std::move(ability)}});
  };
  for (const auto& u : heroes()) add(u);
  for (const auto& u : creatures()) add(u);

  json::array traits;
  for (int t = 0; t < kTraits; ++t) {
    const TraitDef& d = traitDef(t);
    json::array needs, values;
    for (std::size_t level = 0; level < d.needs.size() && d.needs[level] > 0; ++level) {
      needs.push_back(d.needs[level]);
      values.push_back(d.value[level]);
    }
    traits.push_back(json::object{{"name", d.name}, {"effect", d.effect}, {"units", std::move(needs)}, {"values", std::move(values)}});
  }
  json::array itemList;
  for (const ItemDef& item : items())
    itemList.push_back(json::object{
        {"def", item.id}, {"name", item.name}, {"kind", itemKindName(item.kind)}, {"tier", item.tier}, {"text", item.text}});
  json::object catalog{{"units", std::move(unitList)}, {"traits", std::move(traits)}, {"items", std::move(itemList)}};
  std::uint64_t hash = 14695981039346656037ULL;  // FNV-1a: only has to notice changes
  for (const char c : json::serialize(catalog)) hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
  catalog["version"] = std::to_string(hash);
  return catalog;
}

json::object catalogIfNew(const json::object& catalog, const json::object& request) {
  const json::string& version = catalog.at("version").get_string();
  if (const auto known = getString(request, "known", 32); known && std::string_view(version) == *known)
    return {{"version", version}, {"same", true}};
  return catalog;
}

}  // namespace wf
