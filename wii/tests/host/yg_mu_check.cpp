// Melee Unlocked's own code on the Wii's messages (built against a Melee
// Unlocked checkout): its compatibility key, its candidate checks
// (yougame_link.cpp, the mu-cand branch), its address and probe parsers.
// usage: yg_mu_check WII_CAND.json WII_PROBE.bin MU_CAND_OUT.json [WII_RELAY.json MU_RELAY_OUT.json]
#include "yougame_compatibility.h"
#include "yougame_transport.h"
#include "yougame_udp.h"
#include "yougame_room_relay.h"
#include <arpa/inet.h>
#include <cstdio>
#include <fstream>
#include <sstream>
using json = nlohmann::json;
static int fails;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s\n", #c); ++fails; } } while (0)
static bool addr_ok(const std::string& s) {  // yougame_link.cpp parse_addr
  size_t colon = s.rfind(':');
  if (colon == std::string::npos) return false;
  in_addr a{};
  const auto port = yougame::udp::port(s.c_str() + colon + 1);
  return port.valid && inet_pton(AF_INET, s.substr(0, colon).c_str(), &a) == 1;
}
int main(int argc, char** argv) {
  // a release's key: a Squad Strike build's ("-sq" on every key, yougame_squad.h)
  const std::string compat = yougame::compatibility_key(yougame::pool_version(), false, "", false, "", "sq");
  std::printf("MU compatibility key (a release, Unranked/Direct): %s\n", compat.c_str());
  CHECK(compat == "mu-any-p2-sq");
  std::stringstream ss; ss << std::ifstream(argv[1]).rdbuf();
  const json m = json::parse(ss.str());
  const json& d = m["d"];
  CHECK(m.value("t", "") == "msg" && m.value("to", "") == "c-mu");
  CHECK(d.value("kind", "") == "mu-cand" && d.value("v", 0) == 2 && d.value("compat", "") == compat);
  CHECK(d.count("token"));                                  // own-UDP candidate (links_mode false)
  CHECK(yougame::transport::seat_without_links(d));         // the whole match takes own UDP
  CHECK(addr_ok(d.value("lan", "")) && addr_ok(d.value("ext", "")));
  const uint64_t theirs = std::strtoull(d.value("token", "").c_str(), nullptr, 16);
  unsigned char b[14]; std::ifstream(argv[2], std::ios::binary).read((char*)b, 14);
  yougame::udp::Probe p{};
  CHECK(yougame::udp::probe(b, 14, p) && p.token == theirs && p.type == 0 && p.player == 1);
  // MU's own candidate for the Wii to read (transport::candidate, direct=false)
  json cand = yougame::transport::candidate(false, compat, "ADA#1", "", "10.0.0.2:50001", "198.51.100.7:50002",
                                            "0123456789abcdef");
  std::ofstream(argv[3]) << json{{"t", "msg"}, {"from", "c-mu"}, {"d", cand}}.dump();
  if (argc > 5) {
    // the Wii's relay frame through Melee Unlocked's own reader, as seat 2
    std::stringstream rs; rs << std::ifstream(argv[4]).rdbuf();
    const json f = json::parse(rs.str());
    int from = 0; std::vector<std::string> got;
    CHECK(yougame::room_relay::entries_for(f, 2, from, got) && from == 1 && got.size() == 2 &&
          got[0] == std::string("\xAA\xBB\xCC") && got[1].size() == 1200);
    std::printf("Wii relay frame -> MU entries_for: from %d, %zu datagram(s) for port 2\n", from, got.size());
    // Melee Unlocked's own frames() for the Wii, as seat 1 to seat 2
    std::deque<yougame::room_relay::Datagram> q;
    q.push_back({2, std::string("\xAA\xBB\xCC")});
    q.push_back({2, std::string(1200, 'x')});
    q.push_back({3, std::string("zz")});
    const auto frames = yougame::room_relay::frames(1, q, 4);
    CHECK(frames.size() == 1);
    std::ofstream(argv[5]) << frames[0].dump();
  }
  std::printf("%s (%d failures)\n", fails ? "FAILED" : "ok", fails);
  return fails != 0;
}
