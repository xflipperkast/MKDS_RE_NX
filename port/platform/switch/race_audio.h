#pragma once

#include "frame.h"

#define RACE_AUDIO_EFFECTS_MASK ((1u << SWITCH_MAX_LOCAL_PLAYERS) - 1)
#define RACE_AUDIO_MUSIC_SHIFT SWITCH_MAX_LOCAL_PLAYERS
#define RACE_AUDIO_MENU_ROUTE 1u

// Keep the current music owner on equal laps while they're still racing.
static inline unsigned switch_race_audio_route(const FrameSnapshot *const frames[], unsigned players,
                                               unsigned previous_route) {
    if (players < 2 || !frames[0] || frames[0]->scene != 2) return RACE_AUDIO_MENU_ROUTE;

    unsigned effects = 1;
    unsigned owner = previous_route >> RACE_AUDIO_MUSIC_SHIFT;
    if (owner >= players || !frames[owner] || frames[owner]->scene != 2) owner = 0;
    for (unsigned player = 1; player < players; player++) {
        if (frames[player] && frames[player]->scene == 2) effects |= 1u << player;
    }
    for (unsigned player = 0; player < players; player++) {
        if (!(effects & (1u << player))) continue;
        const FrameSnapshot *candidate = frames[player];
        const FrameSnapshot *current = frames[owner];
        if (candidate->race_lap > current->race_lap ||
            (candidate->race_lap == current->race_lap && candidate->driving && !current->driving)) {
            owner = player;
        }
    }
    return effects | (owner << RACE_AUDIO_MUSIC_SHIFT);
}
