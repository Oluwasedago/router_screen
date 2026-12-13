// Real values come from include/secrets.h (git-ignored). Builds without it
// (CI, a fresh clone) fall back to the example values so they still compile.
#pragma once
#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

// PIN for rebooting the router from the screen. Empty = reboot is disabled.
#ifndef REBOOT_PIN
#define REBOOT_PIN ""
#endif

// Password for firmware updates over Wi-Fi. Empty = updates over Wi-Fi are off.
#ifndef OTA_PASSWORD
#define OTA_PASSWORD ""
#endif
