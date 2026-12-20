#pragma once

// The ImGui half: Wren scripts in ImGuiColorTextEdit with a breakpoint gutter, error and
// paused-line markers and values on hover, plus a debug panel (controls, call stack,
// breakpoints and variables) for an ImWren::Debugger.
//
//     ImWren::Debugger dbg;              // see debugger.h
//     ImWren::Session session(dbg);
//     session.openFile = [&](const std::string& file, int line) { /* show it, then doc.GoTo(line) */ };
//
//     auto doc = std::make_unique<ImWren::Document>(session, "/abs/path/main.wren");
//     doc->SetText(source);
//
//     // every frame
//     session.Update();
//     ImGui::Begin("main.wren"); doc->Render("##main"); ImGui::End();
//     ImGui::Begin("Debug"); session.DrawDebugPanel(); ImGui::End();
//
// The windows, tabs, file loading and saving stay yours: ImWren draws the contents.
// Files are compared as strings, so give the same (e.g. absolute) path everywhere: to
// Document, Debugger::SetModuleFile and Session::SetErrors. NormalizePath() helps.

#include <imwren/debugger.h>
#include <imwren/language.h>

#include <imgui.h>
#include <TextEditor.h>

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ImWren
{
	class Session;

	// An absolute path with '/' separators and no "." or ".." parts
	std::string NormalizePath(const std::string& path);

	struct Style
	{
		ImFont* monoFont{ nullptr }; // the editor, values (null: the current font)
		ImFont* boldFont{ nullptr }; // section headings (null: the current font)

		// Button labels. Plain words by default; set icon-font glyphs if you have them.
		struct
		{
			const char* resume{ "Continue" };
			const char* pause{ "Break" };
			const char* stepOver{ "Over" };
			const char* stepInto{ "Into" };
			const char* stepOut{ "Out" };
			const char* stop{ "Stop" };
			const char* remove{ "x" };
		} icons{};

		ImVec4 accent{ 0.345f, 0.769f, 0.867f, 1.0f };   // the continue button
		ImU32 breakpoint{ IM_COL32(229, 72, 77, 255) };
		ImU32 pausedArrow{ IM_COL32(255, 200, 0, 255) };
		ImU32 pausedLine{ IM_COL32(255, 200, 0, 48) };    // marker behind the paused line
		ImU32 pausedLineNumber{ IM_COL32(255, 200, 0, 255) };
		ImU32 errorLine{ IM_COL32(200, 40, 40, 48) };
		ImU32 errorLineNumber{ IM_COL32(240, 80, 80, 255) };
		ImU32 errorBanner{ IM_COL32(150, 40, 40, 140) };
		ImVec4 pausedText{ 1.0f, 0.8f, 0.2f, 1.0f };

		// Shown after the error in the debug panel when it paused at one
		const char* atErrorHint{ "(continue to let the error finish)" };
	};

	// A script error to mark in the editor
	struct Error
	{
		std::string file{};
		int line{ 0 };          // 1-based; 0 if not known
		std::string message{};
	};

	// One file in a text editor. Wren files (.wren) get the breakpoint gutter, markers and
	// hover values; other files are plain text with the editor's language for their extension.
	class Document
	{
	public:
		Document(Session& session, std::string file);
		~Document(); // its breakpoints stay with the session
		Document(const Document&) = delete;
		Document& operator=(const Document&) = delete;

		const std::string& File() const { return file; }
		std::string Name() const; // the file name without folders
		bool IsWren() const { return wren; }

		TextEditor& Editor() { return editor; }
		const TextEditor& Editor() const { return editor; }

		// Replaces the text (as loaded from disk): keeps its breakpoints and marks it saved
		void SetText(const std::string& text);
		std::string GetText() const { return editor.GetText(); }
		bool IsDirty() const;
		void MarkSaved();
		void SetReadOnly(bool readOnly);
		bool IsReadOnly() const { return readOnly; }

		// Moves the cursor to a 1-based line, scrolls to it and focuses the editor
		void GoTo(int line);

		// The editor. Size 0 fills the space left (negative leaves that much room).
		void Render(const char* id, const ImVec2& size = ImVec2(0, 0));

	private:
		friend class Session;
		void Gutter(TextEditor::Decorator& dec);
		void Hover(TextEditor::PopupData& data);

		Session& session;
		std::string file;
		bool wren{ false };
		bool readOnly{ false };
		bool loaded{ false }; // has its text: until then its breakpoints stay with the session
		size_t savedUndo{ 0 };
		TextEditor editor{};
	};

	// The debugger's UI state for a set of documents: breakpoints (kept on their lines while a
	// file is open, so they move with edits), markers, the selected stack frame and the panel.
	class Session
	{
	public:
		explicit Session(Debugger& debugger);
		~Session();
		Session(const Session&) = delete;
		Session& operator=(const Session&) = delete;

		Debugger& GetDebugger() const { return debugger; }
		Style style{};

		// Show a file at a 1-based line: from the call stack, the breakpoint list, and when the
		// debugger pauses. Open it (as a Document) if it is not open yet.
		std::function<void(const std::string& file, int line)> openFile{};
		// Breakpoints or break-on-error changed, e.g. to save them. While editing moves lines
		// this can come often.
		std::function<void()> onChanged{};
		// Whether the script is running, so Break makes sense. Set it each frame.
		bool running{ true };

		// ---- Breakpoints (by file and 1-based line) --------------------------------------------

		void ToggleBreakpoint(const std::string& file, int line);
		void ToggleBreakpointAtCursor(Document& doc);
		bool HasBreakpoint(const std::string& file, int line);
		void ClearBreakpoints();
		const std::map<std::string, std::set<int>>& Breakpoints();
		void SetBreakpoints(const std::map<std::string, std::set<int>>& breakpoints);

		void SetBreakOnError(bool enabled);
		bool BreakOnError() const;

		// ---- Errors -----------------------------------------------------------------------------

		void SetErrors(const std::vector<Error>& errors);
		const std::vector<Error>& Errors() const { return errors; }

		// ---- Each frame ---------------------------------------------------------------------------

		// Call once a frame before drawing. Returns true on the frame the debugger paused (it has
		// asked openFile to show where), e.g. to bring the debug panel forward.
		bool Update();

		int SelectedFrame() const { return selectedFrame; }
		void SelectFrame(int frame);
		// Where the selected frame is while paused (empty / 0 otherwise)
		const std::string& PausedFile() const { return pausedFile; }
		int PausedLine() const { return pausedLine; }

		Document* Find(const std::string& file) const;
		const std::vector<Document*>& Documents() const { return documents; }

		// ---- Drawing (the contents of your windows) ---------------------------------------------

		void DrawDebugPanel();  // all of the below
		void DrawToolbar();     // continue / break, steps, stop, break on errors
		void DrawStatus();      // where it is paused, or what it is doing
		void DrawCallStack();
		void DrawBreakpoints();
		void DrawVariables();   // locals, captured and module variables of the selected frame

		// The Visual Studio keys: F5 continue, Shift+F5 stop, F9 breakpoint (in [active]),
		// F10 step over, F11 step into, Shift+F11 step out, Pause to break. Skip this if your
		// app uses those keys for other things, and call the debugger yourself.
		void HandleShortcuts(Document* active);

	private:
		friend class Document;
		void Sync();
		void ApplyBreakpoints(Document& doc);
		void ApplyMarkers(Document& doc);
		bool ToolButton(const char* label, const char* id, const char* tip, bool enabled, bool accent = false);
		void VariableRows(const std::vector<Variable>& vars, int depth);
		void VariableSection(const char* label, const char* help, const std::vector<Variable>& vars, bool open);

		Debugger& debugger;
		std::vector<Document*> documents{};
		std::map<std::string, std::set<int>> breakpoints{};
		std::string breakpointSignature{};
		std::vector<Error> errors{};
		std::string markerSignature{};
		std::uint32_t pauseCount{ 0 };
		int selectedFrame{ 0 };
		std::string pausedFile{};
		int pausedLine{ 0 };
	};
}
