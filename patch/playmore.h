/* M1+ Music Now Playing lookup helpers (patch/playmore.c). */
#pragma once

int pm_goto(
    int artist); /* Go to Artist (1) / Go to Album (0) for the playing track (1 handled or Subsonic miss told, 0 nothing opened) */
int pm_goto_names(const char *album, const char *artist_name, int go_artist); /* any local track by album/artist name */
int pm_goto_rec(void *rec, int artist); /* any record: NetEase lookup, Subsonic source or local library */
