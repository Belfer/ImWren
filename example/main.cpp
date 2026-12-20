// ImWren example: one Wren script in an editor, run every frame, with the debugger.
//
// The host side of debugging is small: make the VM with Debugger::Configure(), Attach() it,
// tell it which file each module came from, and make the calls that may stop through
// Debugger::Call(). While paused, call Resume() once the user asks to go on.

#include <imwren/imwren.h>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace
{
	struct Circle { float x, y, r, hue; };

	struct Example
	{
		ImWren::Debugger dbg;
		ImWren::Session session{ dbg };
		std::unique_ptr<ImWren::Document> doc;
		std::string file;

		WrenVM* vm{ nullptr };
		WrenHandle* game{ nullptr };
		WrenHandle* initMethod{ nullptr };
		WrenHandle* updateMethod{ nullptr };
		bool started{ false }; // Game.init() finished
		bool failed{ false };  // an error (or Stop) halted it until it runs again

		std::vector<ImWren::Error> errors;
		std::string output;
		bool scrollOutput{ false };

		// What the script drew in its last update, and the size it drew in
		std::vector<Circle> circles;
		std::vector<Circle> drawing;
		ImVec2 canvas{ 400, 300 };
	};

	Example* app = nullptr;

	std::string load(const std::string& path)
	{
		std::ifstream in(path, std::ios::binary);
		std::stringstream ss;
		ss << in.rdbuf();
		return ss.str();
	}

	void log(const std::string& text)
	{
		app->output += text;
		app->scrollOutput = true;
	}

	// ---- Wren callbacks --------------------------------------------------------------------------

	void wren_write(WrenVM*, const char* text)
	{
		log(text);
	}

	void wren_error(WrenVM*, WrenErrorType type, const char* module, int line, const char* message)
	{
		char buf[1024];
		switch (type)
		{
		case WREN_ERROR_COMPILE:
			std::snprintf(buf, sizeof buf, "[%s line %d] %s\n", module, line, message);
			app->errors.push_back({ app->file, line, message });
			break;
		case WREN_ERROR_RUNTIME:
			std::snprintf(buf, sizeof buf, "Runtime error: %s\n", message);
			app->errors.push_back({ "", 0, message });
			break;
		case WREN_ERROR_STACK_TRACE:
			std::snprintf(buf, sizeof buf, "  at %s (%s line %d)\n", message, module, line);
			// The first frame is where the runtime error happened
			if (!app->errors.empty() && app->errors.back().line == 0)
			{
				app->errors.back().file = app->dbg.ModuleFile(module);
				app->errors.back().line = line;
			}
			break;
		}
		log(buf);
	}

	void canvas_width(WrenVM* vm) { wrenSetSlotDouble(vm, 0, app->canvas.x); }
	void canvas_height(WrenVM* vm) { wrenSetSlotDouble(vm, 0, app->canvas.y); }
	void canvas_circle(WrenVM* vm)
	{
		app->drawing.push_back({ (float)wrenGetSlotDouble(vm, 1), (float)wrenGetSlotDouble(vm, 2),
			(float)wrenGetSlotDouble(vm, 3), (float)wrenGetSlotDouble(vm, 4) });
	}

	WrenForeignMethodFn wren_bind(WrenVM*, const char* module, const char* className, bool isStatic, const char* signature)
	{
		if (std::strcmp(className, "Canvas") != 0 || !isStatic)
			return nullptr;
		if (std::strcmp(signature, "width") == 0) return canvas_width;
		if (std::strcmp(signature, "height") == 0) return canvas_height;
		if (std::strcmp(signature, "circle(_,_,_,_)") == 0) return canvas_circle;
		return nullptr;
	}

	// ---- Running the script ----------------------------------------------------------------------

	void release(WrenHandle*& h)
	{
		if (h != nullptr && app->vm != nullptr)
			wrenReleaseHandle(app->vm, h);
		h = nullptr;
	}

	void shutdown_vm()
	{
		if (app->vm == nullptr)
			return;
		release(app->game);
		release(app->initMethod);
		release(app->updateMethod);
		app->dbg.Detach();
		wrenFreeVM(app->vm);
		app->vm = nullptr;
	}

	// (Re)starts the script from the editor's text
	void run()
	{
		shutdown_vm();
		app->errors.clear();
		app->circles.clear();
		app->started = false;
		app->failed = false;
		app->output.clear();

		WrenConfiguration config;
		wrenInitConfiguration(&config);
		config.writeFn = wren_write;
		config.errorFn = wren_error;
		config.bindForeignMethodFn = wren_bind;
		app->dbg.Configure(config);
		app->vm = wrenNewVM(&config);
		app->dbg.Attach(app->vm);
		app->dbg.ClearModules();
		app->dbg.SetModuleFile("main", app->file);

		// The module's top-level code runs outside the debugger: only Call() can stop
		const std::string source = app->doc->GetText();
		if (wrenInterpret(app->vm, "main", source.c_str()) != WREN_RESULT_SUCCESS || !wrenHasVariable(app->vm, "main", "Game"))
		{
			app->failed = true;
			if (app->errors.empty())
				log("The script needs a class Game with static init() and update(dt).\n");
			return;
		}
		wrenEnsureSlots(app->vm, 1);
		wrenGetVariable(app->vm, "main", "Game", 0);
		app->game = wrenGetSlotHandle(app->vm, 0);
		app->initMethod = wrenMakeCallHandle(app->vm, "init()");
		app->updateMethod = wrenMakeCallHandle(app->vm, "update(_)");
		log("Running main.wren\n");
	}

	void finish(WrenInterpretResult result, bool initCall)
	{
		if (result == WREN_RESULT_SUCCESS)
		{
			if (initCall)
				app->started = true;
			else
				app->circles.swap(app->drawing);
		}
		else if (result != WREN_RESULT_SUSPENDED)
		{
			app->failed = true;
			log("Halted. Fix the error and press Ctrl+S (or F5) to run it again.\n");
		}
	}

	// One frame of the script: init() once, then update(dt). A paused call continues where it
	// stopped once the user steps or continues.
	void tick(double dt)
	{
		if (app->vm == nullptr || app->failed)
			return;
		if (app->dbg.IsPaused())
		{
			if (app->dbg.ResumePending())
			{
				const bool initCall = !app->started;
				finish(app->dbg.Resume(), initCall);
			}
			return;
		}
		app->drawing.clear();
		wrenEnsureSlots(app->vm, 2);
		wrenSetSlotHandle(app->vm, 0, app->game);
		if (!app->started)
		{
			finish(app->dbg.Call(app->initMethod), true);
			return;
		}
		wrenSetSlotDouble(app->vm, 1, dt);
		finish(app->dbg.Call(app->updateMethod), false);
	}

	void save_and_run()
	{
		std::ofstream out(app->file, std::ios::binary);
		out << app->doc->GetText();
		app->doc->MarkSaved();
		run();
	}

	// ---- Windows -------------------------------------------------------------------------------

	void editor_window()
	{
		ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(620, 560), ImGuiCond_FirstUseEver);
		const std::string title = app->doc->Name() + (app->doc->IsDirty() ? " *" : "") + "###Editor";
		ImGui::Begin(title.c_str());
		if (ImGui::Button("Save and run (Ctrl+S)"))
			save_and_run();
		ImGui::SameLine();
		const auto pos = app->doc->Editor().GetMainCursorPosition();
		ImGui::TextDisabled("Ln %d, Col %d", (int)pos.line + 1, (int)pos.index + 1);
		app->doc->Render("##main");
		ImGui::End();
	}

	void canvas_window()
	{
		ImGui::SetNextWindowPos(ImVec2(640, 10), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(500, 360), ImGuiCond_FirstUseEver);
		ImGui::Begin("Canvas");
		const ImVec2 p = ImGui::GetCursorScreenPos();
		const ImVec2 size = ImGui::GetContentRegionAvail();
		app->canvas = ImVec2((std::max)(size.x, 50.0f), (std::max)(size.y, 50.0f));
		ImDrawList* draw = ImGui::GetWindowDrawList();
		draw->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), IM_COL32(20, 22, 28, 255));
		for (const auto& c : app->circles)
		{
			float r, g, b;
			ImGui::ColorConvertHSVtoRGB(c.hue, 0.55f, 0.95f, r, g, b);
			draw->AddCircleFilled(ImVec2(p.x + c.x, p.y + c.y), c.r, ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, 1)));
		}
		if (app->dbg.IsPaused())
			draw->AddText(ImVec2(p.x + 8, p.y + 6), IM_COL32(255, 200, 0, 255), "Paused");
		else if (app->failed)
			draw->AddText(ImVec2(p.x + 8, p.y + 6), IM_COL32(240, 110, 110, 255), "Halted. Ctrl+S runs it again.");
		ImGui::Dummy(size);
		ImGui::End();
	}

	void output_window()
	{
		ImGui::SetNextWindowPos(ImVec2(10, 580), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(620, 200), ImGuiCond_FirstUseEver);
		ImGui::Begin("Output");
		ImGui::TextUnformatted(app->output.c_str());
		if (app->scrollOutput)
		{
			ImGui::SetScrollHereY(1.0f);
			app->scrollOutput = false;
		}
		ImGui::End();
	}

	void debug_window(bool bringForward)
	{
		ImGui::SetNextWindowPos(ImVec2(640, 380), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(500, 400), ImGuiCond_FirstUseEver);
		if (bringForward)
			ImGui::SetNextWindowFocus();
		ImGui::Begin("Debug");
		app->session.DrawDebugPanel();
		ImGui::End();
	}
}

