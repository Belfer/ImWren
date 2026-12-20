#include <imwren/editor.h>

#include <cstring>
#include <filesystem>

namespace ImWren
{
	namespace fs = std::filesystem;

	static std::string file_label(const std::string& file, int line)
	{
		return fs::path(file).filename().generic_string() + ":" + std::to_string(line);
	}

	namespace { struct FontScope
	{
		bool pushed;
		explicit FontScope(ImFont* font) : pushed(font != nullptr) { if (pushed) ImGui::PushFont(font); }
		~FontScope() { if (pushed) ImGui::PopFont(); }
	}; }

	static void banner(ImU32 color, const std::string& text)
	{
		ImDrawList* draw = ImGui::GetWindowDrawList();
		const ImVec2 p = ImGui::GetCursorScreenPos();
		const float w = ImGui::GetContentRegionAvail().x;
		const float pad = ImGui::GetStyle().FramePadding.x;
		ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - pad * 2);
		const ImVec2 size = ImGui::CalcTextSize(text.c_str(), nullptr, false, w - pad * 2);
		draw->AddRectFilled(p, ImVec2(p.x + w, p.y + size.y + pad * 2), color, ImGui::GetStyle().FrameRounding + 2);
		ImGui::SetCursorScreenPos(ImVec2(p.x + pad, p.y + pad));
		ImGui::TextUnformatted(text.c_str());
		ImGui::PopTextWrapPos();
		ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + size.y + pad * 2 + ImGui::GetStyle().ItemSpacing.y));
		ImGui::Dummy(ImVec2(0, 0));
	}

	bool Session::ToolButton(const char* label, const char* id, const char* tip, bool enabled, bool accent)
	{
		ImGui::BeginDisabled(!enabled);
		if (accent) ImGui::PushStyleColor(ImGuiCol_Text, style.accent);
		const std::string text = std::string(label) + "##" + id;
		// A single glyph (an icon) gets a square button, words their own width
		const size_t n = std::strlen(label);
		const bool glyph = n == 1 || (n <= 4 && ((unsigned char)label[0] & 0x80) != 0);
		const float width = glyph ? ImGui::GetFrameHeight() * 1.4f : 0.0f;
		const bool pressed = ImGui::Button(text.c_str(), ImVec2(width, 0));
		if (accent) ImGui::PopStyleColor();
		ImGui::EndDisabled();
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled))
			ImGui::SetTooltip("%s", tip);
		ImGui::SameLine();
		return pressed;
	}

	void Session::DrawToolbar()
	{
		const bool paused = debugger.IsPaused();
		if (paused)
		{
			if (ToolButton(style.icons.resume, "continue", "Continue (F5)", true, true)) debugger.Command(Step::Continue);
		}
		else if (ToolButton(style.icons.pause, "break", "Break: stop at the next line of your code (Pause)", running && !debugger.PauseRequested()))
			debugger.Command(Step::Pause);
		if (ToolButton(style.icons.stepOver, "over", "Step over (F10)", paused)) debugger.Command(Step::Over);
		if (ToolButton(style.icons.stepInto, "into", "Step into (F11)", paused)) debugger.Command(Step::Into);
		if (ToolButton(style.icons.stepOut, "out", "Step out (Shift+F11)", paused)) debugger.Command(Step::Out);
		if (ToolButton(style.icons.stop, "stop", "Stop: drop the paused call (Shift+F5)", paused)) debugger.Stop();
		ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x * 2);
		bool brk = debugger.BreakOnError();
		if (ImGui::Checkbox("Break on errors", &brk))
			SetBreakOnError(brk);
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
			ImGui::SetTooltip("Pause at a runtime error, with its values, before it aborts the call");
	}

	void Session::DrawStatus()
	{
		const bool paused = debugger.IsPaused();
		const auto frames = paused ? debugger.Frames() : std::vector<Frame>{};
		if (paused && debugger.AtError())
			banner(style.errorBanner, debugger.Reason() + "   " + style.atErrorHint);
		else if (paused && !frames.empty())
			ImGui::TextColored(style.pausedText, "%s in %s, %s", debugger.Reason().c_str(), frames[0].function.c_str(),
				file_label(frames[0].file.empty() ? frames[0].module : frames[0].file, frames[0].line).c_str());
		else if (debugger.PauseRequested())
			ImGui::TextDisabled("Waiting for the next line of your code...");
		else if (running)
			ImGui::TextDisabled("Running. Click beside a line number (or press F9) for a breakpoint.");
		else
			ImGui::TextDisabled("Not running.");
	}

	void Session::DrawCallStack()
	{
		{
			FontScope bold(style.boldFont);
			ImGui::TextUnformatted("Call stack");
		}
		const auto frames = debugger.IsPaused() ? debugger.Frames() : std::vector<Frame>{};
		if (frames.empty())
			ImGui::TextDisabled(debugger.IsPaused() ? "(no frames)" : "(running)");
		for (int i = 0; i < (int)frames.size(); ++i)
		{
			const auto& f = frames[(size_t)i];
			const std::string label = f.function + "##frame" + std::to_string(i);
			if (ImGui::Selectable(label.c_str(), i == selectedFrame))
			{
				selectedFrame = i;
				if (!f.file.empty() && openFile)
					openFile(f.file, f.line);
			}
			ImGui::SameLine();
			ImGui::TextDisabled("%s", file_label(f.file.empty() ? f.module : f.file, f.line).c_str());
		}
	}

	void Session::DrawBreakpoints()
	{
		Sync();
		{
			FontScope bold(style.boldFont);
			ImGui::TextUnformatted("Breakpoints");
		}
		if (breakpoints.empty())
		{
			ImGui::TextDisabled("None yet");
			return;
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Remove all"))
		{
			ClearBreakpoints();
			return;
		}
		std::string removeFile;
		int removeLine = 0;
		for (const auto& b : breakpoints)
		{
			for (int line : b.second)
			{
				ImGui::PushID((b.first + ":" + std::to_string(line)).c_str());
				// The dot
				const float h = ImGui::GetTextLineHeight();
				const ImVec2 p = ImGui::GetCursorScreenPos();
				ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + h * 0.5f, p.y + h * 0.5f), h * 0.3f, style.breakpoint);
				ImGui::Dummy(ImVec2(h, h));
				ImGui::SameLine();
				if (ImGui::Selectable(file_label(b.first, line).c_str(), false, ImGuiSelectableFlags_AllowOverlap) && openFile)
					openFile(b.first, line);
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
					ImGui::SetTooltip("%s", b.first.c_str());
				ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ImGui::GetFrameHeight());
				if (ImGui::SmallButton(style.icons.remove))
				{
					removeFile = b.first;
					removeLine = line;
				}
				ImGui::PopID();
			}
		}
		if (removeLine > 0)
			ToggleBreakpoint(removeFile, removeLine);
	}

	void Session::VariableRows(const std::vector<Variable>& vars, int depth)
	{
		for (int i = 0; i < (int)vars.size(); ++i)
		{
			const Variable& v = vars[(size_t)i];
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::PushID(i);
			ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_DrawLinesToNodes;
			if (!v.expandable)
				flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
			const bool open = ImGui::TreeNodeEx(v.name.c_str(), flags);
			if (ImGui::BeginPopupContextItem("##var"))
			{
				if (ImGui::MenuItem("Copy value")) ImGui::SetClipboardText(v.value.c_str());
				if (ImGui::MenuItem("Copy name")) ImGui::SetClipboardText(v.name.c_str());
				ImGui::EndPopup();
			}
			ImGui::TableNextColumn();
			{
				FontScope mono(style.monoFont);
				ImGui::TextUnformatted(v.value.c_str());
			}
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) && ImGui::GetItemRectSize().x > ImGui::GetContentRegionAvail().x)
				ImGui::SetTooltip("%s", v.value.c_str());
			ImGui::TableNextColumn();
			ImGui::TextDisabled("%s", v.type.c_str());
			if (open && v.expandable)
			{
				if (depth < 24)
					VariableRows(debugger.Children(v.id), depth + 1);
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
	}

	void Session::VariableSection(const char* label, const char* help, const std::vector<Variable>& vars, bool open)
	{
		if (vars.empty())
			return;
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		bool expanded;
		{
			FontScope bold(style.boldFont);
			expanded = ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_SpanAllColumns | (open ? ImGuiTreeNodeFlags_DefaultOpen : 0));
		}
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
			ImGui::SetTooltip("%s", help);
		ImGui::TableNextColumn();
		ImGui::TextDisabled("%d", (int)vars.size());
		ImGui::TableNextColumn();
		if (expanded)
		{
			VariableRows(vars, 0);
			ImGui::TreePop();
		}
	}

	void Session::DrawVariables()
	{
		if (!debugger.IsPaused())
		{
			ImGui::TextDisabled("Variables show here while paused.");
			return;
		}
		if (ImGui::BeginTable("##vars", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV))
		{
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.32f);
			ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.5f);
			ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, 0.18f);
			ImGui::TableHeadersRow();
			ImGui::PushID(selectedFrame);
			VariableSection("Locals", "this, the parameters and the variables in scope", debugger.Locals(selectedFrame), true);
			VariableSection("Captured", "Static fields (__name) and variables a function closes over", debugger.Captured(selectedFrame), true);
			VariableSection("Module", "The module's top-level variables", debugger.ModuleVariables(selectedFrame), false);
			ImGui::PopID();
			ImGui::EndTable();
		}
	}

	void Session::DrawDebugPanel()
	{
		ImGui::PushID(this);
		DrawToolbar();
		DrawStatus();
		ImGui::Spacing();
		if (ImGui::BeginTable("##debug", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV, ImGui::GetContentRegionAvail()))
		{
			ImGui::TableSetupColumn("left", ImGuiTableColumnFlags_WidthStretch, 0.34f);
			ImGui::TableSetupColumn("right", ImGuiTableColumnFlags_WidthStretch, 0.66f);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::BeginChild("##stack", ImVec2(0, 0));
			DrawCallStack();
			ImGui::Spacing();
			DrawBreakpoints();
			ImGui::EndChild();
			ImGui::TableNextColumn();
			DrawVariables();
			ImGui::EndTable();
		}
		ImGui::PopID();
	}
}
