// Saints Row: The Third: game-specific host code.
//
// Every address belongs to default.xex 0.0.0.3 with title update 3 (0.0.4.3), as pinned in
// disc-manifest.json.

#include "sr3_pch.h"

#include <sched.h>
#include <time.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <unordered_set>

// The XDK Direct3D library waits for the GPU (ring buffer space, fences) in loops that call
// sub_82982F70 with a wait record (+0 device, +8 last fence seen, +12 tick count at that time). It
// pauses with 32 db16cyc instructions, checks for a GPU hang, and returns 1 to keep waiting. The pause
// translates to nothing, so a waiting thread would spin a whole core. A check that says "keep waiting"
// yields during the first millisecond of a wait, so short waits end as soon as the GPU catches up, and
// sleeps 0.1 ms at a time after that. Checks of one wait follow each other at once, so a pause of more
// than 2 ms since the last one starts a new wait.
REX_EXTERN(__imp__sub_82982F70);
REX_HOOK_RAW(sub_82982F70) {
  using Clock = std::chrono::steady_clock;
  thread_local u32 wait_record = 0;
  thread_local Clock::time_point wait_started, last_check;
  const u32 record = ctx.r3.u32;
  __imp__sub_82982F70(ctx, base);
  if (ctx.r3.u32 == 0) {
    return;
  }
  const auto now = Clock::now();
  if (record != wait_record || now - last_check > std::chrono::milliseconds(2)) {
    wait_record = record;
    wait_started = now;
  }
  if (now - wait_started < std::chrono::milliseconds(1)) {
    sched_yield();
  } else {
    const timespec pause = {0, 100000};
    nanosleep(&pause, nullptr);
  }
  last_check = Clock::now();
}

namespace sr3 {
void ResetGameFixes();
void SetFrameRate(int fps);
extern void (*g_main_loop_test)(PPCContext& ctx, u8* base);
}

// Thread names. The game names threads from outside (the SetThreadName exception through
// RaiseException, sub_82B48E08). In the runtime a new thread stores its own first name before
// it enters guest code; when both happen at the same moment, the same string is freed twice and the
// app aborts (seen in other ports). Names only serve debuggers, so one that arrives before the thread
// has reached its XAPI entry (sub_82B49D20) is dropped. Thread numbers are not used twice in one start.
namespace {
std::mutex g_thread_lock;
std::unordered_set<u32> g_started_threads;
}  // namespace

REX_EXTERN(__imp__sub_82B49D20);
REX_HOOK_RAW(sub_82B49D20) {
  const u32 thread = REX_LOAD_U32(ctx.r13.u32 + 256);
  {
    std::lock_guard guard(g_thread_lock);
    g_started_threads.insert(REX_LOAD_U32(thread + 332));
  }
  __imp__sub_82B49D20(ctx, base);
}

REX_EXTERN(__imp__sub_82B48E08);
REX_HOOK_RAW(sub_82B48E08) {
  constexpr u32 kSetThreadName = 0x406D1388;
  if (ctx.r3.u32 == kSetThreadName && ctx.r5.u32 == 4 && ctx.r6.u32 != 0 &&
      REX_LOAD_U32(ctx.r6.u32) == 0x1000) {
    const u32 target = REX_LOAD_U32(ctx.r6.u32 + 8);
    if (target != ~u32{0}) {
      std::lock_guard guard(g_thread_lock);
      if (!g_started_threads.contains(target)) {
        return;
      }
    }
  }
  __imp__sub_82B48E08(ctx, base);
}

