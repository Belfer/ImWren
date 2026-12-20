#include <imwren/debugger.h>

extern "C" {
#include <wren_vm.h>
}

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <unordered_map>

namespace ImWren
{
	struct Debugger::Impl
	{
		WrenVM* vm{ nullptr };

		std::set<std::pair<std::string, int>> breakpoints{}; // file, line
		std::vector<unsigned char> breakLines{};            // breakLines[line]: some file has one there
		std::unordered_map<std::string, std::string> moduleFiles{};
		std::set<std::string> stepModules{};
		std::vector<ForeignFormatter> formatters{};
		bool breakOnError{ false };

		Step mode{ Step::Continue };
		int stepDepth{ 0 };
		std::string stepModule{}; // the line it was paused on, until execution moves on
		int stepLine{ 0 };
		int depth{ 0 };

		bool paused{ false };
		bool resume{ false };
		bool atError{ false };
		bool stopped{ false };
		std::uint32_t pauses{ 0 };
		std::string reason{};

		// class -> (module, the names of the fields it declares)
		std::unordered_map<std::string, std::vector<std::pair<std::string, std::vector<std::string>>>> fields{};
	};

	// The hooks only get the VM: this finds its debugger
	static std::unordered_map<WrenVM*, Debugger::Impl*>& registry()
	{
		static std::unordered_map<WrenVM*, Debugger::Impl*> r;
		return r;
	}

	static Debugger::Impl* of(WrenVM* vm)
	{
		auto it = registry().find(vm);
		return it != registry().end() ? it->second : nullptr;
	}

	// ---- Hooks --------------------------------------------------------------------------------

	static bool hook_line(WrenVM* vm, const char* module, int line, int depth)
	{
		Debugger::Impl* d = of(vm);
		if (d == nullptr)
			return false;
		// Coming back to the line it paused on (after a call on that line returns) is not a new
		// line: neither a breakpoint there nor a step stops again until it has moved on
		const bool sameLine = d->stepLine > 0 && depth == d->stepDepth && line == d->stepLine && d->stepModule == module;
		if (!sameLine && depth <= d->stepDepth)
			d->stepLine = 0;

		bool stop = false;
		if (!sameLine && line < (int)d->breakLines.size() && d->breakLines[(size_t)line])
		{
			auto it = d->moduleFiles.find(module);
			if (it != d->moduleFiles.end() && d->breakpoints.count({ it->second, line }))
			{
				stop = true;
				d->reason = "Breakpoint";
			}
		}
		if (!stop && d->mode != Step::Continue && d->stepModules.count(module))
		{
			switch (d->mode)
			{
			case Step::Pause: stop = true; break;
			case Step::Into: stop = !sameLine; break;
			case Step::Over: stop = depth <= d->stepDepth && !sameLine; break;
			case Step::Out: stop = depth < d->stepDepth; break;
			default: break;
			}
			if (stop)
				d->reason = d->mode == Step::Pause ? "Paused" : "Step";
		}
		if (stop)
		{
			d->atError = false;
			d->depth = depth;
		}
		return stop;
	}

	static bool hook_error(WrenVM* vm, const char* message)
	{
		Debugger::Impl* d = of(vm);
		if (d == nullptr || !d->breakOnError)
			return false;
		d->atError = true;
		d->reason = message;
		return true;
	}

	static void hook_class(WrenVM* vm, const char* module, const char* className, int numFields, const char** names)
	{
		Debugger::Impl* d = of(vm);
		if (d == nullptr)
			return;
		auto& entries = d->fields[className];
		std::vector<std::string> list(names, names + numFields);
		for (auto& e : entries)
		{
			if (e.first == module)
			{
				e.second = list;
				return;
			}
		}
		entries.push_back({ module, list });
	}

	static void set_hooks(Debugger::Impl& d, bool on)
	{
		const bool lines = !d.breakpoints.empty() || d.mode != Step::Continue;
		wrenDebugSetLineHook(d.vm, on && lines);
		wrenDebugSetErrorHook(d.vm, on && d.breakOnError);
	}

