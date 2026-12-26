// Run the game's mode parser and WW3D device creation with real compatibility
// surfaces. A null window keeps this test independent of a GPU and display server.
#include "PreRTS.h"
#include "Common/CommandLine.h"
#include "Common/GameMemory.h"
#include "Common/GlobalData.h"
#include "Common/Monitors.h"
#include "Platform/RendererName.h"
#include "Platform/GraphicsAdapters.h"
#include "PosixDevice9.h"
#include "dx8wrapper.h"
#include "fullscreenfit.h"
#include "ww3d.h"
#include "wwmath.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

struct StartupWrapper : DX8Wrapper
{
	using DX8Wrapper::D3DInterface;
	using DX8Wrapper::Release_Device;
};

static void checkPlacement()
{
	WindowModeRequest request;
	CHECK(request.resolve(WINDOW_MODE_WINDOWED) == 2);
	CHECK(request.resolve(WINDOW_MODE_FULLSCREEN) == 0);
	CHECK(request.resolve(WINDOW_MODE_BORDERLESS) == 1);
	request.read("-win");
	CHECK(request.resolve(WINDOW_MODE_BORDERLESS) == WINDOW_MODE_WINDOWED);
	request.read("-FullScreen");
	CHECK(request.resolve(WINDOW_MODE_WINDOWED) == WINDOW_MODE_FULLSCREEN);
	request.read("-borderless");
	CHECK(request.resolve(WINDOW_MODE_WINDOWED) == WINDOW_MODE_BORDERLESS);
	request.read("-headless");
	request.read("-fullscreen");
	CHECK(request.headless && request.resolve(WINDOW_MODE_FULLSCREEN) == WINDOW_MODE_WINDOWED);
#if defined(_WIN32)
	CHECK(DEFAULT_WINDOW_MODE == WINDOW_MODE_WINDOWED);
#else
	CHECK(DEFAULT_WINDOW_MODE == WINDOW_MODE_FULLSCREEN);
#endif

	// Synthetic work areas include a taskbar on the left, a display above
	// the primary, and two different DPI-scaled frame sizes.
	const MonitorRect primary = { 48, 0, 1920, 1080 };
	const auto preferred = initialWindowSize(primary, 16, 39);
	CHECK(preferred.width == 1280 && preferred.height == 720);
	const MonitorRect secondary = { -1366, -768, 0, -40 };
	const auto small = initialWindowSize(secondary, 24, 58);
	CHECK(small.height == 670 && small.width == 1191);
	const auto outer = centeredWindow(secondary, small.width + 24, small.height + 58);
	CHECK(outer.top == secondary.top && outer.bottom == secondary.bottom);
	CHECK(outer.left == -1291 && outer.right == -76);
	const auto narrow = initialWindowSize({0, 0, 1024, 728}, 16, 39);
	CHECK(narrow.width == 1008 && narrow.height == 600);
	const auto tiny = initialWindowSize({0, 0, 800, 560}, 16, 39);
	CHECK(tiny.width == 784 && tiny.height == 521);
	const auto missing = initialWindowSize({}, 0, 0);
	CHECK(missing.width == 800 && missing.height == 600);

	const auto aspect = Fullscreen_Fit(3440, 1440, 1920, 1080, true);
	CHECK(aspect.x == 440 && aspect.y == 0 && aspect.width == 2560 && aspect.height == 1440);
	const auto stretch = Fullscreen_Fit(3440, 1440, 1920, 1080, false);
	CHECK(stretch.x == 0 && stretch.width == 3440 && stretch.height == 1440);
}