// XContentCreate (sub_829B7F28: user, drive name, content, flags, ...; the overlapped is the second
// argument on the stack). With an overlapped the runtime opens the package after this has returned
// and reads the drive name only then, but the name is in the caller's stack frame. So the call
// comes back when the package is open. That takes 0.1 to 0.3 s for the add-on packages; the runtime
// follows the block chain of every file in them, so a cold hard disk needs up to 10 s.
REX_EXTERN(__imp__sub_829B7F28);
REX_HOOK_RAW(sub_829B7F28) {
  using Clock = std::chrono::steady_clock;
  constexpr u32 kPending = 997;
  const u32 overlapped = REX_LOAD_U32(ctx.r1.u32 + 84);
  __imp__sub_829B7F28(ctx, base);
  if (ctx.r3.u32 != kPending || overlapped == 0) {
    return;
  }
  const auto start = Clock::now();
  while (REX_LOAD_U32(overlapped) == kPending) {
    if (Clock::now() - start > std::chrono::seconds(60)) {
      REXLOG_WARN("XContentCreate did not finish in 60 s");
      break;
    }
    const timespec pause = {0, 1000000};
    nanosleep(&pause, nullptr);
  }
}

// The thread that receives network data (sub_82535600) asks its two sockets for data again and again,
// with a timeout of 0.1 ms that pauses it on a console. Here the answer comes back at once when there is
// no network game, and the thread would spin a whole core. After an answer without data it sleeps 2 ms.
REX_EXTERN(__imp__sub_829298B8);
REX_HOOK_RAW(sub_829298B8) {
  __imp__sub_829298B8(ctx, base);
  if (ctx.r3.s32 <= 0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
}

// XAudio2 mixes on several threads. The first one hands out the work (sub_82BF6200) and waits for the
// others in a loop of db16cyc instructions, which translate to nothing, so it spent up to a fifth of a
// core spinning. It sleeps a moment in each round instead (a midasm_hook in the manifest at 0x82BF62CC).
void Sr3MixerWait() {
  const timespec pause = {0, 20000};
  nanosleep(&pause, nullptr);
}

// The frame rate. The game runs as fast as it can (its V-Sync (Gameplay) option is off at first), and
// its speed does not depend on that: a console is the limit. Here it would heat the phone and arrive
// unevenly, so each pass of the main loop (sub_82259AE0) starts no sooner than one frame after the
// last one while a level is played: 1/30 s, or 1/60 s, the Frame Rate setting. Menus and loading
// screens always get 1/60 s. The top of the game-state stack (depth 0x82E99CDC, entries from 0x82FBC848)
// is 5 in play. SR3_FRAME_RATE in the environment sets the rate on the Mac.
namespace {
std::atomic<int> g_frame_rate = 30;
constexpr u32 kStateDepth = 0x82E99CDC, kStateStack = 0x82FBC848, kInPlay = 5;

bool InPlay(u8* base) {
  const u32 depth = REX_LOAD_U32(kStateDepth);
  return depth < 20 && REX_LOAD_U32(kStateStack + depth * 4) == kInPlay;
}
}  // namespace

void sr3::SetFrameRate(int fps) {
  g_frame_rate = fps;
}

void (*sr3::g_main_loop_test)(PPCContext& ctx, u8* base) = nullptr;

REX_EXTERN(__imp__sub_82259AE0);
REX_HOOK_RAW(sub_82259AE0) {
  using Clock = std::chrono::steady_clock;
  static Clock::time_point next;
  if (sr3::g_main_loop_test != nullptr) {
    sr3::g_main_loop_test(ctx, base);
  }
  if (const int fps = g_frame_rate; fps > 0) {
    const auto frame = std::chrono::nanoseconds(1'000'000'000 / (InPlay(base) ? fps : 60));
    const auto now = Clock::now();
    if (now < next) {
      std::this_thread::sleep_until(next);
      next += frame;
    } else {
      // Late. A little is caught up by the next pass, more is let go.
      next = now - next < frame / 2 ? next + frame : now + frame;
    }
  }
  __imp__sub_82259AE0(ctx, base);
}

// Thread numbers begin again when the game is started a second time in one process (Xenith).
void sr3::ResetGameFixes() {
  std::lock_guard guard(g_thread_lock);
  g_started_threads.clear();
}
