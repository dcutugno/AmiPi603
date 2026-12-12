/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#pragma once
#include "config.h"
#if PPC_BOARD && PPC_HDMI_AUDIO && !defined(V3D_HOST_TEST)
#include "hdmi_audio.h"
#define AUDIO_YIELD() hdmiAudioYield()
#else
#define AUDIO_YIELD() ((void)0)
#endif
