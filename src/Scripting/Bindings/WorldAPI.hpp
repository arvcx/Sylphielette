#pragma once

// World bindings: getWorld(), getTile(x, y), getTiles(), getObjects().

struct lua_State;

namespace sylphie::scripting {
void installWorldApi(::lua_State* lua);
}
