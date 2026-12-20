// Session and Document breakpoints, without drawing anything.

#include <imwren/debugger.h>
#include <imwren/editor.h>

#include <imgui.h>

#include <cstdio>
#include <set>
#include <string>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static std::string lines(int n)
{
	std::string text;
	for (int i = 1; i <= n; i++)
		text += "var a" + std::to_string(i) + " = " + std::to_string(i) + "\n";
	return text;
}

static std::set<int> breakpoints(ImWren::Session& session, const std::string& file)
{
	const auto& all = session.Breakpoints();
	auto it = all.find(file);
	return it == all.end() ? std::set<int>{} : it->second;
}

int main()
{
	ImGui::CreateContext();
	{
		ImWren::Debugger debugger;
		ImWren::Session session(debugger);
		const std::string file = ImWren::NormalizePath("game.wren");

		// Breakpoints the session has before the file opens (say, restored from settings)
		session.SetBreakpoints({ { file, { 5, 12 } } });

		{
			ImWren::Document doc(session, file);
			CHECK(session.HasBreakpoint(file, 5));   // still there before it has text
			CHECK(session.HasBreakpoint(file, 12));
			doc.SetText(lines(20));
			CHECK(session.HasBreakpoint(file, 5));
			CHECK(session.HasBreakpoint(file, 12));
			CHECK(!session.HasBreakpoint(file, 1));
			CHECK(breakpoints(session, file).size() == 2);

			session.ToggleBreakpoint(file, 7);
			CHECK(session.HasBreakpoint(file, 7));
			doc.SetText(lines(20)); // reloaded from disk keeps them
			CHECK((breakpoints(session, file) == std::set<int>{ 5, 7, 12 }));
		}
		// Closed, the file keeps its breakpoints, and they come back when it opens again
		CHECK((breakpoints(session, file) == std::set<int>{ 5, 7, 12 }));
		{
			ImWren::Document doc(session, file);
			doc.SetText(lines(20));
			CHECK((breakpoints(session, file) == std::set<int>{ 5, 7, 12 }));
		}

		// Toggled before its text arrives, it lands on the right line
		{
			ImWren::Document doc(session, file);
			session.ToggleBreakpoint(file, 9);
			doc.SetText(lines(20));
			CHECK((breakpoints(session, file) == std::set<int>{ 5, 7, 9, 12 }));
		}
	}
	ImGui::DestroyContext();

	if (failures == 0)
		std::printf("All editor tests passed\n");
	return failures == 0 ? 0 : 1;
}
