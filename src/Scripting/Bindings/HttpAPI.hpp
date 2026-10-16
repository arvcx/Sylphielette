#pragma once

// HTTP bindings.
//
// Requests are dispatched to the task pool, so a script never blocks a network
// thread. Results arrive through the callback on a later tick.

struct lua_State;

namespace sylphie::scripting {
void installHttpApi(::lua_State* lua);
}
