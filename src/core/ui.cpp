#include "core/ui.h"
#include "core/app.h"
#include <pe/math/types.h>
#include <pe/math/color.h>
#include <cmath>
#include <cstdio>
#include <algorithm>

namespace rally::ui {
	namespace {
		pe::Font bodyFont, headFont;
		bool haveHead = false;    // otherwise titles use the body font

		int widgetCount = 0;      // widgets declared this frame
		int lastWidgetCount = 0;  // from last frame (focus wraps over this)
		int focus = 0;
		bool activate = false;    // enter/A pressed this frame
		int horizontal = 0;       // -1/+1 left/right nav this frame
		bool mouseMoved = false;
		bool editing = false;     // a textField is capturing keys
		int editingIndex = -1;
		bool backPressed = false;
		std::function<void(SoundEvent)> soundHook;
		void sound(SoundEvent e) { if (soundHook) soundHook(e); }

		bool padPressed(pe::PadButton b) { return inputs().pressed(b); }

		// Focus bookkeeping: returns this widget's index and whether it has focus.
		bool nextWidget(pe::Rect r, int& index) {
			index = widgetCount++;
			pe::Vec2 m = inputs().mousePosition();
			if (mouseMoved && r.contains(m) && focus != index) { focus = index; sound(SoundEvent::Move); }
			return focus == index;
		}

		void drawFrame(pe::Rect r, bool focused, bool enabled) {
			pe::Color bg = focused ? pe::Color{ 52, 46, 30, 240 } : pe::Color{ 38, 42, 50, 230 };
			if (!enabled) bg = pe::Color{ 30, 32, 36, 200 };
			pe::ui::canvas().rect(r, bg);
			if (focused && enabled) {
				pe::ui::canvas().rect(shapes::pixels(r.x, r.y, (5 * s()), r.height), kAccent);
				pe::ui::canvas().outline(r, 1.5f, kAccent);
			}
		}

	}

	void init() {
		// Bahnschrift ships with Windows 10+ and has the right motorsport look;
		// it is loaded from the system at runtime, never bundled.
		const char* body[] = {
			"C:/Windows/Fonts/bahnschrift.ttf",
			"C:/Windows/Fonts/segoeuib.ttf",
			"/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
			"/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
		};
		bool haveBody = false;
		for (const char* path : body)
			if (!haveBody && fileExists(path)) haveBody = bodyFont.load(path, 64);
		if (!haveBody) bodyFont.loadDefault(64);
		const char* head = "res/fonts/Cherry_Bomb_One/CherryBombOne-Regular.ttf";
		haveHead = fileExists(head) && headFont.load(head, 128);
	}

	void shutdown() {
		bodyFont = {};
		headFont = {};
		haveHead = false;
	}

	float s() { return pe::ui::screenSize().y / 1080.0f; }
	const pe::Font& font() { return bodyFont; }
	const pe::Font& titleFont() { return haveHead ? headFont : bodyFont; }

	void beginFrame() {
		lastWidgetCount = widgetCount;
		widgetCount = 0;
		pe::Vec2 d = inputs().mouseDelta();
		mouseMoved = (d.x != 0 || d.y != 0) || inputs().pressed(pe::MouseButton::Left);
		activate = false;
		horizontal = 0;
		backPressed = false;

		if (editing) {
			if (inputs().pressed(pe::Key::Enter) || inputs().pressed(pe::Key::Escape) || inputs().pressed(pe::Key::Tab)) editing = false;
			return;
		}

		int n = std::max(1, lastWidgetCount);
		if (inputs().pressed(pe::Key::Down) || padPressed(pe::PadButton::DpadDown)) { focus = (focus + 1) % n; sound(SoundEvent::Move); }
		if (inputs().pressed(pe::Key::Up) || padPressed(pe::PadButton::DpadUp)) { focus = (focus - 1 + n) % n; sound(SoundEvent::Move); }
		if (inputs().pressed(pe::Key::Left) || padPressed(pe::PadButton::DpadLeft)) horizontal = -1;
		if (inputs().pressed(pe::Key::Right) || padPressed(pe::PadButton::DpadRight)) horizontal = 1;
		if (inputs().pressed(pe::Key::Enter) || padPressed(pe::PadButton::South)) activate = true;
		if (inputs().pressed(pe::Key::Escape) || padPressed(pe::PadButton::East)) { backPressed = true; sound(SoundEvent::Back); }
		if (focus >= n) focus = 0;
	}

	void resetFocus() { focus = 0; editing = false; }
	void setSoundHook(std::function<void(SoundEvent)> fn) { soundHook = std::move(fn); }

	bool back() { return backPressed && !editing; }
	bool typing() { return editing; }

	pe::Vec2 measure(const std::string& str, float size, bool title) {
		const pe::Font& f = title ? titleFont() : font();
		return f.measure(str, size, size * 0.02f);
	}

	void text(const std::string& str, float x, float y, float size, pe::Color c, Align a, bool title) {
		const pe::Font& f = title ? titleFont() : font();
		pe::Vec2 sz = f.measure(str, size, size * 0.02f);
		if (a == Center) x -= sz.x * 0.5f;
		else if (a == Right) x -= sz.x;
		pe::ui::canvas().text(f, str, { std::round(x), std::round(y) }, c, size, size * 0.02f);
	}

	void panel(pe::Rect r, pe::Color c) {
		pe::ui::canvas().rect(r, c);
		pe::ui::canvas().rect(shapes::pixels(r.x, r.y, r.width, (3 * s())), kAccent);
	}