	// ---- Values -------------------------------------------------------------------------------

	static_assert(sizeof(Value) == sizeof(std::uint64_t), "Values are passed around as 64-bit ids");

	static std::uint64_t value_id(Value v) { std::uint64_t id; std::memcpy(&id, &v, sizeof id); return id; }
	static Value id_value(std::uint64_t id) { Value v; std::memcpy(&v, &id, sizeof v); return v; }

	static std::string fmt_num(double n)
	{
		if (std::isnan(n)) return "nan";
		if (std::isinf(n)) return n > 0 ? "infinity" : "-infinity";
		char buf[64];
		if (n == std::floor(n) && std::fabs(n) < 1e15)
			std::snprintf(buf, sizeof buf, "%.0f", n == 0 ? 0.0 : n);
		else
			std::snprintf(buf, sizeof buf, "%.6g", n);
		return buf;
	}

	static std::string class_name(ObjClass* cls)
	{
		return cls != nullptr && cls->name != nullptr ? cls->name->value : "?";
	}

	// The module a class was declared in: the module of any of its own methods
	static std::string class_module(ObjClass* cls)
	{
		for (int i = 0; i < cls->methods.count; i++)
		{
			const Method& m = cls->methods.data[i];
			if (m.type == METHOD_BLOCK && m.as.closure->fn->module != nullptr && m.as.closure->fn->module->name != nullptr)
				return m.as.closure->fn->module->name->value;
		}
		return "";
	}

	// An instance's field names: the superclass's first, then the class's own
	static std::vector<std::string> field_names(const Debugger::Impl& d, ObjClass* cls)
	{
		if (cls == nullptr)
			return {};
		std::vector<std::string> names = field_names(d, cls->superclass);
		const int own = cls->numFields - (cls->superclass ? cls->superclass->numFields : 0);
		const std::vector<std::string>* found = nullptr;
		auto it = d.fields.find(class_name(cls));
		if (it != d.fields.end() && !it->second.empty())
		{
			found = &it->second.front().second;
			if (it->second.size() > 1)
			{
				const std::string module = class_module(cls);
				for (const auto& e : it->second)
					if (e.first == module)
						found = &e.second;
			}
		}
		for (int i = 0; i < own; i++)
			names.push_back(found && i < (int)found->size() ? (*found)[(size_t)i] : "field " + std::to_string(names.size()));
		return names;
	}

	static bool format_foreign(const Debugger::Impl& d, ObjForeign* f, std::string& summary, std::vector<std::pair<std::string, double>>& parts)
	{
		const std::string cls = class_name(f->obj.classObj);
		for (const auto& fmt : d.formatters)
		{
			summary.clear();
			parts.clear();
			if (fmt && fmt(cls.c_str(), f->data, summary, parts))
				return true;
		}
		return false;
	}

	static std::string short_summary(const Debugger::Impl& d, Value v);

