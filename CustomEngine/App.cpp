#include "pch.h"
#include "App.h"

#include "AI\AIModule.h"
#include "AI\NavigationLeaves.h"
#include "Animation\AnimationModule.h"
#include "Audio\AudioListener.h"
#include "Audio\AudioModule.h"
#include "Common\Win32Helper.h"
#include "Content\AIDemo.h"
#include "Content\AnimationDemo.h"
#include "Content\AudioDemo.h"
#include "Content\FreeCameraController.h"
#include "Content\MeshDemo.h"
#include "Content\ParticleDemo.h"
#include "Content\PhysicsDemo.h"
#include "Content\Rotator.h"
#include "Content\SpriteDemo.h"
#include "Content\UIDemo.h"
#include "Modules\AppModule.h"
#include "Network\NetworkModule.h"
#include "Particles\ParticleModule.h"
#include "Physics\Collider.h"
#include "Physics\PhysicsModule.h"
#include "Scene\CameraComponent.h"
#include "Scene\MeshRenderer.h"
#include "Scene\PrefabModule.h"
#include "Sprites\SpriteTrack.h"
#include "UI\UIModule.h"

#include <shellapi.h>

#include <optional>
#include <string_view>

using namespace CustomEngine;

namespace
{
	constexpr wchar_t c_windowClassName[] = L"CustomEngineWindow";
	constexpr wchar_t c_windowTitle[] = L"CustomEngine";

	// The camera starts above the cube and looks down at it.
	constexpr Math::Vector3 c_cameraPosition = { 0.0f, 0.7f, 1.5f };
	constexpr Math::Vector3 c_cameraTarget = { 0.0f, -0.1f, 0.0f };

	// The corners of the turning cube of 1 m reach this far from its axis, so a sphere of this radius holds them as they turn.
	constexpr float c_cubeReach = 0.71f;

	// A camera that the input moves, looking down at a rotating cube, the physics demo around the cube, the animation demo above
	// it, the sprite demo around and over everything, the fox of the mesh demo moving by the AI demo, music, and a campfire.
	void CreateScene(Scene::World& world, const std::filesystem::path& assetRoot)
	{
		Scene::Level& level = world.AddLevel();

		Scene::GameObject* const camera = level.CreateGameObject("Camera");
		camera->transform.position = c_cameraPosition;
		camera->transform.rotation = Scene::CameraRotation(Scene::LookAtAngles(c_cameraPosition, c_cameraTarget));
		camera->AddComponent<Scene::CameraComponent>();
		camera->AddComponent<FreeCameraController>();
		camera->AddComponent<Audio::AudioListener>();

		Scene::GameObject* const cube = level.CreateGameObject("Cube");
		cube->AddComponent<Scene::MeshRenderer>();
		cube->AddComponent<Rotator>();
		cube->AddComponent<Physics::SphereCollider>()->radius = c_cubeReach;

		CreatePhysicsDemo(level);
		CreateAnimationDemo(level);
		CreateSpriteDemo(level);
		CreateAIDemo(level, *camera, CreateMeshDemo(level));
		CreateAudioDemo(level);
		CreateUIDemo(level);
		CreateParticleDemo(world, assetRoot);
	}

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
	};

	// The choice that `option` names on the command line, or the first without the option. Throws for a name it does not know,
	// instead of running another choice. `kind` names a choice in the messages.
	template <typename T, size_t choiceCount>
	T Choose(std::wstring_view option, const Choice<T> (&choices)[choiceCount], std::string_view kind)
	{
		int count = 0;
		const std::unique_ptr<LPWSTR[], LocalFreeDeleter> arguments(CommandLineToArgvW(GetCommandLineW(), &count));
		if (!arguments)
		{
			ThrowLastError();
		}

		// The first argument is the program.
		std::optional<std::wstring_view> name;
		for (int i = 1; i < count; i++)
		{
			const std::wstring_view argument = arguments[i];
			if (argument.starts_with(option))
			{
				if (name)
				{
					throw std::runtime_error(std::format("The command line has {} more than once.", WideToUtf8(option)));
				}
				name = argument.substr(option.size());
			}
		}
		if (!name)
		{
			return choices[0].value;
		}

		std::string known;
		for (const Choice<T>& choice : choices)
		{
			if (choice.name == *name)
			{
				return choice.value;
			}
			known += (known.empty() ? "" : ", ") + WideToUtf8(choice.name);
		}
		throw std::runtime_error(std::format("There is no {} \"{}\" for {}. The {}s are {}.", kind, WideToUtf8(*name),
			WideToUtf8(option), kind, known));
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
	// Not inlined, so that wWinMain contains no AVX instruction that would run before its check.
	__declspec(noinline) int RunApp(HINSTANCE instance, int showCommand)
	{
		try
		{
			// The window thread loads every asset.
			const ComInitialization com;
			Animation::RegisterTrackKind(std::string(Sprites::SpriteTrack::c_kind), &Sprites::SpriteTrack::Read);
			App app(instance, showCommand);
			return app.Run();
		}
		catch (const std::exception& exception)
		{
			MessageBoxW(nullptr, Utf8ToWide(exception.what()).c_str(), c_windowTitle, MB_OK | MB_ICONERROR);
			return EXIT_FAILURE;
		}
	}
}

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int showCommand)
{
	// All code is compiled for AVX2, even std::wstring and exceptions, so this uses neither.
	if (!SupportsAvx2AndFma())
	{
		MessageBoxW(nullptr, L"This program needs a CPU with AVX2 and FMA, and an operating system that supports them.", c_windowTitle,
			MB_OK | MB_ICONERROR);
		return EXIT_FAILURE;
	}
	return RunApp(instance, showCommand);
}

