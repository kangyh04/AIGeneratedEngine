#include "pch.h"
#include "App.h"

#include "Animation\JsonNode.h"
#include "Audio\AudioModule.h"
#include "Common\Log.h"
#include "Common\Win32Helper.h"
#include "Modules\AppModule.h"
#include "Physics\PhysicsModule.h"
#include "Renderer\GraphicsModule.h"
#include "Scene\AssetPath.h"
#include "Scene\PrefabModule.h"
#include "Scene\SaveModule.h"
#include "Spatial\SpatialModule.h"
#include "UI\UIModule.h"

#include <shellapi.h>
#include <shlobj_core.h>

#include <atomic>
#include <charconv>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

using namespace CustomEngine;

namespace
{
	constexpr wchar_t c_windowClassName[] = L"CustomEngineWindow";

	// COM on the thread for the lifetime of the object. WIC, which decodes the images of sprites, needs it.
	class ComInitialization
	{
	public:
		ComInitialization()
		{
			ThrowIfFailed(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
		}
		ComInitialization(const ComInitialization&) = delete;
		ComInitialization& operator=(const ComInitialization&) = delete;
		~ComInitialization()
		{
			CoUninitialize();
		}
	};

	std::wstring Utf8ToWide(const char* text)
	{
		const int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
		std::wstring wide(static_cast<size_t>(length), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, text, -1, wide.data(), length);
		return wide;
	}

	std::string WideToUtf8(std::wstring_view text)
	{
		if (text.empty())
		{
			return {};	// WideCharToMultiByte fails for a length of 0.
		}
		const int wideLength = static_cast<int>(text.size());
		const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), wideLength, nullptr, 0, nullptr, nullptr);
		if (length == 0)
		{
			ThrowLastError();
		}
		std::string utf8(static_cast<size_t>(length), '\0');
		if (WideCharToMultiByte(CP_UTF8, 0, text.data(), wideLength, utf8.data(), length, nullptr, nullptr) == 0)
		{
			ThrowLastError();
		}
		return utf8;
	}

	struct LocalFreeDeleter
	{
		void operator()(LPWSTR* memory) const noexcept
		{
			LocalFree(memory);
		}
	};

	struct CoTaskMemFreeDeleter
	{
		void operator()(wchar_t* memory) const noexcept
		{
			CoTaskMemFree(memory);
		}
	};

	// The folder of the game in the Saved Games folder of the user, which this creates if it does not exist.
	std::filesystem::path GetSaveFolder(const wchar_t* gameName)
	{
		wchar_t* path = nullptr;
		const HRESULT result = SHGetKnownFolderPath(FOLDERID_SavedGames, KF_FLAG_CREATE, nullptr, &path);
		const std::unique_ptr<wchar_t, CoTaskMemFreeDeleter> owner(path);
		ThrowIfFailed(result);
		return std::filesystem::path(path) / gameName;
	}

	template <typename T>
	struct Choice
	{
		std::wstring_view name;
		T value;
	};

	// -graphics=<name> chooses one. Without the option, the first.
	constexpr std::wstring_view c_graphicsOption = L"-graphics=";
	constexpr Choice<CreateModuleFunction> c_graphicsModules[] =
	{
		{ L"rhi", CreateRhiGraphicsModule },
		{ L"null", CreateNullGraphicsModule },
	};

	// -msaa=<count> chooses how many samples the scene has in each pixel, also with -graphics=null, which ignores it. Without the
	// option, the first. One sample leaves the edges jagged.
	constexpr std::wstring_view c_msaaOption = L"-msaa=";
	constexpr Choice<uint32_t> c_sampleCounts[] =
	{
		{ L"4", RHI::c_multisampleCount },
		{ L"1", 1 },
	};

	// -vsync=<on or off> chooses whether frames wait for the display refresh (GraphicsModule::SetVsync), also with -graphics=null,
	// which ignores it. Without the option, the first.
	constexpr std::wstring_view c_vsyncOption = L"-vsync=";
	constexpr Choice<bool> c_vsyncChoices[] =
	{
		{ L"on", true },
		{ L"off", false },
	};

	// -frametimes writes the frame times of about each second (FrameTimes) to the log and as a line to this file next to the
	// executable, which it replaces at the start. To the second file it writes, also for each of these intervals, the CPU times of
	// the phases of the frames (Scene::World::SetPhaseTimes). Without effect with -savecheck=.
	constexpr std::wstring_view c_frameTimesOption = L"-frametimes";
	constexpr wchar_t c_frameTimesFile[] = L"frame-times.csv";
	constexpr wchar_t c_phaseTimesFile[] = L"frame-phases.csv";
	constexpr double c_minPhaseMilliseconds = 0.001;	// Phases that never took this long are left out.

	// -physics=<name> chooses one. Without the option, the first.
	constexpr std::wstring_view c_physicsOption = L"-physics=";
	constexpr Choice<Physics::CreatePhysicsFunction> c_physicsModules[] =
	{
		{ L"impulse", Physics::CreateImpulsePhysicsModule },
		{ L"null", Physics::CreateNullPhysicsModule },
	};

	// -audio=<name> chooses one. Without the option, the first.
	constexpr std::wstring_view c_audioOption = L"-audio=";
	constexpr Choice<Audio::CreateAudioFunction> c_audioModules[] =
	{
		{ L"miniaudio", Audio::CreateMiniaudioModule },
		{ L"null", Audio::CreateNullAudioModule },
	};

	// -broadphase=<name> chooses how the physics module finds the pairs of colliders that it tests, also with -physics=null, which
	// ignores it. Without the option, the first: the fastest of them in scenes of thousands of bodies.
	constexpr std::wstring_view c_broadPhaseOption = L"-broadphase=";
	constexpr Choice<Physics::BroadPhaseKind> c_broadPhases[] =
	{
		{ L"tree", Physics::BroadPhaseKind::AabbTree },
		{ L"sap", Physics::BroadPhaseKind::SweepAndPrune },
		{ L"allpairs", Physics::BroadPhaseKind::AllPairs },
		{ L"octree", Physics::BroadPhaseKind::Octree },
	};

	// -savecheck=<K>,<M> checks with Scene::SaveCheck that the game goes on after a load as it went on after the save: it runs K
	// frames, saves in memory, runs M, loads and runs M again, then ends and logs where the two first differ, if they do. Every
	// frame gets the same time, the game gets no input, and physics shows no time of its steps.
	constexpr std::wstring_view c_saveCheckOption = L"-savecheck=";
	// Not the length of a physics step, so that the time that physics carries over to the next frame is part of the check.
	constexpr float c_saveCheckFrameSeconds = 1.0f / 75.0f;

	// -console opens the console in release builds. Debug builds always open it and accept the option.
	constexpr std::wstring_view c_consoleOption = L"-console";
