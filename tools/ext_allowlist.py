"""Temporary allow-list of shared files that still contain fork NetEase references (emptied by Task 6)."""

ALLOWED = {
    # Task 4 routes shared source/navigation seams through the neutral extension API.
    'patch/entries.h': 'Task 4: extension API',
    'patch/home.c': 'Task 4: extension API boot seam',
    'patch/home.h': 'Task 4: extension API',
    'patch/libsrc.c': 'Task 4: extension API',
    'patch/lvcc.c': 'Task 4: extension API',
    'patch/lvedit.c': 'Task 4: extension API',
    'patch/lvgl/lvlyr.c': 'Task 4: extension API',
    'patch/lvhost.c': 'Task 4: extension API',
    'patch/lvinfo.c': 'Task 4: extension API',
    'patch/lvlyr.c': 'Task 4: extension API',
    'patch/lvpage.h': 'Task 4: extension API',
    'patch/lyrics.c': 'Task 4: extension API',
    'patch/m1plus.c': 'Task 4: extension API',
    'patch/nowplaying.c': 'Task 4: extension API',
    'patch/onlineart.c': 'Task 4: extension API',
    'patch/playmore.c': 'Task 4: extension API',
    'patch/qsave.c': 'Task 4: extension API',
    'patch/queuepage.c': 'Task 4: extension API',
    'patch/recent.c': 'Task 4: extension API',
    'patch/sbsrc.c': 'Task 4: extension API',
    'patch/scrobble.c': 'Task 4: extension API',
    'patch/setfiles.c': 'Task 4: extension API',
    # Task 5 routes shared playback UI and queue seams through the neutral extension API.
    'patch/lvplay.c': 'Task 5: playback UI extension API',
    'patch/lvqueue.c': 'Task 5: queue extension API',
    'patch/shuffle.c': 'Task 5: queue adapter',
}
