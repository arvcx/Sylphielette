#include "Scripting/LuaRuntime.hpp"

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

#include "Core/Logger.hpp"

namespace zephyr::scripting {

Status LuaRuntime::validateSource(std::string_view source, const std::string& name) {
    if (state_ == nullptr) return Error(ErrorCode::LUA_RUNTIME_ERROR, "cannot create a Lua state");
    const std::string chunkName = "=" + name;
    const int result = luaL_loadbufferx(state_, source.data(), source.size(), chunkName.c_str(), "t");
    if (result == LUA_OK) {
        lua_pop(state_, 1);
        return Status::ok();
    }
    const char* message = lua_tostring(state_, -1);
    const Error error(result == LUA_ERRSYNTAX ? ErrorCode::LUA_SYNTAX_ERROR
                                               : ErrorCode::LUA_RUNTIME_ERROR,
                      message != nullptr ? message : "cannot load Lua source");
    lua_pop(state_, 1);
    return error;
}

namespace {

constexpr const char* kSubsystem = "scripting.lua";
constexpr const char* kInstanceRegistry = "zephyr.objects";
/// Registry key anchoring the cooperative coroutine: a raw pointer would dangle
/// as soon as the collector ran.
constexpr const char* kCooperativeRegistry = "zephyr.cooperative";
/// Registry key holding the instruction counter.
constexpr const char* kInstructionCounter = "zephyr.instructions";
/// Instructions between two hook calls. A count of 0 would leave the hook
/// counting down from zero instead: it would fire only after the counter
/// underflowed, so the budget would never be enforced.
constexpr int kHookGranularity = 1000;
constexpr const char* kSandboxMarker = "zephyr_sandboxed";

/// A userdata wrapper: the payload is a stable id into the runtime registry
/// table, so a stale pointer can never be dereferenced after an object died.
struct ObjectRef {
    int id = 0;
};

void* luaRealloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    auto* limit = static_cast<size_t*>(ud);
    if (nsize == 0) {
        std::free(ptr);
        return nullptr;
    }
    const size_t actual = (osize == 0 || ptr == nullptr) ? 0 : osize;
    // The old block is released as part of the realloc, so the budget only has to
    // cover the live total afterwards, not actual + nsize.
    const size_t remaining = *limit > actual ? *limit - actual : 0;
    if (*limit != 0 && nsize > remaining) {
        return nullptr;   // allocation refused: Lua raises an out of memory error
    }
    void* next = std::realloc(ptr, nsize);
    if (next != nullptr) {
        *limit = remaining + nsize;
    }
    return next;
}

LuaRuntime* runtimeOf(lua_State* lua) {
    lua_getfield(lua, LUA_REGISTRYINDEX, "zephyr.runtime");
    auto* runtime = static_cast<LuaRuntime*>(lua_touserdata(lua, -1));
    lua_pop(lua, 1);
    return runtime;
}

/// Instruction budget hook. Raises a normal Lua error so the script unwinds
/// through its own pcall like any other error.
void budgetHook(lua_State* lua, lua_Debug* /*debug*/) {
    LuaRuntime* runtime = runtimeOf(lua);
    if (runtime != nullptr && runtime->interrupted()) {
        const std::string reason = runtime->lastError();
        luaL_error(lua, "script interrupted: %s", reason.c_str());
    }
}

void countHook(lua_State* lua, lua_Debug* /*debug*/) {
    LuaRuntime* runtime = runtimeOf(lua);
    if (runtime == nullptr) {
        return;
    }
    const ScriptRuntimeConfig& config = runtime->config();
    if (config.instructionBudget == 0) {
        return;
    }
    if (runtime->countInstructions(lua, kHookGranularity) > config.instructionBudget) {
        // lua_pushvfstring only understands %d, so the budget is formatted as a
        // Lua integer: %llu would end up in the message verbatim.
        luaL_error(lua, "script exceeded its instruction budget (%d)",
                   static_cast<lua_Integer>(config.instructionBudget));
    }
    if (runtime->shouldYieldSlice(lua)) lua_yield(lua, 0);
}

/// The scripting layer's own monotonic millisecond clock. sleep() deadlines are
/// recorded and compared with it, so the caller has to pass a value from the
/// same source.
uint64_t nowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

int luaPanic(lua_State* lua) {
    const char* message = lua_tostring(lua, -1);
    LUM_FATAL(kSubsystem, "unprotected error in script: %s", message != nullptr ? message : "unknown");
    return 0;
}

} // namespace