#if defined(_DEBUG)
	constexpr bool c_consoleWithoutOption = true;
#else
	constexpr bool c_consoleWithoutOption = false;
#endif

	// The game window while it exists. The console control handler reads it on a thread of its own.
	std::atomic<HWND> g_consoleCloseWindow = nullptr;
	// Also set while the app loads, before there is a window: the app closes the window as soon as it creates it.
	std::atomic<bool> g_consoleCloseRequested = false;

	// Ctrl+C, Ctrl+Break and closing the console close the window, so that the app shuts down as it does then. Other signals
	// keep their default.
	BOOL WINAPI OnConsoleControl(DWORD signal) noexcept
	{
		if (signal != CTRL_C_EVENT && signal != CTRL_BREAK_EVENT && signal != CTRL_CLOSE_EVENT)
		{
			return FALSE;
		}
		g_consoleCloseRequested = true;
		if (const HWND window = g_consoleCloseWindow.load(); window != nullptr)
		{
			// Not checked: it fails only for a window that is going away, and then the app is ending already.
			PostMessageW(window, WM_CLOSE, 0, 0);
		}
		if (signal == CTRL_CLOSE_EVENT)
		{
			// Windows ends the process when this returns. Waiting lets the main thread end it after the shutdown, or Windows
			// after its time-out for this signal.
			Sleep(INFINITE);
		}
		// Handled: for Ctrl+C and Ctrl+Break, the default handler, which ends the process, does not run.
		return TRUE;
	}

	// The arguments of the command line after the program.
	std::vector<std::wstring> GetArguments()
	{
		int count = 0;
		const std::unique_ptr<LPWSTR[], LocalFreeDeleter> arguments(CommandLineToArgvW(GetCommandLineW(), &count));
		if (!arguments)
		{
			ThrowLastError();
		}
		return std::vector<std::wstring>(arguments.get() + 1, arguments.get() + count);
	}

	[[noreturn]] void ThrowRepeatedOption(std::wstring_view option)
	{
		throw std::runtime_error(std::format("The command line has {} more than once.", WideToUtf8(option)));
	}

	// True if the command line has the option, which takes no value. Throws if it has it more than once.
	bool HasFlag(std::wstring_view option)
	{
		bool found = false;
		for (const std::wstring& argument : GetArguments())
		{
			if (argument == option)
			{
				if (found)
				{
					ThrowRepeatedOption(option);
				}
				found = true;
			}
		}
		return found;
	}

	// What follows the option on the command line, or nothing without it. Throws if the command line has it more than once.
	std::optional<std::wstring> FindOption(std::wstring_view option)
	{
		std::optional<std::wstring> value;
		for (const std::wstring& argument : GetArguments())
		{
			if (argument.starts_with(option))
			{
				if (value)
				{
					ThrowRepeatedOption(option);
				}
				value = argument.substr(option.size());
			}
		}
		return value;
	}

	// The choice that `option` names on the command line, or the first without the option. Throws for a name it does not know,
	// instead of running another choice. `kind` names a choice in the messages.
	template <typename T, size_t choiceCount>
	const Choice<T>& Choose(std::wstring_view option, const Choice<T> (&choices)[choiceCount], std::string_view kind)
	{
		const std::optional<std::wstring> name = FindOption(option);
		if (!name)
		{
			return choices[0];
		}

		std::string known;
		for (const Choice<T>& choice : choices)
		{
			if (choice.name == *name)
			{
				return choice;
			}
			known += (known.empty() ? "" : ", ") + WideToUtf8(choice.name);
		}
		throw std::runtime_error(std::format("There is no {} \"{}\" for {}. The {}s are {}.", kind, WideToUtf8(*name),
			WideToUtf8(option), kind, known));
	}

	// The frames before and after the save of -savecheck=. Throws for anything but two numbers from 1 with a comma between.
	std::optional<Scene::SaveCheck> FindSaveCheck()
	{
		const std::optional<std::wstring> value = FindOption(c_saveCheckOption);
		if (!value)
		{
			return std::nullopt;
		}
		const std::string text = WideToUtf8(*value);
		const char* const end = text.data() + text.size();
		uint32_t framesBefore = 0;
		uint32_t framesAfter = 0;
		const std::from_chars_result before = std::from_chars(text.data(), end, framesBefore);
		if (before.ec == std::errc{} && before.ptr != end && *before.ptr == ',')
		{
			const std::from_chars_result after = std::from_chars(before.ptr + 1, end, framesAfter);
			if (after.ec == std::errc{} && after.ptr == end && framesBefore != 0 && framesAfter != 0)
			{
				return Scene::SaveCheck(framesBefore, framesAfter);
			}
		}
		throw std::runtime_error(std::format("{} takes two numbers of frames from 1, like {}120,60, not \"{}\".", WideToUtf8(c_saveCheckOption),
			WideToUtf8(c_saveCheckOption), text));
	}

	bool SupportsAvx2AndFma()
	{
		constexpr int c_avx2Function = 7;
		constexpr int c_fma = 1 << 12;				// Function 1, ECX.
		constexpr int c_osUsesXsave = 1 << 27;		// Function 1, ECX. _xgetbv needs it.
		constexpr int c_avx2 = 1 << 5;				// Function 7, EBX.
		constexpr uint64_t c_savedRegisters = 0x6;	// The operating system saves XMM and YMM registers.

		int registers[4];	// EAX, EBX, ECX, EDX.
		__cpuid(registers, 0);
		if (registers[0] < c_avx2Function)
		{
			return false;
		}
		__cpuid(registers, 1);
		if ((registers[2] & c_fma) == 0 || (registers[2] & c_osUsesXsave) == 0 ||
			(_xgetbv(_XCR_XFEATURE_ENABLED_MASK) & c_savedRegisters) != c_savedRegisters)
		{
			return false;
		}
		__cpuidex(registers, c_avx2Function, 0);
		return (registers[1] & c_avx2) != 0;
	}

	// The only place exceptions are caught: show the error and exit with a nonzero code.
	// Not inlined, so that RunGame contains no AVX instruction that would run before its check.
	__declspec(noinline) int RunApp(HINSTANCE instance, int showCommand, const Game& game)
	{
		try
		{
			if (HasFlag(c_consoleOption) || c_consoleWithoutOption)
			{
				OpenLogConsole();
				if (!SetConsoleCtrlHandler(OnConsoleControl, TRUE))
				{
					ThrowLastError();
				}
			}
			// The window thread loads every asset.
			const ComInitialization com;
			for (const Plugin& plugin : game.plugins)
			{
				if (plugin.registerGlobals != nullptr)
				{
					plugin.registerGlobals();
				}
			}
			App app(instance, showCommand, game);
			return app.Run();
		}
		catch (const std::exception& exception)
		{
			LogLine(std::format("Error: {}", exception.what()));
			MessageBoxW(nullptr, Utf8ToWide(exception.what()).c_str(), game.windowTitle, MB_OK | MB_ICONERROR);
			return EXIT_FAILURE;
		}
	}
}

