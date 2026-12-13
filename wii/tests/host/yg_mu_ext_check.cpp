// Melee Unlocked's own code against the Wii's bytes, for what a YouGame match adds on the Wii:
//  - Ranked's room key and rules digest (yougame_ranked_rules.h, yougame_compatibility.h; built with
//    -DYOUGAME_RANKED_BRANCH=1, as Melee Unlocked's releases are) = SO_YG_COMPAT_RANKED, SO_MU_RANKED_DIGEST;
//  - chat lines made by chat_wire.h encode() read by so_mu_chat_decode;
//  - the Wii's build message read in slippi_net.cpp's NP_MSG_MU_BUILD order (its reader is a NetplayClient
//    member, so the order is followed here field for field: version, port, mod view, fingerprint, name, caps,
//    digest, shield, caps2, caps3, colours, caps4).
// usage: g++ -std=c++17 -DMU_SQUAD=1 -DYOUGAME_RANKED_BRANCH=1 -I$MU/port/runtime/hle -I$MU/port/runtime -I$MU/port/third_party
//        -Iwii/src/slippi -Iwii/tests/host yg_mu_ext_check.cpp so_mu_wire.o
#include "yougame_ranked_rules.h"
#include "yougame_compatibility.h"
#include "yougame_squad.h"
#include "chat_wire.h"
#include <cstdio>
#include <cstring>
extern "C" {
#include "so_mu_wire.h"
#include "so_yg_msg.h"
}

static int failures;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

