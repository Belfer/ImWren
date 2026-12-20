#include <imwren/editor.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>

namespace ImWren
{
	namespace fs = std::filesystem;

	std::string NormalizePath(const std::string& path)
	{
		std::error_code ec{};
		return fs::absolute(fs::path(path), ec).lexically_normal().generic_string();
	}

	static std::string lower(std::string s)
	{
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		return s;
	}

	namespace { struct FontScope
	{
		bool pushed;
		explicit FontScope(ImFont* font) : pushed(font != nullptr) { if (pushed) ImGui::PushFont(font); }
		~FontScope() { if (pushed) ImGui::PopFont(); }
	}; }

	// ---- Document -------------------------------------------------------------------------------

	Document::Document(Session& s, std::string path) : session(s), file(std::move(path))
	{
		const std::string ext = lower(fs::path(file).extension().generic_string());
		wren = ext == ".wren";
		editor.SetLanguage(wren ? Language() : TextEditor::LookupLanguageByExtension(ext));
		editor.SetPalette(Palette());
		editor.SetTabSize(4);
		editor.SetShowWhitespacesEnabled(false);
		if (wren)
			editor.SetLineDecorator(2, [this](TextEditor::Decorator& dec) { Gutter(dec); });
		session.documents.push_back(this);
		// Its breakpoints go on its lines once it has them (SetText, or the first Render)
	}

	Document::~Document()
	{
		session.Sync(); // the closed file keeps its breakpoints
		auto& docs = session.documents;
		docs.erase(std::remove(docs.begin(), docs.end(), this), docs.end());
	}

	std::string Document::Name() const
	{
		return fs::path(file).filename().generic_string();
	}

	void Document::SetText(const std::string& text)
	{
		session.Sync(); // its breakpoints, as they are on its lines now
		editor.SetText(text);
		loaded = true;
		session.ApplyBreakpoints(*this);
		session.ApplyMarkers(*this);
		savedUndo = editor.GetUndoIndex();
	}

	bool Document::IsDirty() const
	{
		return !readOnly && editor.GetUndoIndex() != savedUndo;
	}

	void Document::MarkSaved()
	{
		savedUndo = editor.GetUndoIndex();
	}

	void Document::SetReadOnly(bool value)
	{
		readOnly = value;
		editor.SetReadOnlyEnabled(value);
	}

	void Document::GoTo(int line)
	{
		if (line > 0)
		{
			editor.SetCursor(TextEditor::DocPos((size_t)(line - 1), 0));
			editor.ScrollToLine((size_t)(line - 1));
		}
		editor.SetFocus();
	}

	void Document::Render(const char* id, const ImVec2& size)
	{
		if (!loaded) // shown without SetText: an empty or new file
		{
			loaded = true;
			session.ApplyBreakpoints(*this);
			session.ApplyMarkers(*this);
		}

		// Paused, hovering a name shows its value
		if (wren && session.debugger.IsPaused())
		{
			if (!editor.HasTextHoverCallback())
				editor.SetTextHoverCallback([this](TextEditor::PopupData& data) { Hover(data); });
		}
		else if (editor.HasTextHoverCallback())
			editor.ClearTextHoverCallback();

		FontScope mono(session.style.monoFont);
		editor.Render(id, size);
	}