int CustomEngine::RunGame(HINSTANCE instance, int showCommand, const Game& game)
{
	// All code is compiled for AVX2, even std::wstring and exceptions, so this uses neither.
	if (!SupportsAvx2AndFma())
	{
		// Only the debugger output: the console opens after this check, in code compiled for AVX2.
		OutputDebugStringW(L"Error: This program needs a CPU with AVX2 and FMA, and an operating system that supports them.\n");
		MessageBoxW(nullptr, L"This program needs a CPU with AVX2 and FMA, and an operating system that supports them.", game.windowTitle,
			MB_OK | MB_ICONERROR);
		return EXIT_FAILURE;
	}
	return RunApp(instance, showCommand, game);
}

App::App(HINSTANCE instance, int showCommand, const Game& game)
{
	// Before the window, so that a wrong command line or game ends the app before anything shows.
	Scene::CheckSlotName(WideToUtf8(game.windowTitle), "game folder");
	CheckLightLimits(game.lightLimits);
	const auto& graphics = Choose(c_graphicsOption, c_graphicsModules, "graphics module");
	const auto& sampleCount = Choose(c_msaaOption, c_sampleCounts, "sample count");
	const auto& vsync = Choose(c_vsyncOption, c_vsyncChoices, "vsync setting");
	const auto& physics = Choose(c_physicsOption, c_physicsModules, "physics module");
	const auto& broadPhase = Choose(c_broadPhaseOption, c_broadPhases, "broad phase");
	const auto& audio = Choose(c_audioOption, c_audioModules, "audio module");
	m_saveCheck = FindSaveCheck();
	if (HasFlag(c_frameTimesOption) && !m_saveCheck)
	{
		m_frameTimes.emplace();
		m_frameTimesFile.open(GetExecutableDirectory() / c_frameTimesFile, std::ios::binary | std::ios::trunc);
		WriteFrameTimes("frames,average frame ms,max frame ms,average gpu ms");
		m_phaseTimesFile.open(GetExecutableDirectory() / c_phaseTimesFile, std::ios::binary | std::ios::trunc);
		WritePhaseTimes("second,phase,owner,average ms,max ms\n");
		m_world.SetPhaseTimes(&m_phaseTimes.emplace());
	}
	Log("Graphics module {} with sample count {} and vsync {}, physics module {} with broad phase {}, audio module {}",
		WideToUtf8(graphics.name), WideToUtf8(sampleCount.name), WideToUtf8(vsync.name), WideToUtf8(physics.name),
		WideToUtf8(broadPhase.name), WideToUtf8(audio.name));
	const std::filesystem::path assetRoot = GetExecutableDirectory() / "Assets";
	Log("Asset root {}", WideToUtf8(assetRoot.native()));
	Input::ActionMap actions;
	if (game.inputActions != nullptr)
	{
		actions = Input::LoadActionMap(Animation::ReadJsonFile(Scene::AssetFilePath(assetRoot, game.inputActions), "input action"),
			std::format("Input action file {}", game.inputActions));
	}
	// Before the scene, which can copy game objects from prefabs.
	m_world.AddModule(Scene::CreatePrefabModule(assetRoot));
	game.createScene(m_world, assetRoot);

	WNDCLASSEXW windowClass = {};
	windowClass.cbSize = sizeof(windowClass);
	windowClass.lpfnWndProc = WindowProc;
	windowClass.hInstance = instance;
	windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	windowClass.lpszClassName = c_windowClassName;
	if (windowClass.hCursor == nullptr)
	{
		ThrowLastError();
	}
	if (RegisterClassExW(&windowClass) == 0)
	{
		ThrowLastError();
	}

	m_window.reset(CreateWindowExW(0, c_windowClassName, game.windowTitle, WS_OVERLAPPEDWINDOW,
		CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, instance, this));
	if (!m_window)
	{
		ThrowLastError();
	}
	g_consoleCloseWindow = m_window.get();
	if (g_consoleCloseRequested && !PostMessageW(m_window.get(), WM_CLOSE, 0, 0))
	{
		ThrowLastError();
	}

	m_world.AddModule(m_saveCheck ? CreateNullInputModule(std::move(actions)) : CreateWin32InputModule(m_window.get(), std::move(actions)));
	// Before the physics module, so that what a click moves takes part in the steps of the same frame.
	m_world.AddModule(UI::CreateUIModule(m_world));
	std::vector<CreateWorldPassFunction> worldPasses;
	for (const Plugin& plugin : game.plugins)
	{
		if (plugin.createWorldPass != nullptr)
		{
			worldPasses.push_back(plugin.createWorldPass);
		}
	}
	m_world.AddModule(graphics.value(m_window.get(), sampleCount.value, assetRoot, worldPasses));
	m_world.GetModule<GraphicsModule>().SetLightLimits(game.lightLimits);
	m_world.GetModule<GraphicsModule>().SetVsync(vsync.value);
	// Also before the physics module, so that what the modules of the plugins move takes part in the steps of the same frame.
	for (const Plugin& plugin : game.plugins)
	{
		if (plugin.createModule != nullptr)
		{
			m_world.AddModule(plugin.createModule(m_world, assetRoot));
		}
	}
	std::unique_ptr<Physics::PhysicsModule> physicsModule = physics.value(broadPhase.value, assetRoot);
	physicsModule->SetStepsTimed(!m_saveCheck);
	m_world.AddModule(std::move(physicsModule));
	m_world.AddModule(audio.value(assetRoot));
	// Last, so that its EndUpdate sees what the EndUpdate of every other module changed before the graphics module draws.
	m_world.AddModule(Spatial::CreateSpatialModule(m_world, assetRoot));
	// After every module, whose EndFrame comes before the save or load that its own EndFrame does. Not in snapshots: it keeps no
	// state of the world.
	const std::filesystem::path saveFolder = GetSaveFolder(game.windowTitle);
	Log("Save folder {}", WideToUtf8(saveFolder.native()));
	m_world.AddModule(Scene::CreateSaveModule(saveFolder));

	ShowWindow(m_window.get(), showCommand);
	RECT clientRect = {};
	if (!GetClientRect(m_window.get(), &clientRect))
	{
		ThrowLastError();
	}
	Log("Window client area {} x {} pixels", clientRect.right, clientRect.bottom);
}

