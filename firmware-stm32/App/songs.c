/* songs.c -- the alarm tune played on ring (M4). Two-tone urgent beep,
   looped by alarm_manager until the user waves it off. */
#include "songs.h"

const note_t alarm_song[] = {
    { 988, 220 }, { 0, 60 },   /* B5 */
    { 1319, 220 }, { 0, 60 },  /* E6 */
    { 988, 220 }, { 0, 60 },
    { 1319, 220 }, { 0, 300 },
};
const size_t alarm_song_len = sizeof(alarm_song) / sizeof(alarm_song[0]);
