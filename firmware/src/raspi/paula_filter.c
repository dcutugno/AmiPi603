/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "config.h"
#if PI5_PAULA || PPC_PAULA_HDMI || defined(PAULA_HOST_TEST)
#include "paula_filter.h"

// Original coefficient derivation: tests/paula-hdmi/filter_test.py.
// A1200 Rev 2: 680 ohm || 6800 pF feedback, fc=34419.3216 Hz. Above Nyquist:
// matched analog pole, numerator fitted to the analog gain at 20 kHz (unity DC).
// This approximates the analog audible-band response, not an A500 4.4 kHz pole.
#define FIX_B0 INT64_C(994787983)
#define FIX_B1 INT64_C(67090819)
#define FIX_P  INT64_C(11863022)
// Requested LED approximation: 3300 Hz Butterworth Q=1/sqrt(2), bilinear
// transform prewarped at 3300 Hz. Board's nominal RC values are not exactly this.
#define LED_B0 INT64_C(38050806)
#define LED_B1 INT64_C(76101612)
#define LED_B2 INT64_C(38050806)
#define LED_A1 (-INT64_C(1504758279))
#define LED_A2 INT64_C(583219680)

static int64_t roundDivide(int64_t value, int64_t divisor)
{
    return (value + (value < 0 ? -divisor/2 : divisor/2)) / divisor;
}

static int32_t history(struct PaulaFilter* f, int64_t value)
{
    // Four times PCM full scale. Also bounds each recurrence accumulator below
    // 2^61 even for arbitrary full-scale input; no signed-overflow dependency.
    const int64_t limit = INT64_C(1) << 29;
    value = roundDivide(value, INT64_C(1) << 30);
    if (value > limit) { value = limit; f->clips++; }
    if (value < -limit) { value = -limit; f->clips++; }
    return (int32_t)value;
}

void paulaFilterFrame(struct PaulaFilter* f, int16_t pcm[2], unsigned led_on)
{
    for (unsigned side = 0; side < 2; side++) {
        struct PaulaFilterChannel* c = &f->channel[side];
        int32_t input = (int32_t)pcm[side] * 4096;
        int32_t fixed = history(f, FIX_B0*input + FIX_B1*c->fixed_x + FIX_P*c->fixed_y);
        c->fixed_x = input; c->fixed_y = fixed;
        int32_t led = history(f, LED_B0*fixed + LED_B1*c->x1 + LED_B2*c->x2 - LED_A1*c->y1 - LED_A2*c->y2);
        c->x2 = c->x1; c->x1 = fixed; c->y2 = c->y1; c->y1 = led;
        // Run LED histories while bypassed: switching never clears their state.
        int64_t output = roundDivide(led_on ? led : fixed, 4096);
        if (output > 32767) { output = 32767; f->clips++; }
        if (output < -32768) { output = -32768; f->clips++; }
        pcm[side] = (int16_t)output;
    }
}
#endif