	static Variable describe(const Debugger::Impl& d, const std::string& name, Value v)
	{
		Variable out{};
		out.name = name;
		out.id = value_id(v);
		if (IS_NUM(v)) { out.value = fmt_num(AS_NUM(v)); out.type = "Num"; return out; }
		if (IS_NULL(v)) { out.value = "null"; out.type = "Null"; return out; }
		if (IS_BOOL(v)) { out.value = AS_BOOL(v) ? "true" : "false"; out.type = "Bool"; return out; }
		if (!IS_OBJ(v)) { out.value = "?"; return out; }

		Obj* o = AS_OBJ(v);
		out.type = class_name(o->classObj);
		switch (o->type)
		{
		case OBJ_STRING:
		{
			const std::string text = ((ObjString*)o)->value;
			std::string shown;
			for (char c : text)
			{
				if (shown.size() > 160) { shown += "..."; break; }
				if (c == '\n') shown += "\\n";
				else if (c == '"') shown += "\\\"";
				else shown += c;
			}
			out.value = "\"" + shown + "\"";
			break;
		}
		case OBJ_LIST:
		{
			ObjList* l = (ObjList*)o;
			std::string preview;
			for (int i = 0; i < l->elements.count && i < 4; i++)
				preview += (i ? ", " : "") + short_summary(d, l->elements.data[i]);
			if (l->elements.count > 4) preview += ", ...";
			out.value = "[" + preview + "]";
			if (l->elements.count > 4) out.value += "  (" + std::to_string(l->elements.count) + ")";
			out.expandable = l->elements.count > 0;
			break;
		}
		case OBJ_MAP:
		{
			ObjMap* m = (ObjMap*)o;
			out.value = "{" + std::to_string(m->count) + (m->count == 1 ? " entry}" : " entries}");
			out.expandable = m->count > 0;
			break;
		}
		case OBJ_RANGE:
		{
			ObjRange* r = (ObjRange*)o;
			out.value = fmt_num(r->from) + (r->isInclusive ? ".." : "...") + fmt_num(r->to);
			break;
		}
		case OBJ_INSTANCE:
			out.value = out.type;
			out.expandable = o->classObj->numFields > 0;
			break;
		case OBJ_FOREIGN:
		{
			std::string summary;
			std::vector<std::pair<std::string, double>> parts;
			if (format_foreign(d, (ObjForeign*)o, summary, parts))
			{
				out.value = summary;
				out.expandable = !parts.empty();
			}
			else
				out.value = out.type;
			break;
		}
		case OBJ_CLASS:
			out.value = "class " + class_name((ObjClass*)o);
			out.type = "Class";
			break;
		case OBJ_CLOSURE:
			out.value = std::string("Fn ") + (((ObjClosure*)o)->fn->debug->name ? ((ObjClosure*)o)->fn->debug->name : "");
			break;
		case OBJ_FIBER:
			out.value = "Fiber";
			break;
		default:
			out.value = out.type;
			break;
		}
		return out;
	}

	static std::string short_summary(const Debugger::Impl& d, Value v)
	{
		if (IS_OBJ(v) && (AS_OBJ(v)->type == OBJ_LIST || AS_OBJ(v)->type == OBJ_MAP))
			return AS_OBJ(v)->type == OBJ_LIST ? "[...]" : "{...}";
		return describe(d, "", v).value;
	}

	// ---- Frames -------------------------------------------------------------------------------

	struct FrameRef
	{
		ObjFiber* fiber{ nullptr };
		CallFrame* frame{ nullptr };
		Value* limit{ nullptr }; // the frame's stack ends here
		bool top{ false };
	};

	// The paused call's frames, innermost first, across fibers. Stubs and core code are left out.
	static std::vector<FrameRef> frames_of(const Debugger::Impl& d)
	{
		std::vector<FrameRef> out;
		if (d.vm == nullptr || !d.paused || d.vm->debugFiber == nullptr)
			return out;
		for (ObjFiber* f = d.vm->debugFiber; f != nullptr; f = f->caller)
		{
			for (int i = f->numFrames - 1; i >= 0; i--)
			{
				CallFrame* fr = &f->frames[i];
				ObjFn* fn = fr->closure->fn;
				if (fn->module == nullptr || fn->module->name == nullptr)
					continue;
				Value* limit = i + 1 < f->numFrames ? f->frames[i + 1].stackStart : f->stackTop;
				out.push_back({ f, fr, limit, f == d.vm->debugFiber && i == f->numFrames - 1 });
			}
		}
		return out;
	}

	// The bytecode offset a frame is at: the next instruction in the paused frame, the call
	// instruction in its callers (and the failing instruction at an error)
	static int frame_offset(const Debugger::Impl& d, const FrameRef& r)
	{
		ObjFn* fn = r.frame->closure->fn;
		int offset = (int)(r.frame->ip - fn->code.data);
		if (!r.top || d.atError)
			offset -= 1;
		return (std::max)(0, (std::min)(offset, fn->debug->sourceLines.count - 1));
	}