LuaRuntime::LuaRuntime(ScriptRuntimeConfig config) : config_(std::move(config)) {
    memoryLimit_ = new size_t(config_.memoryLimitKb * 1024);
    state_ = lua_newstate(luaRealloc, memoryLimit_, 0);
    if (state_ == nullptr) {
        delete memoryLimit_;
        memoryLimit_ = nullptr;
        LUM_ERROR(kSubsystem, "cannot create a Lua state");
        return;
    }
    lua_atpanic(state_, luaPanic);

    // Remember the runtime and its configuration for the hooks.
    lua_pushlightuserdata(state_, this);
    lua_setfield(state_, LUA_REGISTRYINDEX, "zephyr.runtime");
    lua_pushinteger(state_, 0);
    lua_setfield(state_, LUA_REGISTRYINDEX, "zephyr.instructions");

    // Registry table holding after()/every() timers: an array of
    // { fn=<function>, due=<ms>, interval=<ms|0>, dead=<bool> }.
    lua_newtable(state_);
    lua_setfield(state_, LUA_REGISTRYINDEX, "zephyr.timers");

    installStdlib();
    installSandbox();
}

LuaRuntime::~LuaRuntime() {
    if (state_ != nullptr) {
        lua_close(state_);
        state_ = nullptr;
    }
    // lua_close() does not own the allocator's userdata, so it is freed here.
    delete memoryLimit_;
    memoryLimit_ = nullptr;
}

void LuaRuntime::setConfig(const ScriptRuntimeConfig& config) {
    std::lock_guard lock(mutex_);
    config_ = config;
}

void LuaRuntime::installStdlib() {
    luaL_openlibs(state_);
    if (state_ == nullptr) {
        return;
    }

    // Script identity, so scripts can log a stable name.
    lua_pushstring(state_, kSandboxMarker);
    lua_setglobal(state_, "__ZEPHYR_SANDBOXED");

    applyHook(state_);

    lua_pushboolean(state_, 0);
    lua_setglobal(state_, "__zephyr_waiting");
}

void LuaRuntime::installSandbox() {
    // Remove the parts of the standard library a bot script has no business
    // touching. Everything the bindings need is added back explicitly.
    static const char* kRemoved[] = {
        "io",      "os",       "package", "loadfile", "dofile", "load", "loadstring",
        "require", "collectgarbage", "debug", "rawequal", "rawget", "rawset", "rawlen",
        "setmetatable", "getmetatable", "module", "string.dump", "next",
    };
    for (const char* name : kRemoved) {
        lua_pushnil(state_);
        lua_setglobal(state_, name);
    }

    if (!config_.allowOsInfo) {
        lua_pushnil(state_);
        lua_setglobal(state_, "os");
    }
}

Result<std::string> LuaRuntime::run(std::string_view source, std::string_view chunkName) {
    if (state_ == nullptr) {
        return Error(ErrorCode::LUA_RUNTIME_ERROR, "Lua state is not available");
    }
    clearInterrupt();
    resetInstructionBudget();

    const std::string name = "=" + std::string(chunkName);
    if (luaL_loadbuffer(state_, source.data(), source.size(), name.c_str()) != LUA_OK) {
        lastError_ = lua_tostring(state_, -1) != nullptr ? lua_tostring(state_, -1) : "load failed";
        lua_pop(state_, 1);
        const bool syntax = lastError_.find("syntax error") != std::string::npos ||
                            lastError_.find("<eof>") != std::string::npos;
        return Error(syntax ? ErrorCode::LUA_SYNTAX_ERROR : ErrorCode::LUA_RUNTIME_ERROR, lastError_);
    }

    const int base = lua_gettop(state_);
    if (lua_pcall(state_, 0, 0, 0) != LUA_OK) {
        lastError_ = lua_tostring(state_, -1) != nullptr ? lua_tostring(state_, -1) : "runtime error";
        lua_pop(state_, 1);
        lua_settop(state_, base);
        return Error(ErrorCode::LUA_RUNTIME_ERROR, lastError_);
    }
    lua_settop(state_, base);
    lastError_.clear();
    return std::string{};
}