App::App(HINSTANCE instance, int showCommand)
{
	// Before the window, so that a wrong command line ends the app before anything shows.
	const CreateModuleFunction createGraphicsModule = Choose(c_graphicsOption, c_graphicsModules, "graphics module");
	const Physics::CreatePhysicsFunction createPhysicsModule = Choose(c_physicsOption, c_physicsModules, "physics module");
	const Physics::BroadPhaseKind broadPhase = Choose(c_broadPhaseOption, c_broadPhases, "broad phase");
	const Audio::CreateAudioFunction createAudioModule = Choose(c_audioOption, c_audioModules, "audio module");
	const std::filesystem::path assetRoot = GetExecutableDirectory() / "Assets";
	// Before the scene, whose physics demo copies the falling boxes from prefabs.
	m_world.AddModule(Scene::CreatePrefabModule(assetRoot));
	CreateScene(m_world, assetRoot);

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

	m_window.reset(CreateWindowExW(0, c_windowClassName, c_windowTitle, WS_OVERLAPPEDWINDOW,
		CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, instance, this));
	if (!m_window)
	{
		ThrowLastError();
	}

	m_world.AddModule(CreateWin32InputModule(m_window.get()));
	// Before the physics module, so that what a click moves takes part in the steps of the same frame.
	m_world.AddModule(UI::CreateUIModule(m_world));
	m_world.AddModule(createGraphicsModule(m_window.get(), assetRoot));
	// Also before the physics module, so that the agents that it moves take part in the steps of the same frame.
	AI::GameObjectLeafTypes leafTypes;
	AI::RegisterNavigationLeaves(leafTypes);
	m_world.AddModule(AI::CreateAIModule(m_world, assetRoot, c_foxNavMeshSettings, std::move(leafTypes)));
	m_world.AddModule(createPhysicsModule(broadPhase));
	m_world.AddModule(Animation::CreateKeyframeAnimationModule(assetRoot));
	m_world.AddModule(Particles::CreateParticleModule(assetRoot));
	m_world.AddModule(createAudioModule(assetRoot));
	m_world.AddModule(Network::CreateNullNetworkModule());

	ShowWindow(m_window.get(), showCommand);
}

void App::WindowDeleter::operator()(HWND window) const noexcept
{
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
			return static_cast<int>(message.wParam);
		}

		if (!m_minimized)
		{
			// The world asks for the time after its modules began the frame, so the timer only measures it.
			m_world.Update([this]
			{
				m_timer.Tick([] {});
				return static_cast<float>(m_timer.GetElapsedSeconds());
			});
		}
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