	static int frame_line(const Debugger::Impl& d, const FrameRef& r)
	{
		ObjFn* fn = r.frame->closure->fn;
		return fn->debug->sourceLines.count > 0 ? fn->debug->sourceLines.data[frame_offset(d, r)] : 0;
	}

	static bool frame_has_this(const FrameRef& r)
	{
		const Value receiver = r.frame->stackStart[0];
		return !(IS_CLOSURE(receiver) && AS_CLOSURE(receiver) == r.frame->closure);
	}

	static std::string frame_function(const FrameRef& r)
	{
		ObjFn* fn = r.frame->closure->fn;
		const std::string name = fn->debug->name ? fn->debug->name : "?";
		if (name == "(script)")
			return "(module)";
		if (frame_has_this(r))
		{
			const Value receiver = r.frame->stackStart[0];
			if (IS_CLASS(receiver))
				return class_name(AS_CLASS(receiver)) + "." + name;
			if (IS_OBJ(receiver))
				return class_name(AS_OBJ(receiver)->classObj) + "." + name;
		}
		return name;
	}

	// ---- Debugger -----------------------------------------------------------------------------

	Debugger::Debugger() : impl(std::make_unique<Impl>()) {}

	Debugger::~Debugger()
	{
		Detach();
	}

	void Debugger::Configure(WrenConfiguration& config)
	{
		config.debugLineFn = hook_line;
		config.debugErrorFn = hook_error;
		config.debugClassFn = hook_class;
	}

	void Debugger::Attach(WrenVM* vm)
	{
		Detach();
		Impl& d = *impl;
		d.vm = vm;
		d.paused = d.resume = d.atError = d.stopped = false;
		d.mode = Step::Continue;
		d.fields.clear();
		if (vm != nullptr)
			registry()[vm] = impl.get();
	}

	void Debugger::Detach()
	{
		Impl& d = *impl;
		if (d.vm != nullptr)
			registry().erase(d.vm);
		d.vm = nullptr;
		d.paused = d.resume = false;
	}

	WrenVM* Debugger::VM() const { return impl->vm; }

	void Debugger::SetModuleFile(const std::string& module, const std::string& file, bool steppable)
	{
		impl->moduleFiles[module] = file;
		if (steppable)
			impl->stepModules.insert(module);
		else
			impl->stepModules.erase(module);
	}

	void Debugger::ClearModules()
	{
		impl->moduleFiles.clear();
		impl->stepModules.clear();
	}

	std::string Debugger::ModuleFile(const std::string& module) const
	{
		auto it = impl->moduleFiles.find(module);
		return it != impl->moduleFiles.end() ? it->second : std::string();
	}

	void Debugger::SetBreakpoints(const std::vector<std::pair<std::string, int>>& fileLines)
	{
		Impl& d = *impl;
		d.breakpoints.clear();
		d.breakLines.clear();
		for (const auto& b : fileLines)
		{
			if (b.second <= 0)
				continue;
			d.breakpoints.insert(b);
			if ((int)d.breakLines.size() <= b.second)
				d.breakLines.resize((size_t)b.second + 1, 0);
			d.breakLines[(size_t)b.second] = 1;
		}
	}

	void Debugger::SetBreakOnError(bool enabled) { impl->breakOnError = enabled; }
	bool Debugger::BreakOnError() const { return impl->breakOnError; }

	static WrenInterpretResult finish(Debugger& self, Debugger::Impl& d, WrenInterpretResult result)
	{
		if (result == WREN_RESULT_SUSPENDED)
		{
			d.paused = true;
			d.resume = false;
			d.pauses++;
			d.depth = d.vm->debugFiber ? d.vm->debugFiber->numFrames : 0;
			if (self.onPause)
				self.onPause();
		}
		return result;
	}

	WrenInterpretResult Debugger::Call(WrenHandle* method)
	{
		Impl& d = *impl;
		if (d.vm == nullptr || d.paused)
			return WREN_RESULT_RUNTIME_ERROR;
		d.stopped = false;
		d.stepLine = 0;
		set_hooks(d, true);
		const WrenInterpretResult result = wrenCall(d.vm, method);
		set_hooks(d, false);
		return finish(*this, d, result);
	}

