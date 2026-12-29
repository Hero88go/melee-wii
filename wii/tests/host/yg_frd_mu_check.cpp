// Melee Unlocked's own Friends room code against the Wii's (so_ygf_* in so_yg_dbl.c): room codes, tickets, frames,
// setups (plan, digests, the match block, the setup hash), item settings and the result. Build as yg_dbl_mu_check.cpp.
#include "yougame_compatibility.h"
#include "yougame_lobby_search.h"
#include "yougame_friends_room_contract.h"
namespace host { inline void log(const char*, ...) {} }
#include "yougame_lobby.h"
#include "../host/controls_wire.h"
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <random>
extern "C" {
#include "so_yg_dbl.h"
}
using json = nlohmann::json;
namespace lb = yougame::lobby;
namespace fc = yougame::friends_room_contract;
static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { if (failures++ < 20) std::printf("FAIL %d %s\n", __LINE__, #c); } } while (0)
static SoJson doc_of(const std::string& t) { SoJson d; CHECK(so_json_parse(&d, t.c_str(), t.size()) == 0); return d; }
int main() {
  std::mt19937 rng(11);
  static char b[8192];
  const std::string key = SO_YGD_KEY, settings = lb::settings_digest(key);
  for (int i = 0; i < 3000; ++i) {
    std::string code; int n = 1 + rng() % 6;
    for (int k = 0; k < n; ++k) code += "ABCXYZabcz09"[rng() % 12];
    code += "#" + std::to_string(rng() % 1000);
    const std::string v = "1.1." + std::to_string(rng() % 30);
    char out[SO_YGF_ROOMS][13];
    CHECK(so_ygf_rooms(out, code.c_str(), v.c_str()) == 5 && fc::home_room(code) == out[0]);
    const auto copies = fc::admission_copies(out[0], key, v);
    CHECK(copies.size() == 4);
    for (size_t k = 0; k < copies.size(); ++k) CHECK(copies[k] == out[k + 1]);
  }
  for (long rev : {1L, 77L, 90001L}) {
    so_ygf_rules(b, sizeof b, rev); CHECK(lb::rules_frame(lb::Rules{}, rev, "ffa").dump() == b);
    so_ygf_start(b, sizeof b, rev); CHECK(lb::start_frame(0, rev, 0).dump() == b);
    so_ygf_open_seat(b, sizeof b, 3, rev); CHECK(lb::open_seat_frame(3, rev).dump() == b);
  }
  so_ygf_leave(b, sizeof b); CHECK(lb::leave_frame().dump() == b);
  { SoYgdTicket t{"melee-unlocked", "build-1", "pid", "Wii", "1.1.19", 1, 0};
    CHECK(so_ygf_ticket_body(b, sizeof b, &t, "mfabcdefghij") > 0);
    const json h = json::parse(b); CHECK(h.dump() == b && h["mode"] == "ffa" && h["players"] == 6 && h["queue"] == "private" && h["lobby"]["friends"] == lb::friends_declaration_json()); }
  int plans = 0, refused = 0;
  for (int round = 0; round < 4000; ++round) {
    // a room as Rooms shows it: Melee Unlocked hosts, its session freezes its item settings; the Wii is a guest
    const int humans = 2 + rng() % 3, cpus = rng() % (5 - humans);
    json parts = json::array(), seats = json::array(), sseats = json::array();
    lb::Rules r; r.teams = rng() % 3 == 0; r.friendly_fire = rng() & 1; r.time = rng() % 4 == 0; r.stocks = 1 + rng() % 9; r.minutes = r.time ? 1 + rng() % 9 : rng() % 9; r.pause = rng() & 1;
    const std::string mode = r.teams ? "teams" : "ffa";
    const int me = 1 + rng() % (humans - 1);
    const bool same = rng() & 1;
    for (int i = 0; i < 6; ++i) {
      if (i < humans + cpus) {
        const int ch = rng() % 26, color = rng() % 6, team = r.teams ? (same ? 1 : (int)(rng() % 3)) : 0;
        const bool cpu = i >= humans;
        const std::string id = cpu ? "cpu:" + std::to_string(i) : "u-" + std::to_string(i), name = cpu ? "CPU" : i == 0 ? "J\xC3\xB6\"r\\g" : "P" + std::to_string(i);
        json s = {{"seat", i}, {"kind", cpu ? "cpu" : "human"}, {"pick", {{"char", ch}, {"color", color}, {"team", team}}}};
        json f = {{"seat", i}, {"port", i}, {"kind", cpu ? "cpu" : "human"}, {"id", id}, {"name", name}, {"char", ch}, {"color", color}, {"team", team}};
        if (cpu) { s["level"] = 5; f["level"] = 5; }
        else { s["id"] = id; s["name"] = name; s["ready"] = true; f["settingsDigest"] = settings; f["cardDigest"] = SO_YGD_CARD; if (round & 1) { f["connectionId"] = "c-" + std::to_string(i); f["localIndex"] = 0; }
               parts.push_back({{"id", id}, {"connectionId", "c-" + std::to_string(i)}, {"localIndex", 0}, {"name", name}}); }
        seats.push_back(s); sseats.push_back(f);
      } else seats.push_back({{"seat", i}, {"kind", "open"}});
    }
    json state = {{"t", "yg.mu.lobby"}, {"v", 1}, {"op", "state"}, {"rev", 9}, {"host", 0}, {"mode", mode}, {"friends", lb::friends_declaration_json()}, {"rules", lb::rules_json(r)}, {"seats", seats}, {"setup", nullptr}};
    json welcome = {{"t", "welcome"}, {"me", "c-" + std::to_string(me)}, {"host", "c-0"}, {"revision", 2}, {"participants", parts}, {"muLobby", state}};
    lb::Session::Options oh, og; oh.me = "u-0"; oh.connection_id = "c-0"; oh.settings_digest = og.settings_digest = settings; oh.card_digest = og.card_digest = SO_YGD_CARD;
    og.me = "u-" + std::to_string(me); og.connection_id = "c-" + std::to_string(me);
    lb::Session host(oh), guest(og);
    for (auto* s : {&host, &guest}) { s->set_host_connection("c-0"); s->set_room_participants(parts); s->receive(welcome); }
    lb::Session::RulesX x{}; x[0] = rng() % 3 ? 0xFF : rng() % 5; for (int i = 1; i < 9; ++i) x[i] = rng(); x[9] = 5 + rng() % 16; x[10] = rng() % 2 ? 0 : MU_ROOM_PERSONAL;
    const int turns = 1 + rng() % 3;
    for (int k = 0; k < turns; ++k) { auto y = x; if (k + 1 < turns) y[1] ^= 1 + k; host.set_rules_x(y); }
    json sent; for (auto& f : host.due(100)) if (f.value("t", "") == "msg" && f["d"].value("kind", "") == "mu-rules-x") sent = f;
    CHECK(!sent.is_null()); sent["from"] = "c-0";
    guest.receive(sent);
    // the Wii
    SoYgdAgree a; so_ygd_agree_init(&a); SoYgdState st; SoYgfRules rules{};
    const std::string wt = welcome.dump(1), rt = sent.dump();
    SoJson d = doc_of(wt); so_ygd_agree_observe(&a, &d); CHECK(so_ygd_state(&d, &st) == 1 && st.host == 0);
    CHECK(st.friends_rules == (r == lb::Rules{}));
    d = doc_of(rt); CHECK(so_ygf_take_rules_x(&d, a.host, st.seats[0].id, &rules) == 1);
    CHECK(so_ygf_take_rules_x(&d, "c-9", st.seats[0].id, &rules) == 0);
    CHECK(!so_ygf_rules_refused(&rules));
    // our acknowledgement satisfies the host's session (with everyone else's)
    for (int i = 1; i < humans; ++i) { so_ygf_rules_ack(b, sizeof b, &rules, ("u-" + std::to_string(i)).c_str()); json ack = json::parse(b); CHECK(ack.dump() == b); ack["from"] = "c-" + std::to_string(i); host.receive(ack); }
    CHECK(host.rules_x_synced());
    json setup = {{"t", "yg.mu.lobby"}, {"v", 1}, {"op", "setup"}, {"rev", 12}, {"matchId", "match-" + std::to_string(round)}, {"seed", (uint32_t)rng()}, {"mode", mode}, {"rules", lb::rules_json(r)}, {"stage", 3}, {"inputDelay", 2}, {"seats", sseats}};
    do setup["stage"] = 2 + rng() % 31; while (!lb::stage_ok(setup["stage"].get<int>()));
    guest.receive(setup);
    CHECK(guest.has_setup());
    lb::Plan plan = lb::plan(guest.setup(), og.me, settings, SO_YGD_CARD);
    CHECK(guest.rules_x_for_setup(&plan.rules_x, &plan.rules_x_revision)); plan.rules_x_on = true;
    const std::string sj = setup.dump(1); d = doc_of(sj);
    SoYgdPlan wp; const int res = so_ygf_setup(&d, &a, og.me.c_str(), settings.c_str(), &rules, &wp);
    CHECK(plan.ok == (res == 0));
    if (plan.ok != (res == 0)) { if (failures < 20) std::printf("mu %d (%s) wii %d (%s)\n", plan.ok, plan.why.c_str(), res, wp.why); continue; }
    if (!plan.ok) { ++refused; continue; }
    ++plans;
    CHECK(plan.local_port == wp.local_port && plan.stage == wp.stage && plan.ports == wp.ports && plan.humans == wp.humans && plan.seed == wp.seed && plan.match_id == wp.match_id);
    CHECK(lb::setup_digest(plan) == wp.digest);
    uint64_t in = lb::inputs_hash(plan);
    if (x[10]) { controls::wire::State cs; cs.version = 3; cs.room = x[10]; for (int i = 0; i < humans; ++i) cs.player[i] = cs.have_offer[i] = true;
      in = controls::wire::fold_inputs(mu_fnv64_u32(in, controls::wire::movement_word(cs)), true, 3, controls::wire::decide(cs)); CHECK(controls::wire::settled(cs)); }
    CHECK(in == wp.inputs);
    for (int p = 0; p < plan.ports; ++p) CHECK(plan.port[p].id == wp.port[p].id && plan.port[p].pick.ch == wp.port[p].ch && plan.port[p].pick.color == wp.port[p].color && plan.port[p].pick.team == wp.port[p].team && plan.port[p].name == wp.port[p].name && (wp.port[p].cpu || std::string("c-") + std::to_string(p) == wp.port[p].conn));
    uint8_t mb[0x138], wb[0x138]; for (auto& q : mb) q = rng(); std::memcpy(wb, mb, sizeof mb);
    CHECK(lb::apply(plan, mb, sizeof mb));
    mb[0xB] = x[0]; for (int i = 0; i < 8; ++i) mb[0x20 + i] = x[1 + i];
    const float ratio = 0.1f * (float)(x[9] & MU_LOBBY_RX_RATIO); uint32_t bits; std::memcpy(&bits, &ratio, 4); for (int i = 0; i < 4; ++i) mb[0x30 + i] = bits >> (24 - 8 * i);
    u8 c[2] = {0, 1}; so_ygd_apply(&wp, wb, c);
    CHECK(!std::memcmp(mb, wb, sizeof mb));
    if (std::memcmp(mb, wb, sizeof mb) && failures < 12) for (int i = 0; i < 0x138; ++i) if (mb[i] != wb[i]) std::printf(" %03x %02x/%02x", i, mb[i], wb[i]);
    if (plan.ports == 2) for (int w : {0, 1, -1}) {
      lb::Outcome o; o.winner = w; o.end_method = w < 0 ? 7 : 2;
      CHECK(so_ygf_finish(b, sizeof b, &wp, w) > 0); CHECK(json::parse(b) == lb::finish_report(plan, o));
    }
  }
  { // the Wii as host: a Melee Unlocked guest takes its settings and freezes them
    SoYgfRules r; so_ygf_rules_default(&r); so_ygf_rules_x(b, sizeof b, &r, "u-0"); json f = json::parse(b); CHECK(f.dump() == b); f["from"] = "c-0";
    json parts = json::array(), seats = json::array();
    for (int i = 0; i < 6; ++i) { if (i < 2) { parts.push_back({{"id", "u-" + std::to_string(i)}, {"connectionId", "c-" + std::to_string(i)}, {"localIndex", 0}}); seats.push_back({{"seat", i}, {"kind", "human"}, {"id", "u-" + std::to_string(i)}, {"name", "x"}, {"ready", true}, {"pick", {{"char", 2}, {"color", 0}, {"team", 0}}}}); } else seats.push_back({{"seat", i}, {"kind", "open"}}); }
    lb::Session::Options og; og.me = "u-1"; og.connection_id = "c-1"; og.settings_digest = settings; og.card_digest = SO_YGD_CARD; lb::Session g(og);
    g.set_host_connection("c-0"); g.set_room_participants(parts);
    g.receive({{"t", "yg.mu.lobby"}, {"v", 1}, {"op", "state"}, {"rev", 1}, {"host", 0}, {"mode", "ffa"}, {"friends", lb::friends_declaration_json()}, {"rules", lb::rules_json(lb::Rules{})}, {"seats", seats}});
    g.receive(f); json ack; for (auto& q : g.due(5)) if (q.value("t", "") == "msg") ack = q; ack["from"] = "c-1"; const std::string at = ack.dump();
    char from[64], id[64]; SoJson d = doc_of(at); CHECK(so_ygf_take_ack(&d, 1, from, 64, id, 64) == 1 && !std::strcmp(id, "u-1")); CHECK(so_ygf_take_ack(&d, 2, from, 64, id, 64) == 0);
  }
  std::printf("yg_frd_mu: %d checks, %d matches compared, %d refused by both: %s\n", checks, plans, refused, failures ? "FAIL" : "ok");
  return failures ? 1 : 0;
}
