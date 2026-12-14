// Melee Unlocked's own Doubles code against the Wii's (so_yg_dbl.c):
//  - the lobby key (yougame_link.cpp lobby_room_key for a release: lobby::compatibility(pool_version(),
//    compatibility_key(..., tag "")) and its settings digest (lobby::settings_digest);
//  - every frame the Wii sends, byte for byte against lobby_wire.h's builders' dump();
//  - the hold and search tickets' lobby, friends and friends_mode objects against lobby_v2_hold /
//    search_ticket's;
//  - SelectionAgreement::build + lobby::plan + doubles_colors + apply against so_ygd_agree_plan,
//    so_ygd_colors and so_ygd_apply on rooms of every team order, and the match block bytes.
// usage: g++ -std=c++17 -I$MU/port/runtime/hle -I$MU/port/runtime -I$MU/port/third_party -Iwii/src/slippi
//        -Iwii/tests/host yg_dbl_mu_check.cpp so_yg_dbl.o so_json.o so_util.o
#include "yougame_compatibility.h"
#include "yougame_lobby_search.h"
#include <cstdio>
#include <cstring>
#include <random>
extern "C" {
#include "so_yg_dbl.h"
}

using json = nlohmann::json;
namespace lb = yougame::lobby;
static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static std::string wii(int (*fn)(char*, int)) { char b[4096]; int n = fn(b, sizeof b); return n > 0 ? std::string(b, n) : ""; }

