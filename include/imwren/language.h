#pragma once

// Wren for ImGuiColorTextEdit: keywords, declarations and the core classes are coloured; `//`
// and nested `/* */` comments, strings with `\` escapes and `%(...)` interpolation, raw
// `"""` strings, and fields (`_x`, `__x`) as identifiers.

#include <TextEditor.h>

#include <initializer_list>
#include <string>

namespace ImWren
{
	// The Wren language definition (one shared instance)
	const TextEditor::Language* Language();

	// Colours your own classes like the core ones (e.g. what your foreign modules provide).
	// Call before opening documents.
	void AddClassNames(std::initializer_list<const char*> names);
	void AddClassName(const std::string& name);

	// A dark palette that goes with ImGui's default dark style. The background follows the
	// current ImGui style's window background.
	TextEditor::Palette Palette();
}
