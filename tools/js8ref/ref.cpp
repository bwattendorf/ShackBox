// A command-line driver for JS8Core (github.com/JS8Call-improved/JS8Core,
// MIT), used as a black-box reference for crates/js8: it builds frames,
// reads frames and decodes audio with JS8Core's own code, so ShackBox's
// port can be compared with it. Not part of the firmware. ShackBox's own
// code (MIT); link it with a libjs8core.a built from JS8Core:
//
//   g++ -std=c++20 -O2 -I$JS8CORE/include -I$JS8CORE tools/js8ref/ref.cpp \
//       libjs8core.a -pthread -o js8ref
//
//   js8ref frames MYCALL MYGRID SELECTED SUBMODE FORCEID FORCEDATA TEXT
//       one line a frame: 12 characters, type, 79 tones
//   js8ref tones TYPE COSTAS(0 original, 1 modified) TWELVECHARS
//   js8ref unpack TYPE TWELVECHARS      what each JS8Core unpacker returns
//   js8ref decode SUBMODE(A, B, E) LOW_HZ HIGH_HZ FILE.raw
//       FILE.raw: one slot of 12 kHz signed 16-bit samples, from the slot's
//       start; one line a decode: 12 characters, type, Hz, dt, SNR

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "js8core/decoder.hpp"
#include "js8core/protocol/costas.hpp"
#include "js8core/protocol/varicode.hpp"

using namespace js8core;
namespace vc = js8core::protocol::varicode;

static void print_tones(int type, protocol::CostasArray const& costas, std::string const& text) {
  int tones[79];
  legacy_encode(type, costas, text.c_str(), tones);
  for (int t : tones) std::printf("%d", t);
}

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  std::string cmd = argv[1];
  if (cmd == "frames" && argc == 9) {
    int submode = std::atoi(argv[5]);
    auto frames = vc::build_message_frames(argv[2], argv[3], argv[4], argv[8], std::atoi(argv[6]) != 0,
                                           std::atoi(argv[7]) != 0, submode, nullptr);
    auto costas = protocol::costas(submode == 0 ? protocol::CostasType::Original : protocol::CostasType::Modified);
    for (auto const& f : frames) {
      std::printf("%s %d ", f.first.c_str(), f.second);
      print_tones(f.second, costas, f.first);
      std::printf("\n");
    }
    return 0;
  }
  if (cmd == "tones" && argc == 5) {
    auto costas = protocol::costas(std::atoi(argv[3]) == 0 ? protocol::CostasType::Original
                                                           : protocol::CostasType::Modified);
    print_tones(std::atoi(argv[2]), costas, argv[4]);
    std::printf("\n");
    return 0;
  }
  if (cmd == "unpack" && argc == 4) {
    int type = std::atoi(argv[2]);
    std::string f = argv[3];
    if (type & 4) {
      std::printf("fast|%s\n", vc::unpack_fast_data_message(f).c_str());
      return 0;
    }
    std::printf("data|%s\n", vc::unpack_data_message(f).c_str());
    std::uint8_t t = 0, b3 = 0;
    bool alt = false;
    std::uint16_t num = 0;
    auto hb = vc::unpack_heartbeat_message(f, &t, &alt, &b3);
    std::printf("hb|%d|%d|%d", (int)hb.size(), alt ? 1 : 0, b3);
    for (auto& s : hb) std::printf("|%s", s.c_str());
    std::printf("\n");
    auto cp = vc::unpack_compound_message(f, &t, &num, &b3);
    std::printf("compound|%d|%d|%d", (int)cp.size(), t, num);
    for (auto& s : cp) std::printf("|%s", s.c_str());
    std::printf("\n");
    auto dm = vc::unpack_directed_message(f, &t);
    std::printf("directed|%d", (int)dm.size());
    for (auto& s : dm) std::printf("|%s", s.c_str());
    std::printf("\n");
    return 0;
  }
  if (cmd == "decode" && argc == 6) {
    char sm = argv[2][0];
    int bit = sm == 'A' ? 0 : sm == 'B' ? 1 : 2;
    int secs = sm == 'A' ? 15 : sm == 'B' ? 10 : 30;
    std::FILE* fp = std::fopen(argv[5], "rb");
    if (!fp) return 1;
    DecodeState state;
    state.samples.assign(static_cast<std::size_t>(kJs8NtMax * kJs8RxSampleRate), 0);
    std::size_t got = std::fread(state.samples.data(), 2, state.samples.size(), fp);
    std::fclose(fp);
    (void)got;
    state.params.nfa = std::atoi(argv[3]);
    state.params.nfb = std::atoi(argv[4]);
    state.params.nfqso = (state.params.nfa + state.params.nfb) / 2;
    state.params.nsubmodes = 1 << bit;
    state.params.newdat = true;
    int size = secs * kJs8RxSampleRate;
    if (bit == 0) { state.params.kposA = 0; state.params.kszA = size; }
    if (bit == 1) { state.params.kposB = 0; state.params.kszB = size; }
    if (bit == 2) { state.params.kposE = 0; state.params.kszE = size; }
    legacy_decode(state, [](events::Variant const& ev) {
      if (auto const* d = std::get_if<events::Decoded>(&ev)) {
        std::printf("%s %d %.1f %.2f %d\n", d->data.c_str(), d->type, d->frequency, d->xdt, d->snr);
      }
    });
    return 0;
  }
  return 2;
}
