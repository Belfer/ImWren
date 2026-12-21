#pragma once

// ImWren::Debugger: breakpoints, stepping and variable inspection for a Wren VM.
//
// This part has no ImGui in it. It needs a Wren VM with the debugger hooks (for now the fork
// at github.com/Belfer/wren, branch debugger-hooks), which adds a line hook, suspend/resume of a
// call, a pause at uncaught runtime errors, and the names of locals, upvalues and fields.
//
//     ImWren::Debugger dbg;
//     WrenConfiguration config;
//     wrenInitConfiguration(&config);
//     dbg.Configure(config);              // installs the debug hooks
//     WrenVM* vm = wrenNewVM(&config);
//     dbg.Attach(vm);
//     dbg.SetModuleFile("main", "/abs/path/main.wren");
//
//     // every frame
//     if (dbg.IsPaused()) { if (dbg.ResumePending()) dbg.Resume(); }
//     else { /* set up slots */ dbg.Call(updateHandle); }
//
//     dbg.Detach();                       // before wrenFreeVM
//     wrenFreeVM(vm);
//
// Only calls made through Call() can stop. A call the debugger paused stays suspended on its
// fiber until Resume(); in between, do not call into the VM except through the inspection
// functions below (or to free it).

#include <wren.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ImWren
{
	enum class Step
	{
		Continue, // run until the next breakpoint
		Over,     // the next line in this function, or its caller
		Into,     // the next line anywhere in a steppable module
		Out,      // the next line in the caller
		Pause     // stop at the next line of a steppable module
	};

	struct Frame
	{
		std::string function{}; // e.g. "Player.update(_)", or "(module)"
		std::string module{};
		std::string file{};     // as given to SetModuleFile, or empty
		int line{ 0 };
	};

	struct Variable
	{
		std::string name{};
		std::string value{};    // a one-line summary
		std::string type{};     // the value's class
		std::uint64_t id{ 0 };  // pass to Children()
		bool expandable{ false };
	};

	// Describes a foreign object for the debugger: a one-line summary and, optionally, named
	// numeric parts (shown as its children). Return false for objects it does not know.
	using ForeignFormatter = std::function<bool(const char* className, const void* data, std::string& summary,
		std::vector<std::pair<std::string, double>>& parts)>;

	class Debugger
	{
	public:
		Debugger();
		~Debugger();
		Debugger(const Debugger&) = delete;
		Debugger& operator=(const Debugger&) = delete;

		// ---- Setup ----------------------------------------------------------------------------

		// Sets the debug hooks of a configuration. Call before wrenNewVM().
		void Configure(WrenConfiguration& config);
		// Starts debugging a VM made with that configuration, and Detach() before freeing it.
		// Breakpoints, break-on-error, modules and formatters carry over to the next VM.
		void Attach(WrenVM* vm);
		void Detach();
		WrenVM* VM() const;

		// Where a module's source lives, so breakpoints (which are by file) can find it.
		// Stepping only stops in steppable modules: leave a library out to step over it.
		void SetModuleFile(const std::string& module, const std::string& file, bool steppable = true);
		void ClearModules();
		std::string ModuleFile(const std::string& module) const;

		// ---- Breakpoints ----------------------------------------------------------------------

		// Every breakpoint, by file (as given to SetModuleFile) and 1-based line
		void SetBreakpoints(const std::vector<std::pair<std::string, int>>& fileLines);
		// Pause at a runtime error nothing catches, with its values, before it aborts the call
		void SetBreakOnError(bool enabled);
		bool BreakOnError() const;

		// ---- Running --------------------------------------------------------------------------

		// wrenCall() with the debugger on. Returns WREN_RESULT_SUSPENDED when it paused.
		WrenInterpretResult Call(WrenHandle* method);
		// After Command() asked to continue or step: call Resume() from the same place the
		// paused call was made (e.g. the same phase of your frame).
		bool ResumePending() const;
		WrenInterpretResult Resume();

		// What the user asked for (from the UI or shortcuts)
		void Command(Step step);
		// Drops the paused call. The VM is usable again, but the call never finishes.
		void Stop();

		// ---- State ----------------------------------------------------------------------------

		bool IsPaused() const;
		bool PauseRequested() const;   // Pause asked for, waiting for a line to stop at
		bool AtError() const;          // paused at a runtime error
		bool WasStopped() const;       // Stop() dropped a call (until the next Attach)
		std::uint32_t PauseCount() const; // goes up every time it pauses
		const std::string& Reason() const; // "Breakpoint", "Step", "Paused" or the error

		// Called when it pauses, and when Stop() drops a call
		std::function<void()> onPause{};
		std::function<void()> onStop{};

		// ---- Inspecting a paused call ----------------------------------------------------------

		std::vector<Frame> Frames() const;              // innermost first
		std::vector<Variable> Locals(int frame) const;  // this, parameters and variables in scope
		std::vector<Variable> Captured(int frame) const; // upvalues, including static fields
		std::vector<Variable> ModuleVariables(int frame) const;
		std::vector<Variable> Children(std::uint64_t id) const;
		// A name as written in the source: a local, `_field`, `__static` or a module variable
		bool Lookup(int frame, const std::string& name, Variable& out) const;

		void AddFormatter(ForeignFormatter formatter);
		void ClearFormatters();

		struct Impl; // internal

	private:
		std::unique_ptr<Impl> impl;
	};
}
