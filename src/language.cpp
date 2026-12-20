#include <imwren/language.h>

#include <languages/TextEditorC.h>

namespace ImWren
{
	static TextEditor::Iterator get_identifier(TextEditor::Iterator start, TextEditor::Iterator end)
	{
		if (start < end && (*start == '_' || TextEditor::CodePoint::isXidStart(*start)))
		{
			start++;
			while (start < end && (*start == '_' || TextEditor::CodePoint::isXidContinue(*start)))
				start++;
		}
		return start;
	}

	static TextEditor::Language& language()
	{
		static TextEditor::Language l;
		static bool initialized = false;
		if (!initialized)
		{
			initialized = true;
			l.name = "Wren";
			l.singleLineComment = "//";
			l.commentStart = "/*";
			l.commentEnd = "*/";
			l.nestedComments = true;
			l.hasDoubleQuotedStrings = true;
			l.otherStringStart = "\"\"\"";
			l.otherStringEnd = "\"\"\"";
			l.stringEscape = '\\';

			static const char* const keywords[] = {
				"as", "break", "continue", "else", "false", "for", "if", "in", "is", "null", "return",
				"super", "this", "true", "while", "Fn", "Fiber"
			};
			static const char* const declarations[] = {
				"var", "class", "construct", "static", "foreign", "import"
			};
			static const char* const core[] = {
				"Bool", "Class", "List", "Map", "MapEntry", "Null", "Num", "Object", "Range", "Sequence",
				"String", "System", "Random", "Meta"
			};
			for (auto k : keywords) l.keywords.insert(k);
			for (auto d : declarations) l.declarations.insert(d);
			for (auto c : core) l.identifiers.insert(c);

			l.isPunctuation = TextEditorC::isPunctuation;
			l.getIdentifier = get_identifier;
			l.getNumber = TextEditorC::getNumber;
		}
		return l;
	}

	const TextEditor::Language* Language()
	{
		return &language();
	}

	void AddClassNames(std::initializer_list<const char*> names)
	{
		for (auto n : names)
			language().identifiers.insert(n);
	}

	void AddClassName(const std::string& name)
	{
		language().identifiers.insert(name);
	}

	TextEditor::Palette Palette()
	{
		TextEditor::Palette p = TextEditor::GetDarkPalette();
		auto set = [&p](TextEditor::Color c, ImU32 v) { p[(size_t)c] = v; };
		// ImU32 colours are ABGR
		set(TextEditor::Color::text, 0xFFEBDED6);
		set(TextEditor::Color::keyword, 0xFFDDC458);      // #58c4dd
		set(TextEditor::Color::declaration, 0xFFEA92C7);  // #c792ea
		set(TextEditor::Color::identifier, 0xFF6BCBFF);   // #ffcb6b
		set(TextEditor::Color::number, 0xFF6C8CF7);       // #f78c6c
		set(TextEditor::Color::string, 0xFF8DE8C3);       // #c3e88d
		set(TextEditor::Color::punctuation, 0xFFB8A79A);
		set(TextEditor::Color::comment, 0xFF907A6B);
		set(TextEditor::Color::background, ImGui::ColorConvertFloat4ToU32(ImGui::GetStyle().Colors[ImGuiCol_WindowBg]));
		set(TextEditor::Color::lineNumber, 0xFF6E625A);
		set(TextEditor::Color::currentLineNumber, 0xFFDDC458);
		set(TextEditor::Color::currentLineHighlight, 0x14FFFFFF);
		set(TextEditor::Color::currentLineHighlightBorder, 0x00000000);
		set(TextEditor::Color::selection, 0x66A2842A);
		set(TextEditor::Color::cursor, 0xFFDDC458);
		return p;
	}
}
