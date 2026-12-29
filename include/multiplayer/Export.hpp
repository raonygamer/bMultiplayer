#pragma once

/// Imports the public bMultiplayer classes and functions from the loaded mod.
#if defined(_WIN32)
#if defined(MULTIPLAYER_BUILD)
#define MULTIPLAYER_API __declspec(dllexport)
#else
#define MULTIPLAYER_API __declspec(dllimport)
#endif
#else
#define MULTIPLAYER_API __attribute__((visibility("default")))
#endif
