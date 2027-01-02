"""Temporary allow-list of shared files that still contain fork NetEase references (emptied by Task 6)."""

ALLOWED = {
    # Task 5 routes shared playback UI and queue seams through the neutral extension API.
    'patch/lvplay.c': 'Task 5: playback UI extension API',
    'patch/lvqueue.c': 'Task 5: queue extension API',
    'patch/shuffle.c': 'Task 5: queue adapter',
}