	// The margin between the line numbers and the text: click to add or remove a breakpoint
	void Document::Gutter(TextEditor::Decorator& dec)
	{
		const Style& st = session.style;
		const ImVec2 p = ImGui::GetCursorScreenPos();
		const int line = (int)dec.line + 1;
		// One id per line: sharing one makes ImGui's navigation scroll to the last line drawn
		ImGui::PushID(line);
		ImGui::InvisibleButton("##bp", ImVec2(dec.width, dec.height));
		ImGui::PopID();
		const bool hovered = ImGui::IsItemHovered();
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
			session.ToggleBreakpoint(file, line);

		ImDrawList* draw = ImGui::GetWindowDrawList();
		const ImVec2 c(std::round(p.x + dec.width * 0.5f), std::round(p.y + dec.height * 0.5f));
		const float r = std::round(dec.glyphSize.y * 0.3f);
		if (dec.userData)
			draw->AddCircleFilled(c, r, st.breakpoint);
		else if (hovered)
			draw->AddCircleFilled(c, r, (st.breakpoint & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 80));
		if (line == session.pausedLine && file == session.pausedFile)
		{
			const float h = std::round(dec.glyphSize.y * 0.34f);
			draw->AddTriangleFilled(ImVec2(c.x - h, c.y - h), ImVec2(c.x - h, c.y + h), ImVec2(c.x + h, c.y), st.pausedArrow);
		}
		if (hovered && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
			ImGui::SetTooltip(dec.userData ? "Remove the breakpoint (F9)" : "Add a breakpoint (F9)");
	}

	void Document::Hover(TextEditor::PopupData& data)
	{
		const Debugger& dbg = session.debugger;
		const std::string word = editor.GetWord(data.pos);
		Variable v{};
		if (word.empty() || !dbg.Lookup(session.selectedFrame, word, v))
		{
			ImGui::CloseCurrentPopup();
			return;
		}
		{
			FontScope mono(session.style.monoFont);
			ImGui::Text("%s = %s", v.name.c_str(), v.value.c_str());
		}
		ImGui::TextDisabled("%s", v.type.c_str());
		if (v.expandable)
		{
			const auto children = dbg.Children(v.id);
			ImGui::Separator();
			FontScope mono(session.style.monoFont);
			int shown = 0;
			for (const auto& c : children)
			{
				if (++shown > 12)
				{
					ImGui::TextDisabled("... %d more in the Debug panel", (int)children.size() - 12);
					break;
				}
				ImGui::Text("%s = %s", c.name.c_str(), c.value.c_str());
			}
		}
	}

	// ---- Session: breakpoints and markers -------------------------------------------------------

	Session::Session(Debugger& d) : debugger(d) {}

	Session::~Session()
	{
		// Documents outliving their session would point at nothing
		IM_ASSERT(documents.empty() && "Destroy the documents before their session");
	}

	static std::set<int> doc_breakpoints(const Document& d)
	{
		std::set<int> lines;
		d.Editor().IterateUserData([&lines](size_t line, void* data) { if (data) lines.insert((int)line + 1); });
		return lines;
	}

	// Takes the breakpoints of open files from their lines, and hands all of them to the
	// debugger when they changed
	void Session::Sync()
	{
		for (Document* d : documents)
		{
			if (!d->wren || !d->loaded) // no lines yet: the session keeps its breakpoints
				continue;
			auto lines = doc_breakpoints(*d);
			if (lines.empty())
				breakpoints.erase(d->file);
			else
				breakpoints[d->file] = lines;
		}
		std::vector<std::pair<std::string, int>> all;
		std::string sig;
		for (const auto& b : breakpoints)
		{
			for (int line : b.second)
			{
				all.push_back({ b.first, line });
				sig += b.first + ":" + std::to_string(line) + "\n";
			}
		}
		if (sig == breakpointSignature)
			return;
		breakpointSignature = sig;
		debugger.SetBreakpoints(all);
		if (onChanged)
			onChanged();
	}

	void Session::ApplyBreakpoints(Document& d)
	{
		if (!d.wren || !d.loaded)
			return;
		auto it = breakpoints.find(d.file);
		if (it != breakpoints.end())
			for (int line : it->second)
				d.editor.SetUserData((size_t)(line - 1), (void*)1);
	}

	void Session::ApplyMarkers(Document& d)
	{
		d.editor.ClearMarkers();
		for (const auto& e : errors)
			if (e.line > 0 && e.file == d.file)
				d.editor.AddMarker((size_t)(e.line - 1), style.errorLineNumber, style.errorLine, e.message, e.message);
		if (pausedLine > 0 && pausedFile == d.file)
		{
			const std::string why = debugger.AtError() ? debugger.Reason() : "";
			d.editor.AddMarker((size_t)(pausedLine - 1), style.pausedLineNumber, style.pausedLine, why, why);
		}
	}

	Document* Session::Find(const std::string& file) const
	{
		for (Document* d : documents)
			if (d->file == file)
				return d;
		return nullptr;
	}

	void Session::ToggleBreakpoint(const std::string& file, int line)
	{
		if (line <= 0)
			return;
		Document* d = Find(file);
		if (d && !d->wren)
			return;
		if (d && d->loaded)
		{
			const size_t l = (size_t)(line - 1);
			d->editor.SetUserData(l, d->editor.GetUserData(l) ? nullptr : (void*)1);
		}
		else
		{
			auto& lines = breakpoints[file];
			if (!lines.erase(line))
				lines.insert(line);
			if (lines.empty())
				breakpoints.erase(file);
		}
		Sync();
	}

	void Session::ToggleBreakpointAtCursor(Document& doc)
	{
		if (doc.wren)
			ToggleBreakpoint(doc.file, (int)doc.editor.GetMainCursorPosition().line + 1);
	}

	bool Session::HasBreakpoint(const std::string& file, int line)
	{
		Sync();
		auto it = breakpoints.find(file);
		return it != breakpoints.end() && it->second.count(line) > 0;
	}

	void Session::ClearBreakpoints()
	{
		for (Document* d : documents)
			for (int line : doc_breakpoints(*d))
				d->editor.SetUserData((size_t)(line - 1), nullptr);
		breakpoints.clear();
		Sync();
	}

	const std::map<std::string, std::set<int>>& Session::Breakpoints()
	{
		Sync();
		return breakpoints;
	}

	void Session::SetBreakpoints(const std::map<std::string, std::set<int>>& value)
	{
		for (Document* d : documents)
			for (int line : doc_breakpoints(*d))
				d->editor.SetUserData((size_t)(line - 1), nullptr);
		breakpoints = value;
		for (Document* d : documents)
			ApplyBreakpoints(*d);
		Sync();
	}

	void Session::SetBreakOnError(bool enabled)
	{
		if (debugger.BreakOnError() == enabled)
			return;
		debugger.SetBreakOnError(enabled);
		if (onChanged)
			onChanged();
	}

	bool Session::BreakOnError() const
	{
		return debugger.BreakOnError();
	}

	void Session::SetErrors(const std::vector<Error>& value)
	{
		errors = value;
	}

	void Session::SelectFrame(int frame)
	{
		selectedFrame = frame;
	}

	bool Session::Update()
	{
		Sync();

		// Each time the debugger stops: show the line
		bool newlyPaused = false;
		const std::uint32_t count = debugger.PauseCount();
		if (count != pauseCount)
		{
			pauseCount = count;
			if (debugger.IsPaused())
			{
				newlyPaused = true;
				selectedFrame = 0;
				const auto frames = debugger.Frames();
				if (!frames.empty() && !frames[0].file.empty() && openFile)
					openFile(frames[0].file, frames[0].line);
			}
		}

		// Markers: the errors, and the line the selected frame is at
		std::string sig;
		for (const auto& e : errors)
			sig += e.file + ":" + std::to_string(e.line) + ":" + e.message + "\n";
		pausedFile.clear();
		pausedLine = 0;
		if (debugger.IsPaused())
		{
			const auto frames = debugger.Frames();
			if (!frames.empty())
			{
				selectedFrame = (std::max)(0, (std::min)(selectedFrame, (int)frames.size() - 1));
				const auto& f = frames[(size_t)selectedFrame];
				pausedFile = f.file;
				pausedLine = f.line;
			}
			sig += "@" + pausedFile + ":" + std::to_string(pausedLine);
		}
		if (sig != markerSignature)
		{
			markerSignature = sig;
			for (Document* d : documents)
				ApplyMarkers(*d);
		}
		return newlyPaused;
	}

	void Session::HandleShortcuts(Document* active)
	{
		const ImGuiInputFlags g = ImGuiInputFlags_RouteGlobal;
		const bool paused = debugger.IsPaused();
		if (paused)
		{
			if (ImGui::Shortcut(ImGuiKey_F5, g)) debugger.Command(Step::Continue);
			if (ImGui::Shortcut(ImGuiMod_Shift | ImGuiKey_F5, g)) debugger.Stop();
			if (ImGui::Shortcut(ImGuiKey_F10, g)) debugger.Command(Step::Over);
			if (ImGui::Shortcut(ImGuiKey_F11, g)) debugger.Command(Step::Into);
			if (ImGui::Shortcut(ImGuiMod_Shift | ImGuiKey_F11, g)) debugger.Command(Step::Out);
		}
		else if (ImGui::Shortcut(ImGuiKey_Pause, g) && running)
			debugger.Command(Step::Pause);
		if (ImGui::Shortcut(ImGuiKey_F9, g) && active != nullptr)
			ToggleBreakpointAtCursor(*active);
	}
}