int main(int, char**)
{
	if (!glfwInit())
		return 1;
	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
	glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
	glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif
	GLFWwindow* window = glfwCreateWindow(1150, 800, "ImWren example", nullptr, nullptr);
	if (window == nullptr)
		return 1;
	glfwMakeContextCurrent(window);
	glfwSwapInterval(1);

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
	io.IniFilename = nullptr;
	ImGui::StyleColorsDark();
	ImGui_ImplGlfw_InitForOpenGL(window, true);
	ImGui_ImplOpenGL3_Init("#version 330");

	Example example;
	app = &example;
	app->file = ImWren::NormalizePath(IMWREN_EXAMPLE_DIR "main.wren");
	app->doc = std::make_unique<ImWren::Document>(app->session, app->file);
	app->doc->SetText(load(app->file));
	app->dbg.SetBreakOnError(true);
	// Only one file here: show it at the line
	app->session.openFile = [](const std::string&, int line) { app->doc->GoTo(line); };
	app->dbg.onStop = []() { app->failed = true; log("Stopped in the debugger. Ctrl+S (or F5) runs it again.\n"); };
	run();

	double last = glfwGetTime();
	while (!glfwWindowShouldClose(window))
	{
		glfwPollEvents();
		if (glfwGetWindowAttrib(window, GLFW_ICONIFIED))
		{
			glfwWaitEventsTimeout(0.1);
			continue;
		}
		const double now = glfwGetTime();
		const double dt = (std::min)(now - last, 0.1);
		last = now;

		ImGui_ImplOpenGL3_NewFrame();
		ImGui_ImplGlfw_NewFrame();
		ImGui::NewFrame();

		tick(dt);
		app->session.running = app->vm != nullptr && !app->failed;
		app->session.SetErrors(app->errors);
		const bool paused = app->session.Update();

		const bool wasPaused = app->dbg.IsPaused();
		app->session.HandleShortcuts(app->doc.get());
		if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, ImGuiInputFlags_RouteGlobal))
			save_and_run();
		if (!wasPaused && ImGui::Shortcut(ImGuiKey_F5, ImGuiInputFlags_RouteGlobal))
			save_and_run();

		editor_window();
		canvas_window();
		output_window();
		debug_window(paused);

		ImGui::Render();
		int w, h;
		glfwGetFramebufferSize(window, &w, &h);
		glViewport(0, 0, w, h);
		glClearColor(0.08f, 0.08f, 0.1f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
		glfwSwapBuffers(window);
	}

	app->doc.reset();
	shutdown_vm();
	ImGui_ImplOpenGL3_Shutdown();
	ImGui_ImplGlfw_Shutdown();
	ImGui::DestroyContext();
	glfwDestroyWindow(window);
	glfwTerminate();
	return 0;
}
