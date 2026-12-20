// Tests the keyboard and mouse state, the pointer for UI, the gamepad dead zones and polling, how input maps to camera controls and
// to the actions of an action file, and how the camera turns and moves and finds its angles from a rotation. Prints every failed
// check and returns 1 if there is one.

#include "pch.h"

#include "Input\CameraControls.h"
#include "Input\Gamepad.h"
#include "Input\InputActions.h"
#include "Input\InputState.h"
#include "Scene\CameraController.h"

#include <process.h>

#include <array>
#include <cstdio>
#include <initializer_list>
#include <optional>
#include <random>
#include <span>
#include <string_view>
#include <utility>

namespace
{
	int g_checks = 0;
	int g_failures = 0;

	void Check(bool condition, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!condition)
		{
			g_failures++;
			std::printf("FAILED line %u: %s\n", location.line(), expectation.c_str());
		}
	}

	void CheckNear(const std::string& name, double actual, double expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		g_checks++;

		// Written so that NaN fails.
		if (!(std::abs(actual - expected) <= tolerance))
		{
			g_failures++;
			std::printf("FAILED line %u: %s is %.9g instead of %.9g, off by %.3g with %.3g allowed\n", location.line(), name.c_str(),
				actual, expected, std::abs(actual - expected), tolerance);
		}
	}

	void CheckVector(const std::string& name, const Math::Vector3& actual, const Math::Vector3& expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		CheckNear("x of " + name, actual.x, expected.x, tolerance, location);
		CheckNear("y of " + name, actual.y, expected.y, tolerance, location);
		CheckNear("z of " + name, actual.z, expected.z, tolerance, location);
	}

	void CheckVector(const std::string& name, const Math::Vector2& actual, const Math::Vector2& expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		CheckNear("x of " + name, actual.x, expected.x, tolerance, location);
		CheckNear("y of " + name, actual.y, expected.y, tolerance, location);
	}

	template <typename TException, typename TFunction>
	void CheckThrows(TFunction function, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		bool thrown = false;
		try
		{
			function();
		}
		catch (const TException&)
		{
			thrown = true;
		}
		Check(thrown, expectation, location);
	}

	// Results of float calculations with a few roundings, on values up to about 10.
	constexpr double c_tolerance = 1e-5;
	constexpr float c_quarterTurn = std::numbers::pi_v<float> / 2.0f;
	constexpr unsigned c_seed = 12345;
	constexpr int c_samples = 10000;

	// ---------------------------------------------------------------------------------------- Keyboard and mouse

	// The app is active, as it is while it gets key messages.
	Input::InputState HoldKeys(std::initializer_list<WPARAM> keys)
	{
		Input::InputState input;
		input.OnMessage(WM_ACTIVATEAPP, TRUE);
		for (const WPARAM key : keys)
		{
			input.OnMessage(WM_KEYDOWN, key);
		}
		return input;
	}

	void TestKeys()
	{
		Input::InputState input;
		input.OnMessage(WM_KEYDOWN, 'W');
		Check(input.IsDown('W') && input.WasPressed('W') && !input.WasReleased('W'), "a key that goes down is down and pressed");
		Check(!input.IsDown('S') && !input.WasPressed('S'), "other keys stay up");

		input.EndFrame();
		Check(input.IsDown('W') && !input.WasPressed('W'), "a held key is not pressed again in the next frame");

		input.OnMessage(WM_KEYDOWN, 'W');
		Check(!input.WasPressed('W'), "auto-repeat does not press a held key again");

		input.OnMessage(WM_KEYUP, 'W');
		Check(!input.IsDown('W') && input.WasReleased('W') && !input.WasPressed('W'), "a key that goes up is up and released");

		input.EndFrame();
		Check(!input.IsDown('W') && !input.WasReleased('W'), "a released key is not released again in the next frame");

		input.OnMessage(WM_KEYUP, 'S');
		Check(!input.IsDown('S') && !input.WasReleased('S'), "a key that was not down is not released");

		input.OnMessage(WM_SYSKEYDOWN, VK_MENU);
		Check(input.IsDown(VK_MENU) && input.WasPressed(VK_MENU), "a system key goes down");
		input.OnMessage(WM_SYSKEYUP, VK_MENU);
		Check(!input.IsDown(VK_MENU) && input.WasReleased(VK_MENU), "a system key goes up");

		input.EndFrame();
		input.OnMessage(WM_PAINT, 'W');
		input.OnMessage(WM_CHAR, 'W');
		Check(!input.IsDown('W') && !input.WasPressed('W'), "other messages are ignored");

		// Virtual-key codes are below 256, so anything else is a mistake of the caller.
		constexpr int c_notAKey = 256;
		CheckThrows<std::out_of_range>([&] { input.OnMessage(WM_KEYDOWN, c_notAKey); }, "a key code above 255 throws");
		CheckThrows<std::out_of_range>([&] { static_cast<void>(input.IsDown(c_notAKey)); }, "asking for a key code above 255 throws");
	}

	void TestMessageOrder()
	{
		// Both messages of a short tap can arrive before the frame reads the state.
		Input::InputState input;
		input.OnMessage(WM_KEYDOWN, 'E');
		input.OnMessage(WM_KEYUP, 'E');
		Check(input.WasPressed('E') && input.WasReleased('E') && !input.IsDown('E'), "a tap within one frame is pressed, released and up");

		input.OnMessage(WM_KEYDOWN, 'Q');
		input.EndFrame();
		input.OnMessage(WM_KEYUP, 'Q');
		input.OnMessage(WM_KEYDOWN, 'Q');
		Check(input.WasReleased('Q') && input.WasPressed('Q') && input.IsDown('Q'),
			"a held key that goes up and down again within one frame is released, pressed and down");
	}

	void TestMouseButtons()
	{
		struct Button
		{
			const char* name;
			UINT down;
			UINT up;
			WPARAM wParam;
			int key;
		};
		const Button buttons[] =
		{
			{ "the left button", WM_LBUTTONDOWN, WM_LBUTTONUP, 0, VK_LBUTTON },
			{ "the right button", WM_RBUTTONDOWN, WM_RBUTTONUP, 0, VK_RBUTTON },
			{ "the middle button", WM_MBUTTONDOWN, WM_MBUTTONUP, 0, VK_MBUTTON },
			{ "X button 1", WM_XBUTTONDOWN, WM_XBUTTONUP, MAKEWPARAM(MK_XBUTTON1, XBUTTON1), VK_XBUTTON1 },
			{ "X button 2", WM_XBUTTONDOWN, WM_XBUTTONUP, MAKEWPARAM(MK_XBUTTON2, XBUTTON2), VK_XBUTTON2 },
		};
		for (const Button& button : buttons)
		{
			Input::InputState input;
			input.OnMessage(button.down, button.wParam);
			Check(input.IsDown(button.key) && input.WasPressed(button.key), std::string(button.name) + " goes down as its virtual key");
			for (const Button& other : buttons)
			{
				if (other.key != button.key)
				{
					Check(!input.IsDown(other.key), std::string(button.name) + " leaves " + other.name + " up");
				}
			}
			input.OnMessage(button.up, button.wParam);
			Check(!input.IsDown(button.key) && input.WasReleased(button.key), std::string(button.name) + " goes up as its virtual key");
		}
	}

	void TestFocusLoss()
	{
		Input::InputState input = HoldKeys({ 'W', VK_SHIFT });
		input.OnMessage(WM_RBUTTONDOWN, 0);
		input.EndFrame();

		input.OnMessage(WM_KILLFOCUS, 0);
		Check(!input.IsDown('W') && input.WasReleased('W'), "losing the focus releases a held key");
		Check(!input.IsDown(VK_SHIFT) && input.WasReleased(VK_SHIFT), "losing the focus releases every held key");
		Check(!input.IsDown(VK_RBUTTON) && input.WasReleased(VK_RBUTTON), "losing the focus releases a held mouse button");
		Check(!input.WasReleased('S'), "losing the focus releases only keys that were down");

		// The key-up of a key held while the focus left goes to the other window, and a later one changes nothing.
		input.EndFrame();
		input.OnMessage(WM_KEYUP, 'W');
		Check(!input.IsDown('W') && !input.WasReleased('W'), "a key-up after losing the focus releases nothing again");
	}

	void TestActivation()
	{
		Input::InputState input;
		Check(!input.IsActive(), "the app is not active before a window of it is activated");
		input.OnMessage(WM_ACTIVATEAPP, TRUE);
		Check(input.IsActive(), "activating a window of the app makes the app active");
		input.EndFrame();
		input.OnMessage(WM_KILLFOCUS, 0);
		Check(input.IsActive(), "the app stays active through a new frame and a change of the focus");
		input.OnMessage(WM_ACTIVATEAPP, FALSE);
		Check(!input.IsActive(), "activating another app makes the app inactive");
	}

	void TestMouseMovement()
	{
		Input::InputState input;
		RAWMOUSE relative = {};
		relative.usFlags = MOUSE_MOVE_RELATIVE;
		relative.lLastX = 5;
		relative.lLastY = -3;
		input.OnRawMouse(relative);
		relative.lLastX = 2;
		relative.lLastY = 10;
		input.OnRawMouse(relative);
		POINT delta = input.GetMouseDelta();
		Check(delta.x == 7 && delta.y == 7, "relative mouse movement adds up");

		RAWMOUSE absolute = {};
		absolute.usFlags = MOUSE_MOVE_ABSOLUTE | MOUSE_VIRTUAL_DESKTOP;
		absolute.lLastX = 30000;
		absolute.lLastY = 40000;
		input.OnRawMouse(absolute);
		delta = input.GetMouseDelta();
		Check(delta.x == 7 && delta.y == 7, "absolute mouse positions are ignored");

		input.EndFrame();
		delta = input.GetMouseDelta();
		Check(delta.x == 0 && delta.y == 0, "a new frame starts without mouse movement");

		input.OnMessage(WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA));
		input.OnMessage(WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA));
		input.OnMessage(WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)));
		Check(input.GetWheelDelta() == WHEEL_DELTA, "wheel rotation adds up in both directions");
		input.EndFrame();
		Check(input.GetWheelDelta() == 0, "a new frame starts without wheel rotation");
	}

	bool PointerIs(const std::optional<Input::Pointer>& pointer, float x, float y, bool down, bool pressed, bool released)
	{
		return pointer && pointer->position.x == x && pointer->position.y == y && pointer->windowWidth == 800 &&
			pointer->windowHeight == 600 && pointer->down == down && pointer->pressed == pressed && pointer->released == released;
	}

	void TestPointer()
	{
		Input::InputState input;
		Check(!input.GetPointer(800, 600), "there is no pointer before the cursor moves over the client area");
		input.OnMouseMove({ 10, 20 }, 0);
		Check(!input.GetPointer(800, 600), "there is no pointer while the app is inactive");
		input.OnMessage(WM_ACTIVATEAPP, TRUE);
		Check(PointerIs(input.GetPointer(800, 600), 10.5f, 20.5f, false, false, false),
			"the pointer is at the center of the pixel of the cursor, with the size of the client area");
		Check(!input.GetPointer(0, 600) && !input.GetPointer(800, 0), "there is no pointer in an empty client area");

		input.OnMessage(WM_LBUTTONDOWN, MK_LBUTTON);
		Check(PointerIs(input.GetPointer(800, 600), 10.5f, 20.5f, true, true, false), "the left button goes down in the pointer");
		input.EndFrame();
		input.OnMouseMove({ 30, 40 }, MK_LBUTTON);
		Check(PointerIs(input.GetPointer(800, 600), 30.5f, 40.5f, true, false, false), "it stays down in the next frame while moving");
		input.OnMessage(WM_RBUTTONDOWN, MK_LBUTTON | MK_RBUTTON);
		input.OnMessage(WM_LBUTTONUP, MK_RBUTTON);
		Check(PointerIs(input.GetPointer(800, 600), 30.5f, 40.5f, false, false, true), "the left button goes up in the pointer");
		input.EndFrame();
		input.OnMessage(WM_LBUTTONDOWN, MK_LBUTTON | MK_RBUTTON);
		input.OnMessage(WM_LBUTTONUP, MK_RBUTTON);
		Check(PointerIs(input.GetPointer(800, 600), 30.5f, 40.5f, false, true, true), "a press and a release in one frame both show");

		input.OnMessage(WM_MOUSELEAVE, 0);
		Check(!input.GetPointer(800, 600), "there is no pointer after the cursor leaves the client area");
		input.OnMouseMove({ -3, 7 }, MK_RBUTTON);
		Check(PointerIs(input.GetPointer(800, 600), -2.5f, 7.5f, false, true, true) && input.IsDown(VK_RBUTTON),
			"it comes back with the next move, which keeps the buttons that its flags report down");
		input.OnMessage(WM_ACTIVATEAPP, FALSE);
		Check(!input.GetPointer(800, 600), "there is no pointer once another app is active");
	}

	void TestMouseButtonsLostOutside()
	{
		struct Button
		{
			const char* name;
			UINT down;
			WPARAM wParam;
			int key;
			WPARAM flag;
		};
		const Button buttons[] =
		{
			{ "the left button", WM_LBUTTONDOWN, MK_LBUTTON, VK_LBUTTON, MK_LBUTTON },
			{ "the right button", WM_RBUTTONDOWN, MK_RBUTTON, VK_RBUTTON, MK_RBUTTON },
			{ "the middle button", WM_MBUTTONDOWN, MK_MBUTTON, VK_MBUTTON, MK_MBUTTON },
			{ "X button 1", WM_XBUTTONDOWN, MAKEWPARAM(MK_XBUTTON1, XBUTTON1), VK_XBUTTON1, MK_XBUTTON1 },
			{ "X button 2", WM_XBUTTONDOWN, MAKEWPARAM(MK_XBUTTON2, XBUTTON2), VK_XBUTTON2, MK_XBUTTON2 },
		};
		for (const Button& button : buttons)
		{
			Input::InputState input;
			input.OnMessage(button.down, button.wParam);
			input.EndFrame();
			input.OnMouseMove({ 1, 1 }, button.flag);
			Check(input.IsDown(button.key) && !input.WasReleased(button.key), std::string(button.name) + " stays down while a move reports it");
			input.OnMouseMove({ 2, 2 }, 0);
			Check(!input.IsDown(button.key) && input.WasReleased(button.key),
				std::string(button.name) + " goes up when a move reports it up, as after a release outside the window");
			input.EndFrame();
			input.OnMessage(button.down, button.wParam);
			Check(input.WasPressed(button.key), std::string(button.name) + " can be pressed again");
		}

		Input::InputState input;
		input.OnMouseMove({ 1, 1 }, MK_LBUTTON);
		input.OnMessage(WM_LBUTTONUP, 0);
		Check(!input.IsDown(VK_LBUTTON) && !input.WasPressed(VK_LBUTTON) && !input.WasReleased(VK_LBUTTON),
			"a button that went down outside the window neither goes down nor up here");
	}

	// ---------------------------------------------------------------------------------------- Gamepad

	constexpr double c_maxStick = 32767.0;

	void TestDeadZone()
	{
		constexpr SHORT c_deadZone = XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
		constexpr Math::Vector2 c_zero = { 0.0f, 0.0f };
		const double diagonal = std::sqrt(0.5);

		CheckVector("the centered stick", Input::ApplyDeadZone(0, 0, c_deadZone), c_zero, 0.0);
		CheckVector("the stick at the edge of the dead zone", Input::ApplyDeadZone(c_deadZone, 0, c_deadZone), c_zero, 0.0);
		CheckVector("the stick just past the dead zone", Input::ApplyDeadZone(c_deadZone + 1, 0, c_deadZone),
			{ static_cast<float>(1.0 / (c_maxStick - c_deadZone)), 0.0f }, c_tolerance);
		CheckVector("the stick halfway from the dead zone", Input::ApplyDeadZone((32767 + c_deadZone) / 2, 0, c_deadZone),
			{ 0.5f, 0.0f }, c_tolerance);
		CheckVector("the stick all the way right", Input::ApplyDeadZone(32767, 0, c_deadZone), { 1.0f, 0.0f }, c_tolerance);
		CheckVector("the stick all the way left", Input::ApplyDeadZone(-32768, 0, c_deadZone), { -1.0f, 0.0f }, c_tolerance);
		CheckVector("the stick all the way up", Input::ApplyDeadZone(0, 32767, c_deadZone), { 0.0f, 1.0f }, c_tolerance);
		CheckVector("the stick all the way down", Input::ApplyDeadZone(0, -32768, c_deadZone), { 0.0f, -1.0f }, c_tolerance);
		CheckVector("the stick in the corner", Input::ApplyDeadZone(32767, 32767, c_deadZone),
			{ static_cast<float>(diagonal), static_cast<float>(diagonal) }, c_tolerance);

		// The dead zone is a circle: on a diagonal, both axes can be inside it while the stick is past it.
		constexpr SHORT c_pastOnDiagonal = 6000;	// Length 8485.
		constexpr SHORT c_insideOnDiagonal = 5500;	// Length 7778.
		const Math::Vector2 past = Input::ApplyDeadZone(c_pastOnDiagonal, c_pastOnDiagonal, c_deadZone);
		Check(past.x > 0.0f && past.x == past.y, "a diagonal past the dead zone moves along the diagonal");
		CheckVector("a diagonal inside the dead zone", Input::ApplyDeadZone(c_insideOnDiagonal, c_insideOnDiagonal, c_deadZone), c_zero, 0.0);

		// Every position reads in the direction of the stick, with the length of the way past the dead zone, from 0 to 1.
		std::mt19937 random(c_seed);
		std::uniform_int_distribution<int> axis(-32768, 32767);
		for (int sample = 0; sample < c_samples; sample++)
		{
			const SHORT x = static_cast<SHORT>(axis(random));
			const SHORT y = static_cast<SHORT>(axis(random));
			const Math::Vector2 stick = Input::ApplyDeadZone(x, y, c_deadZone);
			const double magnitude = std::sqrt(static_cast<double>(x) * x + static_cast<double>(y) * y);
			const double expected = std::clamp((magnitude - c_deadZone) / (c_maxStick - c_deadZone), 0.0, 1.0);
			CheckNear("length of a random stick position", Math::Length(stick), expected, c_tolerance);
			if (expected > 0.0)
			{
				CheckNear("direction of a random stick position", (stick.x * y - stick.y * x) / magnitude, 0.0, c_tolerance);
				Check(stick.x * x + stick.y * y > 0.0f, "a random stick position reads in its direction");
			}
		}
	}

	void TestReadGamepad()
	{
		// Past the dead zone of the left stick, inside the one of the right stick.
		constexpr SHORT c_between = 8000;
		static_assert(c_between > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE && c_between < XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);

		XINPUT_STATE state = {};
		state.Gamepad.sThumbLX = c_between;
		state.Gamepad.sThumbRX = c_between;
		state.Gamepad.sThumbLY = 0;
		state.Gamepad.sThumbRY = 0;
		state.Gamepad.wButtons = XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_A;
		state.Gamepad.bLeftTrigger = 255;
		const Input::GamepadState gamepad = Input::ReadGamepad(state);
		Check(gamepad.leftStick.x > 0.0f && gamepad.leftStick.y == 0.0f, "the left stick uses the dead zone of the left stick");
		Check(gamepad.rightStick.x == 0.0f && gamepad.rightStick.y == 0.0f, "the right stick uses the dead zone of the right stick");
		Check(gamepad.buttons == state.Gamepad.wButtons, "the buttons are passed on");

		state.Gamepad.sThumbLX = 0;
		state.Gamepad.sThumbLY = -32768;
		state.Gamepad.sThumbRX = 32767;
		state.Gamepad.sThumbRY = 0;
		const Input::GamepadState pushed = Input::ReadGamepad(state);
		CheckVector("the left stick all the way down", pushed.leftStick, { 0.0f, -1.0f }, c_tolerance);
		CheckVector("the right stick all the way right", pushed.rightStick, { 1.0f, 0.0f }, c_tolerance);
	}

	void TestTriggers()
	{
		XINPUT_STATE state = {};
		Input::GamepadState gamepad = Input::ReadGamepad(state);
		Check(gamepad.leftTrigger == 0.0f && gamepad.rightTrigger == 0.0f, "triggers that are let go read 0");
		state.Gamepad.bLeftTrigger = XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
		state.Gamepad.bRightTrigger = 255;
		gamepad = Input::ReadGamepad(state);
		Check(gamepad.leftTrigger == 0.0f && gamepad.rightTrigger == 1.0f, "a trigger reads 0 at the edge of its dead zone and 1 all the way");
		state.Gamepad.bLeftTrigger = XINPUT_GAMEPAD_TRIGGER_THRESHOLD + 45;
		CheckNear("a trigger a fifth past its dead zone", Input::ReadGamepad(state).leftTrigger, 0.2, c_tolerance);
	}

	// What the replacement of XInputGetState returns for each slot, and how often each slot was asked.
	std::array<DWORD, XUSER_MAX_COUNT> g_slotResults;
	std::array<int, XUSER_MAX_COUNT> g_slotCalls;

	// The state tells the slots apart by one button for each.
	DWORD WINAPI GetStateOfSlots(DWORD userIndex, XINPUT_STATE* state)
	{
		g_slotCalls.at(userIndex)++;
		*state = {};
		state->Gamepad.wButtons = static_cast<WORD>(1u << userIndex);
		return g_slotResults.at(userIndex);
	}

	void TestGamepadPoller()
	{
		constexpr float c_frameSeconds = 1.0f / 60.0f;
		constexpr float c_interval = Input::GamepadPoller::c_scanIntervalSeconds;
		using Calls = std::array<int, XUSER_MAX_COUNT>;

		g_slotResults.fill(ERROR_DEVICE_NOT_CONNECTED);
		g_slotCalls.fill(0);
		Input::GamepadPoller poller(GetStateOfSlots);

		Input::GamepadState gamepad = poller.Poll(c_frameSeconds);
		Check(gamepad.buttons == 0 && g_slotCalls == Calls{ 1, 1, 1, 1 }, "the first poll asks every slot");
		poller.Poll(c_interval * 0.5f);
		Check(g_slotCalls == Calls{ 1, 1, 1, 1 }, "empty slots are not asked again before the interval is over");
		poller.Poll(c_interval * 0.5f);
		Check(g_slotCalls == Calls{ 2, 2, 2, 2 }, "empty slots are asked again when the interval is over");

		// Gamepads connect to the third slot, and later to the second.
		g_slotResults[2] = ERROR_SUCCESS;
		gamepad = poller.Poll(c_interval);
		Check(gamepad.buttons == 1u << 2 && g_slotCalls == Calls{ 3, 3, 3, 2 }, "the first connected gamepad is used");
		g_slotResults[1] = ERROR_SUCCESS;
		constexpr int c_frames = 10;
		for (int frame = 0; frame < c_frames; frame++)
		{
			gamepad = poller.Poll(c_frameSeconds);
			Check(gamepad.buttons == 1u << 2, "the gamepad in use stays in use");
		}
		Check(g_slotCalls == Calls{ 3, 3, 3 + c_frames, 2 }, "only the slot in use is asked in every frame");

		g_slotResults[1] = ERROR_DEVICE_NOT_CONNECTED;
		g_slotResults[2] = ERROR_DEVICE_NOT_CONNECTED;
		gamepad = poller.Poll(c_frameSeconds);
		Check(gamepad.buttons == 0 && gamepad.leftStick.x == 0.0f && g_slotCalls == Calls{ 3, 3, 4 + c_frames, 2 },
			"a disconnected gamepad reads as nothing pressed, and the empty slots wait for the interval");

		// Failures other than a missing gamepad are errors, in the slot in use and while looking for one.
		g_slotResults[2] = ERROR_SUCCESS;
		gamepad = poller.Poll(c_interval);
		Check(gamepad.buttons == 1u << 2, "a gamepad that connects again is found after the interval");
		g_slotResults[2] = ERROR_ACCESS_DENIED;
		CheckThrows<std::runtime_error>([&] { poller.Poll(c_frameSeconds); }, "a failure in the slot in use throws");

		g_slotResults.fill(ERROR_DEVICE_NOT_CONNECTED);
		g_slotResults[1] = ERROR_ACCESS_DENIED;
		Input::GamepadPoller scanning(GetStateOfSlots);
		CheckThrows<std::runtime_error>([&] { scanning.Poll(c_frameSeconds); }, "a failure while looking for a gamepad throws");
	}

	// ---------------------------------------------------------------------------------------- Camera controls

	void TestCameraControls()
	{
		constexpr float c_seconds = 0.5f;
		constexpr Input::GamepadState c_noGamepad = {};
		constexpr Math::Vector2 c_noLook = { 0.0f, 0.0f };
		const float diagonal = std::sqrt(0.5f);

		struct KeyMove
		{
			WPARAM key;
			Math::Vector3 move;
		};
		const KeyMove keyMoves[] =
		{
			{ 'W', { 0.0f, 0.0f, -1.0f } },
			{ 'S', { 0.0f, 0.0f, 1.0f } },
			{ 'A', { -1.0f, 0.0f, 0.0f } },
			{ 'D', { 1.0f, 0.0f, 0.0f } },
			{ 'E', { 0.0f, 1.0f, 0.0f } },
			{ 'Q', { 0.0f, -1.0f, 0.0f } },
		};
		for (const KeyMove& keyMove : keyMoves)
		{
			const std::string key(1, static_cast<char>(keyMove.key));
			const Input::CameraControls controls = Input::ReadCameraControls(HoldKeys({ keyMove.key }), c_noGamepad, c_seconds);
			CheckVector("move with " + key, controls.move, keyMove.move, 0.0);
			CheckVector("look with " + key, controls.look, c_noLook, 0.0);
			Check(!controls.fast, key + " is not fast");
		}

		CheckVector("move with W and D", Input::ReadCameraControls(HoldKeys({ 'W', 'D' }), c_noGamepad, c_seconds).move,
			{ diagonal, 0.0f, -diagonal }, c_tolerance);
		CheckVector("move with W and S", Input::ReadCameraControls(HoldKeys({ 'W', 'S' }), c_noGamepad, c_seconds).move,
			{ 0.0f, 0.0f, 0.0f }, 0.0);

		Input::GamepadState gamepad = {};
		gamepad.leftStick = { 0.25f, 0.5f };
		CheckVector("move with the left stick", Input::ReadCameraControls(HoldKeys({}), gamepad, c_seconds).move,
			{ 0.25f, 0.0f, -0.5f }, 0.0);
		CheckVector("move with W and the left stick", Input::ReadCameraControls(HoldKeys({ 'W' }), gamepad, c_seconds).move,
			Math::Normalize(Math::Vector3{ 0.25f, 0.0f, -1.5f }), c_tolerance);
		gamepad.leftStick = { 0.0f, -0.5f };
		CheckVector("move with W and the left stick pulled back", Input::ReadCameraControls(HoldKeys({ 'W' }), gamepad, c_seconds).move,
			{ 0.0f, 0.0f, -0.5f }, 0.0);

		gamepad = {};
		gamepad.buttons = XINPUT_GAMEPAD_RIGHT_SHOULDER;
		CheckVector("move with RB", Input::ReadCameraControls(HoldKeys({}), gamepad, c_seconds).move, { 0.0f, 1.0f, 0.0f }, 0.0);
		gamepad.buttons = XINPUT_GAMEPAD_LEFT_SHOULDER;
		CheckVector("move with LB", Input::ReadCameraControls(HoldKeys({}), gamepad, c_seconds).move, { 0.0f, -1.0f, 0.0f }, 0.0);
		CheckVector("move with LB and E", Input::ReadCameraControls(HoldKeys({ 'E' }), gamepad, c_seconds).move, { 0.0f, 0.0f, 0.0f }, 0.0);

		// The mouse turns only while the right button is down.
		constexpr LONG c_countsRight = 100;
		constexpr LONG c_countsDown = 50;
		Input::InputState input = HoldKeys({});
		RAWMOUSE mouse = {};
		mouse.lLastX = c_countsRight;
		mouse.lLastY = c_countsDown;
		input.OnRawMouse(mouse);
		CheckVector("look with the mouse without the right button", Input::ReadCameraControls(input, c_noGamepad, c_seconds).look,
			c_noLook, 0.0);
		input.OnMessage(WM_RBUTTONDOWN, 0);
		const Math::Vector2 mouseLook = { c_countsRight * Input::c_mouseRadiansPerCount, -c_countsDown * Input::c_mouseRadiansPerCount };
		CheckVector("look with the mouse to the right and down", Input::ReadCameraControls(input, c_noGamepad, c_seconds).look,
			mouseLook, c_tolerance);
		CheckVector("look with the mouse in a frame of twice the time", Input::ReadCameraControls(input, c_noGamepad, 2.0f * c_seconds).look,
			mouseLook, c_tolerance);

		// The stick turns in proportion to the time.
		gamepad = {};
		gamepad.rightStick = { 1.0f, -0.5f };
		const Math::Vector2 stickLook = { Input::c_stickRadiansPerSecond * c_seconds, -0.5f * Input::c_stickRadiansPerSecond * c_seconds };
		CheckVector("look with the right stick", Input::ReadCameraControls(HoldKeys({}), gamepad, c_seconds).look, stickLook, c_tolerance);
		CheckVector("look with the right stick for twice the time", Input::ReadCameraControls(HoldKeys({}), gamepad, 2.0f * c_seconds).look,
			stickLook * 2.0f, c_tolerance);
		CheckVector("look with the right stick for no time", Input::ReadCameraControls(HoldKeys({}), gamepad, 0.0f).look, c_noLook, 0.0);
		CheckVector("look with the mouse and the right stick", Input::ReadCameraControls(input, gamepad, c_seconds).look,
			mouseLook + stickLook, c_tolerance);

		Check(Input::ReadCameraControls(HoldKeys({ VK_SHIFT }), c_noGamepad, c_seconds).fast, "Shift is fast");
		gamepad = {};
		gamepad.buttons = XINPUT_GAMEPAD_LEFT_THUMB;
		Check(Input::ReadCameraControls(HoldKeys({}), gamepad, c_seconds).fast, "pressing the left stick is fast");

		// The gamepad does nothing before the app is active and while another app is active. The keyboard still counts.
		gamepad = {};
		gamepad.leftStick = { 0.5f, 0.5f };
		gamepad.rightStick = { 1.0f, 1.0f };
		gamepad.buttons = XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_LEFT_THUMB;
		const Input::CameraControls beforeActive = Input::ReadCameraControls(Input::InputState(), gamepad, c_seconds);
		CheckVector("move with the gamepad before the app is active", beforeActive.move, { 0.0f, 0.0f, 0.0f }, 0.0);
		CheckVector("look with the gamepad before the app is active", beforeActive.look, c_noLook, 0.0);
		Check(!beforeActive.fast, "pressing the left stick before the app is active is not fast");

		Input::InputState inactive = HoldKeys({ 'W' });
		inactive.OnMessage(WM_ACTIVATEAPP, FALSE);
		const Input::CameraControls whileInactive = Input::ReadCameraControls(inactive, gamepad, c_seconds);
		CheckVector("move with W and the gamepad while another app is active", whileInactive.move, { 0.0f, 0.0f, -1.0f }, 0.0);
		CheckVector("look with the gamepad while another app is active", whileInactive.look, c_noLook, 0.0);
		Check(!whileInactive.fast, "pressing the left stick while another app is active is not fast");

		inactive.OnMessage(WM_ACTIVATEAPP, TRUE);
		const Input::CameraControls activeAgain = Input::ReadCameraControls(inactive, gamepad, c_seconds);
		Check(activeAgain.look.x > 0.0f && activeAgain.fast, "the gamepad counts again when the app is active again");
	}

	// ---------------------------------------------------------------------------------------- Input actions

	using Input::Key;

	constexpr Key c_w = static_cast<Key>('W');
	constexpr Key c_s = static_cast<Key>('S');
	constexpr Key c_space = static_cast<Key>(VK_SPACE);

	constexpr float c_actionFrameSeconds = 0.25f;

	Input::ActionMap LoadActions(std::string_view text)
	{
		return Input::LoadActionMap(std::as_bytes(std::span(text)), "the test file");
	}

	// The action file with these elements in its arrays.
	std::string MakeActionFile(std::string_view actions, std::string_view contexts)
	{
		return std::format(R"({{ "format": "CustomEngine.InputActions", "version": 1, "actions": [{}], "contexts": [{}] }})", actions, contexts);
	}

	// One frame in which these keys read these values and the others read 0.
	void RunFrame(Input::InputActions& actions, std::initializer_list<std::pair<Key, float>> keys = {}, float seconds = c_actionFrameSeconds)
	{
		actions.Update(seconds, [keys](Key key)
			{
				const auto found = std::ranges::find(keys, key, &std::pair<Key, float>::first);
				return found != keys.end() ? found->second : 0.0f;
			});
	}

	// The events of the action in this frame: S(tarted), T(riggered), C(ompleted) and (canceled) X, or - for none.
	std::string Events(const Input::ActionState& state)
	{
		std::string events;
		events += state.started ? "S" : "";
		events += state.triggered ? "T" : "";
		events += state.completed ? "C" : "";
		events += state.canceled ? "X" : "";
		return events.empty() ? "-" : events;
	}

	void TestActionTriggers()
	{
		// One character for each frame: whether the key is down.
		struct Case
		{
			const char* name;
			const char* trigger;
			const char* frames;
			const char* events;
		};
		const Case cases[] =
		{
			{ "down by default", "", "0110", "- ST T C" },
			{ "down", R"(, "trigger": "down")", "0110", "- ST T C" },
			{ "pressed", R"(, "trigger": "pressed")", "011010", "- ST - C ST C" },
			{ "released", R"(, "trigger": "released")", "0110", "- S - TC" },
			{ "hold", R"(, "trigger": "hold", "seconds": 0.5)", "1111101", "S - T - - C S" },
			{ "hold let go early", R"(, "trigger": "hold", "seconds": 0.5)", "110", "S - X" },
			{ "hold let go when its time is over", R"(, "trigger": "hold", "seconds": 0.5)", "1100", "S - X -" },
			{ "tap", R"(, "trigger": "tap", "seconds": 0.25)", "100", "S TC -" },
			{ "tap held too long", R"(, "trigger": "tap", "seconds": 0.25)", "110", "S - X" },
		};
		for (const Case& test : cases)
		{
			Input::InputActions actions(LoadActions(MakeActionFile(std::format(R"({{ "name": "Act"{} }})", test.trigger),
				R"({ "name": "Play", "mappings": [{ "action": "Act", "key": "W" }] })")));
			actions.AddContext("Play", 0);
			std::string events;
			for (const char down : std::string_view(test.frames))
			{
				RunFrame(actions, { { c_w, down == '1' ? 1.0f : 0.0f } });
				events += (events.empty() ? "" : " ") + Events(actions.Get("Act"));
			}
			Check(events == test.events, std::format("{}: the events are \"{}\" instead of \"{}\"", test.name, events, test.events));
		}
	}

	void TestActionOfTwoKeys()
	{
		Input::InputActions actions(LoadActions(MakeActionFile(
			R"({ "name": "Held" }, { "name": "Pressed", "trigger": "pressed" }, { "name": "Released", "trigger": "released" })",
			R"({ "name": "Play", "mappings": [
				{ "action": "Held", "key": "W" }, { "action": "Held", "key": "S" },
				{ "action": "Pressed", "key": "W" }, { "action": "Pressed", "key": "S" },
				{ "action": "Released", "key": "W" }, { "action": "Released", "key": "S" }] })")));
		actions.AddContext("Play", 0);

		RunFrame(actions, { { c_w, 1.0f } });
		Check(actions.Get("Held").started && actions.Get("Held").seconds == 0.0f, "the first key starts the action");
		RunFrame(actions, { { c_w, 1.0f }, { c_s, 1.0f } });
		Check(Events(actions.Get("Held")) == "T" && Events(actions.Get("Pressed")) == "T",
			"the second key does not start the action again, but is pressed");
		RunFrame(actions, { { c_s, 1.0f } });
		Check(Events(actions.Get("Held")) == "T" && Events(actions.Get("Released")) == "-", "the action goes on while one of its keys is down");
		Check(actions.Get("Held").seconds == 2.0f * c_actionFrameSeconds, "the seconds of an action count from its start");
		RunFrame(actions);
		Check(Events(actions.Get("Held")) == "C" && Events(actions.Get("Released")) == "TC", "the action ends when all of its keys are up");
		Check(actions.Get("Held").seconds == 3.0f * c_actionFrameSeconds, "an action that ends still has its seconds");
		RunFrame(actions);
		Check(actions.Get("Held").seconds == 0.0f, "an action at rest has no seconds");
	}

	void TestActionValues()
	{
		Input::InputActions actions(LoadActions(MakeActionFile(
			R"({ "name": "Move", "maxLength": 1 }, { "name": "Look" }, { "name": "Climb" })",
			R"({ "name": "Play", "mappings": [
				{ "action": "Move", "key": "D" }, { "action": "Move", "key": "A", "scale": -1 },
				{ "action": "Move", "key": "W", "axis": "y" }, { "action": "Move", "key": "GamepadLeftX" },
				{ "action": "Look", "key": "MouseX", "scale": 0.5, "while": "MouseRight" },
				{ "action": "Look", "key": "GamepadRightY", "axis": "y", "scale": 2, "perSecond": true },
				{ "action": "Climb", "key": "E", "axis": "z", "scale": 3 }] })")));
		actions.AddContext("Play", 0);
		constexpr Key c_a = static_cast<Key>('A');
		constexpr Key c_d = static_cast<Key>('D');
		constexpr Key c_e = static_cast<Key>('E');
		constexpr Key c_right = static_cast<Key>(VK_RBUTTON);
		const float diagonal = std::sqrt(0.5f);

		RunFrame(actions, { { c_w, 1.0f } });
		CheckVector("the value of a key on y", actions.Get("Move").value, { 0.0f, 1.0f, 0.0f }, 0.0);
		RunFrame(actions, { { c_w, 1.0f }, { c_d, 1.0f } });
		CheckVector("the value of two keys, cut to the length", actions.Get("Move").value, { diagonal, diagonal, 0.0f }, c_tolerance);
		RunFrame(actions, { { Key::GamepadLeftX, 0.25f } });
		CheckVector("the value of an axis below the length", actions.Get("Move").value, { 0.25f, 0.0f, 0.0f }, 0.0);
		RunFrame(actions, { { c_a, 1.0f }, { c_d, 1.0f } });
		CheckVector("the value of opposite keys", actions.Get("Move").value, {}, 0.0);
		Check(actions.Get("Move").triggered, "an action goes on while opposite keys are down");
		RunFrame(actions);
		CheckVector("the value at rest", actions.Get("Move").value, {}, 0.0);

		RunFrame(actions, { { c_e, 1.0f } });
		CheckVector("the value of a scaled key on z without a length", actions.Get("Climb").value, { 0.0f, 0.0f, 3.0f }, 0.0);

		RunFrame(actions, { { Key::MouseX, -8.0f } });
		Check(Events(actions.Get("Look")) == "-", "a mapping does not count while the key of its \"while\" is up");
		RunFrame(actions, { { Key::MouseX, -8.0f }, { c_right, 1.0f } });
		CheckVector("the value while the key of \"while\" is down", actions.Get("Look").value, { -4.0f, 0.0f, 0.0f }, 0.0);
		RunFrame(actions, { { Key::MouseX, -8.0f }, { c_right, 1.0f } }, 2.0f * c_actionFrameSeconds);
		CheckVector("the value of the mouse in a longer frame", actions.Get("Look").value, { -4.0f, 0.0f, 0.0f }, 0.0);
		RunFrame(actions, { { Key::GamepadRightY, 1.0f } });
		CheckVector("the value per second", actions.Get("Look").value, { 0.0f, 2.0f * c_actionFrameSeconds, 0.0f }, 0.0);
		RunFrame(actions, { { Key::GamepadRightY, 1.0f } }, 2.0f * c_actionFrameSeconds);
		CheckVector("the value per second in a longer frame", actions.Get("Look").value, { 0.0f, 4.0f * c_actionFrameSeconds, 0.0f }, 0.0);
	}

	// Walking and driving share the keys of Move and differ in those of Space; the menu takes W from both.
	Input::InputActions MakeContexts()
	{
		return Input::InputActions(LoadActions(MakeActionFile(
			R"({ "name": "Move" }, { "name": "Jump", "trigger": "pressed" }, { "name": "Brake" }, { "name": "Charge", "trigger": "released" },
				{ "name": "Select", "trigger": "pressed" })",
			R"({ "name": "Walking", "mappings": [{ "action": "Move", "key": "W" }, { "action": "Jump", "key": "Space" },
					{ "action": "Charge", "key": "S" }] },
				{ "name": "Driving", "mappings": [{ "action": "Move", "key": "W", "scale": 5 }, { "action": "Brake", "key": "Space" }] },
				{ "name": "Menu", "mappings": [{ "action": "Select", "key": "W" }] })")));
	}

	void TestContexts()
	{
		{
			Input::InputActions actions = MakeContexts();
			RunFrame(actions, { { c_w, 1.0f }, { c_space, 1.0f } });
			Check(Events(actions.Get("Move")) == "-" && Events(actions.Get("Jump")) == "-", "no context is active at the start");
			actions.AddContext("Walking", 0);
			Check(Events(actions.Get("Move")) == "-", "a context does not change the actions of the frame in which it comes on");
			RunFrame(actions, { { c_w, 1.0f }, { c_space, 1.0f } });
			Check(Events(actions.Get("Move")) == "ST", "a key that is held when its context comes on counts as down");
			Check(Events(actions.Get("Jump")) == "-", "a key that is held when its context comes on is not pressed");
			RunFrame(actions, { { c_w, 1.0f } });
			Check(Events(actions.Get("Jump")) == "-", "and it does not end anything when it goes up");
			RunFrame(actions, { { c_w, 1.0f }, { c_space, 1.0f } });
			Check(Events(actions.Get("Jump")) == "ST", "it is pressed the next time that it goes down");
		}
		{
			Input::InputActions actions = MakeContexts();
			actions.AddContext("Walking", 0);
			RunFrame(actions, { { c_w, 1.0f }, { c_s, 1.0f } });
			actions.RemoveContext("Walking");
			Check(actions.Get("Move").triggered, "a context that goes off leaves the actions of the frame as they are");
			RunFrame(actions, { { c_w, 1.0f }, { c_s, 1.0f } });
			Check(Events(actions.Get("Move")) == "C" && actions.Get("Move").value.x == 0.0f, "an action ends when its context goes off");
			Check(Events(actions.Get("Charge")) == "X", "an action for a release is canceled when its context goes off");
			RunFrame(actions, { { c_w, 1.0f }, { c_s, 1.0f } });
			Check(Events(actions.Get("Move")) == "-" && Events(actions.Get("Charge")) == "-", "it rests after that");

			// Even if the key goes up in the frame in which the context is gone.
			actions.AddContext("Walking", 0);
			RunFrame(actions);
			RunFrame(actions, { { c_s, 1.0f } });
			actions.RemoveContext("Walking");
			RunFrame(actions);
			Check(Events(actions.Get("Charge")) == "X", "an action does not see a release without its context");
		}
		{
			Input::InputActions actions = MakeContexts();
			actions.AddContext("Walking", 0);
			RunFrame(actions, { { c_w, 1.0f }, { c_space, 1.0f } });
			actions.RemoveContext("Walking");
			actions.AddContext("Driving", 0);
			RunFrame(actions, { { c_w, 1.0f }, { c_space, 1.0f } });
			Check(Events(actions.Get("Move")) == "T" && actions.Get("Move").value.x == 5.0f,
				"an action goes on when another context maps its key in the next frame");
			Check(Events(actions.Get("Jump")) == "C" && Events(actions.Get("Brake")) == "ST", "a key goes over to the action of the new context");
		}
		{
			Input::InputActions actions = MakeContexts();
			actions.AddContext("Walking", 0);
			actions.AddContext("Menu", 1);
			RunFrame(actions, { { c_w, 1.0f }, { c_space, 1.0f } });
			Check(Events(actions.Get("Select")) == "ST" && Events(actions.Get("Move")) == "-",
				"a key goes only to the context of the highest priority that maps it");
			Check(Events(actions.Get("Jump")) == "ST", "a key that the higher context does not map goes to the lower one");
			actions.AddContext("Menu", -1);
			RunFrame(actions, { { c_w, 1.0f } });
			Check(Events(actions.Get("Select")) == "C" && Events(actions.Get("Move")) == "ST", "adding an active context changes its priority");
			actions.AddContext("Menu", 0);
			RunFrame(actions);
			RunFrame(actions, { { c_w, 1.0f } });
			Check(Events(actions.Get("Select")) == "ST" && Events(actions.Get("Move")) == "ST", "contexts of the same priority share a key");
		}

		Input::InputActions actions = MakeContexts();
		CheckThrows<std::logic_error>([&] { static_cast<void>(actions.Get("move")); }, "an action that the file does not have throws");
		CheckThrows<std::logic_error>([&] { actions.AddContext("Swimming", 0); }, "adding a context that the file does not have throws");
		CheckThrows<std::logic_error>([&] { actions.RemoveContext("Swimming"); }, "removing a context that the file does not have throws");
		CheckThrows<std::logic_error>([] { static_cast<void>(Input::InputActions().Get("Move")); }, "a game without an action file has no action");
	}

	void TestReadKey()
	{
		constexpr Input::GamepadState c_noGamepad = {};
		Input::InputState input = HoldKeys({ 'W' });
		Check(Input::ReadKey(c_w, input, c_noGamepad) == 1.0f && Input::ReadKey(c_s, input, c_noGamepad) == 0.0f, "a key reads 1 while it is down");
		input.OnMessage(WM_KEYDOWN, 'S');
		input.OnMessage(WM_KEYUP, 'S');
		Check(Input::ReadKey(c_s, input, c_noGamepad) == 1.0f, "a key that goes down and up within a frame reads 1 in it");
		input.EndFrame();
		Check(Input::ReadKey(c_s, input, c_noGamepad) == 0.0f, "and 0 in the next one");

		RAWMOUSE mouse = {};
		mouse.lLastX = 7;
		mouse.lLastY = 3;
		input.OnRawMouse(mouse);
		input.OnMessage(WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-2 * WHEEL_DELTA)));
		Check(Input::ReadKey(Key::MouseX, input, c_noGamepad) == 7.0f && Input::ReadKey(Key::MouseY, input, c_noGamepad) == -3.0f,
			"the mouse reads its counts, up as more");
		Check(Input::ReadKey(Key::MouseWheel, input, c_noGamepad) == -2.0f, "the wheel reads its notches");

		const Input::GamepadState gamepad = { { 0.1f, 0.2f }, { 0.3f, 0.4f }, XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_Y, 0.5f, 0.6f };
		const std::pair<Key, float> axes[] = { { Key::GamepadLeftX, 0.1f }, { Key::GamepadLeftY, 0.2f }, { Key::GamepadRightX, 0.3f },
			{ Key::GamepadRightY, 0.4f }, { Key::GamepadLT, 0.5f }, { Key::GamepadRT, 0.6f } };
		for (const auto& [axis, value] : axes)
		{
			Check(Input::ReadKey(axis, input, gamepad) == value, std::format("the gamepad axis {} reads {}", static_cast<int>(axis), value));
		}
		input.OnMessage(WM_ACTIVATEAPP, FALSE);
		for (const auto& [axis, value] : axes)
		{
			Check(Input::ReadKey(axis, input, gamepad) == 0.0f, std::format("the gamepad axis {} reads 0 while another app is active",
				static_cast<int>(axis)));
		}
	}

	// The key of each name of an action file reads what the player does, for one name of each kind and the ends of the ranges.
	void TestKeyNames()
	{
		struct Case
		{
			const char* name;
			int code;		// The virtual-key code, or 0 for a button of the gamepad.
			WORD button;
		};
		const Case cases[] =
		{
			{ "A", 'A', 0 }, { "Z", 'Z', 0 }, { "0", '0', 0 }, { "9", '9', 0 }, { "Space", VK_SPACE, 0 }, { "Escape", VK_ESCAPE, 0 },
			{ "Ctrl", VK_CONTROL, 0 }, { "PageDown", VK_NEXT, 0 }, { "F1", VK_F1, 0 }, { "F12", VK_F12, 0 }, { "MouseForward", VK_XBUTTON2, 0 },
			{ "GamepadUp", 0, XINPUT_GAMEPAD_DPAD_UP }, { "GamepadLB", 0, XINPUT_GAMEPAD_LEFT_SHOULDER }, { "GamepadY", 0, XINPUT_GAMEPAD_Y },
		};
		for (const Case& test : cases)
		{
			Input::InputActions actions(LoadActions(MakeActionFile(R"({ "name": "Act" })",
				std::format(R"({{ "name": "Play", "mappings": [{{ "action": "Act", "key": "{}" }}] }})", test.name))));
			actions.AddContext("Play", 0);
			const auto isDown = [&](const Input::InputState& input, const Input::GamepadState& gamepad)
				{
					actions.Update(c_actionFrameSeconds, [&](Key key) { return Input::ReadKey(key, input, gamepad); });
					return actions.Get("Act").triggered;
				};
			Check(!isDown(HoldKeys({}), {}), std::string(test.name) + " is up while nothing is down");
			Check(isDown(test.code != 0 ? HoldKeys({ static_cast<WPARAM>(test.code) }) : HoldKeys({}), { .buttons = test.button }),
				std::string(test.name) + " is down with its key");
			Check(!isDown(HoldKeys({ 'B' }), { .buttons = XINPUT_GAMEPAD_B }), std::string(test.name) + " is up while another key is down");
		}
	}

	void TestActionFiles()
	{
		constexpr const char* c_act = R"({ "name": "Act" })";
		const auto withMapping = [](const std::string& mapping)
			{
				return MakeActionFile(c_act, R"({ "name": "Play", "mappings": [)" + mapping + "] }");
			};
		struct Case
		{
			std::string text;
			const char* part;	// Of the message.
		};
		const Case cases[] =
		{
			{ "{", "the test file" },
			{ "[]", "not an object" },
			{ R"({ "format": "CustomEngine.Level", "version": 1, "actions": [], "contexts": [] })", "the format is not" },
			{ R"({ "format": "CustomEngine.InputActions", "version": 2, "actions": [], "contexts": [] })", "the version is 2" },
			{ R"({ "format": "CustomEngine.InputActions", "version": 1, "actions": [] })", "\"contexts\" is missing" },
			{ R"({ "format": "CustomEngine.InputActions", "version": 1, "actions": [], "contexts": [], "keys": [] })", "a member \"keys\"" },
			{ MakeActionFile(R"({ "name": "Act", "maxlength": 1 })", ""), "a member \"maxlength\"" },
			{ MakeActionFile(R"({ "name": "" })", ""), "actions[0]: the name is empty" },
			{ MakeActionFile(R"({ "name": "Act" }, { "name": "Act" })", ""), "actions[1]: the name \"Act\"" },
			{ MakeActionFile(R"({ "name": "Act", "trigger": "Hold" })", ""), "\"trigger\" is \"Hold\"" },
			{ MakeActionFile(R"({ "name": "Act", "trigger": "hold" })", ""), "\"seconds\" is missing" },
			{ MakeActionFile(R"({ "name": "Act", "trigger": "tap", "seconds": 0 })", ""), "\"seconds\" is 0" },
			{ MakeActionFile(R"({ "name": "Act", "trigger": "pressed", "seconds": 1 })", ""), "\"seconds\" is only for" },
			{ MakeActionFile(R"({ "name": "Act", "maxLength": -1 })", ""), "\"maxLength\" is -1" },
			{ MakeActionFile("", R"({ "name": "Play", "mappings": [], "priority": 1 })"), "a member \"priority\"" },
			{ MakeActionFile("", R"({ "name": "Play", "mappings": [] }, { "name": "Play", "mappings": [] })"), "contexts[1]: the name \"Play\"" },
			{ MakeActionFile("", R"({ "name": "Play" })"), "\"mappings\" is missing" },
			{ withMapping(R"({ "action": "Jump", "key": "W" })"), "contexts[0].mappings[0]: \"action\" is \"Jump\"" },
			{ withMapping(R"({ "action": "Act" })"), "\"key\" is missing" },
			{ withMapping(R"({ "action": "Act", "key": "w" })"), "\"key\" is \"w\"" },
			{ withMapping(R"({ "action": "Act", "key": "MouseX", "while": "RightMouse" })"), "\"while\" is \"RightMouse\"" },
			{ withMapping(R"({ "action": "Act", "key": "W", "axis": "w" })"), "\"axis\" is \"w\"" },
			{ withMapping(R"({ "action": "Act", "key": "W", "scale": "1" })"), "\"scale\" is not a number" },
			{ withMapping(R"({ "action": "Act", "key": "W", "perSecond": 1 })"), "\"perSecond\" is not a bool" },
			{ withMapping(R"({ "action": "Act", "key": "W", "sclae": 2 })"), "a member \"sclae\"" },
		};
		for (const Case& test : cases)
		{
			std::string message = "nothing";
			try
			{
				LoadActions(test.text);
			}
			catch (const std::runtime_error& error)
			{
				message = error.what();
			}
			Check(message.find("the test file") != std::string::npos && message.find(test.part) != std::string::npos,
				std::format("{} throws an error with {}, not \"{}\"", test.text, test.part, message));
		}
	}

	// ---------------------------------------------------------------------------------------- Camera

	Math::Vector3 Forward(const Scene::Camera& camera)
	{
		return Math::Rotate({ 0.0f, 0.0f, -1.0f }, camera.rotation);
	}

	Scene::Camera MakeCamera(const Scene::CameraAngles& angles)
	{
		constexpr Math::Vector3 c_position = { 1.0f, 2.0f, 3.0f };
		return { c_position, Scene::CameraRotation(angles), 1.0f, 0.1f, 100.0f };
	}

	void CheckView(const std::string& name, const Math::Vector3& eye, const Math::Vector3& target,
		const std::source_location& location = std::source_location::current())
	{
		const Scene::Camera camera = { eye, Scene::CameraRotation(Scene::LookAtAngles(eye, target)), 1.0f, 0.1f, 100.0f };
		const Math::Matrix4x4 view = Scene::ViewMatrix(camera);
		const Math::Matrix4x4 lookAt = Math::LookAtRH(eye, target, { 0.0f, 1.0f, 0.0f });

		// The last row holds products with the position.
		const double magnitude = 1.0 + std::abs(eye.x) + std::abs(eye.y) + std::abs(eye.z);
		for (int row = 0; row < 4; row++)
		{
			for (int column = 0; column < 4; column++)
			{
				CheckNear(name, view.m[row][column], lookAt.m[row][column], c_tolerance * magnitude, location);
			}
		}
	}

	void TestStartView()
	{
		// The app starts with the view that LookAtRH made from these points before the camera could move.
		CheckView("start view compared with LookAtRH", { 0.0f, 0.7f, 1.5f }, { 0.0f, -0.1f, 0.0f });

		std::mt19937 random(c_seed);
		std::uniform_real_distribution<float> coordinate(-10.0f, 10.0f);
		for (int sample = 0; sample < c_samples; sample++)
		{
			const Math::Vector3 eye = { coordinate(random), coordinate(random), coordinate(random) };
			const Math::Vector3 target = { coordinate(random), coordinate(random), coordinate(random) };
			const Math::Vector3 direction = target - eye;
			const float horizontal = std::sqrt(direction.x * direction.x + direction.z * direction.z);
			if (horizontal > 0.0f && std::abs(std::atan2(direction.y, horizontal)) <= Scene::c_maxPitch)
			{
				CheckView("random view compared with LookAtRH", eye, target);
			}
		}
	}

	void CheckAngles(const std::string& name, const Scene::CameraAngles& actual, const Scene::CameraAngles& expected,
		const std::source_location& location = std::source_location::current())
	{
		// The yaw wraps around at half a turn, where -pi and pi are the same.
		constexpr float c_fullTurn = 2.0f * std::numbers::pi_v<float>;
		CheckNear("yaw of " + name, std::remainder(actual.yaw - expected.yaw, c_fullTurn), 0.0, c_tolerance, location);
		CheckNear("pitch of " + name, actual.pitch, expected.pitch, c_tolerance, location);
	}

	void TestAnglesFromRotation()
	{
		constexpr float c_pi = std::numbers::pi_v<float>;
		CheckAngles("no rotation", Scene::CameraAnglesFromRotation({ 0.0f, 0.0f, 0.0f, 1.0f }), { 0.0f, 0.0f });

		const Scene::CameraAngles start = Scene::LookAtAngles({ 0.0f, 0.7f, 1.5f }, { 0.0f, -0.1f, 0.0f });
		CheckAngles("the start view", Scene::CameraAnglesFromRotation(Scene::CameraRotation(start)), start);

		for (const float pitch : { -Scene::c_maxPitch, Scene::c_maxPitch })
		{
			for (const float yaw : { -c_pi, -1.0f, 0.0f, 2.5f, c_pi })
			{
				const Scene::CameraAngles angles = Scene::CameraAnglesFromRotation(Scene::CameraRotation({ yaw, pitch }));
				CheckAngles(std::format("yaw {} at the pitch {}", yaw, pitch), angles, { yaw, pitch });
				Check(std::abs(angles.yaw) <= c_pi && std::abs(angles.pitch) <= Scene::c_maxPitch, "the angles stay within their ranges");
			}
		}

		// Straight up and down the yaw still comes back, and the pitch stops at the largest one.
		constexpr float c_yaw = 0.8f;
		for (const float sign : { -1.0f, 1.0f })
		{
			const Math::Quaternion vertical = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, sign * c_pi / 2.0f) *
				Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, c_yaw);
			const Scene::CameraAngles angles = Scene::CameraAnglesFromRotation(vertical);
			CheckAngles(sign > 0.0f ? "straight up" : "straight down", angles, { c_yaw, sign * Scene::c_maxPitch });
			Check(std::abs(angles.pitch) <= Scene::c_maxPitch, "the pitch straight up or down stays within its range");
		}

		std::mt19937 random(c_seed);
		std::uniform_real_distribution<float> yaw(-c_pi, c_pi);
		std::uniform_real_distribution<float> pitch(-Scene::c_maxPitch, Scene::c_maxPitch);
		for (int sample = 0; sample < c_samples; sample++)
		{
			const Scene::CameraAngles angles = { yaw(random), pitch(random) };
			const Math::Quaternion rotation = Scene::CameraRotation(angles);
			CheckAngles("random angles", Scene::CameraAnglesFromRotation(rotation), angles);
		}
	}

	void TestTurning()
	{
		Scene::CameraAngles angles = { 0.0f, 0.0f };
		Scene::Camera camera = MakeCamera(angles);
		const Math::Vector3 start = camera.position;
		constexpr Math::Vector3 c_noMove = { 0.0f, 0.0f, 0.0f };

		Scene::UpdateCamera(camera, angles, c_noMove, { c_quarterTurn, 0.0f }, false, 1.0f);
		CheckVector("forward after turning right a quarter", Forward(camera), { 1.0f, 0.0f, 0.0f }, c_tolerance);
		CheckVector("position after turning", camera.position, start, 0.0);

		angles = { 0.0f, 0.0f };
		Scene::UpdateCamera(camera, angles, c_noMove, { -c_quarterTurn, 0.0f }, false, 1.0f);
		CheckVector("forward after turning left a quarter", Forward(camera), { -1.0f, 0.0f, 0.0f }, c_tolerance);

		constexpr float c_up = 0.5f;
		angles = { 0.0f, 0.0f };
		Scene::UpdateCamera(camera, angles, c_noMove, { 0.0f, c_up }, false, 1.0f);
		CheckVector("forward after looking up", Forward(camera), { 0.0f, std::sin(c_up), -std::cos(c_up) }, c_tolerance);

		// The pitch stops short of straight up and down, and the yaw still turns the view there.
		constexpr float c_tooFar = 10.0f;
		Scene::UpdateCamera(camera, angles, c_noMove, { 0.0f, c_tooFar }, false, 1.0f);
		Check(angles.pitch == Scene::c_maxPitch, "looking up stops at the largest pitch");
		CheckNear("height of forward at the largest pitch", Forward(camera).y, std::sin(Scene::c_maxPitch), c_tolerance);
		Scene::UpdateCamera(camera, angles, c_noMove, { 0.0f, -2.0f * c_tooFar }, false, 1.0f);
		Check(angles.pitch == -Scene::c_maxPitch, "looking down stops at the smallest pitch");
		const float cosine = std::cos(Scene::c_maxPitch);
		Scene::UpdateCamera(camera, angles, c_noMove, { c_quarterTurn, 0.0f }, false, 1.0f);
		CheckVector("forward after turning right while looking down all the way", Forward(camera),
			{ cosine, -std::sin(Scene::c_maxPitch), 0.0f }, c_tolerance);

		// Without roll the x axis of the camera stays level, and the yaw stays within half a turn.
		std::mt19937 random(c_seed);
		std::uniform_real_distribution<float> turn(-4.0f, 4.0f);
		angles = { 0.0f, 0.0f };
		for (int sample = 0; sample < c_samples; sample++)
		{
			Scene::UpdateCamera(camera, angles, c_noMove, { turn(random), turn(random) }, false, 1.0f);
			CheckNear("height of the x axis of the camera", Math::Rotate({ 1.0f, 0.0f, 0.0f }, camera.rotation).y, 0.0, c_tolerance);
			Check(std::abs(angles.yaw) <= std::numbers::pi_v<float> && std::abs(angles.pitch) <= Scene::c_maxPitch,
				"the angles stay within their ranges");
		}

		// A full turn in small steps comes back to the same direction.
		constexpr int c_steps = 1000;
		angles = { 0.0f, 0.0f };
		Scene::UpdateCamera(camera, angles, c_noMove, { 0.0f, 0.0f }, false, 1.0f);
		const Math::Vector3 before = Forward(camera);
		for (int step = 0; step < c_steps; step++)
		{
			Scene::UpdateCamera(camera, angles, c_noMove, { 4.0f * c_quarterTurn / c_steps, 0.0f }, false, 1.0f);
		}
		CheckVector("forward after a full turn", Forward(camera), before, 1e-3);
	}

	void TestMoving()
	{
		constexpr float c_seconds = 0.5f;
		constexpr float c_distance = Scene::c_moveSpeed * c_seconds;
		constexpr Math::Vector2 c_noLook = { 0.0f, 0.0f };

		struct Move
		{
			const char* name;
			Scene::CameraAngles angles;
			Math::Vector3 move;
			Math::Vector3 offset;
		};
		const float cosine = std::cos(std::numbers::pi_v<float> / 6.0f);
		const Move moves[] =
		{
			{ "forward", { 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f }, { 0.0f, 0.0f, -1.0f } },
			{ "backward", { 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f } },
			{ "to the right", { 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } },
			{ "up", { 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } },
			{ "forward after turning left", { c_quarterTurn, 0.0f }, { 0.0f, 0.0f, -1.0f }, { -1.0f, 0.0f, 0.0f } },
			{ "to the right after turning left", { c_quarterTurn, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f } },
			{ "forward while looking down", { 0.0f, -std::numbers::pi_v<float> / 6.0f }, { 0.0f, 0.0f, -1.0f }, { 0.0f, -0.5f, -cosine } },
			{ "up while looking down", { 0.0f, -std::numbers::pi_v<float> / 6.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } },
			{ "to the right while looking down", { 0.0f, -std::numbers::pi_v<float> / 6.0f }, { 1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } },
		};
		for (const Move& move : moves)
		{
			Scene::CameraAngles angles = move.angles;
			Scene::Camera camera = MakeCamera(angles);
			const Math::Vector3 start = camera.position;
			Scene::UpdateCamera(camera, angles, move.move, c_noLook, false, c_seconds);
			CheckVector(std::string("position after moving ") + move.name, camera.position, start + move.offset * c_distance, c_tolerance);
		}

		// The distance is in proportion to the time, the length of move, and the fast factor.
		struct Scale
		{
			const char* name;
			float seconds;
			float length;
			bool fast;
			float distance;
		};
		const Scale scales[] =
		{
			{ "for a quarter of the time", 0.25f * c_seconds, 1.0f, false, 0.25f * c_distance },
			{ "for no time", 0.0f, 1.0f, false, 0.0f },
			{ "at half the length", c_seconds, 0.5f, false, 0.5f * c_distance },
			{ "fast", c_seconds, 1.0f, true, Scene::c_fastMoveFactor * c_distance },
		};
		for (const Scale& scale : scales)
		{
			Scene::CameraAngles angles = { 0.0f, 0.0f };
			Scene::Camera camera = MakeCamera(angles);
			const Math::Vector3 start = camera.position;
			Scene::UpdateCamera(camera, angles, { 0.0f, 0.0f, -scale.length }, c_noLook, scale.fast, scale.seconds);
			CheckNear(std::string("distance moved ") + scale.name, Math::Length(camera.position - start), scale.distance, c_tolerance);
		}

		// Turning comes first, so the move of the same frame goes along the new direction.
		Scene::CameraAngles angles = { 0.0f, 0.0f };
		Scene::Camera camera = MakeCamera(angles);
		const Math::Vector3 start = camera.position;
		Scene::UpdateCamera(camera, angles, { 0.0f, 0.0f, -1.0f }, { c_quarterTurn, 0.0f }, false, c_seconds);
		CheckVector("position after turning right and moving forward", camera.position,
			start + Math::Vector3{ 1.0f, 0.0f, 0.0f } * c_distance, c_tolerance);
	}