	bool Debugger::ResumePending() const { return impl->paused && impl->resume; }

	WrenInterpretResult Debugger::Resume()
	{
		Impl& d = *impl;
		if (d.vm == nullptr || !d.paused)
			return WREN_RESULT_RUNTIME_ERROR;
		d.paused = false;
		d.resume = false;
		set_hooks(d, true);
		const WrenInterpretResult result = wrenDebugResume(d.vm);
		set_hooks(d, false);
		return finish(*this, d, result);
	}

	void Debugger::Command(Step step)
	{
		Impl& d = *impl;
		if (d.paused)
		{
			if (step == Step::Pause || d.resume)
				return;
			d.mode = step;
			d.stepDepth = d.depth;
			d.stepModule.clear();
			d.stepLine = 0;
			const auto frames = frames_of(d);
			if (!frames.empty())
			{
				d.stepModule = frames[0].frame->closure->fn->module->name->value;
				d.stepLine = frame_line(d, frames[0]);
			}
			d.resume = true;
		}
		else
			d.mode = step == Step::Pause ? Step::Pause : Step::Continue;
	}

	void Debugger::Stop()
	{
		Impl& d = *impl;
		d.mode = Step::Continue;
		if (!d.paused || d.vm == nullptr)
			return;
		// Drop the paused call
		d.vm->debugFiber = nullptr;
		d.vm->fiber = nullptr;
		d.vm->apiStack = nullptr;
		d.vm->debugErrorPending = false;
		d.paused = false;
		d.resume = false;
		d.stopped = true;
		if (onStop)
			onStop();
	}

	bool Debugger::IsPaused() const { return impl->vm != nullptr && impl->paused; }
	bool Debugger::PauseRequested() const { return !impl->paused && impl->mode == Step::Pause; }
	bool Debugger::AtError() const { return impl->paused && impl->atError; }
	bool Debugger::WasStopped() const { return impl->stopped; }
	std::uint32_t Debugger::PauseCount() const { return impl->pauses; }
	const std::string& Debugger::Reason() const { return impl->reason; }

	std::vector<Frame> Debugger::Frames() const
	{
		const Impl& d = *impl;
		std::vector<Frame> out;
		for (const auto& r : frames_of(d))
		{
			Frame f{};
			f.function = frame_function(r);
			f.module = r.frame->closure->fn->module->name->value;
			f.file = ModuleFile(f.module);
			f.line = frame_line(d, r);
			out.push_back(f);
		}
		return out;
	}

	std::vector<Variable> Debugger::Locals(int frame) const
	{
		const Impl& d = *impl;
		std::vector<Variable> out;
		const auto frames = frames_of(d);
		if (frame < 0 || frame >= (int)frames.size())
			return out;
		const auto& r = frames[(size_t)frame];
		ObjFn* fn = r.frame->closure->fn;
		const int offset = frame_offset(d, r);
		Value* start = r.frame->stackStart;

		if (frame_has_this(r))
			out.push_back(describe(d, "this", start[0]));

		// In declaration order; an inner variable with the same name shadows an outer one
		for (int i = 0; i < fn->debug->numLocals; i++)
		{
			const auto& l = fn->debug->locals[i];
			if (offset < l.start || (l.end >= 0 && offset >= l.end) || std::strchr(l.name, ' ') != nullptr)
				continue;
			if (start + l.slot >= r.limit)
				continue;
			Variable v = describe(d, l.name, start[l.slot]);
			bool replaced = false;
			for (auto& e : out)
			{
				if (e.name == v.name)
				{
					e = v;
					replaced = true;
				}
			}
			if (!replaced)
				out.push_back(v);
		}
		return out;
	}