int main() {
  // Ranked's identity
  const auto rules = yougame::ranked_rules::vanilla();
  const std::string digest = yougame::ranked_rules::branch_digest(rules.digest);
  CHECK(digest == SO_MU_RANKED_DIGEST);
  // as a release builds them: MU_SQUAD=1 (Squad Strike) and YOUGAME_RANKED_BRANCH=1; mode 0 Ranked, 1 Unranked, 2 Direct
  const auto key = [&](int mode) {
    return yougame::squad::compatibility(yougame::pool_version(), false, "", false, mode == 0 ? digest : "", yougame::compat_tag, mode,
                                         false, "");
  };
  CHECK(key(0) == SO_YG_COMPAT_RANKED);
  CHECK(key(1) == SO_YG_COMPAT && key(2) == SO_YG_COMPAT);
  // the Wii's stage list for these screens (so_exi.c default_stages) is Ranked's pool
  const std::vector<uint16_t> wii_stages = {0x2, 0x3, 0x8, 0x1C, 0x1F, 0x20};
  CHECK(rules.stages == wii_stages);
  std::printf("yg_mu_ext: ranked key %s, digest %.8s: %s\n", SO_YG_COMPAT_RANKED, digest.c_str(), failures ? "FAIL" : "ok");

  // chat lines
  {
    chat::wire::Message m;
    m.sender = 1; m.to = 0; m.seq = 0x1234; m.text = "gg  wp :fox: caf\xC3\xA9";
    const auto bytes = chat::wire::encode(m);
    SoMuChat c;
    CHECK(so_mu_chat_decode(bytes.data(), (u32)bytes.size(), &c) == 0);
    CHECK(c.sender == 1 && c.seq == 0x1234 && !c.team && std::strcmp(c.text, "gg wp :fox: caf?") == 0);
    chat::wire::Message t; t.team = true; t.sender = 5; t.to = 0x05; t.text = std::string(120, 'x');
    const auto tb = chat::wire::encode(t);
    CHECK(so_mu_chat_decode(tb.data(), (u32)tb.size(), &c) == 0 && c.team && c.sender == 5 && c.to == 5 &&
          std::strlen(c.text) == 120);
    auto bad = bytes; bad[3] = 2; CHECK(so_mu_chat_decode(bad.data(), (u32)bad.size(), &c) < 0);
    bad = bytes; bad[4] = 2; CHECK(so_mu_chat_decode(bad.data(), (u32)bad.size(), &c) < 0);
    bad = bytes; bad[5] = 6; CHECK(so_mu_chat_decode(bad.data(), (u32)bad.size(), &c) < 0);
    bad = bytes; bad.pop_back(); CHECK(so_mu_chat_decode(bad.data(), (u32)bad.size(), &c) < 0);
    chat::wire::Message empty; const auto eb = chat::wire::encode(empty);
    CHECK(so_mu_chat_decode(eb.data(), (u32)eb.size(), &c) < 0);
  }
  std::printf("yg_mu_ext: chat lines from chat_wire.h: %s\n", failures ? "FAIL" : "ok");

  // the build message, read as slippi_net.cpp reads NP_MSG_MU_BUILD
  for (int ranked = 0; ranked < 2; ++ranked) {
    u8 msg[128];
    const u32 n = so_mu_build_msg(msg, sizeof msg, 1, ranked ? SO_MU_RANKED_DIGEST : nullptr, SO_MU_CAPS4_CHAT);
    CHECK(n > 0);
    size_t at = 0;
    bool ok = true;
    const auto rd = [&](uint8_t& v) { if (at >= n) { ok = false; v = 0; return false; } v = msg[at++]; return true; };
    uint8_t id, m, u, b, version, port, mod_view, fp_len, name_len, ch;
    rd(id); rd(m); rd(u); rd(b); rd(version); rd(port); rd(mod_view); rd(fp_len);
    CHECK(ok && id == SO_MU_MSG_BUILD && m == 'M' && u == 'U' && b == 'B' && version == 1 && port == 1 && mod_view == 0);
    for (uint8_t i = 0; i < fp_len; ++i) rd(ch);
    rd(name_len);
    CHECK(name_len == 17 && at + name_len <= n && std::string((const char*)msg + at, name_len) == "Melee for the Wii");
    CHECK(!so_mu_build_msg(msg, n - 1, 1, ranked ? SO_MU_RANKED_DIGEST : nullptr, SO_MU_CAPS4_CHAT));
    for (uint8_t i = 0; i < name_len; ++i) rd(ch);
    uint8_t caps = 0; rd(caps);
    std::string rules_digest;
    if (caps & 8) for (int i = 0; i < 64; ++i) { rd(ch); rules_digest.push_back((char)ch); }
    uint8_t has_shield = 0; rd(has_shield);
    uint8_t caps2 = 0; rd(caps2);
    uint8_t caps3 = 0; const bool has_caps3 = caps2 && rd(caps3);
    uint8_t c1 = 0, c2 = 0; const bool has_colours = has_caps3 && rd(c1) && rd(c2);
    uint8_t caps4 = 0; const bool has_caps4 = has_colours && rd(caps4);
    CHECK(ok && at == n && has_caps4);
    CHECK((caps4 & SO_MU_CAPS4_CHAT) && !(caps4 & SO_MU_CAPS4_VOICE) && caps3 == 0 && has_shield == 0);
    CHECK((caps & 0x07) == 0);   // no early inputs, no pings, not Static
    // the ranked gate: peer_verdict(local digest, received, remote digest)
    CHECK(yougame::ranked_rules::peer_verdict(digest, true, rules_digest, false) == (ranked ? 1 : -1));
  }
  std::printf("yg_mu_ext: build message, ranked rules verdict: %s\n", failures ? "FAIL" : "ok");

  CHECK(so_mu_badge("dev-b#000") == 1 && so_mu_badge("DEV-A#000") == 1 && so_mu_badge("DEV-D#000") == 2 &&
        so_mu_badge("dev-c#000") == 4 && so_mu_badge("DEV-E#000") == 0 && so_mu_badge("DEV-F#000") == 0 && so_mu_badge("") == 0 && so_mu_badge(nullptr) == 0);
  std::printf("yg_mu_ext_check: %s\n", failures ? "FAILED" : "ok");
  return failures ? 1 : 0;
}