Result<std::string> LuaRuntime::runCooperative(std::string_view source, std::string_view chunkName) {
    if (state_ == nullptr) {
        return Error(ErrorCode::LUA_RUNTIME_ERROR, "Lua state is not available");
    }
    clearInterrupt();
    abandonCooperative();
    resetInstructionBudget();

    const std::string name = "=" + std::string(chunkName);
    if (luaL_loadbuffer(state_, source.data(), source.size(), name.c_str()) != LUA_OK) {
        lastError_ = lua_tostring(state_, -1) != nullptr ? lua_tostring(state_, -1) : "load failed";
        lua_pop(state_, 1);
        const bool syntax = lastError_.find("syntax error") != std::string::npos ||
                            lastError_.find("<eof>") != std::string::npos;
        return Error(syntax ? ErrorCode::LUA_SYNTAX_ERROR : ErrorCode::LUA_RUNTIME_ERROR, lastError_);
    }

    // The thread is anchored in the registry, so the main stack stays clean.
    lua_State* thread = lua_newthread(state_);
    lua_setfield(state_, LUA_REGISTRYINDEX, kCooperativeRegistry);
    cooperative_ = thread;
    applyHook(thread);

    lua_pushvalue(state_, -1);
    lua_xmove(state_, thread, 1);
    lua_pop(state_, 1);   // the loaded chunk on the main state

    // lua_resume takes an int* for the result count in Lua 5.4 and later.
    int resultCount = 0;
    beginCooperativeSlice();
    const int code = lua_resume(thread, state_, 0, &resultCount);
    if (code == LUA_YIELD) {
        suspended_ = true;
        const lua_Integer requested = resultCount > 0 ? lua_tointeger(thread, -1) : 0;
        lua_pop(thread, resultCount);
        wakeAtMs_ = nowMs() + (requested > 0 ? static_cast<uint64_t>(requested) : 0);
        publishWaitingFlag();
        lastError_.clear();
        return std::string{};
    }
    if (code != LUA_OK) {
        lastError_ = lua_tostring(thread, -1) != nullptr ? lua_tostring(thread, -1) : "runtime error";
        lua_pop(thread, 1);
        releaseCooperative();
        return Error(ErrorCode::LUA_RUNTIME_ERROR, lastError_);
    }

    // The chunk finished straight away.
    releaseCooperative();
    lastError_.clear();
    return std::string{};
}

Result<std::string> LuaRuntime::resumeCooperative(uint64_t now) {
    if (state_ == nullptr || cooperative_ == nullptr) {
        return Error(ErrorCode::LUA_RUNTIME_ERROR, "no cooperative script is loaded");
    }
    if (!suspended_) {
        return std::string{};
    }
    clearInterrupt();
    beginCooperativeSlice();

    int resultCount = 0;
    const int code = lua_resume(cooperative_, state_, 0, &resultCount);
    if (code == LUA_YIELD) {
        const lua_Integer requested = resultCount > 0 ? lua_tointeger(cooperative_, -1) : 0;
        lua_pop(cooperative_, resultCount);
        suspended_ = true;
        wakeAtMs_ = now + (requested > 0 ? static_cast<uint64_t>(requested) : 0);
        publishWaitingFlag();
        lastError_.clear();
        return std::string{};
    }

    suspended_ = false;
    wakeAtMs_ = 0;
    if (code != LUA_OK) {
        lastError_ = lua_tostring(cooperative_, -1) != nullptr ? lua_tostring(cooperative_, -1)
                                                               : "runtime error";
        lua_pop(cooperative_, 1);
        releaseCooperative();
        return Error(ErrorCode::LUA_RUNTIME_ERROR, lastError_);
    }

    releaseCooperative();
    lastError_.clear();
    return std::string{};
}

void LuaRuntime::abandonCooperative() {
    releaseCooperative();
    if (state_ != nullptr) {
        publishWaitingFlag();
    }
}

void LuaRuntime::clearTimers() {
    if (state_ == nullptr) return;
    lua_pushnil(state_);
    lua_setfield(state_, LUA_REGISTRYINDEX, "zephyr.timers");
}

void LuaRuntime::resetInstructionBudget() {
    if (state_ == nullptr) return;
    lua_pushinteger(state_, 0);
    lua_setfield(state_, LUA_REGISTRYINDEX, kInstructionCounter);
}

uint64_t LuaRuntime::countInstructions(lua_State* target, uint64_t count) {
    if (target == cooperative_) return cooperativeInstructions_ += count;
    lua_getfield(target, LUA_REGISTRYINDEX, kInstructionCounter);
    const auto steps = static_cast<uint64_t>(lua_tointeger(target, -1)) + count;
    lua_pop(target, 1);
    lua_pushinteger(target, static_cast<lua_Integer>(steps));
    lua_setfield(target, LUA_REGISTRYINDEX, kInstructionCounter);
    return steps;
}

void LuaRuntime::beginCooperativeSlice() {
    if (!yieldedForSlice_) cooperativeInstructions_ = 0;
    yieldedForSlice_ = false;
    sliceDeadline_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(3);
}

bool LuaRuntime::shouldYieldSlice(lua_State* target) {
    if (target != cooperative_ || !lua_isyieldable(target) ||
        std::chrono::steady_clock::now() < sliceDeadline_) return false;
    yieldedForSlice_ = true;
    return true;
}

