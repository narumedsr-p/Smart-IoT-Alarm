/* songs.c -- the alarm tune played on ring (M4). Rick Astley — Never Gonna
   Give You Up (chorus hook), looped by alarm_manager until dismissed. */
#include "songs.h"

#define G4 392
#define A4 440
#define B4 494
#define C5 523
#define D5 587
#define E5 659
#define R  0

const note_t alarm_song[] = {
    /* "Never gonna give you up" */
    { G4, 170 }, { A4, 170 }, { C5, 170 }, { A4, 170 },
    { E5, 360 }, { E5, 360 }, { D5, 540 }, { R, 170 },
    /* "Never gonna let you down" */
    { G4, 170 }, { A4, 170 }, { C5, 170 }, { A4, 170 },
    { D5, 360 }, { D5, 360 }, { C5, 170 }, { B4, 170 }, { A4, 420 }, { R, 170 },
    /* "Never gonna run around and desert you" */
    { G4, 170 }, { A4, 170 }, { C5, 170 }, { A4, 170 },
    { C5, 360 }, { D5, 360 }, { B4, 170 }, { A4, 170 }, { G4, 360 }, { R, 120 },
    { G4, 360 }, { D5, 360 }, { C5, 560 }, { R, 360 },
};
const size_t alarm_song_len = sizeof(alarm_song) / sizeof(alarm_song[0]);
