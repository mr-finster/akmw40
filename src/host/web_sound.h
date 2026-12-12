#pragma once
#ifdef __EMSCRIPTEN__
#include <SDL3/SDL.h>
#include <emscripten.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

namespace websound {

constexpr int kRing = 8192;
constexpr int kQuantum = 128;
constexpr int kTarget = 512;
constexpr int kTargetStep = 256;
constexpr int kTargetMax = 2048;

alignas(16) inline float g_ring[2 * kRing];
inline int32_t g_state[4];

EM_JS(int, page_start, (float* ring, int frames, int32_t* state), {
  try {
    var AC = window.AudioContext || window.webkitAudioContext;
    if (!AC || typeof AudioWorkletNode === 'undefined' || typeof SharedArrayBuffer === 'undefined') return 0;
    var ctx;
    try { ctx = new AC({ sampleRate: 48000, latencyHint: 'interactive' }); } catch (e) { ctx = new AC(); }
    if (!ctx.audioWorklet) { try { ctx.close(); } catch (e) {} return 0; }
    var code = [
      'class AkOut extends AudioWorkletProcessor {',
      '  constructor(o) {',
      '    super();',
      '    var p = o.processorOptions;',
      '    this.f = new Float32Array(p.mem, p.ring, p.frames * 2);',
      '    this.s = new Int32Array(p.mem, p.state, 4);',
      '    this.n = p.frames;',
      '    this.wet = false;',
      '  }',
      '  process(ins, outs) {',
      '    var L = outs[0][0], R = outs[0][1] || L, f = this.f, s = this.s, n = this.n;',
      '    var r = Atomics.load(s, 1), have = Atomics.load(s, 0) - r;',
      '    if (have < 0) have += n;',
      '    var k = have < L.length ? have : L.length;',
      '    for (var i = 0; i < k; i++) { L[i] = f[2 * r]; R[i] = f[2 * r + 1]; if (++r == n) r = 0; }',
      '    if (k < L.length) { if (this.wet) Atomics.add(s, 2, 1); this.wet = false; } else this.wet = true;',
      '    Atomics.store(s, 1, r);',
      '    Atomics.notify(s, 1);',
      '    return true;',
      '  }',
      '}',
      "registerProcessor('ak-out', AkOut);"
    ].join('\n');
    var A = Module.akAudio = { ctx: ctx, state: 1 };
    var url = URL.createObjectURL(new Blob([code], { type: 'application/javascript' }));
    ctx.audioWorklet.addModule(url).then(function () {
      var node = new AudioWorkletNode(ctx, 'ak-out', { numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2],
        processorOptions: { mem: wasmMemory.buffer, ring: ring, frames: frames, state: state } });
      node.onprocessorerror = function () { console.warn('sound: the worklet stopped'); A.state = -1; try { ctx.close(); } catch (e) {} };
      node.connect(ctx.destination);
      A.node = node;
      A.state = 2;
    }).catch(function (e) {
      console.warn('sound: no worklet (' + e + ')');
      A.state = -1;
      try { ctx.close(); } catch (e2) {}
    });
    var wake = function () { if (A.state > 0 && ctx.state !== 'running') { try { var p = ctx.resume(); if (p && p.catch) p.catch(function () {}); } catch (e) {} } };
    ['keydown', 'mousedown', 'pointerdown', 'touchstart', 'touchend', 'click'].forEach(function (ev) { document.addEventListener(ev, wake, true); });
    document.addEventListener('visibilitychange', function () { if (!document.hidden) wake(); });
    return ctx.sampleRate | 0;
  } catch (e) {
    return 0;
  }
});
EM_JS(int, page_state, (), { return Module.akAudio ? Module.akAudio.state : 0; });
EM_JS(int, page_running, (), { return Module.akAudio && Module.akAudio.ctx.state === 'running' ? 1 : 0; });
EM_JS(double, page_delay_ms, (), {
  var A = Module.akAudio;
  if (!A) return 0;
  return ((A.ctx.baseLatency || 0) + (A.ctx.outputLatency || 0)) * 1000;
});

struct Out {
    int rate = 0;
    std::atomic<int> target{0};
    std::atomic<int> dry{0};

    int open() { return rate = page_start(g_ring, kRing, g_state); }
    bool running() const { return th_.joinable(); }

    void start(SDL_AudioStream* game, SDL_AudioStream* menus) {
        if (running()) return;
        game_ = game, menus_ = menus;
        quit_ = false;
        th_ = std::thread([this] { loop(); });
    }
    void stop() {
        if (!running()) return;
        quit_ = true;
        th_.join();
    }

private:
    static void pull(SDL_AudioStream* st, float* out, int frames) {
        int got = st ? SDL_GetAudioStreamData(st, out, frames * 8) : 0;
        if (got < 0) got = 0;
        memset(reinterpret_cast<char*>(out) + got, 0, size_t(frames) * 8 - got);
    }
    void loop() {
        const auto scaled = [this](int f) { return int(int64_t(f) * rate / 48000); };
        const int step = scaled(kTargetStep), most = scaled(kTargetMax);
        int tgt = scaled(kTarget);
        target = tgt;
        std::vector<float> a(2 * size_t(most)), b(2 * size_t(most));
        int32_t dry_seen = __atomic_load_n(&g_state[2], __ATOMIC_SEQ_CST);
        Uint64 bumped = 0;
        int32_t w = g_state[0];
        while (!quit_) {
            const int32_t r = __atomic_load_n(&g_state[1], __ATOMIC_SEQ_CST);
            if (const int32_t d = __atomic_load_n(&g_state[2], __ATOMIC_SEQ_CST); d != dry_seen) {
                dry += d - dry_seen, dry_seen = d;
                if (const Uint64 now = SDL_GetTicks(); now - bumped >= 500) bumped = now, target = tgt = std::min(tgt + step, most);
            }
            const int want = tgt - ((w - r) & (kRing - 1));
            if (want >= kQuantum) {
                pull(game_, a.data(), want);
                pull(menus_, b.data(), want);
                for (int i = 0; i < want; i++) {
                    g_ring[2 * w] = a[2 * size_t(i)] + b[2 * size_t(i)];
                    g_ring[2 * w + 1] = a[2 * size_t(i) + 1] + b[2 * size_t(i) + 1];
                    w = (w + 1) & (kRing - 1);
                }
                __atomic_store_n(&g_state[0], w, __ATOMIC_SEQ_CST);
            }
            __builtin_wasm_memory_atomic_wait32(&g_state[1], r, 20'000'000);
        }
    }
    SDL_AudioStream* game_ = nullptr;
    SDL_AudioStream* menus_ = nullptr;
    std::atomic<bool> quit_{false};
    std::thread th_;
};

}
#endif
