# The Wren VM in ImWren

This is Wren 0.4.0 from [wren-lang/wren](https://github.com/wren-lang/wren) at `c2a75f1` (2022-09-29), with the debugger patch in `patches/debugger.patch`. The patch adds:

- `WrenConfiguration.debugLineFn`: called at each new line while the line hook is on (`wrenDebugSetLineHook`). Return true to suspend the running call.
- `WrenConfiguration.debugErrorFn`: called when an uncaught runtime error is about to abort the call while the error hook is on (`wrenDebugSetErrorHook`). Return true to suspend there instead.
- `WrenConfiguration.debugClassFn`: the names of the fields a class declares, as it is compiled.
- `WREN_RESULT_SUSPENDED`, `wrenDebugIsSuspended()` and `wrenDebugResume()`: a suspended call stays on its fiber until it is resumed.
- The names and live ranges of locals and the names of upvalues in each function's `FnDebug`, for inspection.

With the hooks off (the default), the VM behaves exactly like upstream.

To move to a newer Wren: copy its `src/` over `wren/src/`, apply the patch from the repository root (`git apply -p1 --directory=wren/src wren/patches/debugger.patch`, or by hand where it conflicts), and run the tests.
