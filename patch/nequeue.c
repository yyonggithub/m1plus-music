/* NetEase queue adapter (patch/nequeue.h, docs/modules/netease.md "Playback"): the playing queue's path of one NetEase
 * record is replaced with a fresh URL, a NetEase record is removed, and the record id at an index is read. All queue
 * changes take the payload lock and hand the generic Shuffle order/preload invariants to patch/shuffle.c.
 * Replacement finds the row by REC_ID anywhere in the queue (current, history or future) without moving the play
 * position or starting playback; only a changed next row cancels the gapless preload. Removal stays limited to rows
 * after the playing one: removing the current or a history row would have to renumber the play position. */
#include "offsets.inc"
#include "stock.h"
#include "common.h"
#include "home.h"
#include "qsave.h"
#include "nequeue.h"

#define P(r, off) (*(char **)((char *)(r) + (off)))

static int dlna_running(void) { return *(volatile int *)DMR_SERVERFLAG == 1; }

static int queue_replace_path(int expected_rec_id, const char *new_path, const char *new_name) {
    void *q;
    char tmp[REC_SIZE], old[REC_SIZE];
    int pos;
    if (!new_path || !new_path[0]) return -1;
    pod_queue_lock();
    q = *(void **)PLAY_QUEUE;
    pos = mclGetPlayPos();
    unsigned n = q ? deque_size(q) : 0;
    if (home_off() || dlna_running() || !q || pos < 0 || (unsigned)pos >= n) {
        pod_queue_unlock();
        return -1;
    }
    unsigned idx = n;
    for (unsigned i = 0; i < n; ++i)
        if (I(deque_at(q, i), REC_ID) == expected_rec_id) {
            idx = i;
            break;
        }
    if (idx >= n) {
        pod_queue_unlock();
        return -1;
    }
    void *row = deque_at(q, idx);
    memcpy(old, row, REC_SIZE);
    memcpy(tmp, row, REC_SIZE);
    P(tmp, REC_PATH) = (char *)new_path;
    if (new_name && new_name[0]) P(tmp, REC_NAME) = (char *)new_name;
    void *dq = _create_deque("stSongInfo");
    if (!dq) {
        pod_queue_unlock();
        return -1;
    }
    deque_init(dq);
    _deque_push_back(dq, tmp);
    void *nr = deque_size(dq) == 1 ? deque_at(dq, 0) : (void *)0;
    if (!nr) {
        deque_destroy(dq);
        pod_queue_unlock();
        return -1;
    }
    memcpy(row, nr, REC_SIZE);
    memcpy(nr, old, REC_SIZE); /* old strings, freed with the temporary deque */
    deque_destroy(dq);
    pod_queue_fix_after_replace(idx, pos);
    pod_queue_unlock();
    qsave_mark_dirty();
    return 0;
}

int pod_queue_replace_path(int expected_rec_id, const char *new_path) {
    return queue_replace_path(expected_rec_id, new_path, (const char *)0);
}

int pod_queue_replace_netease(int expected_rec_id, const char *new_path, const char *new_name) {
    return queue_replace_path(expected_rec_id, new_path, new_name);
}

int pod_queue_replace_cache_path(int expected_rec_id, const char *new_path) {
    return queue_replace_path(expected_rec_id, new_path, (const char *)0);
}

int pod_queue_remove_netease(int expected_rec_id) {
    void *q;
    void (*pop)(void *) = cstl_pop_back();
    int pos;
    pod_queue_lock();
    q = *(void **)PLAY_QUEUE;
    pos = mclGetPlayPos();
    unsigned size = q ? deque_size(q) : 0;
    if (home_off() || dlna_running() || !q || pos < 0 || (unsigned)pos >= size || !pop) {
        pod_queue_unlock();
        return -1;
    }
    unsigned idx = size;
    for (unsigned i = 0; i < size; ++i)
        if (I(deque_at(q, i), REC_ID) == expected_rec_id) {
            idx = i;
            break;
        }
    if (idx >= size || idx <= (unsigned)pos) {
        pod_queue_unlock();
        return -1;
    }
    /* Move the row to the end so the pop frees its strings, as the generic remove editor does. */
    char tmp[REC_SIZE];
    memcpy(tmp, deque_at(q, idx), REC_SIZE);
    for (unsigned i = idx; i + 1 < size; ++i) memcpy(deque_at(q, i), deque_at(q, i + 1), REC_SIZE);
    memcpy(deque_at(q, size - 1), tmp, REC_SIZE);
    pod_queue_fix_after_remove(idx, size, pos);
    pop(q);
    pod_queue_unlock();
    qsave_mark_dirty();
    return 0;
}

int pod_queue_id_at(int idx) {
    void *q;
    int id = 0;
    pod_queue_lock();
    q = *(void **)PLAY_QUEUE;
    if (q && idx >= 0 && (unsigned)idx < deque_size(q)) id = I(deque_at(q, (unsigned)idx), REC_ID);
    pod_queue_unlock();
    return id;
}
