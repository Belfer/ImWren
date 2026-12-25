# ImWren

A script editor and debugger for [Wren](https://wren.io), made for [Dear ImGui](https://github.com/ocornut/imgui).

- **Editor**: Wren syntax colouring for [ImGuiColorTextEdit](https://github.com/goossens/ImGuiColorTextEdit), with your own classes coloured like the core ones.
- **Breakpoints**: click beside a line number or press F9. Breakpoints stay on their lines while you edit, and the ones in closed files are kept.
- **Stepping**: break, continue, step over, into and out. Library modules can be stepped over.
- **Inspection**: the call stack, locals, captured variables (including static fields) and module variables. Lists, maps and instances expand lazily, and instance fields show their real names. Foreign objects can show readable values through formatters. While paused, hovering a name in the editor shows its value.
- **Break on errors**: pauses at an uncaught runtime error with every value still in reach, before the error aborts the call.

It needs a few debugger hooks in the Wren VM: a line hook, suspending and resuming a call, a pause at uncaught errors, and the names of locals, upvalues and fields. Until they are merged into [wren-lang/wren](https://github.com/wren-lang/wren), CMake fetches Wren from the fork that carries them, [Belfer/wren](https://github.com/Belfer/wren/tree/dev) (branch `dev`: upstream `main` plus every feature of the fork, namely the debugger hooks, GC fixes, `WeakRef` and signals; ImWren's `stable` branch uses the near-vanilla branch [`imwren`](https://github.com/Belfer/wren/tree/imwren) instead). `IMWREN_WREN_REPOSITORY` and `IMWREN_WREN_TAG` choose the repository and commit; to build against a local Wren checkout, set `FETCHCONTENT_SOURCE_DIR_WREN` to its path.

## Pieces

| Target | Header | What |
| --- | --- | --- |
| `ImWren::Wren` | `wren.h` | The Wren VM, with the debugger hooks |
| `ImWren::Debugger` | `imwren/debugger.h` | Breakpoints, stepping and inspection. No ImGui. |
| `ImWren::ImWren` | `imwren/imwren.h` | `Document` (a script in an editor) and `Session` (breakpoints, markers, the debug panel) |

ImWren draws the contents. The windows, tabs, docking, file loading and saving stay in your app.

## Using it

```cmake
# Your Dear ImGui (1.92 or newer) and ImGuiColorTextEdit targets
set (IMWREN_IMGUI_TARGET imgui)
set (IMWREN_TEXTEDITOR_TARGET texteditor)
add_subdirectory (ImWren)
target_link_libraries (game PRIVATE ImWren::ImWren)   # or ImWren::Debugger without the UI
```

With `IMWREN_FETCH_DEPS=ON` (the default when ImWren is the top-level project), it downloads ImGui and ImGuiColorTextEdit itself.

ImWren builds Wren itself (from the fork above) unless you give it yours. If your project already builds a Wren with the debugger hooks, set `IMWREN_WREN_TARGET` to that target before `add_subdirectory`. Its include directories must have `wren.h` and Wren's `src/vm` headers, which the debugger reads:

```cmake
set (IMWREN_WREN_TARGET wren)   # a Wren built from Belfer/wren, branch dev
add_subdirectory (ImWren)
```

### The host side

Only calls made through `Debugger::Call()` can stop. A paused call waits on its fiber until you `Resume()` it, so make that call from the same place in your frame:

```cpp
ImWren::Debugger dbg;

WrenConfiguration config;
wrenInitConfiguration(&config);
// ... your callbacks
dbg.Configure(config);                 // the debug hooks
WrenVM* vm = wrenNewVM(&config);
dbg.Attach(vm);
dbg.SetModuleFile("main", "/abs/path/main.wren");      // breakpoints are by file
dbg.SetModuleFile("lib", "/abs/path/lib.wren", false); // false: step over it

// Every frame
if (dbg.IsPaused())
{
    if (dbg.ResumePending())           // the user continued or stepped
        handle(dbg.Resume());
}
else
{
    wrenEnsureSlots(vm, 2);
    wrenSetSlotHandle(vm, 0, gameClass);
    wrenSetSlotDouble(vm, 1, dt);
    handle(dbg.Call(updateMethod));    // WREN_RESULT_SUSPENDED when it paused
}

dbg.Detach();                          // before wrenFreeVM
wrenFreeVM(vm);
```

While a call is paused, do not call into the VM except through the debugger's inspection functions. A module's top-level code (`wrenInterpret`) runs outside the debugger, so put the work you want to debug in methods.

### The UI

```cpp
ImWren::Session session(dbg);
session.openFile = [&](const std::string& file, int line) { /* show its document, then */ doc->GoTo(line); };

auto doc = std::make_unique<ImWren::Document>(session, "/abs/path/main.wren");
doc->SetText(source);                  // as loaded; marks it saved

// Every frame, before drawing
session.running = vm != nullptr && !failed;
session.SetErrors(errors);             // { file, line, message } to mark
bool justPaused = session.Update();    // true on the frame it paused
session.HandleShortcuts(doc.get());    // F5, Shift+F5, F9, F10, F11, Shift+F11, Pause

ImGui::Begin("main.wren");
doc->Render("##main");
ImGui::End();

ImGui::Begin("Debug");
session.DrawDebugPanel();              // or DrawToolbar/DrawCallStack/DrawBreakpoints/DrawVariables
ImGui::End();
```

Files are compared as strings. Use the same form (`ImWren::NormalizePath()` gives one) for `Document`, `Debugger::SetModuleFile` and the errors.

`Session::style` sets the fonts (a monospace font for the editor and values), the colours, and the toolbar labels. The labels are plain words by default; set them to glyphs if you load an icon font. To save breakpoints between runs, use `Breakpoints()` / `SetBreakpoints()`. `onChanged` tells you when they change.

Foreign objects show their class name until you describe them:

```cpp
dbg.AddFormatter([](const char* className, const void* data, std::string& summary,
                    std::vector<std::pair<std::string, double>>& parts)
{
    if (std::strcmp(className, "Vec3") != 0) return false;
    const auto* v = static_cast<const Vec3*>(data);
    summary = "(" + std::to_string(v->x) + ", " + std::to_string(v->y) + ", " + std::to_string(v->z) + ")";
    parts = { { "x", v->x }, { "y", v->y }, { "z", v->z } };
    return true;
});
```

## Building the example and tests

```
cmake -S . -B build
cmake --build build
build/example/imwren_example          # GLFW + OpenGL 3: edit, run and debug a script
ctest --test-dir build                # the debugger, without a UI
```

## Licence

MIT. Wren is MIT too.
