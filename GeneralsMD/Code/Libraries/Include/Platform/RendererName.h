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

// Renderer identity and optional visible-presentation observation for the engine.
// The SDL adapter resolves the current frame internally; callers never downcast a legacy device.
// Identity is compared only, and Serial advances after a successful visible swapchain submission.

#pragma once

#ifndef RENDERERNAME_H
#define RENDERERNAME_H

#include <cstdint>
struct RendererPresentation {
    const void *Identity = nullptr;
    std::uint64_t Serial = 0;
};
#if defined(ZH_RENDERER_SDL_GPU)
#include <string>
const char16_t *Renderer_Name();
bool Renderer_Has_Gpu();
const char *Renderer_GPU_Driver();
// Retain SDL's reason across cleanup. A window/target failure can occur
// after the configured driver has already started successfully.
struct RendererStartupError {
    bool DriverFailed = false;
    std::string Message;
};
RendererStartupError &Renderer_Startup_Error();
RendererPresentation Renderer_Current_Presentation();
#endif

#endif // RENDERERNAME_H
