// SPDX-License-Identifier: GPL-3.0-only
// Lockstep: renaming a city/area, building or crossroad as a command (by SoylentGreed).
//
// The rename window (801300) writes the typed name into its target's field
// with 5290(field, length, text) at 8018d0 (swprintf with the text as its
// format): a city/area's +0x10 (0x20 characters, the city window opens it), a
// crossroad's +4 (0x40, the junction window, which then sets +0xd0 = 1), and
// a building's +0x114 (0x40). A building name must travel in full and
// before the lines at that building take its name (801994). Each PC writes
// the name at the boundary. A city is checked by position, a building by
// ID and a crossroad by its first node. Vehicles and line copies still use
// the interface switches and the line Accept.
#pragma once

#include "host.h"

void Rename_Bind(const ModHost* host);

// Render thread, at the 5290 call (game_calls): true when the name became
// a command and the window's write should be skipped.
bool Rename_Capture(unsigned __int64 field, unsigned __int64 length, unsigned __int64 text);

// The command (lockstep/commands).
bool Rename_ApplyCommand(const void* data, size_t size);

// Host, at each boundary: the cities that appeared since the last one get the
// host's names on every PC (the game draws a new city's name in the PC's own
// language). Reset when a session starts.
void Rename_ShareNewCities();
void Rename_ResetCities();
// Every PC, at each boundary: cities that appeared or were renamed, in the log.
void Rename_LogCities();
// The city labels drawn afresh after a shared city rename (see rename.cpp).
bool Rename_InstallLabelRefresh();