void LuaRuntime::releaseCooperative() {
    cooperative_ = nullptr;
    suspended_ = false;
    yieldedForSlice_ = false;
    wakeAtMs_ = 0;
    if (state_ != nullptr) {
        lua_pushnil(state_);
        lua_setfield(state_, LUA_REGISTRYINDEX, kCooperativeRegistry);
    }
}

void LuaRuntime::applyHook(lua_State* target) {
    if (target != nullptr && config_.instructionBudget > 0) {
        lua_sethook(target, countHook, LUA_MASKCOUNT, kHookGranularity);
    } else if (target != nullptr) {
        lua_sethook(target, nullptr, 0, 0);
    }
}

void LuaRuntime::publishWaitingFlag() {
    if (state_ == nullptr) {
        return;
    }
    lua_pushboolean(state_, suspended_ ? 1 : 0);
    lua_setglobal(state_, "__zephyr_waiting");
}

Result<std::string> LuaRuntime::call(std::string_view functionName, int argumentCount) {
    if (state_ == nullptr) {
        return Error(ErrorCode::LUA_RUNTIME_ERROR, "Lua state is not available");
    }
    lua_getglobal(state_, std::string(functionName).c_str());
    if (!lua_isfunction(state_, -1)) {
        lua_pop(state_, 1);
        return Error(ErrorCode::LUA_MODULE_ERROR, "no such function: " + std::string(functionName));
    }
    lua_insert(state_, -(argumentCount + 1));
    const int base = lua_gettop(state_) - argumentCount - 1;

    if (lua_pcall(state_, argumentCount, 0, 0) != LUA_OK) {
        lastError_ = lua_tostring(state_, -1) != nullptr ? lua_tostring(state_, -1) : "runtime error";
        lua_pop(state_, 1);
        lua_settop(state_, base);
        return Error(ErrorCode::LUA_RUNTIME_ERROR, lastError_);
    }
    lua_settop(state_, base);
    return std::string{};
}

Result<std::string> LuaRuntime::runDueTimers(uint64_t nowMs) {
    if (state_ == nullptr) {
        return std::string{};
    }
    // Collect the first due, live timer by copying its function into a registry
    // reference, so the timer table is never held open across the call. The old
    // version left the table and the entry on the stack across lua_pcall, which
    // is what hung it.
    int functionRef = LUA_NOREF;
    {
        lua_getfield(state_, LUA_REGISTRYINDEX, "zephyr.timers");
        if (!lua_istable(state_, -1)) {
            lua_pop(state_, 1);
            return std::string{};
        }
        const lua_Integer count = luaL_len(state_, -1);
        for (lua_Integer i = 1; i <= count; ++i) {
            lua_geti(state_, -1, i);
            if (!lua_istable(state_, -1)) {
                lua_pop(state_, 1);
                continue;
            }
            lua_getfield(state_, -1, "dead");
            const bool dead = lua_toboolean(state_, -1) != 0;
            lua_pop(state_, 1);
            lua_getfield(state_, -1, "due");
            const auto due = static_cast<uint64_t>(lua_tointeger(state_, -1));
            lua_pop(state_, 1);
            lua_getfield(state_, -1, "fn");
            const bool dueNow = !dead && lua_isfunction(state_, -1) && nowMs >= due;
            if (dueNow) {
                // Reschedule here, while the entry is on the stack. Leaving it
                // due is what made a one shot `after()` fire on every frame and
                // `every()` ignore its interval: the timer was found due again on
                // the next call.
                lua_pop(state_, 1);   // fn
                lua_getfield(state_, -1, "repeat");
                const bool repeating = lua_toboolean(state_, -1) != 0;
                lua_pop(state_, 1);
                lua_getfield(state_, -1, "interval");
                const auto interval = static_cast<uint64_t>(lua_tointeger(state_, -1));
                lua_pop(state_, 1);
                if (repeating) {
                    lua_pushinteger(state_, static_cast<lua_Integer>(nowMs + interval));
                    lua_setfield(state_, -2, "due");
                } else {
                    lua_pushboolean(state_, 1);
                    lua_setfield(state_, -2, "dead");
                }
                // Reference the function, then drop the whole stack.
                lua_getfield(state_, -1, "fn");
                functionRef = luaL_ref(state_, LUA_REGISTRYINDEX);
                lua_pop(state_, 1);   // entry
                break;
            }
            lua_pop(state_, 2);   // fn, entry
        }
        lua_pop(state_, 1); // timer table
    }
    if (functionRef == LUA_NOREF) {
        return std::string{};
    }
    lua_rawgeti(state_, LUA_REGISTRYINDEX, functionRef);
    luaL_unref(state_, LUA_REGISTRYINDEX, functionRef);
    resetInstructionBudget();
    if (lua_pcall(state_, 0, 0, 0) != LUA_OK) {
        const char* message = lua_tostring(state_, -1);
        const std::string text = message != nullptr ? message : "timer callback error";
        lua_pop(state_, 1);
        return Error(ErrorCode::LUA_RUNTIME_ERROR, text);
    }
    return std::string{};
}