void App::WindowDeleter::operator()(HWND window) const noexcept
{
	g_consoleCloseWindow = nullptr;
	// Detach App first so messages sent during destruction never reach a partly destroyed App.
	SetWindowLongPtrW(window, GWLP_USERDATA, 0);
	DestroyWindow(window);
}

int App::Run()
{
	for (;;)
	{
		// While minimized nothing is rendered, so sleep until the next message arrives.
		if (m_minimized && !WaitMessage())
		{
			ThrowLastError();
		}

		MSG message = {};
		bool quit = false;
		while (!quit && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
		{
			quit = (message.message == WM_QUIT);
			if (!quit)
			{
				TranslateMessage(&message);
				DispatchMessageW(&message);
			}
		}

		if (m_windowProcException)
		{
			std::rethrow_exception(m_windowProcException);
		}

		if (quit)
		{
			Shutdown();
			if (m_saveCheck)
			{
				LogLine("Save check: the window closed before the check was over");
				return EXIT_FAILURE;
			}
			return static_cast<int>(message.wParam);
		}

		if (m_minimized)
		{
			m_lastUpdate.reset();
			continue;
		}
		if (m_saveCheck)
		{
			m_world.Update(c_saveCheckFrameSeconds);
			if (m_saveCheck->FinishFrame(m_world))
			{
				const std::optional<std::string>& difference = m_saveCheck->GetDifference();
				LogLine("Save check: " + (difference ? "the load differs from the save at " + *difference : "the load went on as the save did"));
				Shutdown();
				return difference ? EXIT_FAILURE : EXIT_SUCCESS;
			}
		}
		else
		{
			if (m_frameTimes)
			{
				MeasureFrame();
			}
			// The world asks for the time after its modules began the frame, so the timer only measures it.
			m_world.Update([this]
			{
				m_timer.Tick([] {});
				return static_cast<float>(m_timer.GetElapsedSeconds());
			});
		}
	}
}

void App::MeasureFrame()
{
	// Not m_timer, which limits the time of a frame.
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	const std::optional<std::chrono::steady_clock::time_point> last = std::exchange(m_lastUpdate, now);
	if (!last)
	{
		// The last frame before the window was minimized has no frame time either.
		m_phaseTimes->DiscardFrame();
		return;
	}
	m_phaseTimes->EndFrame();
	const std::optional<FrameTimes::Interval> interval = m_frameTimes->Add(std::chrono::duration<double>(now - *last).count(),
		m_world.GetModule<GraphicsModule>().GetGpuFrameSeconds());
	if (interval)
	{
		constexpr double c_millisecondsPerSecond = 1000.0;
		const double average = interval->averageSeconds * c_millisecondsPerSecond;
		const double max = interval->maxSeconds * c_millisecondsPerSecond;
		const double gpu = interval->averageGpuSeconds * c_millisecondsPerSecond;
		Log("Frame times: {} frames, average {:.3f} ms, max {:.3f} ms, average GPU {:.3f} ms", interval->frames, average, max, gpu);
		WriteFrameTimes(std::format("{},{:.3f},{:.3f},{:.3f}", interval->frames, average, max, gpu));

		m_intervalCount++;
		std::string lines;
		for (const Common::PhaseTimes::Phase& phase : m_phaseTimes->Take())
		{
			const double phaseAverage = phase.averageSeconds * c_millisecondsPerSecond;
			const double phaseMax = phase.maxSeconds * c_millisecondsPerSecond;
			if (phaseAverage >= c_minPhaseMilliseconds || phaseMax >= c_minPhaseMilliseconds)
			{
				// The name of a type is like "class Scene::Camera". An empty owner has neither character and stays empty.
				const std::string_view owner = phase.owner.substr(phase.owner.find_last_of(": ") + 1);
				lines += std::format("{},{},{},{:.3f},{:.3f}\n", m_intervalCount, phase.name, owner, phaseAverage, phaseMax);
			}
		}
		WritePhaseTimes(lines);
	}
}

void App::WriteFrameTimes(const std::string& line)
{
	m_frameTimesFile << line << '\n' << std::flush;
	if (!m_frameTimesFile)
	{
		throw std::runtime_error("Failed to write the frame time file.");
	}
}

void App::WritePhaseTimes(const std::string& lines)
{
	m_phaseTimesFile << lines << std::flush;
	if (!m_phaseTimesFile)
	{
		throw std::runtime_error("Failed to write the frame phase file.");
	}
}

LRESULT CALLBACK App::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (message == WM_NCCREATE)
	{
		const auto createStruct = reinterpret_cast<const CREATESTRUCTW*>(lParam);
		SetLastError(ERROR_SUCCESS);
		if (SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(createStruct->lpCreateParams)) == 0 &&
			GetLastError() != ERROR_SUCCESS)
		{
			return FALSE;	// CreateWindowExW then fails and the constructor throws.
		}
	}

	const auto app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
	if (app == nullptr)
	{
		return DefWindowProcW(window, message, wParam, lParam);
	}

	// A window procedure is a user-mode callback that C++ exceptions must not unwind through.
	try
	{
		return app->HandleMessage(window, message, wParam, lParam);
	}
	catch (...)
	{
		if (!app->m_windowProcException)
		{
			app->m_windowProcException = std::current_exception();
		}
		return 0;
	}
}

