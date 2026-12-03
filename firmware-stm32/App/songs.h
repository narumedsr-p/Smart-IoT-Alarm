/* songs.h -- the alarm tune. Real array lives in songs.c (firmware); host
   tests provide their own definition. alarm_manager plays this on ring. */
#ifndef SONGS_H
#define SONGS_H

#include "melody.h"

extern const note_t  alarm_song[];
extern const size_t  alarm_song_len;

#endif /* SONGS_H */