	std::vector<Variable> Debugger::Captured(int frame) const
	{
		const Impl& d = *impl;
		std::vector<Variable> out;
		const auto frames = frames_of(d);
		if (frame < 0 || frame >= (int)frames.size())
			return out;
		ObjClosure* closure = frames[(size_t)frame].frame->closure;
		FnDebug* debug = closure->fn->debug;
		for (int i = 0; i < closure->fn->numUpvalues && i < debug->numUpvalueNames; i++)
			if (closure->upvalues[i] != nullptr)
				out.push_back(describe(d, debug->upvalueNames[i], *closure->upvalues[i]->value));
		return out;
	}

	std::vector<Variable> Debugger::ModuleVariables(int frame) const
	{
		const Impl& d = *impl;
		std::vector<Variable> out;
		const auto frames = frames_of(d);
		if (frame < 0 || frame >= (int)frames.size())
			return out;
		ObjModule* m = frames[(size_t)frame].frame->closure->fn->module;
		for (int i = 0; i < m->variables.count && i < m->variableNames.count; i++)
		{
			const Value v = m->variables.data[i];
			if (IS_CLASS(v) || IS_UNDEFINED(v))
				continue;
			out.push_back(describe(d, m->variableNames.data[i]->value, v));
		}
		return out;
	}

	std::vector<Variable> Debugger::Children(std::uint64_t id) const
	{
		const Impl& d = *impl;
		std::vector<Variable> out;
		if (!d.paused)
			return out;
		const Value v = id_value(id);
		if (!IS_OBJ(v))
			return out;
		Obj* o = AS_OBJ(v);
		switch (o->type)
		{
		case OBJ_LIST:
		{
			ObjList* l = (ObjList*)o;
			for (int i = 0; i < l->elements.count && i < 1000; i++)
				out.push_back(describe(d, "[" + std::to_string(i) + "]", l->elements.data[i]));
			break;
		}
		case OBJ_MAP:
		{
			ObjMap* m = (ObjMap*)o;
			for (std::uint32_t i = 0; i < m->capacity && out.size() < 1000; i++)
				if (!IS_UNDEFINED(m->entries[i].key))
					out.push_back(describe(d, "[" + short_summary(d, m->entries[i].key) + "]", m->entries[i].value));
			break;
		}
		case OBJ_INSTANCE:
		{
			ObjInstance* inst = (ObjInstance*)o;
			const std::vector<std::string> names = field_names(d, o->classObj);
			for (int i = 0; i < o->classObj->numFields; i++)
				out.push_back(describe(d, i < (int)names.size() ? names[(size_t)i] : "field " + std::to_string(i), inst->fields[i]));
			break;
		}
		case OBJ_FOREIGN:
		{
			std::string summary;
			std::vector<std::pair<std::string, double>> parts;
			if (format_foreign(d, (ObjForeign*)o, summary, parts))
				for (const auto& p : parts)
					out.push_back(describe(d, p.first, NUM_VAL(p.second)));
			break;
		}
		default:
			break;
		}
		return out;
	}

	bool Debugger::Lookup(int frame, const std::string& name, Variable& out) const
	{
		if (name.empty())
			return false;
		for (const auto& v : Locals(frame))
			if (v.name == name) { out = v; return true; }
		if (name.rfind("__", 0) == 0)
		{
			for (const auto& v : Captured(frame))
				if (v.name == name) { out = v; return true; }
			return false;
		}
		if (name[0] == '_')
		{
			// A field of `this`
			const auto frames = frames_of(*impl);
			if (frame < 0 || frame >= (int)frames.size() || !frame_has_this(frames[(size_t)frame]))
				return false;
			const Value receiver = frames[(size_t)frame].frame->stackStart[0];
			if (!IS_INSTANCE(receiver))
				return false;
			for (const auto& v : Children(value_id(receiver)))
				if (v.name == name) { out = v; return true; }
			return false;
		}
		for (const auto& v : Captured(frame))
			if (v.name == name) { out = v; return true; }
		for (const auto& v : ModuleVariables(frame))
			if (v.name == name) { out = v; return true; }
		return false;
	}

	void Debugger::AddFormatter(ForeignFormatter formatter) { impl->formatters.push_back(std::move(formatter)); }
	void Debugger::ClearFormatters() { impl->formatters.clear(); }
}
