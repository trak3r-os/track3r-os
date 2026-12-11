// SPDX-License-Identifier: GPL-3.0-or-later
//
// OS-MODSOUND T1: renders one note of an instrument module, from its host shared object, to raw float32 on stdout, for tests/modpreset_render_test.py (the factory presets' render check).
// usage: o3m_render MODULE.so NOTE VELOCITY HOLD_FRAMES TOTAL_FRAMES [ID=VALUE ...]
// The instance starts with every parameter at its default (a preset load takes the defaults for what the file does not name), then each ID=VALUE (a parameter's index in the module's
// table, its value in the unit of module.json). The note is held HOLD_FRAMES (rounded up to the engine's 64-frame blocks), released, and TOTAL_FRAMES are written, mono, at 44.1 kHz.
// Host only. The module is the same source as the .tmod, driven through the ABI as the OS drives it (init, set_param, note_on, render in 64-frame blocks, note_off).
#include <o3os/module/loader.h>
#include <o3os/module/view.h>

#include <dlfcn.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr float kRate = 44100.0f;
float x_exp2(float x) { return std::exp2(x); }
float x_log2(float x) { return std::log2(x); }
float x_sin(float x) { return std::sin(x); }
float x_cos(float x) { return std::cos(x); }
void x_log(const char*) {}

alignas(16) unsigned char g_state[65536];

}  // namespace

int main(int argc, char** argv) {
  if (argc < 6) {
    std::fprintf(stderr, "usage: o3m_render MODULE.so NOTE VELOCITY HOLD_FRAMES TOTAL_FRAMES [ID=VALUE ...]\n");
    return 2;
  }
  void* handle = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
  const o3m_module* m = handle != nullptr ? static_cast<const o3m_module*>(dlsym(handle, "o3m_entry")) : nullptr;
  if (m == nullptr) {
    std::fprintf(stderr, "o3m_render: cannot load %s\n", argv[1]);
    return 2;
  }
  o3m_host host{};
  host.abi_major = O3M_ABI_MAJOR;
  host.abi_minor = O3M_ABI_MINOR;
  host.size = sizeof host;
  host.sample_rate = kRate;
  host.log = x_log;
  host.exp2_f = x_exp2;
  host.log2_f = x_log2;
  host.sin_f = x_sin;
  host.cos_f = x_cos;
  host.draw = o3os::module::draw_api();
  if (m->state_bytes > sizeof g_state || m->init(g_state, &host) != 0) {
    std::fprintf(stderr, "o3m_render: init failed\n");
    return 2;
  }
  for (std::uint32_t i = 0; i < m->param_count; ++i) {
    m->set_param(g_state, i, m->params[i].def);
  }
  const std::uint32_t note = static_cast<std::uint32_t>(std::strtoul(argv[2], nullptr, 10));
  const std::uint32_t vel = static_cast<std::uint32_t>(std::strtoul(argv[3], nullptr, 10));
  std::uint32_t hold = static_cast<std::uint32_t>(std::strtoul(argv[4], nullptr, 10));
  const std::uint32_t total = static_cast<std::uint32_t>(std::strtoul(argv[5], nullptr, 10));
  for (int i = 6; i < argc; ++i) {
    char* eq = nullptr;
    const unsigned long id = std::strtoul(argv[i], &eq, 10);
    if (eq == argv[i] || *eq != '=' || id >= m->param_count) {
      std::fprintf(stderr, "o3m_render: bad parameter argument %s\n", argv[i]);
      return 2;
    }
    m->set_param(g_state, static_cast<std::uint32_t>(id), std::strtof(eq + 1, nullptr));
  }
  hold = (hold + 63u) / 64u * 64u;
  if (hold > total) {
    hold = total;
  }
  std::vector<float> out(total, 0.0f);
  m->note_on(g_state, note, vel, 0);
  for (std::uint32_t at = 0; at < total;) {
    if (at == hold) {
      m->note_off(g_state, note);
    }
    const std::uint32_t limit = at < hold ? hold : total;
    const std::uint32_t n = limit - at < 64u ? limit - at : 64u;
    (void)m->render(g_state, nullptr, out.data() + at, n);
    at += n;
  }
  if (hold == total) {
    m->note_off(g_state, note);
  }
  std::fwrite(out.data(), sizeof(float), out.size(), stdout);
  return 0;
}