static void checkModes()
{
	const int sizes[][2] = {
		{800, 600}, {1280, 720}, {1360, 768}, {1366, 768}, {1536, 864}, {1920, 1080},
		{1920, 1200}, {2560, 1440}, {2560, 1600}, {3440, 1440}, {3840, 2160}, {5120, 1440}
	};
	char modes[][16] = { "-fullscreen", "-borderless", "-win" };
	char xres[] = "-xres", yres[] = "-yres";
	for (const auto &size : sizes)
	{
		char width[16], height[16];
		std::snprintf(width, sizeof(width), "%d", size[0]);
		std::snprintf(height, sizeof(height), "%d", size[1]);
		for (int mode = 0; mode < WINDOW_MODE_COUNT; ++mode)
		{
			char *args[] = { nullptr, modes[mode], xres, width, yres, height };
			parseCommandLine(6, args);
			CHECK(TheGlobalData->m_windowMode == mode);
			const bool windowed = mode != WINDOW_MODE_FULLSCREEN;
			CHECK(TheGlobalData->m_windowed == windowed);
			DX8Wrapper::Clear_Device_Failures();
			DX8Wrapper::Set_Requested_VSync(mode == WINDOW_MODE_BORDERLESS);
			const bool ok = WW3D::Set_Render_Device(0, TheGlobalData->m_xResolution, TheGlobalData->m_yResolution,
				32, TheGlobalData->m_windowed, false) == WW3D_ERROR_OK;
			std::printf("%sx%s %s %s\n", width, height, modes[mode], ok ? "OK" : DX8Wrapper::Get_Device_Failures());
			CHECK(ok);
			auto *device = static_cast<PosixDevice9 *>(DX8Wrapper::_Get_D3D_Device());
			CHECK(device != nullptr);
			if (!device) continue;
			const auto &params = device->Get_Present_Parameters();
			CHECK(params.BackBufferWidth == unsigned(size[0]) && params.BackBufferHeight == unsigned(size[1]));
			CHECK(params.Windowed == windowed && params.BackBufferCount == (windowed ? 1u : 2u));
			CHECK(params.PresentationInterval == (mode == WINDOW_MODE_BORDERLESS ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE));
			CHECK(params.BackBufferFormat == D3DFMT_A8R8G8B8);
			CHECK(params.EnableAutoDepthStencil && params.AutoDepthStencilFormat == D3DFMT_D24S8);
			CHECK(params.MultiSampleType == D3DMULTISAMPLE_NONE && params.SwapEffect == D3DSWAPEFFECT_DISCARD);
			IDirect3DSurface9 *depth = nullptr;
			CHECK(device->GetDepthStencilSurface(&depth) == D3D_OK);
			if (depth)
			{
				D3DSURFACE_DESC desc = {};
				CHECK(depth->GetDesc(&desc) == D3D_OK && desc.Format == params.AutoDepthStencilFormat);
				depth->Release();
			}
			StartupWrapper::Release_Device();
		}
	}
}

// Restrict matches to D16, then reject every depth format. Any device
// creation still goes through the real compatibility adapter.
struct RestrictedDepthAdapter : PosixDirect3D9
{
	bool allowD16 = true;
	int creations = 0;
	RenderResult CheckDepthStencilMatch(unsigned adapter, D3DDEVTYPE type, D3DFORMAT display,
		D3DFORMAT target, D3DFORMAT depth) override
	{
		if (!allowD16 || depth != D3DFMT_D16) return D3DERR_NOTAVAILABLE;
		return PosixDirect3D9::CheckDepthStencilMatch(adapter, type, display, target, depth);
	}
	RenderResult CreateDevice(unsigned adapter, D3DDEVTYPE type, RenderWindow window, RenderUInt32 flags,
		D3DPRESENT_PARAMETERS *params, IDirect3DDevice9 **device) override
	{
		++creations;
		CHECK(allowD16 && params->AutoDepthStencilFormat == D3DFMT_D16);
		return PosixDirect3D9::CreateDevice(adapter, type, window, flags, params, device);
	}
};

