// OpenTTD Speed Mod - lets the host of a multiplayer game change the game speed.
// Author: Maciej Borkowski
//
// It writes OpenTTD's own _game_speed variable (percent) in the running server
// process. Unmodified clients follow the server's frame counter by themselves.
#define _WIN32_WINNT 0x0A00
#include <algorithm>
#include <cmath>
#include <windows.h>
#include <windowsx.h>
#include <psapi.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// Addresses are relative to the image base and come from the official symbols.
struct Build {
	uint32_t timestamp, image_size;
	const wchar_t *name;
	uint32_t game_speed, networking, network_server, network_dedicated, pause_mode, frame_counter;
};
static const Build BUILDS[] = {
	{0x69d17088, 0x00f9c000, L"OpenTTD 15.3 (32-bit)", 0xd7b110, 0xdd0936, 0xdd0937, 0xdd0951, 0xe41d8b, 0xdd0940},
	{0x69d170d0, 0x012e3000, L"OpenTTD 15.3 (64-bit)", 0xfe0078, 0x104ba43, 0x104ba5c, 0x104ba5e, 0x111fab3, 0x104ba4c},
};

enum class State { NoGame, Unsupported, NoAccess, NotHosting, Client, Hosting };

struct Game {
	HANDLE proc = nullptr;
	DWORD pid = 0;
	uintptr_t base = 0;
	const Build *build = nullptr;

	template <class T> bool Read(uint32_t rva, T &v) const {
		SIZE_T n;
		return ReadProcessMemory(proc, (void *)(base + rva), &v, sizeof v, &n) && n == sizeof v;
	}
	bool SetSpeed(uint16_t v) const {
		SIZE_T n;
		return WriteProcessMemory(proc, (void *)(base + build->game_speed), &v, sizeof v, &n) && n == sizeof v;
	}
	void Close() { if (proc) CloseHandle(proc); *this = Game{}; }
};

static const int MIN_SPEED = 100, MAX_SPEED = 5000; // Twice the default fast forward limit of the game.
static const double NORMAL_TICKS = 1000.0 / 27.0;

static Game _game;
static State _state = State::NoGame;
static DWORD _only_pid = 0;
static int _wanted = 100;
static bool _paused = false;
static bool _dedicated = false;
static double _actual = 0;
static uint32_t _last_frame = 0;
static ULONGLONG _last_time = 0;

static State Open(DWORD pid, Game &g)
{
	g = Game{};
	g.proc = OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION | SYNCHRONIZE, FALSE, pid);
	if (!g.proc) return State::NoAccess;
	g.pid = pid;
	HMODULE mod; DWORD need;
	IMAGE_DOS_HEADER dos;
	IMAGE_NT_HEADERS32 nt; // The fields used here are at the same offsets in 32 and 64-bit images.
	if (EnumProcessModulesEx(g.proc, &mod, sizeof mod, &need, LIST_MODULES_ALL)) {
		g.base = (uintptr_t)mod;
		if (g.Read(0, dos) && dos.e_magic == IMAGE_DOS_SIGNATURE && g.Read(dos.e_lfanew, nt)) {
			for (const Build &b : BUILDS) {
				if (b.timestamp == nt.FileHeader.TimeDateStamp && b.image_size == nt.OptionalHeader.SizeOfImage) g.build = &b;
			}
		}
	}
	if (!g.build) { g.Close(); return State::Unsupported; }
	return State::NotHosting;
}

static State Query(const Game &g)
{
	uint8_t net = 0, server = 0;
	if (!g.Read(g.build->networking, net) || !g.Read(g.build->network_server, server)) return State::NoGame;
	if (!net) return State::NotHosting;
	return server ? State::Hosting : State::Client;
}

/** Look through all running copies of the game, preferring one that hosts. */
static State Find()
{
	State best = State::NoGame;
	HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snap == INVALID_HANDLE_VALUE) return best;
	PROCESSENTRY32 pe{};
	pe.dwSize = sizeof pe;
	for (BOOL ok = Process32First(snap, &pe); ok; ok = Process32Next(snap, &pe)) {
		if (lstrcmpiW(pe.szExeFile, L"openttd.exe") != 0) continue;
		if (_only_pid && pe.th32ProcessID != _only_pid) continue;
		Game g;
		State s = Open(pe.th32ProcessID, g);
		if (g.build) s = Query(g);
		if (s > best) { best = s; _game.Close(); _game = g; } else { g.Close(); }
	}
	CloseHandle(snap);
	return best;
}

