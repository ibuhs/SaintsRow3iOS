// Commands for the macOS build only; the iOS app does not contain them.
//
// "cmd <Lua>" in the input script (input_script.cpp) runs a line of Lua in the state that holds the
// game's mission scripts, at the start of the next pass of the main loop. The game registers about
// 1,200 functions there (local/tools/luafns.py lists them). What the line returns, or the error, goes
// to the log. A function that waits ("..._do" without "release") has to run in a script thread:
//   cmd function t() teleport("#PLAYER1#", "somewhere") end thread_new("t")
//
// "cmd state" prints the stack of game states (numbers), the one that runs last.
//
// Addresses belong to default.xex 0.0.4.3 (title 5451086D, media 4F438D81).

#include "sr3_pch.h"

#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <rex/logging/log_category.h>

namespace {

constexpr u32 kScriptState = 0x838D2954;  // lua_State*, 0 while no level is loaded

constexpr u32 kStateDepth = 0x82E99CDC;   // index of the top of the stack, -1 when it is empty
constexpr u32 kStateStack = 0x82FBC848;   // state numbers

std::mutex g_lock;
std::vector<std::string> g_commands;

}  // namespace

REX_EXTERN(__imp__sub_829A2750);  // luaL_loadstring(L, text)
REX_EXTERN(__imp__sub_828DA9C8);  // lua_pcall(L, arguments, error function), keeps all results
REX_EXTERN(__imp__sub_828D9FA8);  // lua_tolstring(L, index, length*)

namespace sr3 {
extern void (*g_main_loop_test)(PPCContext& ctx, u8* base);  // game_fixes.cpp
}
static void RunCommands(PPCContext& ctx, u8* base);

void RunEngineCommand(const std::string& text) {
  std::lock_guard lock(g_lock);
  g_commands.push_back(text);
  sr3::g_main_loop_test = RunCommands;
}

static void RunLua(PPCContext& ctx, u8* base, const std::string& text) {
  const u32 state = REX_LOAD_U32(kScriptState);
  if (state == 0) {
    REXLOG_WARN("Lua: no script state, '{}' not run", text);
    return;
  }
  const PPCContext saved = ctx;
  // The text goes on the guest stack, above the frame the calls will use.
  const u32 buffer = (ctx.r1.u32 - static_cast<u32>(text.size()) - 256) & ~u32{15};
  std::memcpy(base + buffer, text.c_str(), text.size() + 1);
  ctx.r1.u64 = buffer - 256;
  REX_STORE_U32(ctx.r1.u32, saved.r1.u32);
  const u32 top = REX_LOAD_U32(state + 8);
  ctx.r3.u64 = state;
  ctx.r4.u64 = buffer;
  __imp__sub_829A2750(ctx, base);
  u32 status = ctx.r3.u32;
  if (status == 0) {
    ctx.r3.u64 = state;
    ctx.r4.u64 = 0;
    ctx.r5.u64 = 0;
    __imp__sub_828DA9C8(ctx, base);
    status = ctx.r3.u32;
  }
  std::string results;
  const u32 count = (REX_LOAD_U32(state + 8) - top) / 16;
  for (u32 i = count; i > 0 && i <= 16; --i) {
    ctx.r3.u64 = state;
    ctx.r4.s64 = -static_cast<int64_t>(i);
    ctx.r5.u64 = 0;
    __imp__sub_828D9FA8(ctx, base);
    results += ctx.r3.u32 ? std::string(" ") + reinterpret_cast<const char*>(base + ctx.r3.u32) : " -";
  }
  REX_STORE_U32(state + 8, top);
  ctx = saved;
  REXLOG_INFO("Lua: {} -> {}{}", text, status == 0 ? "ok" : "error", results);
}

static void PrintState(u8* base) {
  std::string text;
  const int32_t top = static_cast<int32_t>(REX_LOAD_U32(kStateDepth));
  for (int32_t i = 0; i <= top && i < 16; ++i) {
    text += " " + std::to_string(REX_LOAD_U32(kStateStack + i * 4));
  }
  REXLOG_INFO("Lua: state -> ok{}", text);
}

// Runs at the start of each pass of the main loop (game_fixes.cpp).
static void RunCommands(PPCContext& ctx, u8* base) {
  std::vector<std::string> commands;
  {
    std::lock_guard lock(g_lock);
    commands = std::exchange(g_commands, {});
  }
  for (const std::string& command : commands) {
    if (command == "state") {
      PrintState(base);
    } else {
      RunLua(ctx, base, command);
    }
  }
}