#if !defined(NDEBUG)
	struct InvalidInput
	{
		const char* Name;
		void (*Call)();
	};

	const InvalidInput c_invalidInputs[] =
	{
		{ "LookAtAngles straight down asserts", [] { Scene::LookAtAngles({ 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }); } },
		{ "LookAtAngles with the target at the eye asserts", [] { Scene::LookAtAngles({ 1.0f, 2.0f, 3.0f }, { 1.0f, 2.0f, 3.0f }); } },
		{ "LookAtAngles steeper than the largest pitch asserts", [] { Scene::LookAtAngles({ 0.0f, 0.0f, 0.0f }, { 0.01f, 1.0f, 0.0f }); } },
	};

	// A failed assert ends the process, so every input gets its own one.
	void TestInvalidInput()
	{
		constexpr intptr_t c_abortExitCode = 3;
		char* path = nullptr;
		_get_pgmptr(&path);
		for (size_t i = 0; i < std::size(c_invalidInputs); i++)
		{
			Check(_spawnl(_P_WAIT, path, "InputTests", std::to_string(i).c_str(), nullptr) == c_abortExitCode, c_invalidInputs[i].Name);
		}
	}
#endif
}

// In Debug, the argument is the index of an invalid input that has to end the process.
int main([[maybe_unused]] int argumentCount, [[maybe_unused]] char** arguments)
{
	// A failed assert writes to the console and does not open a window.
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

#if !defined(NDEBUG)
	if (argumentCount == 2)
	{
		FILE* ignored = nullptr;
		freopen_s(&ignored, "NUL", "w", stderr);
		c_invalidInputs[std::stoul(arguments[1])].Call();
		return EXIT_SUCCESS;
	}
	TestInvalidInput();
#endif

	try
	{
		TestKeys();
		TestMessageOrder();
		TestMouseButtons();
		TestFocusLoss();
		TestActivation();
		TestMouseMovement();
		TestPointer();
		TestMouseButtonsLostOutside();
		TestDeadZone();
		TestReadGamepad();
		TestTriggers();
		TestGamepadPoller();
		TestCameraControls();
		TestActionTriggers();
		TestActionOfTwoKeys();
		TestActionValues();
		TestContexts();
		TestReadKey();
		TestKeyNames();
		TestActionFiles();
		TestStartView();
		TestAnglesFromRotation();
		TestTurning();
		TestMoving();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
