/*
**	Copyright 2026 İlyas Akın
**	Additional terms under GNU GPL section 7 apply: see LICENSE.md.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// The device's fixed-function draws on this machine's GPU (A3c), through D3D9 calls only, read back
// from the back buffer:
//   - a pre-transformed quad whose edges sit a quarter pixel past an integer lands on the columns D3D9
//     covers (the half-pixel viewport), and its clockwise triangles are front-facing (D3D9's CULL_CCW);
//   - a transformed, unlit quad through the generated vertex program;
//   - textures: A8R8G8B8 as it is (four texels to four quadrants, point sampled), DXT1 as BC1,
//     X8R8G8B8 expanded with alpha 1, and an unbound slot sampling white;
//   - a fan (DrawPrimitiveUP and indexed), static and dynamic buffers, and a static buffer written
//     again after a draw used it, which must flush so both draws show what D3D9 would have shown;
//   - indexed draws from a dynamic buffer whose indices start past its first vertex (MinVertex), with
//     and without a base vertex, byte for byte the picture the same draws make from a static buffer;
//   - a clear between draws, and the depth test ordering two quads whatever order they are drawn in;
//   - partial clears as clear draws: one cut to a smaller viewport, a list of rectangles, and a depth-only
//     rectangle that a following depth-tested draw sees (and whose own state does not leak into it);
//   - a texture's GPU copy goes when the texture does (posixResourceDestroyed);
//   - a cube texture is refused, counted, and draws nothing.
//
// WHAT THIS DOES NOT PROVE: that the shading matches D3D9's beyond these solid colours.  That is the
// reference comparison's (A3b).

#include "PosixDevice9.h"
#include "SdlGpuFrame.h"
#include "SdlProgramCache.h"
#include "SdlSceneContext.h"
#include "SdlResourceMirror.h"
#include "PosixImage.h"
#include "../GameEngineDevice/Include/W3DDevice/GameClient/ProjectedShadowGpu.h"
#include "Platform/SunShadow.h"
#include "Platform/SunSmoke.h"
#include "Platform/RenderLighting.h"
#include "Platform/RendererCapabilities.h"
#include "Platform/RenderEffects.h"
#include "Platform/ShaderCache.h"
#include "../Libraries/Source/WWVegas/WW3D2/ffshader.h"
#include "../Libraries/Source/WWVegas/WW3D2/ffvertex.h"
#include "Platform/EngineShaderName.h"
#include "Platform/ModernWaterBuild.h"
#include "Platform/WaterPerformanceSettings.h"
#include "GameClient/TreeWaterSway.h"

#include "test_environment.h"
#include <SDL3/SDL.h>

#include <stdio.h>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string.h>
#include <vector>

static int failures = 0;

#define CHECK(condition) \
	do { if (!(condition)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); } } while (0)

static const unsigned TARGET_SIZE = 32;

struct ScreenVertex
{
	float x, y, z, rhw;
	uint32_t colour;
	float u, v;
};
static const RenderUInt32 SCREEN_FVF = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

// Two clockwise triangles (D3D9's front face under CULL_CCW), as a list.
static void quad(ScreenVertex *out, float left, float top, float right, float bottom, float z, uint32_t colour)
{
	const ScreenVertex corners[4] = {
		{ left, top, z, 1.0f, colour, 0.0f, 0.0f }, { right, top, z, 1.0f, colour, 1.0f, 0.0f },
		{ left, bottom, z, 1.0f, colour, 0.0f, 1.0f }, { right, bottom, z, 1.0f, colour, 1.0f, 1.0f } };
	out[0] = corners[0]; out[1] = corners[1]; out[2] = corners[2];
	out[3] = corners[1]; out[4] = corners[3]; out[5] = corners[2];
}

static std::vector<uint8_t> pixels;

static void read_back(PosixDevice9 *device)
{
	SdlGpuFrame *gpu = device->Get_Gpu();
	CHECK(gpu->Read_Back(gpu->Back_Buffer(), TARGET_SIZE, TARGET_SIZE, pixels));
}

// The pixel as D3DCOLOR (A8R8G8B8).
static uint32_t at(unsigned x, unsigned y)
{
	const uint8_t *p = &pixels[(y * TARGET_SIZE + x) * 4];
	return ((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | p[0];
}

static bool near_colour(uint32_t a, uint32_t b)
{
	for (int shift = 0; shift < 32; shift += 8) {
		const int d = (int)((a >> shift) & 0xFF) - (int)((b >> shift) & 0xFF);
		if (d > 2 || d < -2) return false;
	}
	return true;
}

#define CHECK_PIXEL(x, y, expected) \
	do { const uint32_t got_ = at(x, y); if (!near_colour(got_ | 0xFF000000u, (expected) | 0xFF000000u)) { ++failures; \
		printf("FAIL %s:%d: pixel (%u, %u) is %08x, expected %08x\n", __FILE__, __LINE__, (unsigned)(x), (unsigned)(y), got_, (unsigned)(expected)); } } while (0)

static const uint32_t BLUE = 0xFF0000FF, RED = 0xFFFF0000, GREEN = 0xFF00FF00, WHITE = 0xFFFFFFFF, YELLOW = 0xFFFFFF00;

static void begin(PosixDevice9 *device, uint32_t colour)
{
	device->Clear(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, colour, 1.0f, 0);
	device->SetFVF(SCREEN_FVF);
	device->SetTexture(0, NULL);
	device->SetRenderState(D3DRS_LIGHTING, 0);
	device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
	device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
}

static void check_half_pixel_and_winding(PosixDevice9 *device)
{
	begin(device, BLUE);
	ScreenVertex v[6];
	quad(v, 8.25f, 8.25f, 24.25f, 24.25f, 0.5f, RED);
	CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex)) == D3D_OK);
	read_back(device);
	// D3D9 covers the pixels whose integer centres lie inside: 9 to 24.
	CHECK_PIXEL(8, 16, BLUE);
	CHECK_PIXEL(9, 16, RED);
	CHECK_PIXEL(24, 16, RED);
	CHECK_PIXEL(25, 16, BLUE);
	CHECK_PIXEL(16, 8, BLUE);
	CHECK_PIXEL(16, 9, RED);
	CHECK_PIXEL(16, 24, RED);
	CHECK_PIXEL(16, 25, BLUE);

	// The same quad wound the other way is culled.
	begin(device, BLUE);
	std::swap(v[1], v[2]);
	std::swap(v[4], v[5]);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	read_back(device);
	CHECK_PIXEL(16, 16, BLUE);
	device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	read_back(device);
	CHECK_PIXEL(16, 16, RED);
	device->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
}

static void check_scene_multisampling(PosixDevice9 *device)
{
	auto *frame = device->Get_Gpu();
	CHECK(frame->Scene_Samples() == 0);
	const auto depth = (SDL_GPUTextureFormat)frame->Back_Buffer_Target().DepthFormat;
	unsigned supported = 0;
	for (auto count : {SDL_GPU_SAMPLECOUNT_2, SDL_GPU_SAMPLECOUNT_4, SDL_GPU_SAMPLECOUNT_8}) {
		const unsigned requested = 1u << count;
		if (frame->Supports_Scene_Depth()
			&& SDL_GPUTextureSupportsSampleCount(frame->Device(), SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, count)
			&& SDL_GPUTextureSupportsSampleCount(frame->Device(), SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, count)
			&& SDL_GPUTextureSupportsSampleCount(frame->Device(), depth, count))
			supported = requested;
		frame->Set_Scene_Samples(requested);
		CHECK(frame->Scene_Samples() == supported);
	}
	frame->Set_Scene_Samples(16);
	CHECK(frame->Scene_Samples() == supported);
	if (!supported) {
		frame->Set_Scene_Samples(0);
		return;
	}
	begin(device, BLUE);
	device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
	device->SetRenderState(D3DRS_ZWRITEENABLE, 1);
	ScreenVertex vertices[6];
	// The vertical edge crosses a pixel centre. A resolved pixel must contain both colours.
	quad(vertices, 8, 8, 24, 24, 0.25f, RED);
	CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(ScreenVertex)) == D3D_OK);
	read_back(device);
	CHECK_PIXEL(16, 16, RED);
	CHECK_PIXEL(4, 16, BLUE);
	CHECK((at(8, 16) & 0xff) > 0 && (at(8, 16) & 0xff) < 255);
	CHECK(((at(8, 16) >> 16) & 0xff) > 0 && ((at(8, 16) >> 16) & 0xff) < 255);

	// A new batch loads both attachments, including the previous pass's depth.
	device->SetRenderState(D3DRS_ZWRITEENABLE, 0);
	quad(vertices, 0, 0, 32, 32, 0.5f, YELLOW);
	CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(ScreenVertex)) == D3D_OK);
	read_back(device);
	CHECK_PIXEL(16, 16, RED);
	CHECK_PIXEL(4, 16, YELLOW);
	device->SetRenderState(D3DRS_ZWRITEENABLE, 1);

	// A later single-sample pass must still see the original geometry's depth.
	frame->Set_Scene_Samples(0);
	CHECK(frame->Scene_Samples() == 0);
	quad(vertices, 0, 0, 32, 32, 0.75f, GREEN);
	CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(ScreenVertex)) == D3D_OK);
	read_back(device);
	CHECK_PIXEL(16, 16, RED);
	CHECK_PIXEL(4, 16, GREEN);
	device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
}

// A world clear, geometry and depth use the smaller target. UI quads submitted
// after Finish_Post must still land on exact output pixels.
static void check_render_scale(PosixDevice9 *device)
{
	auto *frame = device->Get_Gpu();
	const SdlTarget native = frame->Back_Buffer_Target();
	const D3DVIEWPORT9 full = {0, 0, 32, 32, 0, 1}, inset = {4, 8, 24, 16, 0, 1};
	frame->Set_Scene_Samples(4);
	const unsigned samples = frame->Scene_Samples();
	for (bool classic : {false, true}) {
		for (unsigned percent : {75u, 50u, 100u}) {
			RenderPost::Settings settings;
			settings.RenderScalePercent = percent;
			settings.Chain = "copy";
			settings.Classic = classic;
			device->Begin_Post(settings);
			CHECK(device->Post_Active() == !classic);
			CHECK(frame->Scene_Samples() == samples);
			CHECK(frame->Back_Buffer() == native.Colour && frame->Width() == TARGET_SIZE);
			const auto scene = frame->Scene_Target();
			CHECK(scene.Width == TARGET_SIZE * percent / 100 && scene.Height == scene.Width);
			CHECK((scene.Depth == native.Depth) == (percent == 100));
			CHECK((scene.Colour == native.Colour) == (percent == 100));
			const uint64_t generation = frame->Scene_Generation();
			frame->Set_Scene_Scale(percent);
			CHECK(frame->Scene_Generation() == generation && frame->Scene_Target().Colour == scene.Colour);

			begin(device, BLUE);
			device->SetViewport(&inset);
			D3DVIEWPORT9 read = {};
			CHECK(device->GetViewport(&read) == D3D_OK);
			CHECK(!memcmp(&read, &inset, sizeof(read)));
			const unsigned token = device->Begin_Post_View(true, 1, 1000);
			SdlMainViewSnapshot view;
			CHECK(token && device->Read_Main_View(view, false, SdlSceneCapturePhase::OpaqueScene));
			CHECK(view.Target.Depth == scene.Depth && view.Target.Width == scene.Width);
			CHECK(view.Viewport[0] == 4 * percent / 100 && view.Viewport[1] == 8 * percent / 100);
			CHECK(view.Viewport[2] == 24 * percent / 100 && view.Viewport[3] == 16 * percent / 100);
			device->End_Post_View(token);
			device->SetViewport(&full);

			const D3DRECT region = {4, 4, 12, 12};
			CHECK(device->Clear(1, &region, D3DCLEAR_TARGET, GREEN, 1, 0) == D3D_OK);
			ScreenVertex v[6];
			device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
			device->SetRenderState(D3DRS_ZWRITEENABLE, 1);
			quad(v, 12, 12, 28, 28, 0.25f, RED);
			CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex)) == D3D_OK);
			// A reflection the same size as the world must have its own depth plane.
			// Clearing it cannot erase the red quad's depth or rescale its viewport.
			if (percent == 50) {
				IDirect3DTexture9 *texture = nullptr;
				IDirect3DSurface9 *back = nullptr, *mirror = nullptr;
				CHECK(device->CreateTexture(16, 16, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
					D3DPOOL_DEFAULT, &texture, nullptr) == D3D_OK);
				CHECK(texture->GetSurfaceLevel(0, &mirror) == D3D_OK);
				CHECK(device->GetRenderTarget(0, &back) == D3D_OK);
				CHECK(device->SetRenderTarget(0, mirror) == D3D_OK);
				CHECK(device->GetViewport(&read) == D3D_OK && read.Width == 16 && read.Height == 16);
				SdlTarget other;
				std::string refusal;
				CHECK(device->Current_Gpu_Target(other, refusal));
				CHECK(other.Depth != scene.Depth && other.Width == scene.Width);
				CHECK(device->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, 1, 0) == D3D_OK);
				CHECK(device->SetRenderTarget(0, back) == D3D_OK);
				CHECK(device->GetViewport(&read) == D3D_OK && read.Width == 32 && read.Height == 32);
				back->Release();
				mirror->Release();
				texture->Release();
			}
			quad(v, 12, 12, 28, 28, 0.75f, YELLOW);
			CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex)) == D3D_OK);
			device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
			device->Finish_Post(false);
			device->Finish_Post(true); // the display's fallback must never upscale a second time
			SdlTarget restored = {};
			std::string error;
			CHECK(device->Current_Gpu_Target(restored, error));
			CHECK(restored.Colour == native.Colour && restored.Depth == native.Depth);
			quad(v, 15.25f, 14.25f, 16.25f, 23.25f, 0.5f, WHITE);
			CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex)) == D3D_OK);
			read_back(device);
			CHECK_PIXEL(2, 2, BLUE);
			CHECK_PIXEL(8, 8, GREEN);
			CHECK_PIXEL(21, 21, RED);
			CHECK_PIXEL(15, 18, RED);
			CHECK_PIXEL(16, 18, WHITE);
			CHECK_PIXEL(17, 18, RED);
			// At half resolution, filtering the last partially covered MSAA texel
			// reaches pixel 30. Pixel 31 is entirely clear of the quad.
			CHECK_PIXEL(31, 31, BLUE);
			if (percent == 50) {
				const unsigned red = (at(12, 18) >> 16) & 255;
				CHECK(red > 0 && red < 255); // world edge is filtered, unlike the white HUD line
			}
		}
	}
	frame->Set_Scene_Samples(0);
	// No eligible view was rendered. Copy the scene through and restore native coordinates.
	RenderPost::Settings settings;
	settings.Chain = "copy";
	for (int percent = 50; percent <= 100; percent += 5) {
		settings.RenderScalePercent = percent;
		device->Begin_Post(settings);
		CHECK(frame->Scene_Target().Width == (TARGET_SIZE * percent + 50) / 100);
		begin(device, GREEN);
		device->Finish_Post(true);
		read_back(device);
		CHECK_PIXEL(31, 31, GREEN);
	}
}

static void check_transformed(PosixDevice9 *device)
{
	begin(device, BLUE);
	struct Vertex { float x, y, z; uint32_t colour; };
	// Clip space straight through: identity world, view and projection.  y is up, so the clockwise
	// order on screen is (-0.5, 0.5), (0.5, 0.5), (-0.5, -0.5).
	const Vertex v[6] = {
		{ -0.5f, 0.5f, 0.5f, GREEN }, { 0.5f, 0.5f, 0.5f, GREEN }, { -0.5f, -0.5f, 0.5f, GREEN },
		{ 0.5f, 0.5f, 0.5f, GREEN }, { 0.5f, -0.5f, 0.5f, GREEN }, { -0.5f, -0.5f, 0.5f, GREEN } };
	device->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(Vertex));
	read_back(device);
	CHECK_PIXEL(16, 16, GREEN);
	CHECK_PIXEL(2, 2, BLUE);
	CHECK_PIXEL(29, 29, BLUE);
}

static IDirect3DTexture9 *make_texture(PosixDevice9 *device, unsigned w, unsigned h, D3DFORMAT format, const void *bytes,
	unsigned size)
{
	IDirect3DTexture9 *texture = NULL;
	CHECK(device->CreateTexture(w, h, 1, 0, format, D3DPOOL_MANAGED, &texture, NULL) == D3D_OK);
	D3DLOCKED_RECT locked;
	CHECK(texture->LockRect(0, &locked, NULL, 0) == D3D_OK);
	memcpy(locked.pBits, bytes, size);
	texture->UnlockRect(0);
	return texture;
}

static void check_textures(PosixDevice9 *device)
{
	ScreenVertex v[6];
	// The classic D3D9 quad: edges on half pixels, so texel centres fall on pixel centres.
	quad(v, 7.5f, 7.5f, 23.5f, 23.5f, 0.5f, WHITE);

	// A8R8G8B8, four texels.
	const uint32_t texels[4] = { RED, GREEN, BLUE, YELLOW };
	IDirect3DTexture9 *argb = make_texture(device, 2, 2, D3DFMT_A8R8G8B8, texels, sizeof(texels));
	// Reloading can prepare several shortcut images from one sheet. The
	// first real draw should reuse that copy without uploading again.
	const auto uploads = device->Get_Mirrors()->Textures_Uploaded();
	CHECK(!Preload_Render_Image(nullptr, argb));
	CHECK(!Preload_Render_Image(device, nullptr));
	CHECK(Preload_Render_Image(device, argb));
	CHECK(Preload_Render_Image(device, argb));
	CHECK(device->Get_Mirrors()->Textures_Uploaded() == uploads + 1);
	begin(device, 0xFF000000);
	device->SetTexture(0, argb);
	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	read_back(device);
	CHECK_PIXEL(10, 10, RED);
	CHECK_PIXEL(20, 10, GREEN);
	CHECK_PIXEL(10, 20, BLUE);
	CHECK_PIXEL(20, 20, YELLOW);
	CHECK(device->Get_Mirrors()->Textures_Uploaded() == uploads + 1);

	// DXT1: one block, colour 0 pure red (RGB565 0xF800), every index 0.
	const uint8_t block[8] = { 0x00, 0xF8, 0x00, 0x00, 0, 0, 0, 0 };
	IDirect3DTexture9 *dxt = make_texture(device, 4, 4, D3DFMT_DXT1, block, sizeof(block));
	begin(device, 0xFF000000);
	device->SetTexture(0, dxt);
	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	read_back(device);
	CHECK_PIXEL(16, 16, RED);

	// X8R8G8B8 with its unused byte 0: alpha must read 1, so blending over the clear shows the texel.
	const uint32_t x8[1] = { 0x0000FF00 };
	IDirect3DTexture9 *xrgb = make_texture(device, 1, 1, D3DFMT_X8R8G8B8, x8, sizeof(x8));
	begin(device, BLUE);
	device->SetTexture(0, xrgb);
	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
	device->SetRenderState(D3DRS_ALPHABLENDENABLE, 1);
	device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
	device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	device->SetRenderState(D3DRS_ALPHABLENDENABLE, 0);
	read_back(device);
	CHECK_PIXEL(16, 16, GREEN);

	// A stage that reads a texture with none bound samples white.
	begin(device, BLUE);
	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
	quad(v, 7.5f, 7.5f, 23.5f, 23.5f, 0.5f, YELLOW);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	read_back(device);
	CHECK_PIXEL(16, 16, YELLOW);

	// The copies go with their textures.
	const size_t live = device->Get_Mirrors()->Live_Copies();
	device->SetTexture(0, NULL);
	argb->Release();
	dxt->Release();
	xrgb->Release();
	CHECK(device->Get_Mirrors()->Live_Copies() == live - 3);
}

static void check_bump_and_projection(PosixDevice9 *device)
{
	// The three signed formats must cross zero smoothly, including the negative endpoint.
	PosixImage image;
	uint8_t out[12] = {};
	CHECK(image.create(D3DFMT_L6V5U5, 1, 1, 1));
	image.bytes()[0] = 0x10;
	image.bytes()[1] = 0xfd; // U = -16, V = 8, L = 63
	CHECK(Sdl_Convert_Bump_Level(image, out));
	CHECK(out[2] == 1 && out[1] == 195 && out[0] == 255);
	CHECK(image.create(D3DFMT_V8U8, 1, 1, 1));
	image.bytes()[0] = 0xff;
	CHECK(Sdl_Convert_Bump_Level(image, out));
	CHECK(out[2] == 127 && out[1] == 128 && out[0] == 255);
	CHECK(image.create(D3DFMT_L8, 3, 1, 1));
	image.bytes()[0] = 40;
	image.bytes()[1] = 0;
	image.bytes()[2] = 60;
	CHECK(Sdl_Convert_Bump_Level(image, out));
	CHECK(out[2] == 168 && out[6] == 168 && out[10] == 68 && out[5] == 128);

	const auto live = device->Get_Mirrors()->Live_Copies();
	const uint32_t texels[] = {RED, GREEN, BLUE, YELLOW};
	const uint32_t slope = 0x0080007f; // U = 1, V = 0, luminance = 128/255
	auto *bump = make_texture(device, 1, 1, D3DFMT_X8L8V8U8, &slope, sizeof(slope));
	auto *colour = make_texture(device, 2, 2, D3DFMT_A8R8G8B8, texels, sizeof(texels));
	auto parameter = [&](D3DTEXTURESTAGESTATETYPE state, float value) {
		RenderUInt32 bits;
		memcpy(&bits, &value, sizeof(bits));
		device->SetTextureStageState(0, state, bits);
	};
	begin(device, WHITE);
	device->SetTexture(0, bump);
	device->SetTexture(1, colour);
	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_BUMPENVMAP);
	device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
	device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	device->SetTextureStageState(1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
	device->SetTextureStageState(1, D3DTSS_TEXCOORDINDEX, 0);
	ScreenVertex v[6];
	// Two draws in one batch, with the same program but different matrices.
	parameter(D3DTSS_BUMPENVMAT00, .5f);
	quad(v, -.5f, -.5f, 15.5f, 31.5f, .5f, WHITE);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	parameter(D3DTSS_BUMPENVMAT00, 0);
	parameter(D3DTSS_BUMPENVMAT01, .5f);
	quad(v, 15.5f, -.5f, 31.5f, 31.5f, .5f, WHITE);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	read_back(device);
	CHECK_PIXEL(4, 6, GREEN);
	CHECK_PIXEL(20, 6, BLUE);

	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_BUMPENVMAPLUMINANCE);
	parameter(D3DTSS_BUMPENVLSCALE, .5f);
	parameter(D3DTSS_BUMPENVLOFFSET, .25f);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	read_back(device);
	CHECK_PIXEL(20, 6, 0xff000080);
	parameter(D3DTSS_BUMPENVMAT01, 0);
	parameter(D3DTSS_BUMPENVLSCALE, 0);
	parameter(D3DTSS_BUMPENVLOFFSET, 0);
	device->SetTexture(1, NULL);
	device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
	device->SetTextureStageState(1, D3DTSS_TEXCOORDINDEX, 1);

	// A height lookup must not replace the source's ordinary colour view.
	std::string refusal;
	auto *mirrors = device->Get_Mirrors();
	const auto *heightView = mirrors->Texture(colour, refusal, true);
	CHECK(heightView && heightView != mirrors->Texture(colour, refusal));
	CHECK(heightView == mirrors->Texture(colour, refusal, true));

	begin(device, BLUE);
	device->SetTexture(0, colour);
	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	device->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1);
	struct Vertex { float x, y, z; uint32_t colour; float u, v; };
	const Vertex plane[] = {
		{-1,1,.5f,WHITE,0,0}, {1,1,.5f,WHITE,1,0}, {-1,-1,.5f,WHITE,0,1},
		{1,1,.5f,WHITE,1,0}, {1,-1,.5f,WHITE,1,1}, {-1,-1,.5f,WHITE,0,1}};
	D3DMATRIX matrix = {}, saved = {};
	device->GetTransform(D3DTS_TEXTURE0, &saved);
	matrix._11 = 3; matrix._13 = 2; matrix._22 = matrix._33 = matrix._44 = 1;
	device->SetTransform(D3DTS_TEXTURE0, &matrix);
	device->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT3 | D3DTTFF_PROJECTED);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, plane, sizeof(Vertex));
	read_back(device);
	// At u=1/3, (3u)/(1+2u) reads green. Interpolating the vertex ratios would read red.
	CHECK_PIXEL(11, 4, GREEN);
	CHECK_PIXEL(2, 4, RED);
	device->SetTransform(D3DTS_TEXTURE0, &saved);
	device->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	device->SetTexture(0, NULL);
	bump->Release();
	colour->Release();
	CHECK(mirrors->Live_Copies() == live);
}

static void check_water_overlay_coverage(PosixDevice9 *device)
{
	// A translated plane larger than the active rectangle. The shroud texture
	// spans a wider area than the playable map, just like a padded mission map.
	const uint32_t cells[] = {RED, RED, 0xff000000, 0xff000000, 0xff808080, 0xff808080, WHITE, WHITE};
	auto *shroud = make_texture(device, 8, 1, D3DFMT_A8R8G8B8, cells, sizeof(cells));
	LegacyPostEnvironment environment = {};
	environment.Shroud = shroud;
	environment.ShroudRect[0] = 9.f;
	environment.ShroudRect[1] = -1.f;
	environment.ShroudRect[2] = environment.ShroudRect[3] = .5f;
	device->Set_Post_Environment(environment);
	D3DMATRIX world = {}, view = {}, oldWorld, oldView;
	device->GetTransform(D3DTS_WORLD, &oldWorld);
	device->GetTransform(D3DTS_VIEW, &oldView);
	world._11 = world._22 = world._33 = world._44 = 1.f;
	view = world;
	world._41 = 10.f;
	view._41 = -10.f;
	device->SetTransform(D3DTS_WORLD, &world);
	device->SetTransform(D3DTS_VIEW, &view);
	struct V { float x, y, z; uint32_t colour; };
	const V plane[] = {{-1,1,.5f,WHITE}, {1,1,.5f,WHITE}, {-1,-1,.5f,WHITE},
		{1,1,.5f,WHITE}, {1,-1,.5f,WHITE}, {-1,-1,.5f,WHITE}};
	const auto draw = [&]() {
		begin(device, BLUE);
		device->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE);
		CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, plane, sizeof(V)) == D3D_OK);
		read_back(device);
	};
	const float bounds[4] = {9.25f, -.5f, 1.f / 1.5f, 1.f};
	device->Allow_Model_Effects(false); // Classic graphics must still carry the tag through the sort queue.
	device->Set_Model_Effect(DRAW_EFFECT_WATER_OVERLAY, bounds);
	float queued[4] = {};
	CHECK(device->Requested_Model_Effect(queued) == DRAW_EFFECT_WATER_OVERLAY);
	CHECK(!memcmp(queued, bounds, sizeof(bounds)));
	draw();
	CHECK_PIXEL(2, 16, BLUE);
	CHECK_PIXEL(30, 16, BLUE);
	CHECK_PIXEL(25, 5, BLUE);
	CHECK_PIXEL(25, 27, BLUE);
	CHECK_PIXEL(5, 16, RED); // Tinted fog can have zero green.
	CHECK_PIXEL(11, 16, BLUE);
	CHECK_PIXEL(20, 16, 0xff808080);
	CHECK_PIXEL(26, 16, WHITE);
	// A mission boundary expands, then an ordinary unmasked draw uses the same material.
	const float expanded[4] = {9.f, -1.f, .5f, .5f};
	device->Set_Model_Effect(DRAW_EFFECT_WATER_OVERLAY, expanded);
	draw();
	CHECK_PIXEL(2, 16, RED);
	CHECK_PIXEL(11, 16, BLUE);
	device->Set_Model_Effect(DRAW_EFFECT_NONE, nullptr);
	draw();
	CHECK_PIXEL(11, 16, WHITE);
	CHECK_PIXEL(20, 16, WHITE);
	device->Allow_Model_Effects(true);
	device->Set_Post_Environment({});
	// No shroud texture: retain the terrain bounds without reusing the old mask.
	device->Set_Model_Effect(DRAW_EFFECT_WATER_OVERLAY, bounds);
	draw();
	CHECK_PIXEL(2, 16, BLUE);
	CHECK_PIXEL(11, 16, WHITE);
	device->Set_Model_Effect(DRAW_EFFECT_NONE, nullptr);
	device->SetTransform(D3DTS_WORLD, &oldWorld);
	device->SetTransform(D3DTS_VIEW, &oldView);
	shroud->Release();
}

static void check_fans_and_buffers(PosixDevice9 *device)
{
	// A fan through DrawPrimitiveUP: centre and four corners, clockwise.
	begin(device, BLUE);
	const ScreenVertex fan[6] = {
		{ 16, 16, 0.5f, 1, RED, 0, 0 }, { 4, 4, 0.5f, 1, RED, 0, 0 }, { 28, 4, 0.5f, 1, RED, 0, 0 },
		{ 28, 28, 0.5f, 1, RED, 0, 0 }, { 4, 28, 0.5f, 1, RED, 0, 0 }, { 4, 4, 0.5f, 1, RED, 0, 0 } };
	device->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 4, fan, sizeof(ScreenVertex));
	read_back(device);
	CHECK_PIXEL(10, 16, RED);
	CHECK_PIXEL(22, 16, RED);
	CHECK_PIXEL(16, 6, RED);
	CHECK_PIXEL(16, 26, RED);
	CHECK_PIXEL(1, 1, BLUE);

	// A static vertex buffer, drawn, written, and drawn again in one batch: two quads, each as it was.
	IDirect3DVertexBuffer9 *buffer = NULL;
	CHECK(device->CreateVertexBuffer(6 * sizeof(ScreenVertex), D3DUSAGE_WRITEONLY, SCREEN_FVF, D3DPOOL_MANAGED, &buffer, NULL) == D3D_OK);
	void *data = NULL;
	buffer->Lock(0, 0, &data, 0);
	quad((ScreenVertex *)data, 0, 0, 16, 16, 0.5f, RED);
	buffer->Unlock();
	begin(device, BLUE);
	device->SetStreamSource(0, buffer, 0, sizeof(ScreenVertex));
	const unsigned int stale_before = device->Get_Mirrors()->Stale_Flushes();
	device->DrawPrimitive(D3DPT_TRIANGLELIST, 0, 2);
	buffer->Lock(0, 0, &data, 0);
	quad((ScreenVertex *)data, 16, 16, 32, 32, 0.5f, GREEN);
	buffer->Unlock();
	device->DrawPrimitive(D3DPT_TRIANGLELIST, 0, 2);
	read_back(device);
	CHECK_PIXEL(8, 8, RED);
	CHECK_PIXEL(24, 24, GREEN);
	CHECK_PIXEL(24, 8, BLUE);
	CHECK(device->Get_Mirrors()->Stale_Flushes() == stale_before + 1);

	// A dynamic buffer, written between draws with DISCARD, staged at each draw instead: no flush.
	IDirect3DVertexBuffer9 *dynamic = NULL;
	CHECK(device->CreateVertexBuffer(12 * sizeof(ScreenVertex), D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC, SCREEN_FVF,
		D3DPOOL_DEFAULT, &dynamic, NULL) == D3D_OK);
	begin(device, BLUE);
	device->SetStreamSource(0, dynamic, 0, sizeof(ScreenVertex));
	dynamic->Lock(0, 0, &data, D3DLOCK_DISCARD);
	quad((ScreenVertex *)data + 6, 16, 0, 32, 16, 0.5f, YELLOW);
	dynamic->Unlock();
	device->DrawPrimitive(D3DPT_TRIANGLELIST, 6, 2);
	dynamic->Lock(0, 0, &data, D3DLOCK_DISCARD);
	quad((ScreenVertex *)data + 6, 0, 16, 16, 32, 0.5f, GREEN);
	dynamic->Unlock();
	device->DrawPrimitive(D3DPT_TRIANGLELIST, 6, 2);
	read_back(device);
	CHECK_PIXEL(24, 8, YELLOW);
	CHECK_PIXEL(8, 24, GREEN);
	CHECK_PIXEL(8, 8, BLUE);
	CHECK(device->Get_Mirrors()->Stale_Flushes() == stale_before + 1);

	// An indexed fan over a static buffer with a base vertex: the fan's vertices from the UP draw above,
	// placed after two padding vertices.
	IDirect3DVertexBuffer9 *fan_buffer = NULL;
	IDirect3DIndexBuffer9 *indices = NULL;
	CHECK(device->CreateVertexBuffer(8 * sizeof(ScreenVertex), 0, SCREEN_FVF, D3DPOOL_MANAGED, &fan_buffer, NULL) == D3D_OK);
	CHECK(device->CreateIndexBuffer(8 * 2, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &indices, NULL) == D3D_OK);
	fan_buffer->Lock(0, 0, &data, 0);
	memset(data, 0, 2 * sizeof(ScreenVertex));
	memcpy((ScreenVertex *)data + 2, fan, sizeof(fan));
	for (int i = 0; i < 6; ++i) ((ScreenVertex *)data)[2 + i].colour = GREEN;
	fan_buffer->Unlock();
	indices->Lock(0, 0, &data, 0);
	const uint16_t fan_indices[8] = { 99, 99, 0, 1, 2, 3, 4, 5 };
	memcpy(data, fan_indices, sizeof(fan_indices));
	indices->Unlock();
	begin(device, BLUE);
	device->SetStreamSource(0, fan_buffer, 0, sizeof(ScreenVertex));
	device->SetIndices(indices);
	device->DrawIndexedPrimitive(D3DPT_TRIANGLEFAN, 2, 0, 6, 2, 4);
	read_back(device);
	CHECK_PIXEL(10, 16, GREEN);
	CHECK_PIXEL(16, 26, GREEN);
	CHECK_PIXEL(1, 1, BLUE);

	device->SetStreamSource(0, NULL, 0, 0);
	device->SetIndices(NULL);
	buffer->Release();
	dynamic->Release();
	fan_buffer->Release();
	indices->Release();
}

// Indexed draws from a dynamic buffer read only vertices MinVertex onwards, and only those are staged: the
// stream is bound MinVertex vertices before them.  The frame's first draw has nothing staged before it to
// bind to and stages from its base instead.  The buffer's first quad is never read: a draw that reached it
// would paint the whole target red.  The same draws from a static buffer take the other path (no staging),
// and the two pictures must be the same bytes.
static void check_min_vertex(PosixDevice9 *device)
{
	ScreenVertex vertices[24];
	quad(vertices, 0, 0, 32, 32, 0.5f, RED);
	quad(vertices + 6, 16, 0, 32, 16, 0.5f, YELLOW);
	quad(vertices + 12, 0, 16, 16, 32, 0.5f, GREEN);
	quad(vertices + 18, 16, 16, 32, 32, 0.5f, WHITE);
	const uint16_t past_first[12] = { 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17 };
	IDirect3DIndexBuffer9 *indices = NULL;
	void *data = NULL;
	CHECK(device->CreateIndexBuffer(sizeof(past_first), 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &indices, NULL) == D3D_OK);
	indices->Lock(0, 0, &data, 0);
	memcpy(data, past_first, sizeof(past_first));
	indices->Unlock();
	std::vector<uint8_t> pictures[2];
	for (int dynamic = 1; dynamic >= 0; --dynamic) {
		IDirect3DVertexBuffer9 *buffer = NULL;
		CHECK(device->CreateVertexBuffer(sizeof(vertices), dynamic ? D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC : D3DUSAGE_WRITEONLY,
			SCREEN_FVF, dynamic ? D3DPOOL_DEFAULT : D3DPOOL_MANAGED, &buffer, NULL) == D3D_OK);
		buffer->Lock(0, 0, &data, dynamic ? D3DLOCK_DISCARD : 0);
		memcpy(data, vertices, sizeof(vertices));
		buffer->Unlock();
		begin(device, BLUE);
		device->SetStreamSource(0, buffer, 0, sizeof(ScreenVertex));
		device->SetIndices(indices);
		device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 6, 6, 0, 2);		// the frame's first: from its base
		device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 12, 6, 6, 2);
		device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 6, 12, 6, 6, 2);		// a base vertex too: vertices 18 to 23
		read_back(device);
		CHECK_PIXEL(24, 8, YELLOW);
		CHECK_PIXEL(8, 24, GREEN);
		CHECK_PIXEL(24, 24, WHITE);
		CHECK_PIXEL(8, 8, BLUE);
		pictures[dynamic] = pixels;
		device->SetStreamSource(0, NULL, 0, 0);
		device->SetIndices(NULL);
		buffer->Release();
	}
	CHECK(pictures[0] == pictures[1]);
	indices->Release();
}

// The only visible triangles come after 65,536 degenerate ones. Truncating either
// the draw range or the vertex references loses the green quad on readback.
static void check_wide_model_ranges(PosixDevice9 *device)
{
	constexpr unsigned high = 65536, triangles = high + 2, first = high + 3;
	constexpr unsigned vertexBytes = (high + 6) * sizeof(ScreenVertex);
	constexpr unsigned indexBytes = (first + triangles * 3) * sizeof(uint32_t);
	for (bool dynamic : {false, true}) {
		const auto pool = dynamic ? D3DPOOL_DEFAULT : D3DPOOL_MANAGED;
		const unsigned usage = D3DUSAGE_WRITEONLY | (dynamic ? D3DUSAGE_DYNAMIC : 0);
		IDirect3DVertexBuffer9 *vertices = nullptr;
		IDirect3DIndexBuffer9 *indices = nullptr;
		CHECK(device->CreateVertexBuffer(vertexBytes, usage, SCREEN_FVF, pool, &vertices, nullptr) == D3D_OK);
		CHECK(device->CreateIndexBuffer(indexBytes, usage, D3DFMT_INDEX32, pool, &indices, nullptr) == D3D_OK);
		void *data = nullptr;
		CHECK(vertices->Lock(0, 0, &data, dynamic ? D3DLOCK_DISCARD : 0) == D3D_OK);
		memset(data, 0, vertexBytes);
		quad(static_cast<ScreenVertex *>(data), 0, 0, 32, 32, 0.5f, RED);
		quad(static_cast<ScreenVertex *>(data) + high, 8, 8, 24, 24, 0.5f, GREEN);
		CHECK(vertices->Unlock() == D3D_OK);
		CHECK(indices->Lock(0, 0, &data, dynamic ? D3DLOCK_DISCARD : 0) == D3D_OK);
		memset(data, 0, indexBytes);
		auto *tail = static_cast<uint32_t *>(data) + first + high * 3;
		for (unsigned i = 0; i < 6; ++i) tail[i] = high + i;
		CHECK(indices->Unlock() == D3D_OK);
		begin(device, BLUE);
		device->SetStreamSource(0, vertices, 0, sizeof(ScreenVertex));
		device->SetIndices(indices);
		CHECK(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, high + 6, first, triangles) == D3D_OK);
		CHECK(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, high + 6, first, UINT32_MAX / 3 + 2) == D3DERR_INVALIDCALL);
		CHECK(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, high, UINT32_MAX, first, 2) == D3DERR_INVALIDCALL);
		read_back(device);
		CHECK_PIXEL(16, 16, GREEN);
		CHECK_PIXEL(2, 2, BLUE);
		device->SetStreamSource(0, nullptr, 0, 0);
		device->SetIndices(nullptr);
		vertices->Release();
		indices->Release();
	}
}

static void check_clears_and_depth(PosixDevice9 *device)
{
	// A clear between draws hides the first.
	begin(device, BLUE);
	ScreenVertex v[6];
	quad(v, 0, 0, 16, 32, 0.5f, RED);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	device->Clear(0, NULL, D3DCLEAR_TARGET, GREEN, 1.0f, 0);
	quad(v, 16, 0, 32, 32, 0.5f, RED);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	read_back(device);
	CHECK_PIXEL(8, 16, GREEN);
	CHECK_PIXEL(24, 16, RED);

	// The depth test: the nearer quad wins whichever is drawn first.
	for (int order = 0; order < 2; ++order) {
		begin(device, BLUE);
		device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
		ScreenVertex near_quad[6], far_quad[6];
		quad(near_quad, 0, 0, 20, 20, 0.25f, RED);
		quad(far_quad, 10, 10, 32, 32, 0.75f, GREEN);
		device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, order == 0 ? near_quad : far_quad, sizeof(ScreenVertex));
		device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, order == 0 ? far_quad : near_quad, sizeof(ScreenVertex));
		read_back(device);
		CHECK_PIXEL(15, 15, RED);
		CHECK_PIXEL(25, 25, GREEN);
		CHECK_PIXEL(5, 5, RED);
	}
	device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);

	// A clear with a smaller viewport clears only the viewport.
	begin(device, BLUE);
	D3DVIEWPORT9 whole, part = { 8, 8, 16, 16, 0.0f, 1.0f };
	device->GetViewport(&whole);
	device->SetViewport(&part);
	device->Clear(0, NULL, D3DCLEAR_TARGET, GREEN, 1.0f, 0);
	device->SetViewport(&whole);
	read_back(device);
	CHECK_PIXEL(7, 7, BLUE);
	CHECK_PIXEL(8, 8, GREEN);
	CHECK_PIXEL(23, 23, GREEN);
	CHECK_PIXEL(24, 24, BLUE);

	// Rectangles, each cut to the viewport.
	begin(device, BLUE);
	const D3DRECT rects[2] = { { 0, 0, 8, 8 }, { 24, 24, 40, 40 } };
	device->Clear(2, rects, D3DCLEAR_TARGET, RED, 1.0f, 0);
	read_back(device);
	CHECK_PIXEL(0, 0, RED);
	CHECK_PIXEL(7, 7, RED);
	CHECK_PIXEL(8, 8, BLUE);
	CHECK_PIXEL(31, 31, RED);
	CHECK_PIXEL(16, 16, BLUE);

	// Depth only, over the left half: depth 0 everywhere, then 1 on the left, then a quad at 0.5 over
	// everything shows on the left alone, and in its own colour.
	begin(device, BLUE);
	device->Clear(0, NULL, D3DCLEAR_ZBUFFER, 0, 0.0f, 0);
	const D3DRECT left_half = { 0, 0, 16, 32 };
	device->Clear(1, &left_half, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
	device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
	quad(v, 0, 0, 32, 32, 0.5f, YELLOW);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
	read_back(device);
	CHECK_PIXEL(8, 16, YELLOW);
	CHECK_PIXEL(24, 16, BLUE);
}

// A3d: a render-target texture drawn into on the GPU and then sampled, a StretchRect out of it, and a
// draw that would sample the target it draws into refused.
static void check_render_targets(PosixDevice9 *device)
{
	IDirect3DTexture9 *target_texture = NULL;
	CHECK(device->CreateTexture(16, 16, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &target_texture, NULL) == D3D_OK);
	IDirect3DSurface9 *target = NULL, *back = NULL;
	CHECK(target_texture->GetSurfaceLevel(0, &target) == D3D_OK);
	CHECK(device->GetRenderTarget(0, &back) == D3D_OK);
	CHECK(device->Gpu_Owns(target) && device->Gpu_Owns(back));

	// Into the target: red all over, then green on its left half.  The implicit depth surface is bigger
	// than the target, so the pass takes a matching scratch one.  The back buffer's own clear, with no
	// draw after it there, must still happen, on the back buffer and not on the target.
	begin(device, BLUE);
	device->Clear(0, NULL, D3DCLEAR_TARGET, YELLOW, 1.0f, 0);
	CHECK(device->SetRenderTarget(0, target) == D3D_OK);
	device->Clear(0, NULL, D3DCLEAR_TARGET, RED, 1.0f, 0);
	ScreenVertex v[6];
	quad(v, 0, 0, 8, 16, 0.5f, GREEN);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));

	// Back to the back buffer: its yellow clear happened, and only there.
	CHECK(device->SetRenderTarget(0, back) == D3D_OK);
	read_back(device);
	CHECK_PIXEL(16, 16, YELLOW);

	// And the target drawn over all of it, point sampled.
	device->Clear(0, NULL, D3DCLEAR_TARGET, BLUE, 1.0f, 0);
	device->SetTexture(0, target_texture);
	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
	quad(v, -0.5f, -0.5f, 31.5f, 31.5f, 0.5f, WHITE);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	read_back(device);
	CHECK_PIXEL(4, 16, GREEN);
	CHECK_PIXEL(27, 16, RED);

	// A draw into the target that samples it is refused, and leaves the target as it was.
	const unsigned int recorded = device->Draws_Recorded();
	CHECK(device->SetRenderTarget(0, target) == D3D_OK);
	device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex));
	CHECK(device->Draws_Recorded() == recorded);
	CHECK(device->Draw_Refusals().count("sampling the render target it draws into") == 1);

	// The target read back through GetRenderTargetData into a system-memory surface: the GPU's pixels,
	// green on the left and red on the right, not the CPU image's zeroes.
	IDirect3DSurface9 *copy = NULL;
	CHECK(device->CreateOffscreenPlainSurface(16, 16, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, NULL) == D3D_OK);
	CHECK(device->GetRenderTargetData(target, copy) == D3D_OK);
	D3DLOCKED_RECT locked;
	CHECK(copy->LockRect(&locked, NULL, D3DLOCK_READONLY) == D3D_OK);
	const uint32_t *row = (const uint32_t *)((const uint8_t *)locked.pBits + 8 * locked.Pitch);
	CHECK(row[2] == GREEN && row[13] == RED);
	copy->UnlockRect();
	copy->Release();

	// The target's right half into the back buffer's top-left quarter, a GPU blit through StretchRect.
	CHECK(device->SetRenderTarget(0, back) == D3D_OK);
	device->SetTexture(0, NULL);
	device->Clear(0, NULL, D3DCLEAR_TARGET, BLUE, 1.0f, 0);
	const RenderRect from = { 8, 0, 16, 16 };
	const RenderRect to = { 0, 0, 16, 16 };
	CHECK(device->StretchRect(target, &from, back, &to, D3DTEXF_POINT) == D3D_OK);
	read_back(device);
	CHECK_PIXEL(8, 8, RED);
	CHECK_PIXEL(24, 24, BLUE);

	// The front buffer is what Present showed, even after the back buffer has been cleared again.
	CHECK(device->Present(NULL, NULL, NULL, NULL) == D3D_OK);
	device->Clear(0, NULL, D3DCLEAR_TARGET, GREEN, 1.0f, 0);
	IDirect3DSurface9 *front = NULL;
	CHECK(device->CreateOffscreenPlainSurface(TARGET_SIZE, TARGET_SIZE, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &front, NULL) == D3D_OK);
	CHECK(device->GetFrontBufferData(0, front) == D3D_OK);
	CHECK(front->LockRect(&locked, NULL, D3DLOCK_READONLY) == D3D_OK);
	CHECK(((const uint32_t *)((const uint8_t *)locked.pBits + 8 * locked.Pitch))[8] == RED);
	CHECK(((const uint32_t *)((const uint8_t *)locked.pBits + 24 * locked.Pitch))[24] == BLUE);
	front->UnlockRect();
	front->Release();

	// The target cleared on its own: nothing else moves, and the back buffer keeps its green.
	CHECK(device->SetRenderTarget(0, target) == D3D_OK);
	device->Clear(0, NULL, D3DCLEAR_TARGET, YELLOW, 1.0f, 0);
	CHECK(device->SetRenderTarget(0, back) == D3D_OK);
	read_back(device);
	CHECK_PIXEL(24, 24, GREEN);

	target->Release();
	back->Release();
	target_texture->Release();
}

// Keep an encoded copy alive when requested: SDL must then preserve that backing texture if a
// later upload cycles it. This makes accidental cycling of a partial mip update observable.
struct MipReadback
{
	SDL_GPUDevice *device;
	SDL_GPUTransferBuffer *transfer;
	SDL_GPUCommandBuffer *commands;
	unsigned bytes;

	MipReadback(SDL_GPUDevice *gpu, SDL_GPUTexture *texture, unsigned level, unsigned edge)
		: device(gpu), transfer(NULL), commands(NULL), bytes(edge * edge * 4)
	{
		SDL_GPUTransferBufferCreateInfo info = {};
		info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
		info.size = bytes;
		transfer = SDL_CreateGPUTransferBuffer(device, &info);
		if (!transfer) return;
		commands = SDL_AcquireGPUCommandBuffer(device);
		if (!commands) return;
		SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
		if (!pass) { SDL_CancelGPUCommandBuffer(commands); commands = NULL; return; }
		SDL_GPUTextureRegion source = {};
		source.texture = texture; source.mip_level = level;
		source.w = edge; source.h = edge; source.d = 1;
		SDL_GPUTextureTransferInfo destination = {};
		destination.transfer_buffer = transfer;
		destination.pixels_per_row = edge; destination.rows_per_layer = edge;
		SDL_DownloadFromGPUTexture(pass, &source, &destination);
		SDL_EndGPUCopyPass(pass);
	}

	~MipReadback()
	{
		if (commands) SDL_CancelGPUCommandBuffer(commands);
		if (transfer) SDL_ReleaseGPUTransferBuffer(device, transfer);
	}

	bool Ready() const { return commands != NULL; }

	bool Has_Colour(uint32_t expected)
	{
		if (!Ready()) return false;
		SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
		commands = NULL;
		const bool finished = fence && SDL_WaitForGPUFences(device, true, &fence, 1);
		if (fence) SDL_ReleaseGPUFence(device, fence);
		if (!finished) return false;
		const uint32_t *pixels = static_cast<const uint32_t *>(SDL_MapGPUTransferBuffer(device, transfer, false));
		if (!pixels) return false;
		bool matches = true;
		for (unsigned pixel = 0; pixel < bytes / 4; ++pixel) matches = matches && pixels[pixel] == expected;
		SDL_UnmapGPUTransferBuffer(device, transfer);
		return matches;
	}
};

static void fill_mip(IDirect3DTexture9 *texture, unsigned level, unsigned edge, uint32_t colour)
{
	D3DLOCKED_RECT locked;
	const RenderResult result = texture->LockRect(level, &locked, NULL, 0);
	CHECK(result == D3D_OK);
	if (result != D3D_OK) return;
	for (unsigned y = 0; y < edge; ++y) {
		uint32_t *row = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(locked.pBits) + y * locked.Pitch);
		for (unsigned x = 0; x < edge; ++x) row[x] = colour;
	}
	CHECK(texture->UnlockRect(level) == D3D_OK);
}

static void check_mip_colours(SdlGpuFrame *frame, SDL_GPUTexture *texture, const uint32_t *colours, unsigned levels)
{
	for (unsigned level = 0; level < levels; ++level) {
		MipReadback readback(frame->Device(), texture, level, 16u >> level);
		if (!readback.Has_Colour(colours[level])) {
			++failures;
			printf("FAIL dirty mip upload: level %u did not retain colour %08x\n", level, colours[level]);
		}
	}
}

// Force a coloured lower mip. The cloud should fade after sampling, without
// changing its alpha, rebuilding the chain or modifying a subsequent light map.
static void check_cloud_shadow_fade(PosixDevice9 *device)
{
	IDirect3DTexture9 *cloud = nullptr;
	CHECK(device->CreateTexture(16, 16, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &cloud, nullptr) == D3D_OK);
	if (!cloud) return;
	const uint32_t levels[] = { RED, GREEN, 0x403f7fbf, YELLOW, WHITE };
	for (unsigned i = 0; i < 5; ++i) fill_mip(cloud, i, 16u >> i, levels[i]);
	const uint32_t detail = 0x40402010;
	auto *lightMap = make_texture(device, 1, 1, D3DFMT_A8R8G8B8, &detail, sizeof(detail));
	auto *white = make_texture(device, 1, 1, D3DFMT_A8R8G8B8, &WHITE, sizeof(WHITE));
	auto *mirrors = device->Get_Mirrors();
	std::string error;
	auto *gpuCloud = mirrors->Texture(cloud, error);
	CHECK(gpuCloud && mirrors->Texture(lightMap, error) && mirrors->Texture(white, error));
	const auto uploads = mirrors->Textures_Uploaded();

	begin(device, BLUE);
	D3DMATRIX identity = {};
	identity._11 = identity._22 = identity._33 = identity._44 = 1;
	for (auto transform : {D3DTS_WORLD, D3DTS_VIEW, D3DTS_PROJECTION}) device->SetTransform(transform, &identity);
	struct V { float x,y,z; uint32_t colour; float u,v,s,t; };
	const V quad[] = {{-1,1,.4f,WHITE,0,0,0,0}, {1,1,.4f,WHITE,1,0,1,0},
		{-1,-1,.4f,WHITE,0,1,0,1}, {1,1,.4f,WHITE,1,0,1,0},
		{1,-1,.4f,WHITE,1,1,1,1}, {-1,-1,.4f,WHITE,0,1,0,1}};
	device->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX2);
	device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
	device->SetRenderState(D3DRS_ALPHABLENDENABLE, 0);
	// Whitening alpha as well as RGB would discard the half and full fades.
	device->SetRenderState(D3DRS_ALPHATESTENABLE, 1);
	device->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_LESS);
	device->SetRenderState(D3DRS_ALPHAREF, 128);
	const RenderUInt32 tokens[] = {0xffff0101u, 0x0000ffffu};
	IDirect3DPixelShader9 *shader = nullptr;
	CHECK(device->CreatePixelShader(tokens, &shader) == D3D_OK);
	const auto draw = [&](uint32_t expected) {
		device->Clear(0, nullptr, D3DCLEAR_TARGET, BLUE, 1, 0);
		const auto before = device->Draws_Recorded();
		CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, quad, sizeof(V)) == D3D_OK);
		CHECK(device->Draws_Recorded() == before + 1);
		read_back(device);
		CHECK_PIXEL(16, 16, expected);
	};
	const struct { const char *name; unsigned stage; } passes[] = {
		{"terrainnoise.pso", 2}, {"terrainnoise2.pso", 2}, {"roadnoise2.pso", 1},
		{"fterrain.pso", 0}, {"fterrainnoise.pso", 0}, {"fterrainnoise.pso", 2},
		{"fterrainnoise2.pso", 2}, {nullptr, 0}, {nullptr, 1}
	};
	for (const auto &pass : passes) {
		if (pass.name) PosixDevice_Name_Shader(shader, pass.name);
		device->SetPixelShader(pass.name ? shader : nullptr);
		for (unsigned i = 0; i < 4; ++i) {
			device->SetTexture(i, i == pass.stage ? cloud : white);
			device->SetSamplerState(i, D3DSAMP_MAXMIPLEVEL, i == pass.stage ? 2 : 0);
			device->SetSamplerState(i, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
			device->SetTextureStageState(i, D3DTSS_TEXCOORDINDEX, i == pass.stage ? D3DTSS_TCI_CAMERASPACEPOSITION : i);
			device->SetTextureStageState(i, D3DTSS_COLOROP, i <= pass.stage ? D3DTOP_MODULATE : D3DTOP_DISABLE);
			device->SetTextureStageState(i, D3DTSS_ALPHAOP, i <= pass.stage ? D3DTOP_MODULATE : D3DTOP_DISABLE);
		}
		RenderLighting::SetCloudShadowFade(cloud, 0.0f); draw(levels[2]);
		RenderLighting::SetCloudShadowFade(cloud, 0.5f); draw(0xff9fbfdf);
		RenderLighting::SetCloudShadowFade(cloud, 1.0f); draw(WHITE);
		device->SetTexture(pass.stage, lightMap);
		draw(detail);
	}
	CHECK(mirrors->Textures_Uploaded() == uploads);
	CHECK(mirrors->Texture(cloud, error) == gpuCloud);
	if (gpuCloud) check_mip_colours(device->Get_Gpu(), gpuCloud, levels, 5);
	for (unsigned i = 0; i < 4; ++i) {
		device->SetTexture(i, nullptr);
		device->SetSamplerState(i, D3DSAMP_MAXMIPLEVEL, 0);
		device->SetTextureStageState(i, D3DTSS_TEXCOORDINDEX, i);
		device->SetTextureStageState(i, D3DTSS_COLOROP, i ? D3DTOP_DISABLE : D3DTOP_MODULATE);
		device->SetTextureStageState(i, D3DTSS_ALPHAOP, i ? D3DTOP_DISABLE : D3DTOP_SELECTARG1);
	}
	device->SetRenderState(D3DRS_ALPHATESTENABLE, 0);
	device->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_ALWAYS);
	device->SetRenderState(D3DRS_ALPHAREF, 0);
	shader->Release();
	white->Release();
	lightMap->Release();
	cloud->Release();
}

static void check_dirty_mips(PosixDevice9 *device)
{
	SdlGpuFrame *frame = device->Get_Gpu();
	SdlResourceMirrors *mirrors = device->Get_Mirrors();
	CHECK(frame->Flush());
	std::string error;
	IDirect3DTexture9 *texture = NULL;
	CHECK(device->CreateTexture(16, 16, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, NULL) == D3D_OK);
	if (!texture) return;
	const unsigned levels = 5;
	uint32_t colours[levels] = { RED, GREEN, BLUE, YELLOW, WHITE };
	for (unsigned level = 0; level < levels; ++level) fill_mip(texture, level, 16u >> level, colours[level]);
	SDL_GPUTexture *gpuTexture = mirrors->Texture(texture, error);
	CHECK(gpuTexture != NULL);
	CHECK(frame->Pending_Upload_Bytes() == 1364); // 16x16 through 1x1, four bytes per pixel.
	CHECK(frame->Flush());
	if (gpuTexture) {
		check_mip_colours(frame, gpuTexture, colours, levels);

		colours[2] = 0xff00ffff;
		fill_mip(texture, 2, 4, colours[2]);
		CHECK(mirrors->Texture(texture, error) == gpuTexture);
		CHECK(frame->Pending_Upload_Bytes() == 64);
		CHECK(frame->Flush());
		check_mip_colours(frame, gpuTexture, colours, levels);

		{
			MipReadback held(frame->Device(), gpuTexture, 1, 8);
			CHECK(held.Ready());
			colours[0] = 0xffff00ff;
			fill_mip(texture, 0, 16, colours[0]);
			CHECK(mirrors->Texture(texture, error) == gpuTexture);
			CHECK(frame->Pending_Upload_Bytes() == 1024);
			CHECK(frame->Flush());
			CHECK(held.Has_Colour(colours[1]));
			check_mip_colours(frame, gpuTexture, colours, levels);
		}

		// A later full replacement must still cycle when an encoded reader
		// is holding the original image.
		MipReadback heldBase(frame->Device(), gpuTexture, 0, 16);
		CHECK(heldBase.Ready());
		const uint32_t previousBase = colours[0];
		for (unsigned level = 0; level < levels; ++level) {
			colours[level] ^= 0x00010101;
			fill_mip(texture, level, 16u >> level, colours[level]);
		}
		CHECK(mirrors->Texture(texture, error) == gpuTexture);
		CHECK(frame->Pending_Upload_Bytes() == 1364);
		CHECK(frame->Flush());
		CHECK(heldBase.Has_Colour(previousBase));
		check_mip_colours(frame, gpuTexture, colours, levels);
	}
	texture->Release();

	// Even levels never locked (version zero) need their initial zero-filled CPU image uploaded.
	CHECK(device->CreateTexture(16, 16, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, NULL) == D3D_OK);
	if (!texture) return;
	gpuTexture = mirrors->Texture(texture, error);
	CHECK(gpuTexture != NULL);
	CHECK(frame->Pending_Upload_Bytes() == 1364);
	CHECK(frame->Flush());
	const uint32_t zeroes[levels] = {};
	if (gpuTexture) check_mip_colours(frame, gpuTexture, zeroes, levels);
	texture->Release();

	// The POSIX backend also accepts CPU writes to render-target texture mips. Preserve that existing
	// interop: updating a sibling must not replace the GPU-rendered base with its stale CPU image.
	CHECK(device->CreateTexture(16, 16, 2, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
		D3DPOOL_DEFAULT, &texture, NULL) == D3D_OK);
	if (!texture) return;
	IDirect3DSurface9 *target = NULL, *back = NULL;
	CHECK(texture->GetSurfaceLevel(0, &target) == D3D_OK);
	CHECK(device->GetRenderTarget(0, &back) == D3D_OK);
	CHECK(device->SetRenderTarget(0, target) == D3D_OK);
	CHECK(device->Clear(0, NULL, D3DCLEAR_TARGET, RED, 1.0f, 0) == D3D_OK);
	CHECK(frame->Flush());
	CHECK(device->SetRenderTarget(0, back) == D3D_OK);
	fill_mip(texture, 1, 8, GREEN);
	gpuTexture = mirrors->Texture(texture, error);
	CHECK(gpuTexture != NULL);
	CHECK(frame->Pending_Upload_Bytes() == 256);
	CHECK(frame->Flush());
	const uint32_t rendered[2] = { RED, GREEN };
	if (gpuTexture) check_mip_colours(frame, gpuTexture, rendered, 2);
	target->Release();
	back->Release();
	texture->Release();
}

#if defined(__linux__)
// Runtime sun capture and diagnostic mode overrides are enabled only on Linux.
static void check_sun_capture(PosixDevice9 *device)
{
    begin(device, BLUE);
    device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
    device->SetRenderState(D3DRS_ZWRITEENABLE, 1);
    device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, 0);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, 0);
    D3DVIEWPORT9 sceneView = {3, 5, 24, 20, 0, 1};
    device->SetViewport(&sceneView);
    ScreenVertex v[6];
    quad(v, 0, 0, 32, 32, .4f, RED);
    CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(v[0])) == D3D_OK);
    read_back(device);
    const std::vector<uint8_t> scene = pixels;

    IDirect3DTexture9 *savedTexture = NULL;
    CHECK(device->CreateTexture(1,1,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&savedTexture,NULL)==D3D_OK);
    device->SetTexture(7,savedTexture); // unused by this program, owned across the pass
    D3DMATRIX sceneWorld;
    device->GetTransform(D3DTS_WORLD,&sceneWorld);
    CHECK(!device->Begin_Sun_Shadow(0));
    CHECK(device->Begin_Sun_Shadow(32));
    CHECK(!device->Begin_Sun_Shadow(64)); // re-entry leaves the first capture intact
    device->SetTexture(7,NULL);
    savedTexture->Release(); // the capture now holds the only reference
    D3DMATRIX casterWorld=sceneWorld; casterWorld._41=13.0f;
    device->SetTransform(D3DTS_WORLD,&casterWorld);
    device->SetRenderState(D3DRS_ZWRITEENABLE, 0); // a sorted rotor still writes sun depth
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, 1);
    device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    quad(v, 0, 0, 16, 32, .3f, 0x0700FF00); // below the existing 8/255 caster threshold
    device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(v[0]));
    quad(v, 16, 0, 32, 32, .3f, 0x8000FF00);
    device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(v[0]));
    device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE); // additive light must not occlude
    quad(v, 0, 0, 32, 32, .1f, WHITE);
    device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(v[0]));
    CHECK(device->End_Sun_Shadow());
    D3DVIEWPORT9 restored;
    device->GetViewport(&restored);
    CHECK(memcmp(&restored, &sceneView, sizeof(restored)) == 0);
    RenderUInt32 blend=1,write=0;
    device->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend);
    device->GetRenderState(D3DRS_ZWRITEENABLE,&write);
    CHECK(blend==0 && write==1);
    D3DMATRIX restoredWorld;device->GetTransform(D3DTS_WORLD,&restoredWorld);
    CHECK(memcmp(&sceneWorld,&restoredWorld,sizeof(sceneWorld))==0);
    IDirect3DBaseTexture9 *restoredTexture=NULL;
    device->GetTexture(7,&restoredTexture);
    CHECK(restoredTexture==savedTexture && restoredTexture->GetLevelCount()==1);
    if(restoredTexture) restoredTexture->Release();
    device->SetTexture(7,NULL);
    read_back(device);
    CHECK(pixels == scene);
    std::vector<float> depth;
    CHECK(device->Read_Sun_Shadow(depth));
    if (depth.size()==32*32) {
        CHECK(depth[16*32+8]==1.0f);
        CHECK(depth[16*32+24]>.299f && depth[16*32+24]<.301f);
    } else CHECK(false);
    // Scene depth and the restored state must survive too, not just its color.
    quad(v, 0, 0, 32, 32, .6f, GREEN);
    device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(v[0]));
    read_back(device);
    CHECK(pixels == scene);

    CHECK(device->Begin_Sun_Shadow(64));
    CHECK(device->End_Sun_Shadow()); // no casters must erase stale depth
    CHECK(device->Read_Sun_Shadow(depth));
    for(float d:depth) CHECK(d==1.0f);
    CHECK(device->Begin_Sun_Shadow(32));
    CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,1,NULL,sizeof(v[0]))==D3DERR_INVALIDCALL);
    CHECK(!device->End_Sun_Shadow());
    CHECK(device->Begin_Sun_Shadow(32));
    CHECK(device->DrawPrimitiveUP((D3DPRIMITIVETYPE)999,1,v,sizeof(v[0]))==D3DERR_INVALIDCALL);
    CHECK(!device->End_Sun_Shadow()); // rejected capture must not authorize stencil suppression
    CHECK(!device->Read_Sun_Shadow(depth));
    device->Clear_Sun_Shadow();
    sceneView={0,0,TARGET_SIZE,TARGET_SIZE,0,1};device->SetViewport(&sceneView);
    device->SetRenderState(D3DRS_CULLMODE,D3DCULL_CCW);
    printf("sun capture: alpha/rotor and additive rules, scene color/depth/state, empty/resize/refusal checked\n");
}

// An independent world-space fixture: a left-half blocker at z=.25, white ground
// at z=.75, and a translated/scaled scene camera with a nonzero viewport origin.
static void check_sun_receivers(PosixDevice9 *device)
{
    const char *oldMode = getenv("ZH_SUN_SHADOW_MODE");
    const std::string savedMode = oldMode ? oldMode : "";
    const bool hadMode = oldMode != NULL;
    setenv("ZH_SUN_SHADOW_MODE","mapped",1);
    {
    SunShadow::SceneScope mainScene(device,true);
    D3DMATRIX identity = {}; identity._11=identity._22=identity._33=identity._44=1;
    device->SetTransform(D3DTS_WORLD,&identity);
    device->SetTransform(D3DTS_VIEW,&identity);
    device->SetTransform(D3DTS_PROJECTION,&identity);
    begin(device,BLUE);
    device->SetRenderState(D3DRS_ZENABLE,1);
    device->SetRenderState(D3DRS_ZWRITEENABLE,1);
    device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
    device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,0);
    device->SetRenderState(D3DRS_ALPHATESTENABLE,0);
    device->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE);
    struct V { float x,y,z; uint32_t color; };
    const V caster[] = {{-1,1,.25f,WHITE},{0,1,.25f,WHITE},{-1,-1,.25f,WHITE},
        {0,1,.25f,WHITE},{0,-1,.25f,WHITE},{-1,-1,.25f,WHITE}};
    const V receiver[] = {{-1,1,.75f,WHITE},{1,1,.75f,WHITE},{-1,-1,.75f,WHITE},
        {1,1,.75f,WHITE},{1,-1,.75f,WHITE},{-1,-1,.75f,WHITE}};
    CHECK(device->Begin_Sun_Shadow(32));
    CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,caster,sizeof(V))==D3D_OK);
    CHECK(device->End_Sun_Shadow());
    D3DMATRIX view=identity,projection=identity;
    view._41=.25f; projection._11=.8f; projection._22=.8f;
    device->SetTransform(D3DTS_VIEW,&view);
    device->SetTransform(D3DTS_PROJECTION,&projection);
    D3DVIEWPORT9 viewport={3,5,24,20,.2f,.8f}; device->SetViewport(&viewport);
    const auto parameters = [&] { return SunShadow::Parameters(device,0,.5f,0,0,0,1,0); };
    CHECK(parameters()); CHECK(SunShadow::ReceivesView(device));
    CHECK(SunShadow::OwnsSceneShadows(device));
    const auto draw = [&] {
        D3DVIEWPORT9 current; device->GetViewport(&current);
        D3DVIEWPORT9 whole={0,0,TARGET_SIZE,TARGET_SIZE,0,1}; device->SetViewport(&whole);
        device->Clear(0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,BLUE,1,0);
        device->SetViewport(&current);
        CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,receiver,sizeof(V))==D3D_OK);
        read_back(device);
    };
    draw();
    CHECK_PIXEL(10,15,0xFF808080); CHECK_PIXEL(17,15,0xFF808080);
    CHECK_PIXEL(18,15,WHITE); CHECK_PIXEL(24,15,WHITE);
    CHECK_PIXEL(1,15,BLUE); CHECK_PIXEL(15,3,BLUE);
    const auto shadowed = pixels;
    CHECK(SunShadow::Parameters(device,0,0,0,0,0,1,0)); draw(); CHECK_PIXEL(10,15,WHITE);
    CHECK(SunShadow::Parameters(device,2,.5f,0,0,0,1,0)); draw(); CHECK_PIXEL(10,15,WHITE);
    CHECK(SunShadow::Parameters(device,0,.5f,4,0,0,1,0)); draw(); CHECK_PIXEL(17,15,0xFF808080);
    CHECK(SunShadow::Parameters(device,0,.5f,4,0,8,1,0)); draw();
    // A .5 depth gap opens the existing radius to four texels: the hard edge now
    // contains both lit and blocked taps. Full sky fill raises the interior to white.
    CHECK((at(17,15)&255)>128 && (at(17,15)&255)<255);
    CHECK(SunShadow::Parameters(device,0,.5f,4,0,8,1,1)); draw(); CHECK_PIXEL(10,15,WHITE);
    CHECK(!SunShadow::Parameters(device,0,.5f,1,2,0,1,0));
    CHECK(!SunShadow::ReceivesView(device));
    CHECK(parameters()); draw(); CHECK(pixels==shadowed);
    // Exercise every transcribed ground pixel program, including the road's blended
    // no-depth-write layer. All-white inputs yield the same analytic .5/1 sunlight.
    IDirect3DTexture9 *white=make_texture(device,1,1,D3DFMT_A8R8G8B8,&WHITE,sizeof(WHITE));
    for(unsigned i=0;i<5;++i) device->SetTexture(i,white);
    const RenderUInt32 tokens[]={0xffff0101u,0x0000ffffu};
    IDirect3DPixelShader9 *ground=NULL; CHECK(device->CreatePixelShader(tokens,&ground)==D3D_OK);
    const char *names[]={"terrain.pso","terrainnoise.pso","terrainnoise2.pso","fterrain.pso",
        "fterrain0.pso","fterrainnoise.pso","fterrainnoise2.pso","roadnoise2.pso"};
    device->SetPixelShader(ground);
    for(const char *name:names) {
        PosixDevice_Name_Shader(ground,name);
        draw(); CHECK_PIXEL(10,15,0xFF808080); CHECK_PIXEL(24,15,WHITE);
    }
    device->SetRenderState(D3DRS_ZWRITEENABLE,0);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,1);
    device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
    device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
    draw(); CHECK_PIXEL(10,15,0xFF808080); CHECK_PIXEL(24,15,WHITE);
    device->SetRenderState(D3DRS_ZWRITEENABLE,1);device->SetRenderState(D3DRS_ALPHABLENDENABLE,0);
    device->SetPixelShader(NULL);ground->Release();
    for(unsigned i=0;i<5;++i) device->SetTexture(i,NULL);
    white->Release();
    // Scoped exclusions include nesting. Deferred draws keep their own constant bytes.
    {
        SunShadow::ReceiverExclusion exclusion(device);
        { SunShadow::ReceiverExclusion nested(device); draw(); CHECK_PIXEL(10,15,WHITE); }
        draw(); CHECK_PIXEL(10,15,WHITE);
    }
    draw(); CHECK(pixels==shadowed);
    // A nested scene is independent even if its matrices and viewport match. Its
    // attempted clear/capture must not destroy the outer scene's completed map.
    for (bool eligible : {false,true}) {
        {
            SunShadow::SceneScope nestedScene(device,eligible);
            CHECK(SunShadow::ReceiversExcluded(device));
            CHECK(!SunShadow::ReceivesView(device));
            CHECK(!SunShadow::OwnsSceneShadows(device));
            SunShadow::Clear(device);
            CHECK(!SunShadow::Begin(device,64));
            CHECK(!parameters());
            draw(); CHECK_PIXEL(10,15,WHITE);
        }
        CHECK(!SunShadow::ReceiversExcluded(device));
        CHECK(SunShadow::OwnsSceneShadows(device));
        draw(); CHECK(pixels==shadowed);
    }
    // An independent target cannot borrow shadow ownership even with the exact
    // same camera, depth attachment and viewport. Read both targets independently.
    IDirect3DTexture9 *otherTexture=NULL;
    IDirect3DSurface9 *otherTarget=NULL,*back=NULL,*copy=NULL;
    CHECK(device->CreateTexture(TARGET_SIZE,TARGET_SIZE,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,
        D3DPOOL_DEFAULT,&otherTexture,NULL)==D3D_OK);
    CHECK(otherTexture->GetSurfaceLevel(0,&otherTarget)==D3D_OK);
    CHECK(device->GetRenderTarget(0,&back)==D3D_OK);
    CHECK(device->SetRenderTarget(0,otherTarget)==D3D_OK);
    device->SetViewport(&viewport);
    CHECK(!SunShadow::ReceivesView(device)); CHECK(!SunShadow::OwnsSceneShadows(device));
    draw(); CHECK(pixels==shadowed); // draw() reads the original back buffer
    CHECK(device->CreateOffscreenPlainSurface(TARGET_SIZE,TARGET_SIZE,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&copy,NULL)==D3D_OK);
    CHECK(device->GetRenderTargetData(otherTarget,copy)==D3D_OK);
    D3DLOCKED_RECT locked;
    CHECK(copy->LockRect(&locked,NULL,D3DLOCK_READONLY)==D3D_OK);
    CHECK(((const uint32_t*)((const uint8_t*)locked.pBits+15*locked.Pitch))[10]==WHITE);
    copy->UnlockRect(); copy->Release();
    CHECK(device->SetRenderTarget(0,back)==D3D_OK); device->SetViewport(&viewport);
    otherTarget->Release(); otherTexture->Release(); back->Release();
    CHECK(SunShadow::OwnsSceneShadows(device)); draw(); CHECK(pixels==shadowed);
    // A secondary camera/viewport must keep legacy coverage and receive no stale map.
    D3DVIEWPORT9 other=viewport; other.X=4; device->SetViewport(&other);
    CHECK(!SunShadow::ReceivesView(device)); CHECK(!SunShadow::OwnsSceneShadows(device));
    draw(); CHECK_PIXEL(10,15,WHITE);
    device->SetViewport(&viewport);
    D3DMATRIX otherView=view; otherView._41+=.1f; device->SetTransform(D3DTS_VIEW,&otherView);
    CHECK(!SunShadow::ReceivesView(device));
    // Temporary camera-space drawing within the owning scene must not bring
    // stencil volumes back after other geometry already received mapped shadows.
    CHECK(SunShadow::OwnsSceneShadows(device)); draw(); CHECK_PIXEL(10,15,WHITE);
    device->SetTransform(D3DTS_VIEW,&view);
    draw(); CHECK(pixels==shadowed);
    // Ordinary solid geometry can mark stencil for the later occlusion pass.
    device->SetRenderState(D3DRS_STENCILENABLE,1);
    device->SetRenderState(D3DRS_STENCILFUNC,D3DCMP_ALWAYS);
    device->SetRenderState(D3DRS_STENCILPASS,D3DSTENCILOP_REPLACE);
    device->SetRenderState(D3DRS_STENCILREF,7);
    draw(); CHECK(pixels==shadowed);
    device->SetRenderState(D3DRS_STENCILENABLE,0);
    // The bridge's depth-writing alpha-tested material also uses ordinary alpha
    // blending. Ordinary transparent materials receive too, even without depth writes.
    // Tree exclusion still takes precedence.
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,1);
    device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
    device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
    device->SetRenderState(D3DRS_ALPHATESTENABLE,1);
    device->SetRenderState(D3DRS_ALPHAFUNC,D3DCMP_GREATER);
    device->SetRenderState(D3DRS_ALPHAREF,8);
    draw(); CHECK(pixels==shadowed);
    { SunShadow::ReceiverExclusion tree(device); draw(); CHECK_PIXEL(10,15,WHITE); }
    device->SetRenderState(D3DRS_ZWRITEENABLE,0); draw(); CHECK(pixels==shadowed);
    device->SetRenderState(D3DRS_ZWRITEENABLE,1);
    device->SetRenderState(D3DRS_ALPHATESTENABLE,0); draw(); CHECK(pixels==shadowed);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,0);
    // Additive light must stay unshadowed; lack of depth writes alone is not an exclusion.
    device->SetRenderState(D3DRS_ZWRITEENABLE,0); draw(); CHECK(pixels==shadowed);
    device->SetRenderState(D3DRS_ZWRITEENABLE,1);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,1);
    device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE);
    device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE);
    draw(); CHECK_PIXEL(10,15,WHITE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,0);
    // Live selection cannot keep receiving an earlier map after switching modes.
    setenv("ZH_SUN_SHADOW_MODE","capture-only",1);
    CHECK(!SunShadow::ReceivesView(device)); CHECK(!parameters()); draw(); CHECK_PIXEL(10,15,WHITE);
    setenv("ZH_SUN_SHADOW_MODE","mapped",1); CHECK(parameters()); draw(); CHECK(pixels==shadowed);
    // Leave a receiver queued against the old allocation, then replace it. End
    // submits both in order; the queued draw must still sample the old blocker.
    device->Clear(0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,BLUE,1,0);
    device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,receiver,sizeof(V));
    CHECK(device->Begin_Sun_Shadow(64)); CHECK(device->End_Sun_Shadow());
    read_back(device); CHECK_PIXEL(10,15,0xFF808080);
    // An empty replacement clears the previous blocker; parameters must be renewed.
    CHECK(!SunShadow::ReceivesView(device)); CHECK(parameters()); draw(); CHECK_PIXEL(10,15,WHITE);
    // Invalid allocation requests fall back immediately; the last map cannot
    // silently remain the current frame's shadow source.
    CHECK(!SunShadow::Begin(device,0)); CHECK(!SunShadow::OwnsSceneShadows(device));
    CHECK(!parameters());
    CHECK(SunShadow::Begin(device,32)); CHECK(SunShadow::End(device)); CHECK(parameters());
    device->SetTransform(D3DTS_VIEW,&identity); device->SetTransform(D3DTS_PROJECTION,&identity);
    viewport={0,0,TARGET_SIZE,TARGET_SIZE,0,1};device->SetViewport(&viewport);
    device->SetRenderState(D3DRS_CULLMODE,D3DCULL_CCW);
    } // no capture or stencil ownership may escape its scene
    CHECK(!SunShadow::ReceivesView(device)); CHECK(!SunShadow::OwnsSceneShadows(device));
    std::vector<float> expiredDepth; CHECK(!device->Read_Sun_Shadow(expiredDepth));
    {
        SunShadow::SceneScope nextScene(device,true);
        CHECK(!SunShadow::OwnsSceneShadows(device));
    }
    if(hadMode) setenv("ZH_SUN_SHADOW_MODE",savedMode.c_str(),1); else unsetenv("ZH_SUN_SHADOW_MODE");
    printf("sun receivers: shared filter, offset/depth-range matrix, exclusions, nested scenes, targets, modes and empty replacement checked\n");
}


// Analytic two-sphere moments, then the production sampler/constant/camera paths.
static void check_sun_smoke(PosixDevice9 *device)
{
    const char *mode=getenv("ZH_SUN_SHADOW_MODE"); const std::string saved=mode?mode:""; const bool had=mode;
    setenv("ZH_SUN_SHADOW_MODE","mapped",1);
    D3DMATRIX identity={}; identity._11=identity._22=identity._33=identity._44=1;
    const float casters[]={0,0,.25f,.5f,1, 0,0,.75f,.5f,2};
    auto *gpu=device->Get_Gpu();
    CHECK(gpu->Fill_Sun_Smoke(&identity._11,casters,2));
    CHECK(gpu->Sun_Smoke_Count()==2);
    std::vector<float> moments;
    CHECK(gpu->Read_Sun_Smoke(moments));
    if(moments.size()==512*512*4) {
        const unsigned middle=(256*512+256)*4;
        const float rim=1-2*(1.0f/256)*(1.0f/256), shape=rim*rim;
        CHECK(std::fabs(moments[middle]-3*shape)<1e-5f);
        CHECK(std::fabs(moments[middle+1]-1.75f*shape)<1e-5f);
        CHECK(std::fabs(moments[middle+2]-1.375f*shape)<1e-5f);
        CHECK(moments[middle+3]==.25f);
        CHECK(moments[0]==0 && moments[1]==0 && moments[2]==0 && moments[3]==1);
    }
    std::vector<float> projected;
    // A quadrant away from the origin catches an inverted Y axis or swapped instance fields.
    const float offcentre[]={.5f,.5f,.3f,.2f,2};
    CHECK(gpu->Fill_Sun_Smoke(&identity._11,offcentre,1));
    CHECK(gpu->Read_Sun_Smoke(moments));
    if(moments.size()==512*512*4) {
        CHECK(moments[(128*512+384)*4]>1.99f);
        CHECK(moments[(128*512+384)*4+3]==.3f);
        CHECK(moments[(384*512+384)*4]==0 && moments[(128*512+128)*4]==0);
    }
    const float invalid[]={4,0,.5f,.1f,1, 0,0,.5f,0,1, 0,0,.5f,.1f,-1,
        0,0,.5f,.1f,NAN};
    CHECK(SunSmoke::Project(&identity._11,invalid,4,projected)==0);
    std::vector<float> many;
    for(unsigned i=0;i<SunSmoke::MaxCasters+1;++i) many.insert(many.end(),casters,casters+5);
    CHECK(SunSmoke::Project(&identity._11,many.data(),SunSmoke::MaxCasters+1,projected)==SunSmoke::MaxCasters);
    {
    SunShadow::SceneScope scene(device,true);
    device->SetTransform(D3DTS_WORLD,&identity); device->SetTransform(D3DTS_VIEW,&identity);
    device->SetTransform(D3DTS_PROJECTION,&identity);
    D3DVIEWPORT9 viewport={0,0,TARGET_SIZE,TARGET_SIZE,0,1};device->SetViewport(&viewport);
    begin(device,0);
    device->SetRenderState(D3DRS_ZENABLE,1);device->SetRenderState(D3DRS_ZWRITEENABLE,1);
    device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,0);device->SetRenderState(D3DRS_ALPHATESTENABLE,0);
    CHECK(SunShadow::Begin(device,32)); CHECK(SunShadow::End(device));
    const float cloud[]={0,0,.5f,.5f,2};
    CHECK(SunShadow::FillSmoke(device,cloud,1,.6f));
    viewport={3,5,24,20,.2f,.8f};device->SetViewport(&viewport);
    CHECK(SunShadow::Parameters(device,0,0,0,0,0,1,0));
    struct V {float x,y,z;uint32_t color;};
    const auto draw=[&](float z,uint32_t colour=WHITE,float offset=0,bool read=true,uint32_t background=0) {
        const V v[]={{-2+offset,2,z,colour},{2+offset,2,z,colour},{-2+offset,-2,z,colour},
            {2+offset,2,z,colour},{2+offset,-2,z,colour},{-2+offset,-2,z,colour}};
        device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,background,1,0);
        device->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE);
        CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,v,sizeof(V))==D3D_OK);
        if(read) read_back(device);
    };
    draw(.9f); const int behind=at(15,15)&255;
    CHECK(behind>=123 && behind<=128); // logistic integral, gain .6, optical depth 2
    CHECK_PIXEL(4,6,WHITE); // outside the projected disc, even with viewport/depth offsets
    draw(.1f); CHECK((at(15,15)&255)>=235 && (at(15,15)&255)<=240);
    // Refill must submit the queued old-map reader before overwriting its texture.
    draw(.9f,WHITE,0,false);
    const float moved[]={.8f,.8f,.5f,.1f,2};
    CHECK(SunShadow::FillSmoke(device,moved,1,.6f)); read_back(device);
    CHECK(int(at(15,15)&255)==behind);
    const V farther[]={{-2,2,.95f,GREEN},{2,2,.95f,GREEN},{-2,-2,.95f,GREEN},
        {2,2,.95f,GREEN},{2,-2,.95f,GREEN},{-2,-2,.95f,GREEN}};
    device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,farther,sizeof(V));read_back(device);
    CHECK(int(at(15,15)&255)==behind); // refill preserves scene depth as well as colour
    draw(.9f); CHECK_PIXEL(15,15,WHITE);
    CHECK(SunShadow::FillSmoke(device,offcentre,1,.6f));
    draw(.9f); CHECK((at(21,10)&255)>120 && (at(21,10)&255)<140);
    CHECK_PIXEL(9,10,WHITE);CHECK_PIXEL(21,20,WHITE);
    CHECK(SunShadow::FillSmoke(device,cloud,1,.6f));
    device->SetRenderState(D3DRS_ZWRITEENABLE,0);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,1);
    device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
    device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
    draw(.9f,0x80ffffff); CHECK(std::abs(int(at(15,15)&255)-behind/2)<=2);
    device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE);device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE);
    draw(.9f);CHECK_PIXEL(15,15,WHITE);
    device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ZERO);device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_SRCCOLOR);
    draw(.9f,0xff808080,0,true,WHITE);CHECK_PIXEL(15,15,0xff808080); // multiplier remains unshaded
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,0);
    // Perspective main view, followed by the sorting renderer's camera-space vertices.
    D3DMATRIX view=identity,projection=identity; view._41=.25f;projection._34=.5f;
    device->SetTransform(D3DTS_VIEW,&view);device->SetTransform(D3DTS_PROJECTION,&projection);
    CHECK(SunShadow::Parameters(device,0,0,0,0,0,1,0));
    device->SetTransform(D3DTS_VIEW,&identity);CHECK(SunShadow::ReceivesView(device));
    draw(.25f,WHITE,.25f);CHECK_PIXEL(17,15,WHITE); // sunward face has no smoke ahead
    draw(.9f,WHITE,.25f);
    // At optical depth 2, a self-shadow gain of 0.55 leaves each white channel at 134 out of 255.
    CHECK_PIXEL(17,15,0xFF868686);
    const auto particle=pixels;
    // Firelight in normals reaches the pixel after shadowing, exactly once.
    struct G {float x,y,z,nx,ny,nz;uint32_t colour;};
    const G glow[]={{-1.75f,2,.9f,.2f,0,0,0xff808080},{2.25f,2,.9f,.2f,0,0,0xff808080},
        {-1.75f,-2,.9f,.2f,0,0,0xff808080},{2.25f,2,.9f,.2f,0,0,0xff808080},
        {2.25f,-2,.9f,.2f,0,0,0xff808080},{-1.75f,-2,.9f,.2f,0,0,0xff808080}};
    device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0);
    device->SetFVF(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE);
    device->SetRenderState(D3DRS_SPECULARENABLE,1);
    SunShadow::SetSmokeGlow(device,true);
    device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,glow,sizeof(G)); read_back(device);
    const uint32_t lit=at(17,15);
    CHECK(std::abs(int((lit>>16)&255)-int((lit>>8)&255)-51)<=2);
    SunShadow::SetSmokeGlow(device,false);device->SetRenderState(D3DRS_SPECULARENABLE,0);
    { SunShadow::ReceiverExclusion excluded(device);draw(.9f,WHITE,.25f);CHECK_PIXEL(17,15,WHITE); }
    { SunShadow::SceneScope nested(device,true);
      CHECK(!SunShadow::FillSmoke(device,nullptr,0,0));draw(.9f,WHITE,.25f);CHECK_PIXEL(17,15,WHITE); }
    draw(.9f,WHITE,.25f);CHECK(pixels==particle);
    CHECK(SunShadow::FillSmoke(device,nullptr,0,0));draw(.9f,WHITE,.25f);CHECK_PIXEL(17,15,WHITE);
    CHECK(!gpu->Sun_Smoke_Texture());
    device->SetTransform(D3DTS_VIEW,&identity);device->SetTransform(D3DTS_PROJECTION,&identity);
    viewport={0,0,TARGET_SIZE,TARGET_SIZE,0,1};device->SetViewport(&viewport);
    device->SetRenderState(D3DRS_ZWRITEENABLE,1);
    // Cloaked casters use Windows' noise coverage; resetting the effect restores full coverage.
    for(float opacity : {0.0f,.5f,1.0f,2.0f}) {
        CHECK(SunShadow::Begin(device,32));
        const float parameters[]={0,0,0,opacity};
        SunShadow::SetCasterEffect(device,DRAW_EFFECT_CLOAK_SHADOW,parameters);
        ScreenVertex v[6];quad(v,0,0,32,32,.3f,WHITE);device->SetFVF(SCREEN_FVF);
        device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,v,sizeof(ScreenVertex));
        CHECK(SunShadow::End(device));std::vector<float> depth;CHECK(device->Read_Sun_Shadow(depth));
        unsigned occupied=0;for(float z:depth) occupied+=z<1;
        // interleaved gradient noise holds the share to about five texels of 1024 (numpy), not exactly
        CHECK(std::abs(int(occupied)-int(std::min(opacity,2.0f)*.5f*1024))<=24);
    }
    CHECK(SunShadow::Begin(device,32));
    ScreenVertex v[6];quad(v,0,0,32,32,.3f,WHITE);device->SetFVF(SCREEN_FVF);
    device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,v,sizeof(ScreenVertex));CHECK(SunShadow::End(device));
    std::vector<float> depth;CHECK(device->Read_Sun_Shadow(depth));for(float z:depth) CHECK(z<1);
    }
    if(had)setenv("ZH_SUN_SHADOW_MODE",saved.c_str(),1);else unsetenv("ZH_SUN_SHADOW_MODE");
    printf("smoke: moments/front, offset/depth-range reconstruction, queued refill, alpha particles, fire glow, exclusions, empty map and cloak coverage checked\n");
}

// The tree vertex program stores sway metadata in the normal slot. Verify its
// actual displaced alpha silhouette, then receive sunlight through that same program.
// The actual native provider, without a shadow map: exact slope light, replacement uploads,
// camera/viewport reconstruction and scoped state through generated and shipped ground programs.
static void check_terrain_sun(PosixDevice9 *device)
{
    device->Clear_Sun_Shadow();
    CHECK(PosixRenderer_Supports_Feature(device,RendererFeature::TerrainSun));
    CHECK(PosixRenderer_Supports_Feature(device,RendererFeature::TerrainRelief));
    CHECK(PosixRenderer_Supports_Feature(device,RendererFeature::TerrainSubdivision));
    CHECK(PosixRenderer_Supports_Feature(device,RendererFeature::GroundFoliage));
    D3DMATRIX identity={}; identity._11=identity._22=identity._33=identity._44=1;
    for (auto transform:{D3DTS_WORLD,D3DTS_VIEW,D3DTS_PROJECTION}) device->SetTransform(transform,&identity);
    D3DVIEWPORT9 whole={0,0,TARGET_SIZE,TARGET_SIZE,0,1};device->SetViewport(&whole);
    begin(device,BLUE);
    device->SetVertexShader(nullptr);device->SetPixelShader(nullptr);
    device->Set_Emissive(false);device->Set_Headlights(nullptr,0,nullptr);device->Set_Blast_Lights(nullptr,0);
    device->SetRenderState(D3DRS_ZENABLE,1);device->SetRenderState(D3DRS_ZWRITEENABLE,1);
    device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,0);device->SetRenderState(D3DRS_ALPHATESTENABLE,0);
    device->SetRenderState(D3DRS_COLORWRITEENABLE,15);device->SetRenderState(D3DRS_FOGENABLE,0);
    device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
    struct V {float x,y,z;uint32_t colour;float u,v,s,t;};
    V ground[]={{-1,1,.4f,0xff202020,0,0,0,0},{1,1,.4f,0xff202020,1,0,1,0},
        {-1,-1,.4f,0xff202020,0,1,0,1},{1,1,.4f,0xff202020,1,0,1,0},
        {1,-1,.4f,0xff202020,1,1,1,1},{-1,-1,.4f,0xff202020,0,1,0,1}};
    device->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE|D3DFVF_TEX2);
    float light[RenderLighting::TerrainLightFloats]={};light[2]=1;
    light[16]=.6f;light[17]=.4f;light[18]=.2f;
    light[32]=1;light[33]=1;light[34]=4;light[35]=1;
    RenderLighting::SetTerrainLight(device,light);
    unsigned char heights[64];
    for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x)heights[y*8+x]=80+3*x+2*y;
    CHECK(RenderLighting::SetTerrainHeights(device,heights,8,8));CHECK(RenderLighting::HoldsTerrainHeights(device));
    CHECK(!RenderLighting::SetTerrainHeights(device,heights,0,8));CHECK(RenderLighting::HoldsTerrainHeights(device));
    const auto draw=[&] {
        D3DVIEWPORT9 current;device->GetViewport(&current);device->SetViewport(&whole);
        CHECK(device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,BLUE,1,0)==D3D_OK);
        device->SetViewport(&current);
        const auto recorded=device->Draws_Recorded();
        CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,ground,sizeof(V))==D3D_OK);
        CHECK(device->Draws_Recorded()==recorded+1);read_back(device);
    };
    const auto expected=[](float normalZ) {
        const unsigned r=unsigned(std::lround(32+255*.6f*normalZ));
        const unsigned g=unsigned(std::lround(32+255*.4f*normalZ));
        const unsigned b=unsigned(std::lround(32+255*.2f*normalZ));
        return 0xff000000u|(r<<16)|(g<<8)|b;
    };
    RenderLighting::SetTerrainRelight(device,true);draw();
    CHECK_PIXEL(8,16,expected(1/std::sqrt(14.0f)));CHECK_PIXEL(24,16,expected(1/std::sqrt(14.0f)));
    const auto slope=pixels;
    RenderLighting::SetTerrainRelight(device,false);draw();CHECK_PIXEL(16,16,0xff202020);
    CHECK(pixels!=slope);
    // All shipped ground and road programs read the same independent t4 resource.
    IDirect3DTexture9 *white=make_texture(device,1,1,D3DFMT_A8R8G8B8,&WHITE,sizeof(WHITE));
    for(unsigned s=0;s<5;++s)device->SetTexture(s,white);
    const RenderUInt32 tokens[]={0xffff0101u,0x0000ffffu};IDirect3DPixelShader9 *shader=nullptr;
    CHECK(device->CreatePixelShader(tokens,&shader)==D3D_OK);device->SetPixelShader(shader);
    RenderLighting::SetTerrainRelight(device,true);
    for (const char *name:{"terrain.pso","terrainnoise.pso","terrainnoise2.pso","fterrain.pso",
            "fterrain0.pso","fterrainnoise.pso","fterrainnoise2.pso","roadnoise2.pso"}) {
        PosixDevice_Name_Shader(shader,name);draw();CHECK_PIXEL(16,16,expected(1/std::sqrt(14.0f)));
    }
    // Deform the same map dimensions. The next upload must replace the old texture immediately.
    std::memset(heights,90,sizeof(heights));CHECK(RenderLighting::SetTerrainHeights(device,heights,8,8));
    draw();CHECK_PIXEL(16,16,expected(1));CHECK(pixels!=slope);
    {
        // An 8x8 relief with encoded slope .25 covers two world units: its
        // gradient is .25 * 8 * .35 / 2 = .35. The flat height map isolates
        // the atlas-derived normal from the independent terrain-height normal.
        unsigned char relief[8*8*4];
        for(unsigned i=0;i<64;++i) {
            relief[4*i]=128;relief[4*i+1]=128;relief[4*i+2]=128;relief[4*i+3]=255;
        }
        CHECK(RenderLighting::SetTerrainReliefMap(device,nullptr,0,0));
        CHECK(!RenderLighting::HoldsTerrainRelief(device));
        RenderLighting::SetTerrainRelief(device,true);draw();CHECK_PIXEL(16,16,expected(1));
        CHECK(RenderLighting::SetTerrainReliefMap(device,relief,8,8));
        CHECK(RenderLighting::HoldsTerrainRelief(device));
        draw();CHECK_PIXEL(16,16,expected(1));const auto flatRelief=pixels;
        for(unsigned i=0;i<64;++i)relief[4*i]=255;
        CHECK(RenderLighting::SetTerrainReliefMap(device,relief,8,8));
        const uint32_t bumped=expected(1/std::sqrt(1+.35f*.35f));
        // The three blended terrain programs and the road's one-layer program
        // must all bind the native relief at t10, with the atlas sampler's state.
        for(const char *name:{"terrain.pso","terrainnoise.pso","terrainnoise2.pso","roadnoise2.pso"}) {
            PosixDevice_Name_Shader(shader,name);draw();CHECK_PIXEL(16,16,bumped);
        }
        const auto reliefPixels=pixels;CHECK(reliefPixels!=flatRelief);
        RenderLighting::SetTerrainRelief(device,false);draw();CHECK(pixels==flatRelief);
        RenderLighting::SetTerrainRelief(device,true);draw();CHECK(pixels==reliefPixels);
        // Flat-terrain programs have no atlas relief contract, even while enabled.
        PosixDevice_Name_Shader(shader,"fterrain.pso");draw();CHECK_PIXEL(16,16,expected(1));
        device->SetPixelShader(nullptr);draw();CHECK_PIXEL(16,16,bumped);
        device->SetTexture(0,nullptr);draw();CHECK_PIXEL(16,16,expected(1));
        device->SetTexture(0,white);
        RenderLighting::SetTerrainRelight(device,false);draw();CHECK_PIXEL(16,16,0xff202020);
        RenderLighting::SetTerrainRelight(device,true);draw();CHECK_PIXEL(16,16,bumped);
        device->SetPixelShader(shader);PosixDevice_Name_Shader(shader,"roadnoise2.pso");
        // A rejected replacement must exclude the previous map's atlas, rather
        // than leave a valid-looking relief from the old map attached.
        CHECK(!RenderLighting::SetTerrainReliefMap(device,relief,0,8));
        CHECK(!RenderLighting::HoldsTerrainRelief(device));draw();CHECK_PIXEL(16,16,expected(1));
        CHECK(RenderLighting::SetTerrainReliefMap(device,relief,8,8));
        RenderLighting::SetTerrainRelief(device,true);
        // Record against one map, replace it before submission, then draw the
        // new one. The left reader must retain the old resource and the right
        // reader must see the replacement, without a readback between them.
        CHECK(device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,BLUE,1,0)==D3D_OK);
        D3DVIEWPORT9 left={0,0,TARGET_SIZE/2,TARGET_SIZE,0,1},right={TARGET_SIZE/2,0,TARGET_SIZE/2,TARGET_SIZE,0,1};
        device->SetViewport(&left);
        CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,ground,sizeof(V))==D3D_OK);
        for(unsigned i=0;i<64;++i)relief[4*i]=128;
        CHECK(RenderLighting::SetTerrainReliefMap(device,relief,8,8));
        device->SetViewport(&right);
        CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,ground,sizeof(V))==D3D_OK);
        read_back(device);CHECK_PIXEL(8,16,bumped);CHECK_PIXEL(24,16,expected(1));
        device->SetViewport(&whole);
        // Two constant atlas coordinates isolate height bias from bump. Red
        // samples height 1, green height -.5/127; the vertex weight is 128/255.
        V savedGround[6];std::memcpy(savedGround,ground,sizeof(ground));
        for(V &v:ground) {v.colour=0x80202020;v.u=.75f;v.v=.5f;v.s=.25f;v.t=.5f;}
        for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x)relief[4*(y*8+x)+2]=x<4?0:255;
        IDirect3DTexture9 *red=make_texture(device,1,1,D3DFMT_A8R8G8B8,&RED,sizeof(RED));
        IDirect3DTexture9 *green=make_texture(device,1,1,D3DFMT_A8R8G8B8,&GREEN,sizeof(GREEN));
        device->SetTexture(0,red);device->SetTexture(1,green);PosixDevice_Name_Shader(shader,"terrain.pso");
        CHECK(RenderLighting::SetTerrainReliefMap(device,relief,8,8));
        const auto blended=[](float weight) {
            const unsigned r=unsigned(std::lround((32+255*.6f)*(1-weight)));
            const unsigned g=unsigned(std::lround((32+255*.4f)*weight));
            return 0xff000000u|(r<<16)|(g<<8);
        };
        const float weight=128/255.0f;
        const float biased=weight+(-.5f/127-1)*weight*(1-weight);
        RenderLighting::SetTerrainRelief(device,false);draw();CHECK_PIXEL(16,16,blended(weight));
        const auto unbiassed=pixels;
        RenderLighting::SetTerrainRelief(device,true);draw();CHECK_PIXEL(16,16,blended(biased));
        CHECK(pixels!=unbiassed);
        // Atlas replacement is copied from caller storage, not borrowed.
        std::memset(relief,0,sizeof(relief));draw();CHECK_PIXEL(16,16,blended(biased));
        RenderLighting::SetTerrainRelief(device,false);draw();CHECK(pixels==unbiassed);
        device->SetTexture(0,white);device->SetTexture(1,white);red->Release();green->Release();
        std::memcpy(ground,savedGround,sizeof(ground));PosixDevice_Name_Shader(shader,"roadnoise2.pso");
        CHECK(RenderLighting::SetTerrainReliefMap(device,nullptr,0,0));
        CHECK(!RenderLighting::HoldsTerrainRelief(device));
    }
    light[12]=1;light[36]=.6f;light[37]=.8f;light[38]=1;light[39]=2;
    RenderLighting::SetTerrainLight(device,light);draw();
    // z=.4 gives a half-depth fade, applied to the ambient+sun sum exactly once.
    const uint32_t wet=0xff000000u|(unsigned(std::lround((32+255*.6f)*.8f))<<16)
        |(unsigned(std::lround((32+255*.4f)*.9f))<<8)|unsigned(std::lround(32+255*.2f));
    CHECK_PIXEL(16,16,wet);light[12]=0;RenderLighting::SetTerrainLight(device,light);
    // A quadratic height field has exact Catmull-Rom derivative 2*x in its interior.
    // This distinguishes the actual reconstructed world point, including shifted viewport/depth.
    for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x)heights[y*8+x]=80+x*x;
    CHECK(RenderLighting::SetTerrainHeights(device,heights,8,8));
    D3DMATRIX view=identity,projection=identity;view._41=.25f;projection._11=.8f;
    device->SetTransform(D3DTS_VIEW,&view);device->SetTransform(D3DTS_PROJECTION,&projection);
    D3DVIEWPORT9 partial={3,5,24,20,.2f,.8f};device->SetViewport(&partial);draw();
    for(unsigned x:{8u,16u,24u}) {
        const float worldX=(2.0f*(x-partial.X)/partial.Width-1)/projection._11-view._41;
        const float derivative=2*(worldX+4);
        CHECK_PIXEL(x,15,expected(1/std::sqrt(1+derivative*derivative)));
    }
    CHECK_PIXEL(1,15,BLUE);
    // The scope turns off before model draws; no terrain light or material slot leaks out.
    RenderLighting::SetTerrainRelight(device,false);device->SetPixelShader(nullptr);
    for(unsigned s=0;s<5;++s)device->SetTexture(s,nullptr);
    device->SetTransform(D3DTS_VIEW,&identity);device->SetTransform(D3DTS_PROJECTION,&identity);
    device->SetViewport(&whole);draw();CHECK_PIXEL(16,16,0xff202020);
    CHECK(device->Begin_Sun_Shadow(32));RenderLighting::SetTerrainRelight(device,true);
    CHECK(device->End_Sun_Shadow());draw();CHECK_PIXEL(16,16,0xff202020); // capture restored off
    // Attachment reset retains managed map data but clears the active draw scope.
    RenderLighting::SetTerrainRelight(device,true);
    unsigned char resetRelief[4]={255,128,128,255};
    CHECK(RenderLighting::SetTerrainReliefMap(device,resetRelief,1,1));
    RenderLighting::SetTerrainRelief(device,true);
    D3DPRESENT_PARAMETERS parameters={};parameters.BackBufferWidth=parameters.BackBufferHeight=TARGET_SIZE;
    parameters.BackBufferFormat=D3DFMT_X8R8G8B8;parameters.Windowed=1;
    parameters.EnableAutoDepthStencil=1;parameters.AutoDepthStencilFormat=D3DFMT_D24S8;
    CHECK(device->Reset(&parameters)==D3D_OK);CHECK(RenderLighting::HoldsTerrainHeights(device));
    CHECK(!RenderLighting::HoldsTerrainRelief(device));
    draw();CHECK_PIXEL(16,16,0xff202020);
    RenderLighting::SetTerrainRelight(device,true);draw();CHECK(at(16,16)!=0xff202020);
    CHECK(RenderLighting::SetTerrainHeights(device,nullptr,0,0));CHECK(!RenderLighting::HoldsTerrainHeights(device));
    draw();CHECK_PIXEL(16,16,0xff202020);
    shader->Release();white->Release();device->SetRenderState(D3DRS_CULLMODE,D3DCULL_CCW);
    printf("terrain sun: analytic slope/flat/deformation, ground relief bump/blend/queued replacement, all ground programs, no-shadow viewport, model scope, capture and reset checked\n");
}

static void check_sun_trees(PosixDevice9 *device, bool grass = false)
{
    const char *mode=getenv("ZH_SUN_SHADOW_MODE");
    const bool hadMode=mode!=nullptr;const std::string savedMode=mode?mode:"";
    setenv("ZH_SUN_SHADOW_MODE","mapped",1);
    {
    SunShadow::SceneScope scene(device,true);
    D3DMATRIX identity={};identity._11=identity._22=identity._33=identity._44=1;
    for(auto transform:{D3DTS_WORLD,D3DTS_VIEW,D3DTS_PROJECTION}) device->SetTransform(transform,&identity);
    begin(device,BLUE);
    device->SetRenderState(D3DRS_ZENABLE,1);device->SetRenderState(D3DRS_ZWRITEENABLE,1);
    device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,0);
    device->SetRenderState(D3DRS_ALPHATESTENABLE,1);
    device->SetRenderState(D3DRS_ALPHAFUNC,D3DCMP_GREATEREQUAL);
    device->SetRenderState(D3DRS_ALPHAREF,96);
    const uint32_t leaf[]={WHITE,0x00ffffff};
    IDirect3DTexture9 *texture=make_texture(device,2,1,D3DFMT_A8R8G8B8,leaf,sizeof(leaf));
    device->SetTexture(0,texture);
    device->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_POINT);
    device->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
    device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE);
    device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);
    device->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE);
    device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_MODULATE);
    device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);
    device->SetTextureStageState(0,D3DTSS_ALPHAARG2,D3DTA_DIFFUSE);
    device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
    const RenderUInt32 tokens[]={0xfffe0101u,0x0000ffffu};
    IDirect3DVertexShader9 *shader=nullptr;
    CHECK(device->CreateVertexShader(tokens,&shader)==D3D_OK);
    PosixDevice_Name_Shader(shader,grass ? "grass.vso" : "trees.vso");device->SetVertexShader(shader);
    device->SetFVF(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1);
    device->SetVertexShaderConstantF(4,&identity._11,4);
    const float grassFocus[]={0,0,0,100},grassFade[]={1,0,0,0};
    device->SetVertexShaderConstantF(19,grassFocus,1);device->SetVertexShaderConstantF(20,grassFade,1);
    const float sway[]={1,0,0,0};device->SetVertexShaderConstantF(9,sway,1);
    const float noSway[]={0,0,0,0};device->SetVertexShaderConstantF(8,noSway,1);
    struct TreeVertex {float x,y,z,type,shade,base;uint32_t color;float u,v;};
    TreeVertex leafQuad[]={
        {-.75f,.5f,.25f,1,1,0,WHITE,0,0},{.25f,.5f,.25f,1,1,0,WHITE,1,0},
        {-.75f,-.5f,.25f,1,1,0,WHITE,0,1},{.25f,.5f,.25f,1,1,0,WHITE,1,0},
        {.25f,-.5f,.25f,1,1,0,WHITE,1,1},{-.75f,-.5f,.25f,1,1,0,WHITE,0,1}};

    // Compare actual colour coverage with the mapped sun's alpha silhouette at opposite wind
    // phases. A submerged leaf must remain still; an exposed one moves fully; a waterline leaf
    // moves half as far. The texture's transparent half must stay empty in both passes.
    for (int exposure=0; exposure<3; ++exposure) {
        const float windWeight=exposure*.5f;
        const float payload=TreeWaterSway::pack(1,true,.25f,.25f-exposure*1.5f);
        for (auto &v:leafQuad) v.type=payload;
        for (float phase:{-1.0f,1.0f}) {
            const float wind[]={phase,0,0,0};device->SetVertexShaderConstantF(9,wind,1);
            device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,BLUE,1,0);
            device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,leafQuad,sizeof(TreeVertex));read_back(device);
            std::vector<bool> colourCoverage(TARGET_SIZE*TARGET_SIZE);
            for (unsigned y=0;y<TARGET_SIZE;++y) for (unsigned x=0;x<TARGET_SIZE;++x)
                colourCoverage[y*TARGET_SIZE+x]=near_colour(at(x,y),WHITE);
            CHECK(SunShadow::Begin(device,32));
            device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,leafQuad,sizeof(TreeVertex));
            CHECK(SunShadow::End(device));
            std::vector<float> map;CHECK(device->Read_Sun_Shadow(map));
            CHECK(map.size()==TARGET_SIZE*TARGET_SIZE);
            if (map.size()==TARGET_SIZE*TARGET_SIZE) {
                for (unsigned p=0;p<map.size();++p) CHECK(colourCoverage[p]==(map[p]<1));
                const int shift=int(phase*windWeight*4);
                for (int x=0;x<32;++x)
                    CHECK((map[16*32+x]<1)==(x>=4+shift && x<12+shift));
            }
        }
    }

    // A flat silhouette must keep its sun projection when wind is suppressed, and include
    // the visible branch's vertical drop when wind remains. Compare against CPU-projected
    // geometry through the same rasterizer, rather than duplicating the shader interpolation.
    for (int exposure=0; exposure<3; ++exposure) {
        const float windWeight=exposure*.5f,stretch=.5f,windX=.75f,windZ=-.25f;
        const float flat[]={stretch,0,-1,0};
        const auto projected=TreeWaterSway::silhouette(stretch,0,windX,0,windZ);
        const float flatWind[]={projected.x,projected.y,projected.z,0};
        device->SetVertexShaderConstantF(8,flat,1);device->SetVertexShaderConstantF(9,flatWind,1);
        for (auto &v:leafQuad) v.type=TreeWaterSway::pack(1,true,v.z,v.z-exposure*1.5f);
        device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,BLUE,1,0);
        device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,leafQuad,sizeof(TreeVertex));read_back(device);
        const auto silhouette=pixels;
        TreeVertex reference[6];
        for (int i=0;i<6;++i) {
            reference[i]=leafQuad[i];
            const float height=reference[i].z-reference[i].base;
            reference[i].x+=height*windX*windWeight;
            reference[i].z+=height*windZ*windWeight;
            reference[i].x+=(reference[i].z-reference[i].base)*stretch;
            reference[i].z=reference[i].base;
            reference[i].type=0;
        }
        device->SetVertexShaderConstantF(8,noSway,1);
        device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,BLUE,1,0);
        device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,reference,sizeof(TreeVertex));read_back(device);
        CHECK(pixels==silhouette);
    }
    for (auto &v:leafQuad) v.type=1;
    device->SetVertexShaderConstantF(9,sway,1);
    CHECK(SunShadow::Begin(device,32));
    device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,leafQuad,sizeof(TreeVertex));
    CHECK(SunShadow::End(device));
    std::vector<float> depth;CHECK(device->Read_Sun_Shadow(depth));
    if(depth.size()==32*32) {
        CHECK(depth[16*32+6]==1); // unswayed location is now clear
        CHECK(depth[16*32+12]>.249f && depth[16*32+12]<.251f);
        CHECK(depth[16*32+20]==1); // transparent half of the displaced leaf
    }
    CHECK(SunShadow::Parameters(device,0,.5f,0,0,0,1,0));
    device->SetTexture(0,nullptr);
    device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG2);
    device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG2);
    for(auto &v:leafQuad) {v.x=(v.x+.75f)*2-1;v.y*=2;v.z=.75f;v.type=0;}
    device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,BLUE,1,0);
    device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,leafQuad,sizeof(TreeVertex));read_back(device);
    CHECK_PIXEL(12,16,0xff808080);CHECK_PIXEL(20,16,WHITE);
    if (grass) {
        // The grass shader no longer folds blades to their roots at a camera radius.
        // The old distance constant must leave the mapped depth at the authored height.
        const float outside[]={0,0,0,-1};device->SetVertexShaderConstantF(19,outside,1);
        CHECK(SunShadow::Begin(device,32));
        device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,leafQuad,sizeof(TreeVertex));
        CHECK(SunShadow::End(device));CHECK(device->Read_Sun_Shadow(depth));
        if (depth.size()==32*32) CHECK(std::abs(depth[16*32+16]-.75f)<.00001f);
    }
    device->SetVertexShader(nullptr);shader->Release();texture->Release();
    device->SetRenderState(D3DRS_ALPHATESTENABLE,0);
    device->SetRenderState(D3DRS_CULLMODE,D3DCULL_CCW);
    }
    if(hadMode) setenv("ZH_SUN_SHADOW_MODE",savedMode.c_str(),1);else unsetenv("ZH_SUN_SHADOW_MODE");
    printf("sun %s: dry/partial/submerged wind, matching colour/depth and projected silhouettes, alpha gaps and receiving checked\n",grass?"grass":"trees");
}

// Exercise the production water program through the device, including its array-typed
// analytic fallback, native depth/smoke bindings and the shoreline receiver exclusion.
static void check_sun_water(PosixDevice9 *device)
{
    const char *mode=getenv("ZH_SUN_SHADOW_MODE");const bool had=mode!=nullptr;
    const std::string saved=mode?mode:"";setenv("ZH_SUN_SHADOW_MODE","mapped",1);
    {
    SunShadow::SceneScope scene(device,true);
    D3DMATRIX identity={};identity._11=identity._22=identity._33=identity._44=1;
    for(auto transform:{D3DTS_WORLD,D3DTS_VIEW,D3DTS_PROJECTION})device->SetTransform(transform,&identity);
    D3DMATRIX camera=identity;camera._33=-1;camera._43=2;
    device->SetTransform(D3DTS_VIEW,&camera);device->SetTransform(D3DTS_PROJECTION,&camera);
    begin(device,BLUE);
    device->SetRenderState(D3DRS_ZENABLE,1);device->SetRenderState(D3DRS_ZWRITEENABLE,1);
    device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,0);device->SetRenderState(D3DRS_ALPHATESTENABLE,0);
    device->SetPixelShader(nullptr);device->SetVertexShader(nullptr);
    struct V {float x,y,z;uint32_t colour;float uv[8];};
    V vertices[]={{-1,1,.25f,WHITE,{}},{0,1,.25f,WHITE,{}},{-1,-1,.25f,WHITE,{}},
        {0,1,.25f,WHITE,{}},{0,-1,.25f,WHITE,{}},{-1,-1,.25f,WHITE,{}}};
    device->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE|D3DFVF_TEX4);
    CHECK(SunShadow::Begin(device,32));device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,vertices,sizeof(V));
    CHECK(SunShadow::End(device));
    // Capture in one view, then receive through a translated, scaled view. The scene's
    // clip-to-sun matrix is non-symmetric: the blocker's world x=0 edge now lands at
    // screen x=20. An accidentally column-major upload leaves it near x=16 instead.
    D3DMATRIX sceneView = camera;
    sceneView._11 = .8f;
    sceneView._41 = .25f;
    device->SetTransform(D3DTS_VIEW, &sceneView);
    for(auto &v:vertices) {v.x=v.x*2+1;v.z=.75f;v.uv[3]=.75f;}
    const RenderUInt32 tokens[]={0xffff0101u,0x0000ffffu};IDirect3DPixelShader9 *shader=nullptr;
    CHECK(device->CreatePixelShader(tokens,&shader)==D3D_OK);
    const float constants[7][4]={{0,0,0,.75f},{0,0,1,1},{0,0,1,0},{1,1,1,1},{0,1,1,0},{20,1,0,0},{0,0,0,0}};
    device->SetPixelShaderConstantF(1,&constants[0][0],7);
    for(unsigned stage=0;stage<16;++stage)device->SetTexture(stage,nullptr);
    const auto render=[&](float strength) {
        CHECK(SunShadow::Parameters(device,0,strength,0,0,0,1,0));
        device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,BLUE,1,0);
        CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,vertices,sizeof(V))==D3D_OK);
        read_back(device);return pixels;
    };
    for(const char *name:{"trapezoid water ps.1.1","river water ps.1.1"}) {
        PosixDevice_Name_Shader(shader,name);device->SetPixelShader(shader);
        const auto lit=render(0),shadow=render(.8f);
        unsigned darkened=0, translatedShadow=0;
        for(unsigned y=8;y<24;++y)for(unsigned x=4;x<28;++x)for(unsigned c=0;c<3;++c) {
            const unsigned at=(y*TARGET_SIZE+x)*4+c;
            if(x<12 && shadow[at]+2<lit[at]) ++darkened;
            if(x>=17 && x<=18 && shadow[at]+2<lit[at]) ++translatedShadow;
            if(x>20) CHECK(shadow[at]==lit[at]);
        }
        if(darkened<=100)printf("water %s: darkened %u, lit=%u,%u,%u shadow=%u,%u,%u\n",name,darkened,lit[(16*TARGET_SIZE+8)*4],lit[(16*TARGET_SIZE+8)*4+1],lit[(16*TARGET_SIZE+8)*4+2],shadow[(16*TARGET_SIZE+8)*4],shadow[(16*TARGET_SIZE+8)*4+1],shadow[(16*TARGET_SIZE+8)*4+2]);
        CHECK(darkened>100);
        CHECK(translatedShadow>24);
        {SunShadow::ReceiverExclusion exclusion(device);CHECK(render(.8f)==lit);}
    }
    device->SetPixelShader(nullptr);shader->Release();device->SetRenderState(D3DRS_CULLMODE,D3DCULL_CCW);
    }
    if(had)setenv("ZH_SUN_SHADOW_MODE",saved.c_str(),1);else unsetenv("ZH_SUN_SHADOW_MODE");
    printf("sun water: flat/river production receivers, translated/scaled camera and shadow edge, lit region, explicit exclusion and analytic array fallback checked\n");
}

static void check_sun_reset(PosixDevice9 *device)
{
    const char *oldMode=getenv("ZH_SUN_SHADOW_MODE");
    const std::string savedMode=oldMode ? oldMode : "";
    const bool hadMode=oldMode!=NULL;
    setenv("ZH_SUN_SHADOW_MODE","mapped",1);
    begin(device,BLUE);
    CHECK(SunShadow::Begin(device,32)); CHECK(SunShadow::End(device));
    CHECK(SunShadow::Parameters(device,0,.5f,0,0,0,1,0));
    CHECK(SunShadow::OwnsSceneShadows(device));
    // Keep work queued against the old scene allocation while Reset drains it.
    ScreenVertex vertices[6]; quad(vertices,0,0,32,32,.5f,RED);
    CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,vertices,sizeof(vertices[0]))==D3D_OK);
    D3DPRESENT_PARAMETERS original=device->Get_Present_Parameters(), resized=original;
    resized.BackBufferWidth=48; resized.BackBufferHeight=40;
    CHECK(device->Reset(&resized)==D3D_OK);
    std::vector<float> depth;
    CHECK(!device->Read_Sun_Shadow(depth)); CHECK(!SunShadow::OwnsSceneShadows(device));
    CHECK(!SunShadow::Parameters(device,0,.5f,0,0,0,1,0));
    D3DVIEWPORT9 viewport; device->GetViewport(&viewport);
    CHECK(viewport.Width==48 && viewport.Height==40);
    begin(device,GREEN);
    CHECK(SunShadow::Begin(device,64)); CHECK(SunShadow::End(device));
    CHECK(SunShadow::Parameters(device,0,.5f,0,0,0,1,0));
    CHECK(SunShadow::OwnsSceneShadows(device));
    CHECK(device->Read_Sun_Shadow(depth)); CHECK(depth.size()==64*64);
    for(float value:depth) CHECK(value==1.0f);
    std::vector<uint8_t> resizedPixels;
    CHECK(device->Get_Gpu()->Read_Back(device->Get_Gpu()->Back_Buffer(),48,40,resizedPixels));
    for(size_t i=0;i<resizedPixels.size();i+=4)
        CHECK(resizedPixels[i]==0 && resizedPixels[i+1]==255 && resizedPixels[i+2]==0 && resizedPixels[i+3]==255);
    CHECK(device->Reset(&original)==D3D_OK);
    CHECK(!SunShadow::OwnsSceneShadows(device));
    if(hadMode) setenv("ZH_SUN_SHADOW_MODE",savedMode.c_str(),1); else unsetenv("ZH_SUN_SHADOW_MODE");
    printf("sun reset: pending work drained, stale capture invalidated, resized capture and scene verified\n");
}

static PosixDevice9 *sun_fault_device(IDirect3D9 *adapter)
{
    D3DPRESENT_PARAMETERS parameters={};
    parameters.BackBufferWidth=parameters.BackBufferHeight=TARGET_SIZE;
    parameters.BackBufferFormat=D3DFMT_X8R8G8B8;
    parameters.Windowed=parameters.EnableAutoDepthStencil=1;
    parameters.AutoDepthStencilFormat=D3DFMT_D24S8;
    IDirect3DDevice9 *created=NULL;
    CHECK(adapter->CreateDevice(0,D3DDEVTYPE_HAL,NULL,0,&parameters,&created)==D3D_OK);
    if(!created) return NULL;
    PosixDevice9 *device=static_cast<PosixDevice9*>(created);
    if(device->Create_Gpu_Frame(true)!=D3D_OK) { CHECK(false);device->Release();return NULL; }
    begin(device,BLUE);
    D3DMATRIX identity={};identity._11=identity._22=identity._33=identity._44=1;
    device->SetTransform(D3DTS_WORLD,&identity);device->SetTransform(D3DTS_VIEW,&identity);
    device->SetTransform(D3DTS_PROJECTION,&identity);
    device->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE);
    device->SetRenderState(D3DRS_ZENABLE,1);device->SetRenderState(D3DRS_ZWRITEENABLE,1);
    device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
    device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
    device->SetRenderState(D3DRS_ALPHATESTENABLE,0);device->SetRenderState(D3DRS_ALPHABLENDENABLE,0);
    return device;
}

static void check_dynamic_vertex_staging_reuse(IDirect3D9 *adapter)
{
    const char *option = getenv("ZH_GPU_VERTEX_STAGING_PROFILE");
    const bool hadOption = option != NULL;
    const std::string savedOption = option ? option : "";
    setenv("ZH_GPU_VERTEX_STAGING_PROFILE", "1", 1);
    PosixDevice9 *device = sun_fault_device(adapter);
    if (hadOption)
        setenv("ZH_GPU_VERTEX_STAGING_PROFILE", savedOption.c_str(), 1);
    else
        unsetenv("ZH_GPU_VERTEX_STAGING_PROFILE");
    if (!device)
        return;
    begin(device, BLUE);
    ScreenVertex vertices[24];
    quad(vertices, 0, 0, 32, 32, .5f, RED);
    quad(vertices + 6, 16, 0, 32, 16, .5f, YELLOW);
    quad(vertices + 12, 0, 16, 16, 32, .5f, GREEN);
    quad(vertices + 18, 16, 16, 32, 32, .5f, WHITE);
    IDirect3DVertexBuffer9 *buffer = NULL;
    IDirect3DIndexBuffer9 *indices = NULL;
    void *data = NULL;
    CHECK(device->CreateVertexBuffer(sizeof(vertices), D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC, SCREEN_FVF,
        D3DPOOL_DEFAULT, &buffer, NULL) == D3D_OK);
    CHECK(device->CreateIndexBuffer(24 * sizeof(uint16_t), 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &indices,
        NULL) == D3D_OK);
    if (!buffer || !indices) {
        if (buffer)
            buffer->Release();
        if (indices)
            indices->Release();
        device->Release();
        return;
    }
    CHECK(buffer->Lock(0, 0, &data, D3DLOCK_DISCARD) == D3D_OK);
    memcpy(data, vertices, sizeof(vertices));
    CHECK(buffer->Unlock() == D3D_OK);
    CHECK(indices->Lock(0, 0, &data, 0) == D3D_OK);
    for (unsigned i = 0; i < 24; ++i)
        static_cast<uint16_t *>(data)[i] = uint16_t(i);
    CHECK(indices->Unlock() == D3D_OK);
    device->SetStreamSource(0, buffer, 0, sizeof(ScreenVertex));
    device->SetIndices(indices);
    auto draw = [&](int base, unsigned minimum, unsigned count, unsigned first, unsigned primitives, bool hit) {
        const auto before = device->Vertex_Staging_Statistics();
        CHECK(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, base, minimum, count, first, primitives) == D3D_OK);
        const auto after = device->Vertex_Staging_Statistics();
        CHECK(after.hits == before.hits + (hit ? 1 : 0));
        CHECK(after.copies == before.copies + (hit ? 0 : 1));
    };
    draw(0, 6, 6, 6, 2, false);
    draw(0, 6, 6, 9, 1, true);
    draw(0, 6, 6, 6, 2, true);
    CHECK(buffer->AddRef() == 4);
    CHECK(buffer->Release() == 3); // caller, stream and retained staging owner
    read_back(device);
    CHECK_PIXEL(24, 8, YELLOW);
    CHECK_PIXEL(8, 8, BLUE);
    // A readback submits the arena; identical data must be staged again in the new batch.
    draw(0, 6, 6, 6, 2, false);
    draw(0, 6, 6, 9, 1, true);
    CHECK(buffer->Lock(6 * sizeof(ScreenVertex), 6 * sizeof(ScreenVertex), &data, D3DLOCK_NOOVERWRITE) == D3D_OK);
    quad(static_cast<ScreenVertex *>(data), 0, 16, 16, 32, .5f, GREEN);
    CHECK(buffer->Unlock() == D3D_OK);
    draw(0, 6, 6, 6, 2, false);
    draw(0, 6, 6, 6, 2, true);
    // Writes during one still-open lock have the SAME version. Both draws bypass
    // the cache and preserve their own copied pixels; unlocking then misses once.
    CHECK(buffer->Lock(6 * sizeof(ScreenVertex), 6 * sizeof(ScreenVertex), &data, D3DLOCK_NOOVERWRITE) == D3D_OK);
    quad(static_cast<ScreenVertex *>(data), 0, 0, 16, 16, .5f, RED);
    draw(0, 6, 6, 6, 2, false);
    quad(static_cast<ScreenVertex *>(data), 16, 16, 32, 32, .5f, WHITE);
    draw(0, 6, 6, 6, 2, false);
    CHECK(buffer->Unlock() == D3D_OK);
    draw(0, 6, 6, 6, 2, false);
    draw(0, 6, 6, 6, 2, true);
    read_back(device);
    CHECK_PIXEL(24, 8, YELLOW);
    CHECK_PIXEL(8, 24, GREEN);
    CHECK_PIXEL(8, 8, RED);
    CHECK_PIXEL(24, 24, WHITE);
    draw(0, 6, 6, 6, 2, false);
    CHECK(buffer->Lock(0, 0, &data, D3DLOCK_READONLY) == D3D_OK);
    draw(0, 6, 6, 6, 2, false);
    CHECK(buffer->Unlock() == D3D_OK);
    draw(0, 6, 6, 6, 2, true);
    // A failed stage cannot install a range or poison the preceding cached range.
    device->Fail_Next_Vertex_Stage_For_Test();
    const auto beforeFailure = device->Vertex_Staging_Statistics();
    const auto beforeDraws = device->Draws_Recorded();
    CHECK(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 12, 6, 12, 2) == D3DERR_OUTOFVIDEOMEMORY);
    CHECK(device->Draws_Recorded() == beforeDraws);
    CHECK(device->Vertex_Staging_Statistics().copies == beforeFailure.copies);
    draw(0, 6, 6, 6, 2, true);
    draw(0, 12, 6, 12, 2, false); // size and skipped prefix change
    draw(6, 6, 6, 6, 2, false); // physical source start changes
    device->SetStreamSource(0, buffer, 6 * sizeof(ScreenVertex), sizeof(ScreenVertex));
    draw(0, 6, 6, 6, 2, true); // identical physical range through a different stream/base pair
    draw(0, 0, 12, 0, 2, false); // same byte start/size, different skipped-prefix offset
    // User memory is never eligible, even when its contents match a retained VB.
    const auto userBefore = device->Vertex_Staging_Statistics();
    CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(ScreenVertex)) == D3D_OK);
    CHECK(device->Vertex_Staging_Statistics().hits == userBefore.hits
        && device->Vertex_Staging_Statistics().copies == userBefore.copies);
    // A valid different FVF/stride must not reuse the old byte range. Point draws
    // read only the common first position/colour, avoiding layout reinterpretation.
    device->SetStreamSource(0, buffer, 0, sizeof(ScreenVertex));
    auto strideBefore = device->Vertex_Staging_Statistics();
    CHECK(device->DrawPrimitive(D3DPT_POINTLIST, 0, 1) == D3D_OK);
    CHECK(device->Vertex_Staging_Statistics().copies == strideBefore.copies + 1);
    device->SetFVF(SCREEN_FVF | D3DFVF_SPECULAR);
    device->SetStreamSource(0, buffer, 0, sizeof(ScreenVertex) + 4);
    strideBefore = device->Vertex_Staging_Statistics();
    CHECK(device->DrawPrimitive(D3DPT_POINTLIST, 0, 1) == D3D_OK);
    CHECK(device->Vertex_Staging_Statistics().copies == strideBefore.copies + 1);
    device->SetFVF(SCREEN_FVF);
    device->SetStreamSource(0, buffer, 0, sizeof(ScreenVertex));
    draw(0, 6, 6, 6, 2, false);
    const auto stats = device->Vertex_Staging_Statistics();
    CHECK(stats.hits > 6 && stats.reusedBytes > 0 && stats.copiedBytes > stats.reusedBytes);
    // Stream/caller release leaves exactly the retained owner; a failed reset
    // preserves it, while a successful reset drops it before lifecycle teardown.
    device->SetStreamSource(0, NULL, 0, 0);
    CHECK(buffer->Release() == 1);
    CHECK(device->Has_Staged_Vertex_For_Test());
    CHECK(buffer->AddRef() == 2);
    CHECK(buffer->Release() == 1);
    auto parameters = device->Get_Present_Parameters(), invalid = parameters;
    invalid.BackBufferWidth = 0;
    CHECK(device->Reset(&invalid) == D3DERR_INVALIDCALL &&device->Has_Staged_Vertex_For_Test());
    CHECK(device->Reset(&parameters) == D3D_OK && !device->Has_Staged_Vertex_For_Test());
    device->SetIndices(NULL);
    indices->Release();
    CHECK(device->Draw_Refusals().empty());
    device->Release();
    printf("dynamic VB staging: exact indexed pixels, repeated range, write/open/readonly locks, failed staging, physical range/prefix/stride, batch and retained-owner reset checked\n");
}

// Exercise preparation through the actual D3D9 draw resolver. With zero FFT damping,
// the wrapped vertex program must replace z=.75 by the metadata base level .25.
// Depth readback therefore distinguishes the real FFT pipeline from analytic fallback.
static void check_prepared_water_fft(IDirect3D9 *adapter)
{
    const char *option=getenv("ZH_WATER_FFT");const bool hadOption=option!=NULL;
    const std::string savedOption=option?option:"";
    const auto savedSettings=WaterPerformanceSettings::Applied();
    setenv("ZH_WATER_FFT","1",1);
    PosixDevice9 *device=sun_fault_device(adapter);
    if(!device) {
        WaterPerformanceSettings::Applied()=savedSettings;
        if(hadOption)setenv("ZH_WATER_FFT",savedOption.c_str(),1);else unsetenv("ZH_WATER_FFT");
        return;
    }
    struct V {float x,y,z,nx,ny,nz;uint32_t colour;float u0,v0,damping,level;};
    const V vertices[]={
        {-1,1,.75f,1,0,1,WHITE,0,0,0,.25f},{1,1,.75f,1,0,1,WHITE,0,0,0,.25f},
        {-1,-1,.75f,1,0,1,WHITE,0,0,0,.25f},{1,1,.75f,1,0,1,WHITE,0,0,0,.25f},
        {1,-1,.75f,1,0,1,WHITE,0,0,0,.25f},{-1,-1,.75f,1,0,1,WHITE,0,0,0,.25f}};
    device->SetFVF(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX2);
    const RenderUInt32 tokens[]={0xffff0101u,0x0000ffffu};IDirect3DPixelShader9 *shader=NULL;
    CHECK(device->CreatePixelShader(tokens,&shader)==D3D_OK);
    PosixDevice_Name_Shader(shader,"trapezoid water ps.1.1");device->SetPixelShader(shader);
    const float constants[7][4]={{0,0,0,.25f},{0,0,1,1},{0,0,1,0},{1,1,1,1},
        {0,1,1,0},{20,1,0,0},{0,0,0,0}};
    CHECK(device->SetPixelShaderConstantF(1,&constants[0][0],7)==D3D_OK);
    auto *gpu=device->Get_Gpu();
    CHECK(device->Begin_Prepared_Water_Fft()==0); // optical/height-correction guards
    CHECK(gpu->Ocean_Updates()==0);
    const float context[4]={20,1,1,1};device->SetPixelShaderConstantF(6,context,1);
    const auto clear=[&](){CHECK(device->Clear(0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,BLUE,1,0)==D3D_OK);};
    const auto draw=[&](){CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,vertices,sizeof(V))==D3D_OK);};
    const auto checkDepth=[&](float expected){
        std::vector<float> depth;
        CHECK(gpu->Read_Depth(gpu->Back_Buffer_Target().Depth,TARGET_SIZE,TARGET_SIZE,depth));
        CHECK(depth.size()==TARGET_SIZE*TARGET_SIZE);
        if(depth.size()==TARGET_SIZE*TARGET_SIZE) {
            CHECK(std::fabs(depth[8*TARGET_SIZE+8]-expected)<.001f);
            CHECK(std::fabs(depth[24*TARGET_SIZE+24]-expected)<.001f);
        }
    };
    WaterPerformanceSettings::Applied().requestedFftResolution=128;
    gpu->Fail_Next_Ocean_Rebuild_For_Test();
    CHECK(device->Begin_Prepared_Water_Fft()==0);
    clear();const unsigned fallbackDraws=device->Draws_Recorded();draw();
    CHECK(device->Draws_Recorded()==fallbackDraws+1);checkDepth(.75f);

    WaterPerformanceSettings::Applied().requestedFftResolution=256;
    uint64_t token=device->Begin_Prepared_Water_Fft();CHECK(token!=0);
    CHECK(device->Begin_Prepared_Water_Fft()==0);
    device->End_Prepared_Water_Fft(0);device->End_Prepared_Water_Fft(token+1);
    const auto updates=gpu->Ocean_Updates();
    clear();const unsigned preparedDraws=device->Draws_Recorded();
    device->SetRenderState(D3DRS_FILLMODE,D3DFILL_WIREFRAME);draw();
    device->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,1);
    device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE);device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ZERO);
    // Two independent batches retain the same prepared FFT field and vertex program.
    CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,1,vertices,sizeof(V))==D3D_OK);
    CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,1,vertices+3,sizeof(V))==D3D_OK);
    CHECK(device->Draws_Recorded()==preparedDraws+3);CHECK(gpu->Ocean_Updates()==updates);
    checkDepth(.25f);device->End_Prepared_Water_Fft(token);
    setenv("ZH_WATER_FFT","0",1);clear();draw();checkDepth(.75f); // scope ended; complete fallback remains usable
    setenv("ZH_WATER_FFT","1",1);

    // A legacy heading pointer can exist while its native mirror is unavailable.
    // Preparation may omit broad FFT work, but the unheaded draw must complete it
    // before recording; subsequent batches retain the original prepared scope.
    IDirect3DCubeTexture9 *invalidHeading = NULL;
    CHECK(device->CreateCubeTexture(4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &invalidHeading, NULL) == D3D_OK);
    device->SetTexture(11, invalidHeading);
    const float partialTime[4] = {.75f, 0, 0, .25f};
    device->SetPixelShaderConstantF(1, partialTime, 1);
    token = device->Begin_Prepared_Water_Fft();
    CHECK(token != 0);
    CHECK(gpu->Ocean_Ready_Cascades() == WaterFftSpectrum::HeadedCascades);
    const auto partialGeneration = gpu->Ocean_Generation(), partialUpdates = gpu->Ocean_Updates();
    unsigned completedDraws = device->Draws_Recorded();
    clear();
    const auto partialBatch = gpu->Batch();
    draw();
    CHECK(device->Draws_Recorded() == completedDraws + 1);
    CHECK(gpu->Batch() != partialBatch); // late completion really flushed the mirror retry's batch
    CHECK(gpu->Ocean_Ready_Cascades() == WaterFftSpectrum::AllCascades);
    CHECK(gpu->Ocean_Generation() == partialGeneration && gpu->Ocean_Updates() == partialUpdates + 1);
    completedDraws = device->Draws_Recorded();
    draw();
    CHECK(device->Draws_Recorded() == completedDraws + 1);
    CHECK(gpu->Ocean_Updates() == partialUpdates + 1);
    checkDepth(.25f);
    device->End_Prepared_Water_Fft(token);
    device->SetTexture(11, NULL);
    invalidHeading->Release();

    token=device->Begin_Prepared_Water_Fft();CHECK(token!=0);
    const float later[4]={3,0,0,.25f};device->SetPixelShaderConstantF(1,later,1);
    unsigned before=device->Draws_Recorded();draw();CHECK(device->Draws_Recorded()==before);
    device->End_Prepared_Water_Fft(token);
    token=device->Begin_Prepared_Water_Fft();CHECK(token!=0);
    CHECK(gpu->Prepare_Ocean(4,256)); // a changed resource generation cannot reuse the token
    before=device->Draws_Recorded();draw();CHECK(device->Draws_Recorded()==before);
    device->End_Prepared_Water_Fft(token);
    token=device->Begin_Prepared_Water_Fft();CHECK(token!=0);
    auto parameters=device->Get_Present_Parameters();
    auto invalidParameters=parameters;invalidParameters.BackBufferWidth=0;
    CHECK(device->Reset(&invalidParameters)==D3DERR_INVALIDCALL);
    clear();before=device->Draws_Recorded();draw();CHECK(device->Draws_Recorded()==before+1);
    checkDepth(.25f); // a failed reset preserves the active scope and its bindings
    CHECK(device->Reset(&parameters)==D3D_OK);
    CHECK(device->Reset(&parameters)==D3D_OK); // invalid even if surface addresses are reused
    before=device->Draws_Recorded();draw();CHECK(device->Draws_Recorded()==before);
    device->End_Prepared_Water_Fft(token);
    token=device->Begin_Prepared_Water_Fft();CHECK(token!=0); // reset invalidates only the old scope
    clear();draw();checkDepth(.25f);device->End_Prepared_Water_Fft(token);
    CHECK(device->Draw_Refusals().count("prepared water FFT scope changed before draw")==1);
    device->SetPixelShader(NULL);shader->Release();device->Release();
    WaterPerformanceSettings::Applied()=savedSettings;
    if(hadOption)setenv("ZH_WATER_FFT",savedOption.c_str(),1);else unsetenv("ZH_WATER_FFT");
    printf("prepared water FFT: failed allocation retains analytic depth; prepared program replaces height across batches; fill/blend, nested/stale guards, phase/resource/double-reset invalidation and failed-reset preservation checked\n");
}

static void check_sun_failures(IDirect3D9 *adapter)
{
    const char *oldMode=getenv("ZH_SUN_SHADOW_MODE"),*oldFault=getenv("ZH_TEST_SUN_SHADOW_FAILURE");
    const std::string savedMode=oldMode ? oldMode : "",savedFault=oldFault ? oldFault : "";
    const bool hadMode=oldMode!=NULL,hadFault=oldFault!=NULL;
    setenv("ZH_SUN_SHADOW_MODE","mapped",1);unsetenv("ZH_TEST_SUN_SHADOW_FAILURE");
    struct V {float x,y,z;uint32_t color;};
    const V caster[]={{-1,1,.25f,WHITE},{1,1,.25f,WHITE},{-1,-1,.25f,WHITE},
        {1,1,.25f,WHITE},{1,-1,.25f,WHITE},{-1,-1,.25f,WHITE}};
    const V left[]={{-1,1,.75f,WHITE},{0,1,.75f,WHITE},{-1,-1,.75f,WHITE},
        {0,1,.75f,WHITE},{0,-1,.75f,WHITE},{-1,-1,.75f,WHITE}};
    const V right[]={{0,1,.75f,WHITE},{1,1,.75f,WHITE},{0,-1,.75f,WHITE},
        {1,1,.75f,WHITE},{1,-1,.75f,WHITE},{0,-1,.75f,WHITE}};
    const auto parameters=[](PosixDevice9 *device){return SunShadow::Parameters(device,0,.5f,0,0,0,1,0);};
    for(const char *fault : {"smoke-target","smoke-pipeline"}) {
        PosixDevice9 *smokeDevice=sun_fault_device(adapter);if(!smokeDevice) continue;
        { SunShadow::SceneScope scene(smokeDevice,true);
        CHECK(SunShadow::Begin(smokeDevice,32));
        CHECK(smokeDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,caster,sizeof(V))==D3D_OK);
        CHECK(SunShadow::End(smokeDevice));
        const float cloud[]={0,0,.5f,.5f,2};
        setenv("ZH_TEST_SUN_SHADOW_FAILURE",fault,1);
        CHECK(!SunShadow::FillSmoke(smokeDevice,cloud,1,.6f));
        CHECK(!smokeDevice->Get_Gpu()->Sun_Smoke_Texture());
        CHECK(parameters(smokeDevice));CHECK(SunShadow::OwnsSceneShadows(smokeDevice));
        smokeDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,left,sizeof(V));
        read_back(smokeDevice);CHECK_PIXEL(8,16,0xFF808080); // core depth map still works
        unsetenv("ZH_TEST_SUN_SHADOW_FAILURE");
        CHECK(!SunShadow::FillSmoke(smokeDevice,cloud,1,.6f)); // bounded refusal, no per-frame retry spam
        CHECK(!SunShadow::FillSmoke(smokeDevice,nullptr,0,0));
        }
        smokeDevice->Release();
        printf("smoke fault %s: particle fallback signalled, core shadows retained, refusal latched\n",fault);
    }
    for(const char *fault: {"receiver-program","receiver-pipeline"}) for(bool late: {false,true}) {
        PosixDevice9 *device=sun_fault_device(adapter);if(!device) continue;
        {
            SunShadow::SceneScope scene(device,true);
            CHECK(SunShadow::Begin(device,32));
            CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,caster,sizeof(V))==D3D_OK);
            CHECK(SunShadow::End(device));CHECK(parameters(device));
            if(late) {
                CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,left,sizeof(V))==D3D_OK);
                read_back(device);CHECK_PIXEL(8,16,0xFF808080);CHECK_PIXEL(24,16,BLUE);
                // A new shader/pipeline key after an actual submission, so the fault
                // cannot be repaired just by discarding the current CPU draw batch.
                device->SetRenderState(D3DRS_ALPHATESTENABLE,1);
                device->SetRenderState(D3DRS_ALPHAFUNC,D3DCMP_GREATER);
                device->SetRenderState(D3DRS_ALPHAREF,8);
                CHECK(parameters(device)); // changing parameters cannot forget earlier draws
            }
            setenv("ZH_TEST_SUN_SHADOW_FAILURE",fault,1);
            const unsigned recorded=device->Draws_Recorded();
            CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,right,sizeof(V))==D3D_OK);
            CHECK(device->Draws_Recorded()==recorded+1);CHECK(device->Draw_Refusals().empty());
            read_back(device);CHECK_PIXEL(24,16,WHITE);
            CHECK_PIXEL(8,16,late ? 0xFF808080 : BLUE);
            CHECK(!SunShadow::ReceivesView(device));CHECK(SunShadow::OwnsSceneShadows(device)==late);
            CHECK(!parameters(device));CHECK(SunShadow::OwnsSceneShadows(device)==late);
            unsetenv("ZH_TEST_SUN_SHADOW_FAILURE");
            // The failure latch, not the injection environment, now selects ordinary draws.
            CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,left,sizeof(V))==D3D_OK);
            read_back(device);CHECK_PIXEL(8,16,WHITE);CHECK_PIXEL(24,16,WHITE);
        }
        CHECK(!SunShadow::OwnsSceneShadows(device));
        {
            SunShadow::SceneScope next(device,true);
            CHECK(!SunShadow::Begin(device,32));CHECK(!parameters(device));
            CHECK(!SunShadow::OwnsSceneShadows(device));
            device->Clear(0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,BLUE,1,0);
            CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,right,sizeof(V))==D3D_OK);
            read_back(device);CHECK_PIXEL(24,16,WHITE);
        }
        D3DPRESENT_PARAMETERS reset=device->Get_Present_Parameters();CHECK(device->Reset(&reset)==D3D_OK);
        CHECK(!SunShadow::Begin(device,32)); // Reset retains the refused program/pipeline cache
        setenv("ZH_SUN_SHADOW_MODE","capture-only",1);
        CHECK(SunShadow::Begin(device,32));CHECK(SunShadow::End(device));CHECK(!parameters(device));
        setenv("ZH_SUN_SHADOW_MODE","mapped",1);
        CHECK(!SunShadow::Begin(device,32));
        device->Release(); // the next case recreates the device and can receive again
        printf("sun fault %s %s: geometry retained, submitted pixels preserved, ownership and next-scene latch checked\n",
            fault,late ? "after submission" : "before receivers");
    }
    PosixDevice9 *device=sun_fault_device(adapter);
    if(device) {
        {
            SunShadow::SceneScope scene(device,true);
            setenv("ZH_TEST_SUN_SHADOW_FAILURE","target",1);
            CHECK(!SunShadow::Begin(device,32));CHECK(!parameters(device));
            CHECK(!SunShadow::OwnsSceneShadows(device));
            CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,right,sizeof(V))==D3D_OK);
            read_back(device);CHECK_PIXEL(24,16,WHITE);
            unsetenv("ZH_TEST_SUN_SHADOW_FAILURE");
            CHECK(SunShadow::Begin(device,32));
            CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,caster,sizeof(V))==D3D_OK);
            CHECK(SunShadow::End(device));CHECK(parameters(device));
            CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,left,sizeof(V))==D3D_OK);
            setenv("ZH_TEST_SUN_SHADOW_FAILURE","target",1);
            CHECK(!SunShadow::Begin(device,64));CHECK(!parameters(device));
            CHECK(!SunShadow::OwnsSceneShadows(device));
            read_back(device);CHECK_PIXEL(8,16,0xFF808080);CHECK_PIXEL(24,16,WHITE);
            unsetenv("ZH_TEST_SUN_SHADOW_FAILURE");
            CHECK(SunShadow::Begin(device,64));CHECK(SunShadow::End(device));CHECK(parameters(device));
            std::vector<float> depth;CHECK(device->Read_Sun_Shadow(depth));CHECK(depth.size()==64*64);
            for(float value:depth) CHECK(value==1.0f);
            CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,left,sizeof(V))==D3D_OK);
            read_back(device);CHECK_PIXEL(8,16,WHITE);CHECK_PIXEL(24,16,WHITE);
        }
        device->Release();
        printf("sun allocation fault: first allocation and replacement refused, queued old reader retained, recovery and empty clear checked\n");
    }
    if(hadMode) setenv("ZH_SUN_SHADOW_MODE",savedMode.c_str(),1);else unsetenv("ZH_SUN_SHADOW_MODE");
    if(hadFault) setenv("ZH_TEST_SUN_SHADOW_FAILURE",savedFault.c_str(),1);else unsetenv("ZH_TEST_SUN_SHADOW_FAILURE");
}

#endif

static void check_refusal(PosixDevice9 *device)
{
	IDirect3DCubeTexture9 *cube = NULL;
	CHECK(device->CreateCubeTexture(4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &cube, NULL) == D3D_OK);
	begin(device, BLUE);
	device->SetTexture(0, cube);
	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	ScreenVertex v[6];
	quad(v, 0, 0, 32, 32, 0.5f, RED);
	const unsigned int recorded = device->Draws_Recorded();
	CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex)) == D3D_OK);
	CHECK(device->Draws_Recorded() == recorded);
	unsigned int refused = 0;
	for (std::map<std::string, unsigned int>::const_iterator it = device->Draw_Refusals().begin();
		it != device->Draw_Refusals().end(); ++it) {
		if (it->first.find("cube") != std::string::npos) refused += it->second;
	}
	CHECK(refused == 1);
	read_back(device);
	CHECK_PIXEL(16, 16, BLUE);
	device->SetTexture(0, NULL);
	cube->Release();
}

// C1: whether one draw's triangles share derivatives.  Two triangles meeting on the diagonal, one
// sampling about a texel a pixel and one about 32, through a texture whose every level is its own solid
// colour and point sampled everywhere: a pixel's colour names the level it took.  Drawn as one call and
// as two; with derivatives formed per primitive the two maps agree.  Then a grid of triangles two and
// four pixels across, alternating the scales, one call against one per triangle: they agree too.  Then
// the same two triangles INDEXED, sharing their edge's vertices: there one call differs from two (C1).
// Measured on Metal (Apple silicon), 2026-09-26: the GPU forms a quad across an edge the index buffer
// shares, so a pixel beside it takes the neighbour's derivatives; unindexed, or a call per triangle, it
// does not.
static int level_of(uint32_t colour)
{
	return (int)((colour >> 16) & 0xFF) / 32;
}

static void check_quad_derivatives(PosixDevice9 *device)
{
	const unsigned EDGE = 64, LEVELS = 7;
	IDirect3DTexture9 *texture = NULL;
	device->CreateTexture(EDGE, EDGE, LEVELS, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, NULL);
	for (unsigned level = 0; level < LEVELS; ++level) {
		D3DLOCKED_RECT locked;
		texture->LockRect(level, &locked, NULL, 0);
		const unsigned size = EDGE >> level;
		for (unsigned y = 0; y < size; ++y)
			for (unsigned x = 0; x < size; ++x)
				((uint32_t *)((uint8_t *)locked.pBits + y * locked.Pitch))[x] = 0xFF000000u | ((level * 32 + 16) << 16);
		texture->UnlockRect(level);
	}
	const float S = (float)TARGET_SIZE;
	const ScreenVertex triangles[6] = {
		{ 0, 0, 0.5f, 1, WHITE, 0, 0 }, { S, 0, 0.5f, 1, WHITE, 1, 0 }, { 0, S, 0.5f, 1, WHITE, 0, 1 },
		{ S, 0, 0.5f, 1, WHITE, 16, 0 }, { S, S, 0.5f, 1, WHITE, 16, 16 }, { 0, S, 0.5f, 1, WHITE, 0, 16 } };
	int maps[2][TARGET_SIZE * TARGET_SIZE];
	for (int calls = 1; calls <= 2; ++calls) {
		begin(device, BLUE);
		device->SetTexture(0, texture);
		device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
		device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
		device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
		device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
		device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_POINT);
		device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
		if (calls == 1) {
			device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, triangles, sizeof(ScreenVertex));
		}
		else {
			device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, triangles, sizeof(ScreenVertex));
			device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, triangles + 3, sizeof(ScreenVertex));
		}
		read_back(device);
		for (unsigned y = 0; y < TARGET_SIZE; ++y)
			for (unsigned x = 0; x < TARGET_SIZE; ++x)
				maps[calls - 1][y * TARGET_SIZE + x] = level_of(at(x, y));
	}
	int differ = 0;
	for (unsigned i = 0; i < TARGET_SIZE * TARGET_SIZE; ++i) differ += maps[0][i] != maps[1][i];
	CHECK(differ == 0);
	CHECK(maps[0][2 * TARGET_SIZE + 2] == 1 && maps[0][29 * TARGET_SIZE + 29] == 5);	// the two scales took their levels
	// The same with triangles a few pixels across, as the small models C1 found are: a grid of cells,
	// each two triangles, alternating between the two scales, drawn as one call and as one per triangle.
	for (unsigned cell_size = 2; cell_size <= 4; cell_size *= 2) {
		std::vector<ScreenVertex> grid;
		for (unsigned cy = 0; cy < TARGET_SIZE; cy += cell_size) {
			for (unsigned cx = 0; cx < TARGET_SIZE; cx += cell_size) {
				const float l = (float)cx + 0.3f, t = (float)cy + 0.3f, r = l + cell_size, b = t + cell_size;
				const float scale = (((cx + cy) / cell_size) & 1) ? 16.0f / TARGET_SIZE : 1.0f / TARGET_SIZE;
				const ScreenVertex c[4] = {
					{ l, t, 0.5f, 1, WHITE, l * scale, t * scale }, { r, t, 0.5f, 1, WHITE, r * scale, t * scale },
					{ l, b, 0.5f, 1, WHITE, l * scale, b * scale }, { r, b, 0.5f, 1, WHITE, r * scale, b * scale } };
				grid.push_back(c[0]); grid.push_back(c[1]); grid.push_back(c[2]);
				grid.push_back(c[1]); grid.push_back(c[3]); grid.push_back(c[2]);
			}
		}
		for (int calls = 1; calls <= 2; ++calls) {
			begin(device, BLUE);
			device->SetTexture(0, texture);
			device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
			device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
			device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
			if (calls == 1) {
				device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, (unsigned)grid.size() / 3, &grid[0], sizeof(ScreenVertex));
			}
			else {
				for (size_t i = 0; i < grid.size(); i += 3) {
					device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, &grid[i], sizeof(ScreenVertex));
				}
			}
			read_back(device);
			for (unsigned y = 0; y < TARGET_SIZE; ++y)
				for (unsigned x = 0; x < TARGET_SIZE; ++x)
					maps[calls - 1][y * TARGET_SIZE + x] = level_of(at(x, y));
		}
		int small_differ = 0;
		for (unsigned i = 0; i < TARGET_SIZE * TARGET_SIZE; ++i) small_differ += maps[0][i] != maps[1][i];
		if (small_differ != 0) {
			++failures;
			printf("FAIL quad derivatives, %ux%u cells: %d pixels take a different level in one draw than in one per triangle\n",
				cell_size, cell_size, small_differ);
		}
	}
	// Indexed, with the two triangles sharing their edge's vertices (and so those vertices' coordinates),
	// the third vertex of one far out in the texture: one indexed call, the same as two indexed calls,
	// and as one unindexed call of the same six vertices.
	{
		const ScreenVertex shared[4] = {
			{ 0, 0, 0.5f, 1, WHITE, 0, 0 }, { S, 0, 0.5f, 1, WHITE, 1, 0 }, { 0, S, 0.5f, 1, WHITE, 0, 1 },
			{ S, S, 0.5f, 1, WHITE, 16, 16 } };
		const uint16_t list[6] = { 0, 1, 2, 1, 3, 2 };
		IDirect3DVertexBuffer9 *vb = NULL;
		IDirect3DIndexBuffer9 *ib = NULL;
		void *locked = NULL;
		device->CreateVertexBuffer(sizeof(shared), D3DUSAGE_WRITEONLY, SCREEN_FVF, D3DPOOL_MANAGED, &vb, NULL);
		vb->Lock(0, 0, &locked, 0); memcpy(locked, shared, sizeof(shared)); vb->Unlock();
		device->CreateIndexBuffer(sizeof(list), D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, NULL);
		ib->Lock(0, 0, &locked, 0); memcpy(locked, list, sizeof(list)); ib->Unlock();
		ScreenVertex expanded[6];
		for (int i = 0; i < 6; ++i) expanded[i] = shared[list[i]];
		int indexed[3][TARGET_SIZE * TARGET_SIZE];
		for (int way = 0; way < 3; ++way) {
			begin(device, BLUE);
			device->SetTexture(0, texture);
			device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
			device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
			device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
			if (way == 2) {
				device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, expanded, sizeof(ScreenVertex));
			}
			else {
				device->SetStreamSource(0, vb, 0, sizeof(ScreenVertex));
				device->SetIndices(ib);
				if (way == 0) {
					device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 4, 0, 2);
				}
				else {
					device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 4, 0, 1);
					device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 4, 3, 1);
				}
				device->SetStreamSource(0, NULL, 0, 0);
				device->SetIndices(NULL);
			}
			read_back(device);
			for (unsigned y = 0; y < TARGET_SIZE; ++y)
				for (unsigned x = 0; x < TARGET_SIZE; ++x)
					indexed[way][y * TARGET_SIZE + x] = level_of(at(x, y));
		}
		int one_two = 0, two_unindexed = 0;
		for (unsigned i = 0; i < TARGET_SIZE * TARGET_SIZE; ++i) {
			one_two += indexed[0][i] != indexed[1][i];
			two_unindexed += indexed[1][i] != indexed[2][i];
		}
		// Two indexed calls and one unindexed call are per primitive, as D3D9 drew them: they must agree.
		CHECK(two_unindexed == 0);
		// One indexed call is the GPU's own: on Metal (Apple silicon), 2026-09-26, 16 of the 32 pixels
		// along the shared edge take the other triangle's level, in 2x2 blocks - the quad is formed across
		// the edge the index buffer shares.  That is C1, a Mac-against-Windows difference, recorded and
		// not asserted: another GPU may not share its quads.
		printf("posix_gpu_draw_selfcheck: an indexed shared edge in one call differs from per-primitive at %d pixels"
			" (C1: this GPU forms quads across edges an index buffer shares)\n", one_two);
		vb->Release();
		ib->Release();
	}
	device->SetTexture(0, NULL);
	device->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
	texture->Release();
}

#if ZH_VULKAN_WATER
static void check_combat_catalog(PosixDevice9 *device, bool modern)
{
	// Start with an empty cache for each preset. A separate program cache
	// must find the actual combat shaders on disk before the first draw.
	namespace fs = std::filesystem;
	const auto root = fs::temp_directory_path() / ("gm-combat-" + std::to_string(SDL_GetPerformanceCounter()));
	const bool owned = fs::create_directory(root);
	CHECK(owned);
	if (!owned) return;
	CHECK(ShaderCache::Open(root.u8string().c_str()));
	RenderWarmupOptions options;
	options.Phase = RenderWarmupPhase::CollectShaders;
	options.ModernEffects = options.ShadowMap = options.HemiAmbient = modern;
	const auto catalog = device->Warm_Up_Render_Pipelines(modern, 0, 0, options);
	CHECK(catalog.Programs && !catalog.Attempts && !catalog.Pending && !catalog.Failed);
	CHECK(ShaderCache::Start(false));
	ShaderCache::Progress progress;
	do {
		SDL_Delay(1);
		progress = ShaderCache::Poll();
	} while (progress.Running);
	CHECK(progress.Total && progress.Done == progress.Total && !progress.Failed);

	SdlProgramCache probe(device->Get_Gpu()->Device());
	VertexPipelineDescription v{};
	v.FVF = modern ? D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX2
	               : D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1;
	v.LightingEnabled = v.ColourVertexEnabled = v.LocalViewer = true;
	v.HemiAmbient = modern;
	v.StageCount = 1;
	// Point lights can precede, separate or displace the directional lights.
	for (const char *order : {"PD", "DPD", "DPDD", "DPPD", "PPPP"}) {
		v.LightCount = unsigned(std::strlen(order));
		for (unsigned i = 0; i < v.LightCount; ++i)
			v.Lights[i].Type = order[i] == 'P' ? D3DLIGHT_POINT : D3DLIGHT_DIRECTIONAL;
		CHECK(probe.Vertex_Program(v).Shader);
	}
	if (modern) {
		CombinerDescription emp{};
		emp.StageCount = 1;
		emp.ShadowReceiving = true;
		emp.DrawEffect = DRAW_EFFECT_EMP;
		auto &s = emp.Stages[0];
		s.ColourArgument0 = s.AlphaArgument0 = D3DTA_CURRENT;
		s.ColourArgument2 = s.AlphaArgument2 = D3DTA_CURRENT;
		s.ColourOperation = s.AlphaOperation = D3DTOP_SELECTARG1;
		s.ColourArgument1 = s.AlphaArgument1 = D3DTA_DIFFUSE;
		CHECK(probe.Pixel_Program(emp).Shader);
		s.TextureBound = true;
		s.ColourOperation = s.AlphaOperation = D3DTOP_MODULATE;
		s.ColourArgument1 = s.AlphaArgument1 = D3DTA_TEXTURE;
		s.ColourArgument2 = s.AlphaArgument2 = D3DTA_DIFFUSE;
		CHECK(probe.Pixel_Program(emp).Shader);
	}
	// The first bridge or single-overlay road should find its cloud program on disk.
	CombinerDescription cloud{};
	cloud.StageCount = 2;
	cloud.ShadowReceiving = modern;
	cloud.CloudShadowMask = 1u << 1;
	cloud.PixelPipeline.AlphaFunction = D3DCMP_GREATEREQUAL;
	for (unsigned i = 0; i < 2; ++i) {
		auto &s = cloud.Stages[i];
		s.TextureBound = true;
		s.TextureCoordinateIndex = i ? D3DTSS_TCI_CAMERASPACEPOSITION : 0;
		s.ColourArgument0 = s.AlphaArgument0 = D3DTA_CURRENT;
		s.ColourOperation = s.AlphaOperation = D3DTOP_MODULATE;
		s.ColourArgument1 = s.AlphaArgument1 = D3DTA_TEXTURE;
		s.ColourArgument2 = s.AlphaArgument2 = i ? D3DTA_CURRENT : D3DTA_DIFFUSE;
	}
	CHECK(probe.Pixel_Program(cloud).Shader);
	cloud.PixelPipeline.AlphaTestEnabled = true;
	CHECK(probe.Pixel_Program(cloud).Shader);
	CHECK(ShaderCache::Stats().Compiled == 0 && ShaderCache::Stats().Hits == probe.Programs_Built());
	ShaderCache::Close();
	fs::remove_all(root);
}
#endif

static void check_render_warmup(PosixDevice9 *device)
{
	RenderUInt32 before[256], after[256];
	VertexPipelineDescription vertexBefore, vertexAfter;
	for (unsigned i = 0; i < 256; ++i) device->GetRenderState((D3DRENDERSTATETYPE)i, &before[i]);
	CHECK(device->Build_Vertex_Description(vertexBefore));
	const unsigned draws = device->Draws_Recorded();
	const unsigned textures = device->Get_Mirrors()->Textures_Uploaded();
	const unsigned buffers = device->Get_Mirrors()->Buffers_Uploaded();
	const auto cold = device->Warm_Up_Render_Pipelines(true, 16);
	CHECK(cold.Attempts > 0 && cold.Attempts <= 16);
	CHECK(cold.Programs > 0 && cold.Pipelines > 0 && cold.Pipelines <= 16);
	CHECK(cold.Failed == 0);
	const auto hot = device->Warm_Up_Render_Pipelines(true, cold.Attempts);
	CHECK(hot.Programs == 0 && hot.Pipelines == 0 && hot.Failed == 0);
	const auto disabled = device->Warm_Up_Render_Pipelines(true, 0);
	CHECK(disabled.Programs == 0 && disabled.Pipelines == 0 && disabled.Attempts == 0);
#if ZH_VULKAN_WATER
	check_combat_catalog(device, false);
	check_combat_catalog(device, true);
	// The menu starts with calm water. The first shell impact needs both
	// ripple programs even when aircraft effects are disabled.
	RenderWarmupOptions menu;
	menu.Phase = RenderWarmupPhase::FinishMapLoad;
	menu.ShellMap = true;
	menu.DirectionalLights = 3;
	menu.MapSurfacesKnown = true;
	const auto dry = device->Warm_Up_Render_Pipelines(true, 1, 1, menu);
	menu.MainLevel = menu.OpenSea = true;
	menu.Phase = RenderWarmupPhase::BeginMapLoad;
	const auto preparing = device->Warm_Up_Render_Pipelines(true, 1, 1, menu);
	CHECK(preparing.Attempts == dry.Attempts + 4 && preparing.Attempts < 192);
	menu.Phase = RenderWarmupPhase::FinishMapLoad;
	const auto sea = device->Warm_Up_Render_Pipelines(true, 1, 1, menu);
	CHECK(sea.Attempts == preparing.Attempts);
	CHECK(!sea.Limited && sea.Pending == 0 && sea.Failed == 0);
	menu.AircraftRipples = true;
	const auto hit = device->Warm_Up_Render_Pipelines(true, 1, 1, menu);
	CHECK(hit.Programs == 0 && hit.Pipelines == 0 && hit.Pending == 0 && hit.Failed == 0);

	// Map loads enumerate the entire set even when the bounded caller's limits would stop at one.
	// The final set can lose an authored surface and gain a material. Both sets must settle.
	RenderWarmupOptions river;
	river.MapSurfacesKnown = river.Rivers = river.AircraftRipples = true;
	river.ShadowMap = river.HdrScene = river.LeafLighting = true;
	river.Phase = RenderWarmupPhase::BeginMapLoad;
	const auto queued = device->Warm_Up_Render_Pipelines(true, 1, 1, river);
	CHECK(queued.Attempts > 192 && !queued.Limited && queued.Failed == 0);
	CHECK(queued.Pending >= 2 && queued.Pipelines == 0 && queued.WaitMilliseconds == 0);
	auto restored = river;
	restored.Phase = RenderWarmupPhase::FinishMapLoad;
	restored.Rivers = false;
	restored.TeamGlow = true;
	restored.ModernEffects = restored.SunShafts = restored.Heat = restored.SmokeShadows = true;
	restored.RenderScalePercent = 75;
	const auto loadingScene = device->Get_Gpu()->Scene_Target();
	const auto loadingGeneration = device->Get_Gpu()->Scene_Generation();
	const auto sceneFrame = device->Get_Gpu()->Scene_Frame();
	const auto finished = device->Warm_Up_Render_Pipelines(true, 1, 1, restored);
	CHECK(device->Get_Gpu()->Scene_Target().Colour == loadingScene.Colour);
	CHECK(device->Get_Gpu()->Scene_Generation() == loadingGeneration);
	CHECK(finished.Attempts > 192 && !finished.Limited && finished.Failed == 0);
	CHECK(finished.Pending == 0 && finished.Pipelines > queued.Pending);
	// Changing the number of map lights adds distinct lit building and
	// occlusion passes. They must all settle before the first visible draw.
	auto daylight = restored;
	daylight.DirectionalLights = 3;
	const auto directional = device->Warm_Up_Render_Pipelines(true, 1, 1, daylight);
	CHECK(directional.Pipelines > 0 && directional.Pending == 0 && directional.Failed == 0);
	const auto daylightHot = device->Warm_Up_Render_Pipelines(true, 1, 1, daylight);
	CHECK(daylightHot.Programs == 0 && daylightHot.Pipelines == 0 && daylightHot.Failed == 0);
	// Revisit the authored river after the save removed it. Every original
	// variant should still be cached regardless of driver or scheduler speed.
	river.Phase = RenderWarmupPhase::FinishMapLoad;
	const auto riverHot = device->Warm_Up_Render_Pipelines(true, 1, 1, river);
	CHECK(riverHot.Attempts == queued.Attempts && !riverHot.Limited && riverHot.Pending == 0);
	CHECK(riverHot.Programs == 0 && riverHot.Pipelines == 0 && riverHot.Failed == 0);
	// Only an active planar reflection needs the reversed-culling variants.
	river.Mirror = true;
	const auto mirrored = device->Warm_Up_Render_Pipelines(true, 1, 1, river);
	CHECK(mirrored.Attempts > riverHot.Attempts && mirrored.Pipelines > 0);
	CHECK(mirrored.Pending == 0 && mirrored.Failed == 0);

	// Close-up grass adds solid blades with and without sun shadows plus
	// contact shading. The mirror pass skips all three.
	restored.EnhancedGrass = true;
	const auto grass = device->Warm_Up_Render_Pipelines(true, 1, 1, restored);
	CHECK(grass.Pipelines >= 3 && grass.Pending == 0 && grass.Failed == 0);
	river.EnhancedGrass = true;
	const auto grassMirror = device->Warm_Up_Render_Pipelines(true, 1, 1, river);
	CHECK(grassMirror.Pipelines == 0 && grassMirror.Pending == 0 && grassMirror.Failed == 0);

	// With MSAA off, enabling the canopy changes only the individual tree
	// vertex programs. Each light count must be ready before the first draw.
	restored.TreeCanopy = true;
	const auto canopy = device->Warm_Up_Render_Pipelines(true, 1, 1, restored);
	CHECK(canopy.Programs >= MAXIMUM_VERTEX_LIGHTS && canopy.Pipelines >= MAXIMUM_VERTEX_LIGHTS);
	CHECK(canopy.Pending == 0 && canopy.Failed == 0);

	// A flood can start with aircraft effects off and no other water polygon.
	// Prepare both grid strips (idle and active) and the two-sided spillway.
	// On HDR scenes the two active draws can also hit the back buffer on a cut.
	auto flood = restored;
	flood.FloodGrid = true;
	flood.AircraftRipples = false;
	auto &divisor = WaterPerformanceSettings::Applied().shadingDivisor;
	const auto previousDivisor = divisor;
	divisor = 1;
	const auto breach = device->Warm_Up_Render_Pipelines(true, 1, 1, flood);
	const bool hdr = SDL_GPUTextureSupportsFormat(device->Get_Gpu()->Device(),
		SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTURETYPE_2D,
		SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
	const unsigned floodVariants = hdr ? 5 : 3;
	CHECK(breach.Attempts == canopy.Attempts + floodVariants && breach.Pipelines >= 2);
	CHECK(breach.Pending == 0 && breach.Failed == 0);
	// Quarter and half resolution share the same blend state. Changing
	// resolution must leave the already prepared native path usable.
	divisor = 4;
	const auto quarter = device->Warm_Up_Render_Pipelines(true, 1, 1, flood);
	// Each draw needs a material and a composite. Idle and active strips
	// share one composite because only their material pixels differ.
	CHECK(quarter.Attempts == breach.Attempts + 2 * floodVariants);
	CHECK(quarter.Pipelines == 2 * floodVariants - 1);
	CHECK(quarter.Pending == 0 && quarter.Failed == 0);
	divisor = 2;
	const auto repeatBreach = device->Warm_Up_Render_Pipelines(true, 1, 1, flood);
	CHECK(repeatBreach.Programs == 0 && repeatBreach.Pipelines == 0 && repeatBreach.Failed == 0);
	// A river can first enter the camera halfway through a mission, with
	// no flood grid and aircraft effects off. Impacts can still arrive.
	river.AircraftRipples = false;
	const auto ordinary = device->Warm_Up_Render_Pipelines(true, 1, 1, river);
	CHECK(ordinary.Attempts == grassMirror.Attempts + 4 && ordinary.Pipelines == 3);
	CHECK(ordinary.Pending == 0 && ordinary.Failed == 0);
	divisor = 4;
	river.AircraftRipples = true;
	const auto riverReturn = device->Warm_Up_Render_Pipelines(true, 1, 1, river);
	CHECK(riverReturn.Programs == 0 && riverReturn.Pipelines == 0 && riverReturn.Failed == 0);
	auto multipleLevels = river;
	multipleLevels.MainLevel = multipleLevels.OtherLevels = multipleLevels.OpenSea = true;
	multipleLevels.AircraftRipples = false;
	const auto levels = device->Warm_Up_Render_Pipelines(true, 1, 1, multipleLevels);
	CHECK(levels.Pipelines > 0 && levels.Pending == 0 && levels.Failed == 0);
	multipleLevels.AircraftRipples = true;
	divisor = 2;
	const auto impacts = device->Warm_Up_Render_Pipelines(true, 1, 1, multipleLevels);
	CHECK(impacts.Programs == 0 && impacts.Pipelines == 0 && impacts.Failed == 0);
	auto current = river;
	current.RiverFft = true;
	const auto flowing = device->Warm_Up_Render_Pipelines(true, 1, 1, current);
	CHECK(flowing.Pending == 0 && flowing.Failed == 0);
	const auto flowingReturn = device->Warm_Up_Render_Pipelines(true, 1, 1, current);
	CHECK(flowingReturn.Programs == 0 && flowingReturn.Pipelines == 0 && flowingReturn.Failed == 0);
	divisor = previousDivisor;

	// Switching on MSAA adds scene colour, canopy coverage and depth replay pipelines.
	// Repeating the load on the same device must reuse all of them.
	auto *frame = device->Get_Gpu();
	frame->Set_Scene_Samples(4);
	if (frame->Scene_Samples()) {
		const auto msaa = device->Warm_Up_Render_Pipelines(true, 1, 1, restored);
		CHECK(msaa.Pipelines > 0 && msaa.Pending == 0 && msaa.Failed == 0);
		const auto repeat = device->Warm_Up_Render_Pipelines(true, 1, 1, restored);
		CHECK(repeat.Programs == 0 && repeat.Pipelines == 0 && repeat.Pending == 0 && repeat.Failed == 0);
	}
	frame->Set_Scene_Samples(0);
	CHECK(frame->Sun_Smoke_Sampler() && !frame->Sun_Smoke_Texture() && !frame->Sun_Smoke_Count());
	CHECK(frame->Finish_Warmup_Frame() && frame->Scene_Frame() == sceneFrame);
#endif
	for (unsigned i = 0; i < 256; ++i) device->GetRenderState((D3DRENDERSTATETYPE)i, &after[i]);
	CHECK(device->Build_Vertex_Description(vertexAfter));
	CHECK(memcmp(before, after, sizeof(before)) == 0);
	CHECK(memcmp(&vertexBefore, &vertexAfter, sizeof(vertexBefore)) == 0);
	CHECK(device->Draws_Recorded() == draws);
	CHECK(device->Get_Mirrors()->Textures_Uploaded() == textures);
	CHECK(device->Get_Mirrors()->Buffers_Uploaded() == buffers);
	printf("render warmup: %u programs, %u pipelines in %.1f ms; cache hits on repeat, no draws/uploads\n",
		cold.Programs, cold.Pipelines, cold.Milliseconds);
}

static void check_projected_shadow_revisions(PosixDevice9 *device)
{
    using namespace ProjectedShadowGpu;
    if (!Supported(device)) return; // CPU fallback on non-Vulkan devices.
    float heights[25] = {};
    unsigned flips[4] = {};
    const int terrain = 1, map = 2;
    CHECK(InstallTerrain(device, &terrain, &map, 7, 2, 2, heights, flips));
    CHECK(TerrainReady(device, &terrain, &map, 7, 2, 2));
    InvalidateTerrain(device);
    CHECK(!TerrainReady(device, &terrain, &map, 7, 2, 2));
    heights[2] = 1.0f;
    flips[0] = 1;
    CHECK(InstallTerrain(device, &terrain, &map, 8, 2, 2, heights, flips));
    CHECK(!TerrainReady(device, &terrain, &map, 7, 2, 2));
    CHECK(TerrainReady(device, &terrain, &map, 8, 2, 2));
    CHECK(InstallTerrain(device, &terrain, &map, 9, 3, 3, heights, flips));
    CHECK(TerrainReady(device, &terrain, &map, 9, 3, 3));
    CHECK(!TerrainReady(device, &terrain, &map, 8, 2, 2));
    InvalidateTerrain(device);
}

// Exercise the actual compute program and storage layout. A later submission
// must not overwrite an earlier pose still referenced by a queued draw.
static void check_gpu_skinning(PosixDevice9 *device)
{
	using namespace Skinning;
	const auto mirror = CurrentFrame(device,7);
	constexpr unsigned count = 131; // partial second workgroup
	float xyz[count][3] = {}, normals[count][3] = {}, uv[count][2] = {};
	unsigned colors[count] = {};
	uint16_t links[count] = {};
	for (unsigned i=0; i<count; ++i) {
		xyz[i][0] = float(i); xyz[i][1] = -2; xyz[i][2] = 3;
		normals[i][0] = 1;
		uv[i][0] = float(i)/128; uv[i][1] = -1;
		links[i] = i%2; colors[i] = 0xff001100u+i;
	}
	const Bone first[] = {{{1,0,0,0,0,1,0,0,0,0,1,0}},{{0,-1,0,5,1,0,0,6,0,0,1,7}}};
	const Bone second[] = {first[1],first[0]};
	Source source{1,count,xyz,normals,links,colors,uv,nullptr};
	Stream a,b,c,invalid;
	Job jobs[] = {{source,first,2,&a},{source,second,2,&b},{source,first,1,&invalid}};
	Compute(device,jobs,3);
	CHECK(a.buffer && b.buffer == a.buffer && b.offset == count*Stride);
	CHECK(!invalid.buffer);
	Job later{source,second,2,&c};
	Compute(device,&later,1);
	CHECK(c.buffer && c.buffer != a.buffer);
	if (!a.buffer || !b.buffer || !c.buffer) return;

	// CPU-deformed slices can be disjoint in a mixed dynamic VB.
	unsigned char packed[count*Stride];
	for (unsigned i=0; i<sizeof(packed); ++i) packed[i] = i%251;
	Stream left,right;
	const CpuUpload uploads[] = {{packed,1,&left},{packed+Stride,count-1,&right}};
	Upload(device,uploads,2);
	CHECK(left.buffer && left.buffer == right.buffer && left.offset == 0 && right.offset == Stride);
	if (!left.buffer || !right.buffer) return;

	auto *gpu = device->Get_Gpu()->Device();
	SDL_GPUTransferBufferCreateInfo info{};
	info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
	info.size = 4*count*Stride;
	auto *transfer = SDL_CreateGPUTransferBuffer(gpu,&info);
	CHECK(transfer);
	if (!transfer) return;
	auto *cmd = SDL_AcquireGPUCommandBuffer(gpu);
	auto *pass = cmd ? SDL_BeginGPUCopyPass(cmd) : nullptr;
	CHECK(pass);
	if (!pass) {
		if (cmd) SDL_CancelGPUCommandBuffer(cmd);
		SDL_ReleaseGPUTransferBuffer(gpu,transfer);
		return;
	}
	SDL_GPUTransferBufferLocation dst{transfer,0};
	for (auto stream : {a,b,c,left}) {
		SDL_GPUBufferRegion region{static_cast<SDL_GPUBuffer *>(stream.buffer),stream.offset,count*Stride};
		SDL_DownloadFromGPUBuffer(pass,&region,&dst);
		dst.offset += count*Stride;
	}
	SDL_EndGPUCopyPass(pass);
	auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
	const bool finished = fence && SDL_WaitForGPUFences(gpu,true,&fence,1);
	if (fence) SDL_ReleaseGPUFence(gpu,fence);
	auto *bytes = finished ? static_cast<const unsigned char *>(SDL_MapGPUTransferBuffer(gpu,transfer,false)) : nullptr;
	CHECK(bytes);
	if (bytes) {
		CHECK(std::memcmp(bytes+3*count*Stride,packed,sizeof(packed)) == 0);
		for (unsigned n=0; n<3; ++n) for (unsigned i=0; i<count; ++i) {
			const bool rotated = (i%2 != 0) != (n != 0);
			float expected[] = {rotated ? 7.f : float(i), rotated ? float(i)+6 : -2.f, rotated ? 10.f : 3.f,
				rotated ? 0.f : 1.f, rotated ? 1.f : 0.f, 0, 0, uv[i][0], uv[i][1], 0, 0};
			std::memcpy(&expected[6],&colors[i],4);
			CHECK(std::memcmp(bytes+(n*count+i)*Stride,expected,Stride)==0);
		}
		SDL_UnmapGPUTransferBuffer(gpu,transfer);
	}
	SDL_ReleaseGPUTransferBuffer(gpu,transfer);

	// Only the second pose places this quad inside the viewport. Bind it
	// over an empty CPU stream with a nonzero base and a nonzero minimum.
	const float corners[5][3] = {{}, {-.5f,.5f,.5f}, {.5f,.5f,.5f}, {-.5f,-.5f,.5f}, {.5f,-.5f,.5f}};
	const uint16_t pivots[5] = {};
	const unsigned green[5] = {0,GREEN,GREEN,GREEN,GREEN};
	const Source quadSource{2,5,corners,normals,pivots,green,nullptr,nullptr};
	Stream hidden, visible;
	const Job quads[] = {{quadSource,second,2,&hidden},{quadSource,first,2,&visible}};
	Compute(device,quads,2);
	CHECK(visible.buffer && visible.offset == 5*Stride);
	if (!visible.buffer) return;
	constexpr unsigned base = 7, fvf = D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX2;
	const uint16_t indices[] = {1,2,3,2,4,3};
	IDirect3DVertexBuffer9 *vb = nullptr;
	IDirect3DIndexBuffer9 *ib = nullptr;
	CHECK(device->CreateVertexBuffer((base+5)*Stride,D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC,
		fvf,D3DPOOL_DEFAULT,&vb,nullptr) == D3D_OK);
	CHECK(device->CreateIndexBuffer(sizeof(indices),0,D3DFMT_INDEX16,D3DPOOL_MANAGED,&ib,nullptr) == D3D_OK);
	if (vb && ib) {
		void *data = nullptr;
		CHECK(ib->Lock(0,0,&data,0) == D3D_OK);
		if (data) {
			std::memcpy(data,indices,sizeof(indices));
			ib->Unlock();
			begin(device,BLUE);
			device->SetFVF(fvf);
			device->SetStreamSource(0,vb,0,Stride);
			device->SetIndices(ib);
			const Range range{base,5,visible};
			Bind(device,{vb,&range,1});
			CHECK(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,base,1,4,0,2) == D3D_OK);
			Bind(device,{});
			read_back(device);
			CHECK_PIXEL(16,16,GREEN);
			CHECK_PIXEL(2,2,BLUE);
			device->SetStreamSource(0,nullptr,0,0);
			device->SetIndices(nullptr);
		}
	}
	if (ib) ib->Release();
	if (vb) vb->Release();

	// A mirror render can advance WW3D's counter. Only Present starts a new picture.
	const auto mainView = CurrentFrame(device,8);
	CHECK(mainView.picture == mirror.picture && mainView.device == mirror.device && mainView.scene == mirror.scene);
	CHECK(device->Present(nullptr,nullptr,nullptr,nullptr) == D3D_OK);
	CHECK(CurrentFrame(device,8).picture != mainView.picture);
}

int main()
{
	// The ocean checks here count the previous Modern water's headed cascade updates. Clean FFT water is now
	// the default and updates its own global cascades, so pin the previous path unless the caller chose one.
	setenv("ZH_WATER_CLEAN", "0", 0);
	IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
	D3DPRESENT_PARAMETERS parameters;
	memset(&parameters, 0, sizeof(parameters));
	parameters.BackBufferWidth = TARGET_SIZE;
	parameters.BackBufferHeight = TARGET_SIZE;
	parameters.BackBufferFormat = D3DFMT_X8R8G8B8;
	parameters.Windowed = 1;
	parameters.EnableAutoDepthStencil = 1;
	parameters.AutoDepthStencilFormat = D3DFMT_D24S8;
	IDirect3DDevice9 *created = NULL;
	CHECK(d3d->CreateDevice(0, D3DDEVTYPE_HAL, NULL, 0, &parameters, &created) == D3D_OK);
	PosixDevice9 *device = static_cast<PosixDevice9 *>(created);

	// Battle marks, water splashes and the collapse want a live GPU frame, not a device alone.
	CHECK(!RenderEffects::WorldEffectsAvailable(static_cast<IDirect3DDevice9 *>(NULL)));
	CHECK(!RenderEffects::WorldEffectsAvailable(device));

	// Headless first: a draw succeeds and records nothing.
	ScreenVertex v[6];
	quad(v, 0, 0, 8, 8, 0.5f, RED);
	device->SetFVF(SCREEN_FVF);
	CHECK(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ScreenVertex)) == D3D_OK);
	CHECK(device->Draws_Recorded() == 0);
	CHECK(!SunShadow::Begin(device,32));
	CHECK(!SunShadow::Parameters(device,0,.5f,0,0,0,1,0));
	CHECK(!SunShadow::OwnsSceneShadows(device));

	if (!SDL_Init(SDL_INIT_VIDEO) || device->Create_Gpu_Frame(true) != D3D_OK) {
		printf("posix_gpu_draw_selfcheck: SKIP - no GPU device here: %s\n", SDL_GetError());
		device->Release();
		d3d->Release();
		return failures != 0 ? 1 : 77;
	}
	check_gpu_skinning(device);
	check_render_warmup(device);
	check_projected_shadow_revisions(device);
	CHECK(RenderEffects::WorldEffectsAvailable(device));
	check_half_pixel_and_winding(device);
	check_scene_multisampling(device);
	check_render_scale(device);
	check_transformed(device);
	check_textures(device);
	check_bump_and_projection(device);
	check_water_overlay_coverage(device);
	check_fans_and_buffers(device);
	check_min_vertex(device);
	check_wide_model_ranges(device);
	check_clears_and_depth(device);
	check_render_targets(device);
	check_dirty_mips(device);
	check_cloud_shadow_fade(device);
#if defined(__linux__)
	check_sun_capture(device);
	check_sun_receivers(device);
	check_sun_smoke(device);
	check_sun_trees(device);
	check_sun_trees(device,true);
	check_sun_water(device);
	check_sun_reset(device);
	check_terrain_sun(device);
#endif
	check_refusal(device);
	check_quad_derivatives(device);
#if defined(__linux__)
    check_dynamic_vertex_staging_reuse(d3d);
    check_prepared_water_fft(d3d);
	check_sun_failures(d3d);
#endif

	printf("posix_gpu_draw_selfcheck: %s: %u draws recorded, %u textures and %u buffers uploaded, %u stale flushes\n",
		SDL_GetGPUDeviceDriver(device->Get_Gpu()->Device()), device->Draws_Recorded(),
		device->Get_Mirrors()->Textures_Uploaded(), device->Get_Mirrors()->Buffers_Uploaded(),
		device->Get_Mirrors()->Stale_Flushes());
	device->Release();
	d3d->Release();
	SDL_Quit();
	if (failures != 0) {
		printf("posix_gpu_draw_selfcheck: %d FAILED\n", failures);
		return 1;
	}
	return 0;
}
