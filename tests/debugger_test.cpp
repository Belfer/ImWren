// Drives ImWren::Debugger without a UI: breakpoints, stepping, inspection, errors and stop.

#include <imwren/debugger.h>

#include <cstdio>
#include <cstring>
#include <string>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static const char* source = R"(
class Point {
  construct new(x, y) {
    _x = x
    _y = y
  }
  x { _x }
  y { _y }
  sum { _x + _y }
}

var Scale = 2

class Game {
  static run(n) {
    var total = 0
    var p = Point.new(n, 3)
    var items = [1, "two", null]
    total = total + p.sum
    total = total * Scale
    return total
  }
  static fail() {
    var before = 41
    var broken = null
    return broken.size
  }
}
)";

static void write(WrenVM*, const char*) {}
static void error(WrenVM*, WrenErrorType, const char*, int, const char*) {}

static const ImWren::Variable* find(const std::vector<ImWren::Variable>& vars, const char* name)
{
	for (const auto& v : vars)
		if (v.name == name)
			return &v;
	return nullptr;
}

int main()
{
	ImWren::Debugger dbg;
	WrenConfiguration config;
	wrenInitConfiguration(&config);
	config.writeFn = write;
	config.errorFn = error;
	dbg.Configure(config);
	WrenVM* vm = wrenNewVM(&config);
	dbg.Attach(vm);
	dbg.SetModuleFile("main", "/scripts/main.wren");
	int pauses = 0;
	dbg.onPause = [&pauses]() { pauses++; };

	CHECK(wrenInterpret(vm, "main", source) == WREN_RESULT_SUCCESS);
	wrenEnsureSlots(vm, 2);
	wrenGetVariable(vm, "main", "Game", 0);
	WrenHandle* game = wrenGetSlotHandle(vm, 0);
	WrenHandle* run = wrenMakeCallHandle(vm, "run(_)");
	WrenHandle* fail = wrenMakeCallHandle(vm, "fail()");

	auto call_run = [&](double n)
	{
		wrenEnsureSlots(vm, 2);
		wrenSetSlotHandle(vm, 0, game);
		wrenSetSlotDouble(vm, 1, n);
		return dbg.Call(run);
	};

	// No breakpoints: runs through
	CHECK(call_run(4) == WREN_RESULT_SUCCESS);
	CHECK(wrenGetSlotDouble(vm, 0) == 14);
	CHECK(!dbg.IsPaused());

	// A breakpoint on `total = total + p.sum` (line 19)
	dbg.SetBreakpoints({ { "/scripts/main.wren", 19 } });
	CHECK(call_run(5) == WREN_RESULT_SUSPENDED);
	CHECK(dbg.IsPaused());
	CHECK(pauses == 1);
	CHECK(dbg.Reason() == "Breakpoint");
	auto frames = dbg.Frames();
	CHECK(!frames.empty());
	if (!frames.empty())
	{
		CHECK(frames[0].function == "Game.run(_)");
		CHECK(frames[0].line == 19);
		CHECK(frames[0].file == "/scripts/main.wren");
	}
	auto locals = dbg.Locals(0);
	const ImWren::Variable* n = find(locals, "n");
	const ImWren::Variable* total = find(locals, "total");
	const ImWren::Variable* p = find(locals, "p");
	const ImWren::Variable* items = find(locals, "items");
	CHECK(n && n->value == "5" && n->type == "Num");
	CHECK(total && total->value == "0");
	CHECK(p && p->type == "Point" && p->expandable);
	CHECK(items && items->value == "[1, \"two\", null]");
	if (p)
	{
		auto fields = dbg.Children(p->id);
		CHECK(fields.size() == 2);
		CHECK(find(fields, "_x") && find(fields, "_x")->value == "5");
		CHECK(find(fields, "_y") && find(fields, "_y")->value == "3");
	}
	ImWren::Variable scale;
	CHECK(dbg.Lookup(0, "Scale", scale) && scale.value == "2");

	// Step over: the next line (20)
	dbg.Command(ImWren::Step::Over);
	CHECK(dbg.ResumePending());
	CHECK(dbg.Resume() == WREN_RESULT_SUSPENDED);
	frames = dbg.Frames();
	CHECK(!frames.empty() && frames[0].line == 20 && dbg.Reason() == "Step");
	ImWren::Variable t;
	CHECK(dbg.Lookup(0, "total", t) && t.value == "8");

	// Continue: finishes with the right result
	dbg.SetBreakpoints({});
	dbg.Command(ImWren::Step::Continue);
	CHECK(dbg.Resume() == WREN_RESULT_SUCCESS);
	CHECK(wrenGetSlotDouble(vm, 0) == 16);
	CHECK(!dbg.IsPaused());

	// Step into from a breakpoint goes into Point.sum
	dbg.SetBreakpoints({ { "/scripts/main.wren", 19 } });
	CHECK(call_run(1) == WREN_RESULT_SUSPENDED);
	dbg.SetBreakpoints({});
	dbg.Command(ImWren::Step::Into);
	CHECK(dbg.Resume() == WREN_RESULT_SUSPENDED);
	frames = dbg.Frames();
	CHECK(frames.size() >= 2 && frames[0].function == "Point.sum" && frames[1].function == "Game.run(_)");
	ImWren::Variable fx;
	CHECK(dbg.Lookup(0, "_x", fx) && fx.value == "1");
	// Step out: back in run
	dbg.Command(ImWren::Step::Out);
	CHECK(dbg.Resume() == WREN_RESULT_SUSPENDED);
	frames = dbg.Frames();
	CHECK(!frames.empty() && frames[0].function == "Game.run(_)");
	dbg.Command(ImWren::Step::Continue);
	CHECK(dbg.Resume() == WREN_RESULT_SUCCESS);
	CHECK(wrenGetSlotDouble(vm, 0) == 8);

	// Break on error: pauses at the failing line with the values in reach
	dbg.SetBreakOnError(true);
	wrenEnsureSlots(vm, 1);
	wrenSetSlotHandle(vm, 0, game);
	CHECK(dbg.Call(fail) == WREN_RESULT_SUSPENDED);
	CHECK(dbg.AtError());
	CHECK(dbg.Reason().find("Null does not implement 'size'") != std::string::npos);
	frames = dbg.Frames();
	CHECK(!frames.empty() && frames[0].line == 26);
	ImWren::Variable before;
	CHECK(dbg.Lookup(0, "before", before) && before.value == "41");
	// Continuing lets the error finish
	dbg.Command(ImWren::Step::Continue);
	CHECK(dbg.Resume() == WREN_RESULT_RUNTIME_ERROR);
	CHECK(!dbg.IsPaused());

	// Stop drops a paused call, and the VM is usable again
	dbg.SetBreakpoints({ { "/scripts/main.wren", 19 } });
	bool stopped = false;
	dbg.onStop = [&stopped]() { stopped = true; };
	CHECK(call_run(2) == WREN_RESULT_SUSPENDED);
	dbg.Stop();
	CHECK(stopped && dbg.WasStopped() && !dbg.IsPaused());
	dbg.SetBreakpoints({});
	CHECK(call_run(3) == WREN_RESULT_SUCCESS);
	CHECK(wrenGetSlotDouble(vm, 0) == 12);

	// Pause stops at the next line of a steppable module
	dbg.Command(ImWren::Step::Pause);
	CHECK(dbg.PauseRequested());
	CHECK(call_run(1) == WREN_RESULT_SUSPENDED);
	CHECK(dbg.Reason() == "Paused");
	dbg.Command(ImWren::Step::Continue);
	CHECK(dbg.Resume() == WREN_RESULT_SUCCESS);

	// Modules that are not steppable are stepped over
	dbg.SetModuleFile("main", "/scripts/main.wren", false);
	dbg.Command(ImWren::Step::Pause);
	CHECK(call_run(1) == WREN_RESULT_SUCCESS);
	dbg.Command(ImWren::Step::Continue);

	// A breakpoint in a loop body hits on every pass, also after continuing from it
	dbg.SetModuleFile("main", "/scripts/main.wren", true);
	wrenInterpret(vm, "main", "class Loop {\n  static go() {\n    var n = 0\n    for (i in 0...3) {\n      n = n + i\n    }\n    return n\n  }\n}\n");
	wrenEnsureSlots(vm, 1);
	wrenGetVariable(vm, "main", "Loop", 0);
	WrenHandle* loop = wrenGetSlotHandle(vm, 0);
	WrenHandle* go = wrenMakeCallHandle(vm, "go()");
	dbg.SetBreakpoints({ { "/scripts/main.wren", 5 } });
	wrenSetSlotHandle(vm, 0, loop);
	int hits = 0;
	WrenInterpretResult r = dbg.Call(go);
	while (r == WREN_RESULT_SUSPENDED && hits < 10)
	{
		hits++;
		dbg.Command(ImWren::Step::Continue);
		r = dbg.Resume();
	}
	CHECK(hits == 3);
	CHECK(r == WREN_RESULT_SUCCESS && wrenGetSlotDouble(vm, 0) == 3);
	dbg.SetBreakpoints({});
	wrenReleaseHandle(vm, loop);
	wrenReleaseHandle(vm, go);

	// Foreign formatters (none here) and frames are empty once running
	CHECK(dbg.Frames().empty());

	wrenReleaseHandle(vm, game);
	wrenReleaseHandle(vm, run);
	wrenReleaseHandle(vm, fail);
	dbg.Detach();
	wrenFreeVM(vm);

	std::printf(failures == 0 ? "All debugger tests passed\n" : "%d failures\n", failures);
	return failures == 0 ? 0 : 1;
}