LRESULT App::HandleMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	for (const std::unique_ptr<Scene::Module>& module : m_world.GetModules())
	{
		if (AppModule* const appModule = dynamic_cast<AppModule*>(module.get()))
		{
			appModule->HandleWindowMessage(window, message, wParam, lParam);
		}
	}

	switch (message)
	{
	case WM_SIZE:
		m_minimized = (wParam == SIZE_MINIMIZED);
		return 0;

	case WM_DPICHANGED:
	{
		// Per-Monitor V2: move to the rectangle suggested for the new DPI; WM_SIZE follows if the size changes.
		const auto suggested = reinterpret_cast<const RECT*>(lParam);
		if (!SetWindowPos(window, nullptr, suggested->left, suggested->top,
			suggested->right - suggested->left, suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE))
		{
			ThrowLastError();
		}
		return 0;
	}

	case WM_CLOSE:
		// Shutdown waits for the GPU before anything is released; the window is destroyed with App.
		PostQuitMessage(0);
		return 0;
	}

	return DefWindowProcW(window, message, wParam, lParam);
}

// In the reverse order of AddModule, like the destruction of the modules.
void App::Shutdown()
{
	const std::span<const std::unique_ptr<Scene::Module>> modules = m_world.GetModules();
	for (auto module = modules.rbegin(); module != modules.rend(); ++module)
	{
		if (AppModule* const appModule = dynamic_cast<AppModule*>(module->get()))
		{
			appModule->Shutdown();
		}
	}
}
