/* NetEase queue adapter over the generic payload queue primitives (patch/nequeue.c, docs/modules/netease.md "Playback"). */
#pragma once

int pod_queue_replace_path(int expected_rec_id, const char *new_path);
int pod_queue_replace_netease(int expected_rec_id, const char *new_path, const char *new_name);
int pod_queue_replace_cache_path(int expected_rec_id, const char *new_path);
int pod_queue_remove_netease(int expected_rec_id);
int pod_queue_id_at(int idx);
