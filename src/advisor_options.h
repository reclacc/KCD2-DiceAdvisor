// SPDX-License-Identifier: GPL-3.0-only
#pragma once

struct AdvisorOptions {
    bool enabled = true;
#ifdef DICE_ADVISOR_V14
    bool russian = false;
#else
    bool russian = true;
#endif
    bool technical = false;
    int depth = 3;
    int x = 24;
    int y = 40;
    int sizePercent = 200;
};

inline AdvisorOptions advisorOptions;