static void Release()
{
	if (_game.build && _state == State::Hosting) _game.SetSpeed(100);
	_game.Close();
}

static void Update()
{
	State old = _state;
	if (_game.proc && WaitForSingleObject(_game.proc, 0) == WAIT_OBJECT_0) _game.Close();
	State now = _game.build ? Query(_game) : State::NoGame;
	if (now != State::Hosting) {
		// The host left the server: do not leave its next game running fast.
		if (old == State::Hosting && _game.build) _game.SetSpeed(100);
		_game.Close();
		now = Find();
	}
	_state = now;
	if (now != State::Hosting) { _wanted = 100; _actual = 0; _last_time = 0; return; }

	uint16_t cur = 100;
	_game.Read(_game.build->game_speed, cur);
	if (old != State::Hosting) _wanted = (cur >= MIN_SPEED && cur <= MAX_SPEED) ? cur : 100;
	if (cur != _wanted) _game.SetSpeed((uint16_t)_wanted);

	uint8_t pause = 0;
	_game.Read(_game.build->pause_mode, pause);
	_paused = pause != 0;

	uint8_t dedicated = 0;
	_game.Read(_game.build->network_dedicated, dedicated);
	_dedicated = dedicated != 0;

	uint32_t frame = 0;
	ULONGLONG t = GetTickCount64();
	_game.Read(_game.build->frame_counter, frame);
	if (_last_time == 0 || frame < _last_frame) {
		_last_time = t; _last_frame = frame;
	} else if (t - _last_time >= 1000) {
		_actual = (frame - _last_frame) * 1000.0 / (t - _last_time) / NORMAL_TICKS;
		_last_time = t; _last_frame = frame;
	}
}

static void SetWanted(int v)
{
	if (_state != State::Hosting) return;
	int step = v < 1000 ? 50 : 100;
	v = std::max(MIN_SPEED, std::min(MAX_SPEED, (v + step / 2) / step * step));
	if (v == _wanted) return;
	_wanted = v;
	_last_time = 0;
	_actual = 0;
	_game.SetSpeed((uint16_t)v);
}

// ---------------------------------------------------------------- interface

static const int W = 300, H = 146, TITLE = 16;
static const int PRESETS[] = {100, 200, 500, 1000, 2500, 5000};
static const int NUM_PRESETS = sizeof PRESETS / sizeof *PRESETS;
static const RECT CLOSE = {0, 0, 14, TITLE}, TRACK = {10, 64, 290, 78};
static double _scale = 1;
static HFONT _font;
static std::wstring _font_file;
static bool _drag = false;

static int S(int v) { return (int)(v * _scale + 0.5); }
static RECT SR(RECT r) { return {S(r.left), S(r.top), S(r.right), S(r.bottom)}; }
static RECT PresetRect(int i) { return {10 + i * 47, 26, 55 + i * 47, 48}; }

static void Fill(HDC dc, RECT r, COLORREF c)
{
	SetDCBrushColor(dc, c);
	FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}

static void Box(HDC dc, RECT logical, bool lowered, COLORREF face)
{
	RECT r = SR(logical);
	int b = std::max(1, S(1));
	COLORREF light = RGB(212, 212, 212), dark = RGB(84, 84, 84);
	Fill(dc, r, lowered ? light : dark);
	Fill(dc, {r.left, r.top, r.right - b, r.bottom - b}, lowered ? dark : light);
	Fill(dc, {r.left + b, r.top + b, r.right - b, r.bottom - b}, face);
}

static void Text(HDC dc, RECT logical, const std::wstring &s, COLORREF c, UINT align, bool shadow = false)
{
	RECT r = SR(logical);
	UINT f = align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX;
	if (shadow) {
		RECT q = r;
		OffsetRect(&q, std::max(1, S(1)), std::max(1, S(1)));
		SetTextColor(dc, RGB(16, 16, 16));
		DrawTextW(dc, s.c_str(), -1, &q, f);
	}
	SetTextColor(dc, c);
	DrawTextW(dc, s.c_str(), -1, &r, f);
}