	bool button(pe::Rect r, const std::string& label, bool enabled) {
		int idx;
		bool f = nextWidget(r, idx);
		drawFrame(r, f, enabled);
		float fs = r.height * 0.5f;
		text(label, r.x + r.width * 0.5f, r.y + (r.height - fs) * 0.5f, fs, enabled ? kText : kTextDim, Center);
		if (!enabled) return false;
		bool clicked = r.contains(inputs().mousePosition()) && inputs().pressed(pe::MouseButton::Left);
		if (clicked || (f && activate)) { sound(SoundEvent::Select); return true; }
		return false;
	}

	bool toggle(pe::Rect r, const std::string& label, bool& v) {
		int idx;
		bool f = nextWidget(r, idx);
		drawFrame(r, f, true);
		float fs = r.height * 0.45f;
		text(label, r.x + 16 * s(), r.y + (r.height - fs) * 0.5f, fs, kText);
		text(v ? "ON" : "OFF", r.x + r.width - 16 * s(), r.y + (r.height - fs) * 0.5f, fs, v ? kAccent : kTextDim, Right);
		bool clicked = r.contains(inputs().mousePosition()) && inputs().pressed(pe::MouseButton::Left);
		if (clicked || (f && (activate || horizontal != 0))) { v = !v; sound(SoundEvent::Select); return true; }
		return false;
	}

	bool slider(pe::Rect r, const std::string& label, float& v, float lo, float hi, const char* fmt, float displayScale) {
		int idx;
		bool f = nextWidget(r, idx);
		drawFrame(r, f, true);
		float fs = r.height * 0.45f;
		text(label, r.x + 16 * s(), r.y + (r.height - fs) * 0.5f, fs, kText);
		pe::Rect bar = { r.x + r.width * 0.5f, r.y + r.height * 0.42f, r.width * 0.32f, r.height * 0.16f };
		pe::ui::canvas().rect(bar, pe::Color{ 60, 64, 72, 255 });
		float t = (v - lo) / (hi - lo);
		pe::ui::canvas().rect({ bar.x, bar.y, bar.width * t, bar.height }, kAccent);
		char buf[32];
		std::snprintf(buf, sizeof buf, fmt, v * displayScale);
		text(buf, r.x + r.width - 16 * s(), r.y + (r.height - fs) * 0.5f, fs, kText, Right);

		bool changed = false;
		pe::Vec2 m = inputs().mousePosition();
		pe::Rect hit = { bar.x - 6, r.y, bar.width + 12, r.height };
		if (inputs().down(pe::MouseButton::Left) && hit.contains(m)) {
			float nt = std::clamp((m.x - bar.x) / bar.width, 0.0f, 1.0f);
			v = lo + nt * (hi - lo);
			changed = true;
		}
		if (f && horizontal != 0) {
			v = std::clamp(v + horizontal * (hi - lo) * 0.05f, lo, hi);
			sound(SoundEvent::Move);
			changed = true;
		}
		return changed;
	}

	bool choice(pe::Rect r, const std::string& label, int& idx, const std::vector<std::string>& opts) {
		int wi;
		bool f = nextWidget(r, wi);
		drawFrame(r, f, true);
		float fs = r.height * 0.45f;
		text(label, r.x + 16 * s(), r.y + (r.height - fs) * 0.5f, fs, kText);
		if (opts.empty()) return false;
		idx = std::clamp(idx, 0, (int)opts.size() - 1);
		std::string shown = "< " + opts[idx] + " >";
		text(shown, r.x + r.width - 16 * s(), r.y + (r.height - fs) * 0.5f, fs, kAccent, Right);
		bool clicked = r.contains(inputs().mousePosition()) && inputs().pressed(pe::MouseButton::Left);
		int dir = 0;
		if (clicked) dir = (inputs().mousePosition().x < r.x + r.width * 0.75f) ? -1 : 1;
		if (f && horizontal != 0) dir = horizontal;
		if (f && activate) dir = 1;
		if (dir != 0) {
			idx = (idx + dir + (int)opts.size()) % (int)opts.size();
			sound(SoundEvent::Select);
			return true;
		}
		return false;
	}

	bool textField(pe::Rect r, const std::string& label, std::string& value, int maxLen) {
		int idx;
		bool f = nextWidget(r, idx);
		drawFrame(r, f, true);
		float fs = r.height * 0.45f;
		text(label, r.x + 16 * s(), r.y + (r.height - fs) * 0.5f, fs, kTextDim);
		bool active = editing && editingIndex == idx;
		bool clicked = r.contains(inputs().mousePosition()) && inputs().pressed(pe::MouseButton::Left);
		if (!active && (clicked || (f && activate))) {
			editing = true; editingIndex = idx; active = true;
		}
		bool changed = false;
		if (active) {
			if (!f) { editing = false; active = false; }
			pe::ui::requestText();
			for (char c : inputs().text())
				if (c >= 32 && c < 127 && (int)value.size() < maxLen) { value.push_back(c); changed = true; }
			if (inputs().typed(pe::Key::Backspace) && !value.empty()) { value.pop_back(); changed = true; }
		}
		std::string shown = value;
		if (active && std::fmod(pe::Window::time(), 1.0) < 0.5) shown += "_";
		text(shown, r.x + r.width - 16 * s(), r.y + (r.height - fs) * 0.5f, fs, active ? kAccent : kText, Right);
		return changed;
	}

	std::string formatTime(double t, bool sign) {
		char buf[32];
		const char* pre = "";
		if (sign) pre = t < 0 ? "-" : "+";
		double a = std::fabs(t);
		int m = (int)(a / 60.0);
		double sec = a - m * 60.0;
		if (m > 0) std::snprintf(buf, sizeof buf, "%s%d:%06.3f", pre, m, sec);
		else std::snprintf(buf, sizeof buf, "%s%.3f", pre, sec);
		return buf;
	}
}
