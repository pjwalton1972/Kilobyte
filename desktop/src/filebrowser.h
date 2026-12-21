// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The app's own file and folder chooser, for systems with no file dialog of
// their own (the Nintendo Switch). Same arguments and answers as SDL's.
#pragma once
#include <SDL3/SDL.h>
#include <string>

namespace filebrowser {
void openFile(SDL_DialogFileCallback cb, void* ud, const SDL_DialogFileFilter* filters, int nfilters, const char* start);
void openFolder(SDL_DialogFileCallback cb, void* ud, const char* start);
bool isOpen();
void draw();        // once a frame, between ImGui::NewFrame and Render
void back();        // the controller's Back button: up a folder, or cancel at the top
}  // namespace filebrowser