static std::wstring Times(double v)
{
	wchar_t b[32];
	swprintf(b, 32, (v * 10 - (int)(v * 10 / 10) * 10 < 0.5) ? L"%.0f×" : L"%.1f×", v);
	return b;
}

static void MakeFont()
{
	if (_font) DeleteObject(_font);
	_font = CreateFontW(-S(11), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
			_font_file.empty() ? L"Tahoma" : L"OpenTTD Sans");
}

/** Borrow the font that ships with the running game. */
static void LoadGameFont()
{
	if (!_font_file.empty() || !_game.proc) return;
	wchar_t path[MAX_PATH]; DWORD n = MAX_PATH;
	if (!QueryFullProcessImageNameW(_game.proc, 0, path, &n)) return;
	std::wstring p(path);
	p = p.substr(0, p.find_last_of(L'\\')) + L"\\baseset\\OpenTTD-Sans.ttf";
	if (AddFontResourceExW(p.c_str(), FR_PRIVATE, nullptr) > 0) { _font_file = p; MakeFont(); }
}

static void Paint(HDC dc)
{
	const COLORREF face = RGB(148, 148, 148), title = RGB(116, 116, 116), black = RGB(16, 16, 16), white = RGB(252, 252, 252), grey = RGB(100, 100, 100);
	bool on = _state == State::Hosting;
	SelectObject(dc, _font);
	SetBkMode(dc, TRANSPARENT);
	Box(dc, {0, 0, W, H}, false, face);
	Box(dc, {CLOSE.right, 0, W, TITLE}, false, title);
	Box(dc, CLOSE, false, title);
	Text(dc, CLOSE, L"×", white, DT_CENTER);
	Text(dc, {CLOSE.right, 0, W, TITLE}, L"Game speed", white, DT_CENTER, true);

	for (int i = 0; i < NUM_PRESETS; i++) {
		bool sel = on && _wanted == PRESETS[i];
		Box(dc, PresetRect(i), sel, sel ? RGB(180, 180, 180) : face);
		RECT r = PresetRect(i);
		if (sel) OffsetRect(&r, 1, 1);
		Text(dc, r, Times(PRESETS[i] / 100.0), on ? (sel ? white : black) : grey, DT_CENTER, sel);
	}

	Box(dc, {TRACK.left, 69, TRACK.right, 73}, true, title);
	int x = TRACK.left + 5 + (int)((TRACK.right - TRACK.left - 10) * std::sqrt((_wanted - MIN_SPEED) / (double)(MAX_SPEED - MIN_SPEED)) + 0.5);
	Box(dc, {x - 5, TRACK.top, x + 5, TRACK.bottom}, _drag, face);
	Text(dc, {10, 79, 60, 93}, L"1×", on ? black : grey, DT_LEFT);
	Text(dc, {240, 79, 290, 93}, L"50×", on ? black : grey, DT_RIGHT);
	if (on) Text(dc, {60, 79, 240, 93}, Times(_wanted / 100.0), white, DT_CENTER, true);

	Box(dc, {6, 98, W - 6, H - 6}, true, title);
	std::wstring a, b;
	COLORREF bc = white;
	switch (_state) {
		case State::NoGame:      a = L"OpenTTD is not running."; b = L"Start the game and host a server."; break;
		case State::Unsupported: a = L"Unsupported OpenTTD version."; b = L"The official 15.3 release is required."; break;
		case State::NoAccess:    a = L"Cannot access the game."; b = L"Run this mod as administrator."; break;
		case State::NotHosting:  a = L"The game is not hosting a server."; b = L"Start a multiplayer server."; break;
		case State::Client:      a = L"You joined someone else's server."; b = L"Only the host can change the speed."; break;
		case State::Hosting:
			a = std::wstring(L"Server: ") + _game.build->name;
			if (_paused) { b = L"Game paused"; break; }
			b = std::wstring(L"Actual speed: ") + (_actual > 0 ? Times((int)(_actual * 10 + 0.5) / 10.0) : L"...");
			if (_actual > 0 && _actual < _wanted / 100.0 * 0.85) { // A dedicated server on Windows waits up to 1 ms for keyboard input every tick.
				b += _dedicated && _actual > 12 ? L" (dedicated server limit)" : L" (computer too slow)"; bc = RGB(252, 200, 80); }
			break;
	}
	Text(dc, {12, 102, W - 10, 119}, a, white, DT_LEFT);
	Text(dc, {12, 120, W - 10, 137}, b, bc, DT_LEFT);
}

