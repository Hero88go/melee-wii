// Diagnosis only: Melee Unlocked's own setup digest (yougame_lobby_setup.h setup_digest: nlohmann's dump of the frozen
// setup) and setup_block_hash (slippi_online.cpp, transcribed) over the frozen text and block a Wii logged, so a
// mismatch says which half differs. usage: yg_dbl_hash_probe FROZEN_FILE BLOCK_HEX_FILE HUMANS SEED_HEX [WANT_HEX]
#include "yougame_lobby_setup.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>
using json = nlohmann::json;

static uint64_t block_hash(std::vector<uint8_t> b, unsigned humans, uint32_t seed, uint64_t lobby) {
  for (int i = 0; i < 4; ++i) {
    const size_t r = 0x60 + (size_t)i * 0x24; if (mu_setup_record_hashed(b[r + 1])) continue;
    const uint8_t type = b[r + 1]; std::fill(b.begin() + r, b.begin() + r + 0x24, 0); b[r + 1] = type;
  }
  uint64_t h = mu_fnv64_bytes(MU_FNV64_OFFSET, "mu-setup-1", 10);
  h = mu_fnv64_u8(h, 2); h = mu_fnv64_u8(h, humans);
  for (int i = 0; i < 4; ++i) { h = mu_fnv64_u8(h, (unsigned)i); for (int f : {0x61, 0x60, 0x63, 0x67, 0x69}) h = mu_fnv64_u8(h, b[f + i * 0x24]); }
  h = mu_fnv64_u16(h, (unsigned)((b[0xE] << 8) | b[0xF])); h = mu_fnv64_u32(h, seed); h = mu_fnv64_u16(h, 0);
  h = mu_fnv64_bytes(h, b.data(), b.size()); h = mu_fnv64_bytes(h, b.data(), 0);
  h = mu_fnv64_u32(h, (uint32_t)(lobby >> 32)); return mu_fnv64_u32(h, (uint32_t)lobby);
}

int main(int argc, char** argv) {
  if (argc < 5) return 2;
  std::ifstream ff(argv[1]); std::stringstream fs; fs << ff.rdbuf();
  std::ifstream bf(argv[2]); std::string hex((std::istreambuf_iterator<char>(bf)), {});
  std::vector<uint8_t> b;
  for (size_t i = 0; i + 1 < hex.size(); i += 2) if (isxdigit(hex[i])) b.push_back((uint8_t)std::stoul(hex.substr(i, 2), nullptr, 16));
  const json frozen = json::parse(fs.str());
  const std::string text = frozen.dump();
  uint64_t lobby = mu_fnv64_bytes(MU_FNV64_OFFSET, "mu-lobby-setup-1", 16);
  lobby = mu_fnv64_bytes(lobby, text.data(), text.size());
  lobby = mu_fnv64_u8(lobby, 4);
  std::printf("canonical %s (%zu bytes, the Wii's %zu)\n", text == fs.str() ? "same as the Wii's" : "DIFFERS from the Wii's", text.size(), fs.str().size());
  std::printf("digest %016llx\n", (unsigned long long)lobby);
  std::printf("block %zu bytes, hash %016llx\n", b.size(), (unsigned long long)block_hash(b, (unsigned)atoi(argv[3]), (uint32_t)std::stoul(argv[4], nullptr, 16), lobby));
  if (argc > 5) {
    const uint64_t want = std::stoull(argv[5], nullptr, 16);
    // single-byte suspects: which one byte of the non-record area, changed, gives the desktop's hash?
    for (size_t i = 0; i < b.size(); ++i) for (int v = 0; v < 256; ++v) {
      auto c = b; c[i] = (uint8_t)v;
      if (block_hash(c, (unsigned)atoi(argv[3]), (uint32_t)std::stoul(argv[4], nullptr, 16), lobby) == want)
        std::printf("byte %03zx %02x -> %02x gives the desktop's hash\n", i, b[i], v);
    }
  }
  return 0;
}
