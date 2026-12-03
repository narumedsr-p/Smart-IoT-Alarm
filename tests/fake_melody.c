/* Host stub for melody.h: records whether a song is playing and how often
   play/stop were called, so alarm_manager tests can assert on ring behavior. */
#include "melody.h"

int  g_melody_playing = 0;
int  g_melody_play_calls = 0;
int  g_melody_stop_calls = 0;

void melody_init(void *htim, uint32_t channel) { (void)htim; (void)channel; }

void melody_play(const note_t *song, size_t len, bool loop)
{
    (void)song; (void)len; (void)loop;
    g_melody_playing = 1;
    g_melody_play_calls++;
}

void melody_stop(void)
{
    g_melody_playing = 0;
    g_melody_stop_calls++;
}

void melody_tick(uint32_t now_ms) { (void)now_ms; }