bool LuaRuntime::hasPendingTimers() const {
    if (state_ == nullptr) {
        return false;
    }
    lua_getfield(state_, LUA_REGISTRYINDEX, "zephyr.timers");
    bool pending = false;
    if (lua_istable(state_, -1)) {
        const lua_Integer count = luaL_len(state_, -1);
        for (lua_Integer i = 1; i <= count && !pending; ++i) {
            lua_geti(state_, -1, i);
            if (lua_istable(state_, -1)) {
                lua_getfield(state_, -1, "dead");
                pending = lua_toboolean(state_, -1) == 0;
                lua_pop(state_, 1);
            }
            lua_pop(state_, 1);
        }
    }
    lua_pop(state_, 1);
    return pending;
}

void LuaRuntime::interrupt(std::string reason) {
    interrupted_.store(true);
    interruptReason_ = std::move(reason);
    lastError_ = interruptReason_;
    // The hook is per thread, so a script sleeping inside its coroutine needs
    // one there too before it can observe the interrupt.
    if (state_ != nullptr) {
        lua_sethook(state_, budgetHook, LUA_MASKCOUNT, kHookGranularity);
    }
    if (cooperative_ != nullptr) {
        lua_sethook(cooperative_, budgetHook, LUA_MASKCOUNT, kHookGranularity);
    }
}

void LuaRuntime::pushString(std::string_view value) { lua_pushlstring(state_, value.data(), value.size()); }

void LuaRuntime::pushInteger(int64_t value) { lua_pushinteger(state_, static_cast<lua_Integer>(value)); }

void LuaRuntime::pushBoolean(bool value) { lua_pushboolean(state_, value ? 1 : 0); }

void LuaRuntime::pushNil() { lua_pushnil(state_); }

void LuaRuntime::pushStringMap(const std::vector<std::pair<std::string, std::string>>& entries) {
    lua_newtable(state_);
    for (const auto& [key, value] : entries) {
        lua_pushlstring(state_, key.data(), key.size());
        lua_pushlstring(state_, value.data(), value.size());
        lua_settable(state_, -3);
    }
}

std::string LuaRuntime::toString(int stackIndex) const {
    if (state_ == nullptr) {
        return {};
    }
    const char* text = lua_tostring(state_, stackIndex);
    return text != nullptr ? std::string(text) : std::string();
}

int64_t LuaRuntime::toInteger(int stackIndex, int64_t fallback) const {
    if (state_ == nullptr) {
        return fallback;
    }
    if (lua_isnumber(state_, stackIndex)) {
        return static_cast<int64_t>(lua_tointeger(state_, stackIndex));
    }
    if (lua_isstring(state_, stackIndex)) {
        return static_cast<int64_t>(std::atoll(lua_tostring(state_, stackIndex)));
    }
    return fallback;
}

bool LuaRuntime::toBoolean(int stackIndex, bool fallback) const {
    if (state_ == nullptr) {
        return fallback;
    }
    if (lua_isboolean(state_, stackIndex)) {
        return lua_toboolean(state_, stackIndex) != 0;
    }
    if (lua_isnil(state_, stackIndex)) {
        return fallback;
    }
    return lua_toboolean(state_, stackIndex) != 0;
}

std::string LuaRuntime::traceback() const {
    if (state_ == nullptr) {
        return {};
    }
    luaL_traceback(state_, state_, nullptr, 1);
    const std::string result = lua_tostring(state_, -1) != nullptr ? lua_tostring(state_, -1) : "";
    lua_pop(state_, 1);
    return result;
}

int LuaRuntime::registryIndex() const {
    if (state_ == nullptr) {
        return 0;
    }
    lua_pushstring(state_, kInstanceRegistry);
    lua_rawget(state_, LUA_REGISTRYINDEX);
    if (!lua_istable(state_, -1)) {
        lua_pop(state_, 1);
        lua_newtable(state_);
        lua_pushstring(state_, kInstanceRegistry);
        lua_pushvalue(state_, -2);
        lua_rawset(state_, LUA_REGISTRYINDEX);
    }
    return lua_gettop(state_);
}

} // namespace zephyr::scripting