int main() {
  // the key and digest
  const std::string key = lb::compatibility(yougame::pool_version(), [](const std::string& v) {
    return yougame::compatibility_key(v, false, "", false, "", yougame::compat_tag);
  });
  CHECK(key == SO_YGD_KEY);
  const std::string settings = lb::settings_digest(key);
  char d[24];
  so_ygd_settings_digest(SO_YGD_KEY, d);
  CHECK(settings == d);
  CHECK(std::string(lb::kCardDigestNative) == SO_YGD_CARD);
  std::printf("yg_dbl_mu: key %s, settings %s\n", key.c_str(), d);

  // frames, byte for byte
  char b[4096];
  CHECK(so_ygd_hello(b, sizeof b, d) > 0 && lb::hello_frame(settings, SO_YGD_CARD).dump() == b);
  CHECK(lb::frame_text(lb::hello_frame(settings, SO_YGD_CARD)) == b);
  for (int ch : {0, 2, 25}) for (int color : {0, 3, 5}) for (int team : {0, 1, 2}) {
    so_ygd_pick(b, sizeof b, 0, ch, color, team);
    CHECK(lb::pick_frame(0, {ch, color, team}, nullptr).dump() == b && !lb::frame_text(lb::pick_frame(0, {ch, color, team}, nullptr)).empty());
  }
  for (long rev : {0L, 7L, 123456L}) {
    so_ygd_rules(b, sizeof b, rev);
    CHECK(lb::rules_frame(lb::doubles_rules(), rev, "doubles").dump() == b);
    CHECK(lb::frame_text(lb::rules_frame(lb::doubles_rules(), rev, "doubles")) == b);
    so_ygd_search(b, sizeof b, rev);
    CHECK(lb::search_frame(rev, false).dump() == b && lb::frame_text(lb::search_frame(rev, false)) == b);
    for (int seat = 2; seat < 6; ++seat) {
      json f = lb::open_seat_frame(seat, rev); f["kind"] = "closed";
      so_ygd_close_seat(b, sizeof b, seat, rev);
      CHECK(f.dump() == b && lb::frame_text(f) == b);
    }
  }
  so_ygd_cancel(b, sizeof b);
  CHECK(lb::cancel_frame().dump() == b);
  so_ygd_party_matched(b, sizeof b, "gen-1");
  CHECK((json{{"t", "party-matched"}, {"id", "gen-1"}}).dump() == b);
  so_ygd_begin(b, sizeof b, 42);
  CHECK((json{{"t", "begin"}, {"revision", 42}}).dump() == b);

  // the declaration and the tickets' objects
  CHECK(lb::friends_declaration_json().dump() == wii(so_ygd_declaration));
  {
    SoYgdTicket t{"melee-unlocked", "build-1", "pid", "Wii", "1.0.79", 1, 0};
    CHECK(so_ygd_hold_body(b, sizeof b, &t, "abcdefghjkmn") > 0);
    const json hold = json::parse(b);
    CHECK(hold.dump() == b);	// sorted keys
    // launcher_yougame.cpp's hold body from lobby_v2_hold's request
    const json q = lb::friends_declaration_json();
    json lobby = {{"version", 1}, {"minPlayers", 2}, {"maxLocalPlayers", 1}, {"compatibility", key}};
    lobby["friends"] = q;
    CHECK(hold["lobby"] == lobby && hold["players"] == 6 && hold["mode"] == "doubles" && hold["queue"] == "private" &&
          hold["room"] == "abcdefghjkmn" && hold["links"] == false && hold["anonymous"] == false);
    CHECK(so_ygd_search_body(b, sizeof b, &t, "") > 0);
    const json search = json::parse(b);
    CHECK(search.dump() == b);
    const auto decl = lb::native_friends_declaration();
    const auto* mode = lb::find_friends_mode(decl, "doubles");
    // friends::search_ticket(key, "doubles", false): alone, no party, no couch, no CPUs
    json q2 = {{"type", "mpTicket"}, {"mode", "doubles"}, {"players", mode->max_players}, {"queue", "casual"}, {"ranked", false},
               {"friends_mode", lb::friends_mode_json(*mode)},
               {"lobby", {{"version", 1}, {"minPlayers", mode->min_players}, {"maxLocalPlayers", 2}, {"compatibility", key}}}};
    for (const char* k : {"mode", "players", "queue", "friends_mode", "lobby"}) CHECK(search[k] == q2[k]);
    CHECK(search["links"] == false && !search.count("party") && !search.count("room"));
    // ranked Doubles is refused by the declaration: Melee Unlocked's search_ticket throws for it
    CHECK(!mode->options.value("ranked", true));
  }

  // states and parties
  {
    json st = {{"t", "yg.mu.lobby"}, {"v", 1}, {"op", "state"}, {"rev", 5}, {"host", 0}, {"mode", "doubles"},
               {"friends", lb::friends_declaration_json()}, {"rules", lb::rules_json(lb::doubles_rules())},
               {"searching", false},
               {"seats", json::array({json{{"seat", 0}, {"kind", "human"}, {"id", "u-1"}, {"name", "Wii"}, {"pick", {{"char", 2}, {"color", 1}, {"team", 0}}}, {"ready", true}},
                                      json{{"seat", 1}, {"kind", "open"}}, json{{"seat", 2}, {"kind", "closed"}},
                                      json{{"seat", 3}, {"kind", "open"}}, json{{"seat", 4}, {"kind", "open"}}, json{{"seat", 5}, {"kind", "open"}}})}};
    const auto in = lb::decode(st);
    CHECK(in.op == lb::Op::State && !in.why);
    const std::string text = st.dump();
    SoJson doc; SoYgdState s;
    CHECK(so_json_parse(&doc, text.c_str(), text.size()) == 0 && so_ygd_state(&doc, &s) == 1);
    CHECK(s.rev == 5 && s.host == 0 && s.size == 6 && s.doubles_rules == (in.state.rules == lb::doubles_rules()) && s.doubles_rules &&
          s.seats[0].kind == SO_YGD_HUMAN && s.seats[0].picked && s.seats[0].ch == 2 && s.seats[2].kind == SO_YGD_CLOSED &&
          so_ygd_my_seat(&s, "u-1") == 0 && std::string(s.mode) == "doubles" && !s.searching);
    json w = {{"t", "lobby"}, {"party", {{"playing", false}, {"queueing", {{"id", "g1234"}, {"n", 1}, {"mode", "doubles"}, {"queue", "casual"}, {"players", 4}, {"minPlayers", 2}}}}}};
    lb::SearchParty party; party.observe(w);
    const std::string wt = w.dump();
    SoYgdParty p;
    CHECK(so_json_parse(&doc, wt.c_str(), wt.size()) == 0 && so_ygd_party(&doc, &p) == 1);
    CHECK(party.generation == p.gen && party.humans == p.n && party.queue == "casual" && p.casual);
    w["party"]["queueing"]["queue"] = "ranked";
    party.observe(w);
    const std::string wr = w.dump();
    CHECK(so_json_parse(&doc, wr.c_str(), wr.size()) == 0 && so_ygd_party(&doc, &p) == 1 && party.generation.empty() && !p.gen[0]);
  }

  // the match room: every team order, every pick, against SelectionAgreement + plan + colours + apply
  std::mt19937 rng(7);
  int plans = 0;
  for (int round = 0; round < 400; ++round) {
    const char* conns[4] = {"c-a", "c-b", "c-c", "c-d"};
    const char* ids[4] = {"u-a", "u-b", "u-c", "u-d"};
    int team[4] = {0, 0, 1, 1};
    std::shuffle(team, team + 4, rng);
    std::vector<int> order = {0, 1, 2, 3};
    std::shuffle(order.begin(), order.end(), rng);
    json seats = json::array(), participants = json::array();
    for (int i : order) seats.push_back({{"kind", "player"}, {"team", team[i]}, {"of", conns[i]}, {"local", 0}});
    for (int i = 0; i < 4; ++i) participants.push_back({{"id", ids[i]}, {"connectionId", conns[i]}, {"localIndex", 0}, {"name", std::string("P") + char('1' + i)}});
    const uint32_t seed = rng();
    const int me = rng() % 4;
    std::vector<json> frames;
    frames.push_back({{"t", "welcome"}, {"me", conns[me]}, {"host", conns[0]}, {"revision", 3}, {"room", {{"seats", seats}}}, {"participants", participants}});
    int ch[4], color[4];
    for (int i = 0; i < 4; ++i) {
      ch[i] = rng() % 26; color[i] = rng() % 6;
      json sel = {{"kind", "mu-selection"}, {"v", 1}, {"mode", "doubles"}, {"settingsDigest", settings}, {"cardDigest", SO_YGD_CARD}, {"squadBudget", ""},
                  {"picks", json::array({json{{"local", 0}, {"char", ch[i]}, {"color", color[i]}, {"team", 0}, {"level", 0}}})}};
      frames.push_back({{"t", "msg"}, {"from", conns[i]}, {"d", sel}});
    }
    frames.push_back({{"t", "start"}, {"matchId", "m-" + std::to_string(round)}, {"seed", seed}});
    lb::SelectionAgreement agreement;
    agreement.mode = "doubles"; agreement.settings = settings; agreement.card = SO_YGD_CARD;
    SoYgdAgree a; so_ygd_agree_init(&a);
    for (const auto& f : frames) {
      agreement.observe(f);
      // as a relay that re-serialises (Python's json.dumps: spaces, keys in another order) passes it on
      std::string text = f.dump(1);
      if (round % 2) { json r = json::object(); for (auto it = f.rbegin(); it != f.rend(); ++it) r[it.key()] = it.value(); text = r.dump(-1, ' ', false); text = std::string(" ") + text + " "; }
      SoJson doc;
      CHECK(so_json_parse(&doc, text.c_str(), text.size()) == 0);
      so_ygd_agree_observe(&a, &doc);
    }
    agreement.me = conns[me];
    lb::Setup setup;
    const bool built = agreement.setup(&setup);
    SoYgdPlan wp;
    const int res = so_ygd_agree_plan(&a, ids[me], d, 1, &wp);
    CHECK(built == (res == 0));
    if (built != (res == 0)) if (round < 2) std::printf("round %d: mu %d wii %d (%s) picks %d [%s] vs [%s]\n", round, built, res, wp.why, a.npicks, a.npicks ? a.picks[0].settings : "", d);
    if (!built) continue;
    const lb::Plan plan = lb::plan(setup, ids[me], settings, SO_YGD_CARD);
    CHECK(plan.ok && wp.ok);
    if (!plan.ok) { std::printf("plan refused: %s\n", plan.why.c_str()); continue; }
    ++plans;
    CHECK(plan.local_port == wp.local_port && plan.stage == wp.stage && plan.ports == wp.ports && plan.seed == wp.seed &&
          plan.match_id == wp.match_id && plan.machines == wp.machines);
    CHECK(lb::setup_digest(plan) == wp.digest && lb::inputs_hash(plan) == wp.inputs);
    { static int shown = 0; if (lb::setup_digest(plan) != wp.digest && shown++ < 1) std::printf("frozen mu: %s\n", plan.frozen.dump().c_str()); }
    for (int port = 0; port < 4; ++port)
      CHECK(plan.port[port].id == wp.port[port].id && plan.port[port].connection_id == wp.port[port].conn &&
            plan.port[port].pick.ch == wp.port[port].ch && plan.port[port].pick.color == wp.port[port].color &&
            plan.port[port].pick.team == wp.port[port].team && plan.port[port].name == wp.port[port].name);
    static int shown = 0; if (failures && shown++ < 1)
      for (int port = 0; port < 4; ++port)
        std::printf("port %d mu %s %s ch%d c%d t%d | wii %s %s ch%d c%d t%d\n", port, plan.port[port].id.c_str(), plan.port[port].connection_id.c_str(),
                    plan.port[port].pick.ch, plan.port[port].pick.color, plan.port[port].pick.team, wp.port[port].id, wp.port[port].conn,
                    wp.port[port].ch, wp.port[port].color, wp.port[port].team);
    // colours from each machine's selection team_id, then the block
    lb::Plan doubles = plan; doubles.doubles = true;
    std::array<int, lb::kSeats> sent;
    int wsent[4];
    for (int port = 0; port < 4; ++port) sent[port] = wsent[port] = (int)(rng() % 5) - 1;
    const auto colors = lb::doubles_colors(doubles, sent);
    u8 wc[2];
    so_ygd_colors(&wp, wsent, wc);
    CHECK(colors[0] == wc[0] && colors[1] == wc[1]);
    uint8_t block[0x138], wblock[0x138];
    for (auto& x : block) x = (uint8_t)rng();
    std::memcpy(wblock, block, sizeof block);
    CHECK(lb::apply(doubles, block, sizeof block, 0, nullptr, &colors));
    so_ygd_apply(&wp, wblock, wc);
    CHECK(std::memcmp(block, wblock, sizeof block) == 0);
    {
      std::vector<uint8_t> b(block, block + sizeof block);
      for (int i = 0; i < 4; ++i) {
        const size_t r = 0x60 + (size_t)i * 0x24; if (mu_setup_record_hashed(b[r + 1])) continue;
        const uint8_t type = b[r + 1]; std::fill(b.begin() + r, b.begin() + r + 0x24, 0); b[r + 1] = type;
      }
      uint64_t h = mu_fnv64_bytes(MU_FNV64_OFFSET, "mu-setup-1", 10);
      h = mu_fnv64_u8(h, 2); h = mu_fnv64_u8(h, (unsigned)plan.humans);
      for (int i = 0; i < 4; ++i) { h = mu_fnv64_u8(h, (unsigned)i); for (int field : {0x61, 0x60, 0x63, 0x67, 0x69}) h = mu_fnv64_u8(h, b[field + i * 0x24]); }
      h = mu_fnv64_u16(h, (unsigned)((b[0xE] << 8) | b[0xF])); h = mu_fnv64_u32(h, plan.seed); h = mu_fnv64_u16(h, 0);
      h = mu_fnv64_bytes(h, b.data(), b.size()); h = mu_fnv64_bytes(h, b.data(), 0);
      const uint64_t lobby = lb::setup_digest(plan); h = mu_fnv64_u32(h, (uint32_t)(lobby >> 32)); h = mu_fnv64_u32(h, (uint32_t)lobby);
      CHECK(h == so_ygd_setup_hash(&wp, wblock));
    }
    { static int sh = 0; for (int i = 0; i < 0x138 && sh < 6; ++i) if (block[i] != wblock[i]) { std::printf("block %03x mu %02x wii %02x\n", i, block[i], wblock[i]); ++sh; } }
  }
  std::printf("yg_dbl_mu: %d checks, %d plans compared: %s\n", checks, plans, failures ? "FAIL" : "ok");
  return failures ? 1 : 0;
}
