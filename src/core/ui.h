#pragma once
#include <pe/math/types.h>
#include <pe/math/color.h>
#include <pe/gfx/font.h>
#include <pe/math/rect.h>
#include <functional>
#include <string>
#include <vector>

namespace rally::ui {
	// Palette.
	inline const pe::Color kBg = { 18, 20, 24, 235 };
	inline const pe::Color kPanel = { 28, 31, 38, 230 };
	inline const pe::Color kAccent = { 255, 176, 0, 255 };
	inline const pe::Color kAccentDim = { 160, 110, 0, 255 };
	inline const pe::Color kText = { 236, 236, 240, 255 };
	inline const pe::Color kTextDim = { 150, 155, 165, 255 };
	inline const pe::Color kGood = { 90, 210, 120, 255 };
	inline const pe::Color kBad = { 235, 80, 70, 255 };

	enum Align { Left, Center, Right };

	void init();
	void shutdown();

	// Call at the start of each frame's UI pass. Handles keyboard/gamepad
	// focus movement between the widgets drawn last frame.
	void beginFrame();
	// Reset focus to the first widget (call when a screen opens).
	void resetFocus();

	float s();                    // UI scale (screen height / 1080)
	const pe::Font& font();
	const pe::Font& titleFont();

	void text(const std::string& str, float x, float y, float size, pe::Color c, Align a = Left, bool title = false);
	pe::Vec2 measure(const std::string& str, float size, bool title = false);
	void panel(pe::Rect r, pe::Color c = kPanel);

	// Widgets return true when activated / value changed.
	bool button(pe::Rect r, const std::string& label, bool enabled = true);
	bool toggle(pe::Rect r, const std::string& label, bool& v);
	bool slider(pe::Rect r, const std::string& label, float& v, float lo, float hi, const char* fmt = "%.0f%%", float displayScale = 100.0f);
	bool choice(pe::Rect r, const std::string& label, int& idx, const std::vector<std::string>& opts);
	bool textField(pe::Rect r, const std::string& label, std::string& value, int maxLen = 32);

	// True if the "back" input (Esc / gamepad B) was pressed this frame and
	// no text field is capturing it.
	bool back();
	// True while a text field has keyboard focus (gameplay keys should be ignored).
	bool typing();

	// Menu sounds: called when focus moves, a widget is activated, or back is pressed.
	enum class SoundEvent { Select, Move, Back };
	void setSoundHook(std::function<void(SoundEvent)> fn);

	// Everything drawn between these is moved and scaled about `pivot` (in pixels).
	// Where the mouse has to click doesn't move with it. They don't nest.
	void beginMotion(pe::Vec2 offset, float scale = 1.0f, pe::Vec2 pivot = pe::Vec2(0.0f));
	void endMotion();
	float sinceOpened();          // seconds since resetFocus()

	// Small helpers.
	std::string formatTime(double seconds, bool sign = false);
}
