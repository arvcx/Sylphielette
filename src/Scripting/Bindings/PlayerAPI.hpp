#pragma once

// Player bindings: getLocal(), getPlayer(id), getPlayers().

struct lua_State;

namespace sylphie::scripting {
void installPlayerApi(::lua_State* lua);
}
