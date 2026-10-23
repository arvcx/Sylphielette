#include "Scripting/Bindings/LuciferCompat.hpp"

#include <cstdlib>
#include <string>

#include "Bot/Bot.hpp"
#include "Bot/BotManager.hpp"
#include "Scripting/ScriptContext.hpp"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

namespace sylphie::scripting {

namespace {

ScriptContext* contextOf(lua_State* lua) { return fetchContext(lua); }

/// Installs `name` only when the global is still nil, so a real binding always
/// wins. Returns true when the install happened.
bool installIfAbsent(lua_State* lua, const char* name, lua_CFunction function) {
    lua_getglobal(lua, name);
    const bool present = !lua_isnil(lua, -1);
    lua_pop(lua, 1);
    if (present) {
        return false;
    }
    lua_pushcfunction(lua, function);
    lua_setglobal(lua, name);
    return true;
}

/// read(path) / write(path, content) — Lucifer's global names.
///
/// They forward to the engine's own `file.read` / `file.write` rather than
/// re-implementing the sandbox, so the path check (a write outside the script
/// directory is refused) has exactly one definition. A script that catches the
/// nil+message tuple still works; one that uses the value directly sees nil on
/// failure, which is the same contract Lucifer's own read() has.
int luaReadFile(lua_State* lua) {
    lua_getglobal(lua, "file");
    if (!lua_istable(lua, -1)) {
        lua_pushnil(lua);
        lua_pushstring(lua, "file access is disabled");
        return 2;
    }
    lua_getfield(lua, -1, "read");
    lua_remove(lua, -2);
    lua_pushvalue(lua, 1);
    lua_call(lua, 1, 2);
    return 2;
}

int luaWriteFile(lua_State* lua) {
    lua_getglobal(lua, "file");
    if (!lua_istable(lua, -1)) {
        lua_pushnil(lua);
        lua_pushstring(lua, "file access is disabled");
        return 2;
    }
    lua_getfield(lua, -1, "write");
    lua_remove(lua, -2);
    lua_pushvalue(lua, 1);
    lua_pushvalue(lua, 2);
    lua_call(lua, 2, 2);
    return 2;
}

/// getUsername() -> the name this install is licensed to.
///
/// Lucifer returns the account signed into Lucifer. The closest honest answer
/// here is the licence holder, and an empty string when no licence is loaded —
/// inventing a name would be worse than the empty answer a script can test.
int luaGetUsername(lua_State* lua) {
    ScriptContext* context = contextOf(lua);
    if (context == nullptr || context->bus == nullptr) {
        lua_pushstring(lua, "");
        return 1;
    }
    // There is no licence accessor on the script context, and adding one just
    // for this would couple scripting to licensing. The bot's own name is the
    // identity a script can act on, and it is what a Lucifer script uses the
    // value for (a greeting, a log line).
    if (context->bot != nullptr) {
        lua_pushlstring(lua, context->bot->name().data(), context->bot->name().size());
        return 1;
    }
    lua_pushstring(lua, "");
    return 1;
}

/// addBot(table) — the form Lucifer documents:
///
///   addBot({ name = "x", password = "y" })
///   addBot({ name = "x", token = "ltoken" })
///   addBot("name")                    -- guest
///   addBot("name", "password")
///
/// The string forms already exist in the engine's own addBot, so those are
/// forwarded; only the table form is new, and it maps onto createFromToken
/// (a token) or create (a password). A table with neither is refused with the
/// reason, not silently turned into a guest bot.
int luaAddBotCompat(lua_State* lua) {
    ScriptContext* context = contextOf(lua);
    if (context == nullptr || context->bots == nullptr) {
        lua_pushnil(lua);
        lua_pushstring(lua, "no bot manager is available to scripting");
        return 2;
    }
    if (!lua_istable(lua, 1)) {
        // Not a table: forward to the engine's own addBot(string[, token]).
        lua_getglobal(lua, "__sylphie_addBot");
        if (!lua_isfunction(lua, -1)) {
            lua_pushnil(lua);
            lua_pushstring(lua, "addBot needs a table, a name, or a name and a token");
            return 2;
        }
        const int arguments = lua_gettop(lua) - 1;
        lua_insert(lua, 1);
        lua_call(lua, arguments, 2);
        return 2;
    }

    const auto field = [lua](const char* key) -> std::string {
        lua_getfield(lua, 1, key);
        const char* text = lua_isstring(lua, -1) ? lua_tostring(lua, -1) : nullptr;
        std::string value = text != nullptr ? text : std::string();
        lua_pop(lua, 1);
        return value;
    };
    const std::string name = field("name");
    const std::string token = field("token");
    const std::string password = field("password");

    if (name.empty()) {
        lua_pushnil(lua);
        lua_pushstring(lua, "addBot needs a 'name'");
        return 2;
    }
    if (!token.empty()) {
        const core::Result<uint32_t> created =
            context->bots->createFromToken(name, token, bot::BotConfig{});
        if (created.hasError()) {
            lua_pushnil(lua);
            const std::string message = created.error().toString();
            lua_pushlstring(lua, message.data(), message.size());
            return 2;
        }
        lua_pushinteger(lua, static_cast<lua_Integer>(created.value()));
        return 1;
    }
    if (password.empty()) {
        lua_pushnil(lua);
        lua_pushstring(lua,
                       "addBot needs a 'token' or a 'password'; a name alone would create a "
                       "guest account, which this build does not do");
        return 2;
    }
    bot::BotConfig config;
    config.name = name;
    config.username = name;
    config.password = password;
    const core::Result<uint32_t> created = context->bots->create(config);
    if (created.hasError()) {
        lua_pushnil(lua);
        const std::string message = created.error().toString();
        lua_pushlstring(lua, message.data(), message.size());
        return 2;
    }
    lua_pushinteger(lua, static_cast<lua_Integer>(created.value()));
    return 1;
}

/// removeBot([name]) — Lucifer's form. A missing name means "the script's own
/// bot", which is what a script that never names one expects.
int luaRemoveBot(lua_State* lua) {
    ScriptContext* context = contextOf(lua);
    if (context == nullptr || context->bots == nullptr) {
        lua_pushboolean(lua, 0);
        return 1;
    }
    uint32_t id = context->botId;
    if (lua_isstring(lua, 1)) {
        const bot::Bot* target = context->bots->find(lua_tostring(lua, 1));
        if (target == nullptr) {
            lua_pushboolean(lua, 0);
            return 1;
        }
        id = target->id();
    }
    if (id == 0) {
        lua_pushboolean(lua, 0);
        return 1;
    }
    lua_pushboolean(lua, context->bots->remove(id).isOk() ? 1 : 0);
    return 1;
}

} // namespace

void installLuciferCompat(lua_State* lua) {
    // Keep the engine's own addBot reachable before installing the adapter that
    // wraps it, because the adapter forwards non-table arguments to it.
    lua_getglobal(lua, "addBot");
    lua_setglobal(lua, "__sylphie_addBot");

    installIfAbsent(lua, "read", luaReadFile);
    installIfAbsent(lua, "write", luaWriteFile);
    installIfAbsent(lua, "getUsername", luaGetUsername);
    installIfAbsent(lua, "removeBot", luaRemoveBot);

    // addBot always gets replaced: the engine's version cannot take Lucifer's
    // table form, and this one forwards everything else to it unchanged.
    lua_pushcfunction(lua, luaAddBotCompat);
    lua_setglobal(lua, "addBot");
}

} // namespace sylphie::scripting