static void DragTo(int px)
{
	double x = px / _scale;
	// Quadratic scale: finer control at low speeds.
	double f = std::clamp((x - TRACK.left - 5) / (TRACK.right - TRACK.left - 10), 0.0, 1.0);
	SetWanted((int)(MIN_SPEED + f * f * (MAX_SPEED - MIN_SPEED)));
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
	POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
	switch (m) {
		case WM_TIMER:
			Update();
			LoadGameFont();
			InvalidateRect(h, nullptr, FALSE);
			return 0;
		case WM_NCHITTEST: {
			ScreenToClient(h, &p);
			return p.y < S(TITLE) && p.x >= S(CLOSE.right) ? HTCAPTION : HTCLIENT;
		}
		case WM_LBUTTONDOWN: {
			RECT r = SR(CLOSE);
			if (PtInRect(&r, p)) { DestroyWindow(h); return 0; }
			for (int i = 0; i < NUM_PRESETS; i++) { r = SR(PresetRect(i)); if (PtInRect(&r, p)) SetWanted(PRESETS[i]); }
			r = SR(TRACK);
			if (PtInRect(&r, p) && _state == State::Hosting) { _drag = true; SetCapture(h); DragTo(p.x); }
			InvalidateRect(h, nullptr, FALSE);
			return 0;
		}
		case WM_MOUSEMOVE:
			if (_drag) { DragTo(p.x); InvalidateRect(h, nullptr, FALSE); }
			return 0;
		case WM_LBUTTONUP: ReleaseCapture(); return 0;
		case WM_CAPTURECHANGED: _drag = false; InvalidateRect(h, nullptr, FALSE); return 0;
		case WM_DPICHANGED: {
			_scale = HIWORD(w) / 96.0;
			MakeFont();
			RECT *r = (RECT *)l;
			SetWindowPos(h, nullptr, r->left, r->top, S(W), S(H), SWP_NOZORDER | SWP_NOACTIVATE);
			return 0;
		}
		case WM_PRINTCLIENT:
		case WM_PAINT: {
			PAINTSTRUCT ps;
			HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
			HDC mem = CreateCompatibleDC(dc);
			HBITMAP bmp = CreateCompatibleBitmap(dc, S(W), S(H));
			HGDIOBJ old = SelectObject(mem, bmp);
			Paint(mem);
			BitBlt(dc, 0, 0, S(W), S(H), mem, 0, 0, SRCCOPY);
			SelectObject(mem, old);
			DeleteObject(bmp);
			DeleteDC(mem);
			if (m == WM_PAINT) EndPaint(h, &ps);
			return 0;
		}
		case WM_ENDSESSION: if (w) Release(); return 0;
		case WM_DESTROY: Release(); PostQuitMessage(0); return 0;
	}
	return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show)
{
	int argc;
	LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	for (int i = 1; i + 1 < argc; i++) if (!lstrcmpW(argv[i], L"--pid")) _only_pid = _wtoi(argv[i + 1]);
	// Two copies would keep overwriting each other's speed. --pid is for hosting several servers.
	if (!_only_pid) {
		CreateMutexW(nullptr, FALSE, L"Local\\OpenTTDSpeedMod");
		if (GetLastError() == ERROR_ALREADY_EXISTS) {
			HWND other = FindWindowW(L"OpenTTDSpeedMod", nullptr);
			if (other) SetForegroundWindow(other);
			return 0;
		}
	}
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	_scale = GetDpiForSystem() / 96.0;
	MakeFont();

	WNDCLASSW wc{};
	wc.lpfnWndProc = WndProc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.lpszClassName = L"OpenTTDSpeedMod";
	RegisterClassW(&wc);
	HWND h = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"OpenTTD Speed Mod", WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX,
			S(80), S(80), S(W), S(H), nullptr, nullptr, inst, nullptr);
	Update();
	LoadGameFont();
	SetTimer(h, 1, 250, nullptr);
	ShowWindow(h, show);
	MSG msg;
	while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
	return 0;
}