// Deliberately fail *after* creating a GPU frame. A new device must be
// able to claim the same window immediately, without reinitializing SDL.
static int checkWindowRecovery()
{
	if (!SDL_Init(SDL_INIT_VIDEO))
	{
		std::printf("SDL video unavailable: %s\n", SDL_GetError());
		return 77;
	}
	std::printf("Window recovery using SDL video driver: %s\n", SDL_GetCurrentVideoDriver());
	SDL_Window *window = SDL_CreateWindow("Renderer startup test", 800, 600, SDL_WINDOW_HIDDEN);
	if (!window)
	{
		std::printf("SDL window unavailable: %s\n", SDL_GetError());
		SDL_Quit();
		return 77;
	}
#if defined(_WIN32)
	auto handle = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
		SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
#else
	auto handle = reinterpret_cast<RenderWindow>(window);
#endif
	CHECK(handle != nullptr);
	IDirect3D9 *adapter = Direct3DCreate9(D3D_SDK_VERSION);
	D3DPRESENT_PARAMETERS params = {};
	params.hDeviceWindow = handle;
	params.BackBufferWidth = 800;
	params.BackBufferHeight = 600;
	params.BackBufferCount = 2;
	params.BackBufferFormat = D3DFMT_A8R8G8B8;
	params.EnableAutoDepthStencil = true;
	params.AutoDepthStencilFormat = D3DFMT_D32;
	IDirect3DDevice9 *device = nullptr;
	const auto result = adapter->CreateDevice(0, D3DDEVTYPE_HAL, handle, 0, &params, &device);
	const bool unavailable = result == D3DERR_NOTAVAILABLE && Renderer_Startup_Error().DriverFailed;
	if (!unavailable)
	{
		CHECK(result == D3DERR_INVALIDCALL && !device && Renderer_Startup_Error().Message.empty());
		if (device) { device->Release(); device = nullptr; }
		params.Windowed = true;
		params.BackBufferCount = 1;
		params.AutoDepthStencilFormat = D3DFMT_D24S8;
		CHECK(adapter->CreateDevice(0, D3DDEVTYPE_HAL, handle, 0, &params, &device) == D3D_OK);
		CHECK(device && static_cast<PosixDevice9 *>(device)->Get_Gpu());

		// Exercise the real window on each eligible adapter, including GPUs that
		// automatic ranking would skip. Every creation refreshes the list.
		auto &selection = GraphicsAdapters::current();
		const auto devices = selection.devices;
		const auto automatic = selection.activeId;
		if (!devices.empty()) {
			for (const auto &gpu : devices) {
				if (device) { device->Release(); device = nullptr; }
				selection.preferred = gpu.id;
				CHECK(adapter->CreateDevice(0, D3DDEVTYPE_HAL, handle, 0, &params, &device) == D3D_OK);
				CHECK(device && selection.activeId == gpu.id && selection.preferred == gpu.id);
				std::printf("GPU selection: %s (%s)\n", selection.activeName.c_str(), selection.activeId.c_str());
			}
			if (device) { device->Release(); device = nullptr; }
			selection.preferred = "missing-adapter";
			CHECK(adapter->CreateDevice(0, D3DDEVTYPE_HAL, handle, 0, &params, &device) == D3D_OK);
			CHECK(device && selection.activeId == automatic && selection.preferred.empty());
		}
	}
	if (device) device->Release();
	adapter->Release();
	SDL_DestroyWindow(window);
	SDL_Quit();
	return failures ? 1 : unavailable ? 77 : 0;
}

int main(int argc, char **argv)
{
	if (argc > 1 && !std::strcmp(argv[1], "--gpu")) return checkWindowRecovery();
	checkPlacement();
	initMemoryManager();
	WWMath::Init();
	if (!DX8Wrapper::Init(nullptr)) return 1;
	TheWritableGlobalData = NEW GlobalData;
	CHECK(TheGlobalData->m_windowMode == DEFAULT_WINDOW_MODE);
	CHECK(TheGlobalData->m_windowed == (DEFAULT_WINDOW_MODE != WINDOW_MODE_FULLSCREEN));
	checkModes();
	IDirect3D9 *adapter = DX8Wrapper::_Get_D3D();
	CHECK(adapter->CheckDeviceFormat(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, D3DUSAGE_DEPTHSTENCIL,
		D3DRTYPE_SURFACE, D3DFMT_D32) == D3DERR_NOTAVAILABLE);
	RestrictedDepthAdapter restricted;
	StartupWrapper::D3DInterface = &restricted;
	CHECK(WW3D::Set_Render_Device(0, 1536, 864, 32, false) == WW3D_ERROR_OK);
	CHECK(restricted.creations == 1);
	if (DX8Wrapper::_Get_D3D_Device()) StartupWrapper::Release_Device();
	restricted.allowD16 = false;
	restricted.creations = 0;
	for (int windowed = 0; windowed <= 1; ++windowed)
	{
		CHECK(WW3D::Set_Render_Device(0, 1280, 720, 32, windowed) != WW3D_ERROR_OK);
		CHECK(!DX8Wrapper::_Get_D3D_Device() && restricted.creations == 0);
	}
	StartupWrapper::D3DInterface = adapter;
	delete TheWritableGlobalData;
	TheWritableGlobalData = nullptr;
	DX8Wrapper::Shutdown();
	WWMath::Shutdown();
	return failures ? 1 : 0;
}
