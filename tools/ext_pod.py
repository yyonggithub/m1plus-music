"""Fork-owned payload build manifest: NetEase sources, linker roots, libc and hook 51."""

SOURCES = [
    'ext.c', 'nequal.c', 'necode.c', 'neparse.c', 'nelist.c', 'neapi.c', 'nelogin.c', 'necover.c', 'neaudio.c',
    'nequeue.c', 'netag.c', 'neexport.c', 'nedl.c', 'nestream.c', 'neplay.c', 'nelyric.c',
    'lvne.c', 'lvnelogin.c', 'lvneset.c',
]

# NetEase entry points and helpers the tests call directly, passed as linker roots so --gc-sections keeps
# them even when their only production caller is optional. Some entries also have page/playback callers.
KEEP = [
    'ne_quality_level', 'ne_quality_label', 'ne_level_label', 'neqr_make', 'ne_rows_free', 'ne_parse_login_code', 'ne_parse_qr_key',
    'ne_parse_account', 'ne_parse_ids', 'ne_parse_likes', 'ne_parse_rows', 'ne_parse_rows_uid', 'ne_parse_urls', 'ne_cookie_merge', 'ne_cookie_value', 'ne_cookie_parse_import',
    'ne_result_free', 'ne_api_start', 'ne_api_guard', 'ne_api_key', 'ne_api_poll_qr', 'ne_api_verify', 'ne_api_import', 'ne_api_logout',
    'ne_api_account', 'ne_api_account_login', 'ne_api_login_invalidate', 'ne_api_rows', 'ne_api_artists', 'ne_api_urls', 'ne_api_likes', 'ne_api_scrobble', 'ne_api_take', 'ne_api_take_match', 'ne_api_drop', 'ne_api_step', 'ne_auth_gen',
    'ne_api_song_detail', 'ne_api_lookup_song', 'ne_api_album_detail', 'ne_api_export_lyric', 'ne_parse_song_meta', 'ne_parse_album_meta',
    'ne_api_logged_in', 'ne_api_cancel_all', 'nelogin_open', 'nelogin_state', 'ne_cover_hash', 'ne_cover_get', 'ne_cover_trim',
    'ne_cached_cover_get', 'ne_cached_cover_remove', 'ne_cached_cover_prune', 'ne_play_start', 'ne_play_gen', 'ne_rec_ours', 'ne_playing_ours',
    'ne_api_lyric', 'ne_parse_lyric', 'ne_lyric_cache_path', 'ne_lyric_cache_exists', 'ne_lyric_access', 'ne_lyric_step', 'ne_lyric_request_current', 'ne_lyric_clear_want', 'ne_lyric_trim', 'ne_lyric_trim_keep',
    'ne_rec_cover', 'ne_rec_thumb', 'ne_rec_size', 'ne_rec_level', 'ne_rec_liked', 'ne_liked', 'ne_likes_ready', 'ne_likes_gen', 'ne_likes_need', 'ne_start_playqueue', 'ne_play_step', 'ne_play_stop', 'ne_queue_refusal', 'ne_queue_add', 'ne_queue_take_result', 'ne_queue_cancel', 'nemusic_open', 'nemusic_active', 'nemusic_open_lookup', 'pod_open_nemusic', 'pod_open_neset', 'lvneset_open',
    'ne_list_load', 'ne_list_save', 'ne_list_free', 'ne_list_owner_get', 'ne_list_owner_set', 'ne_list_clear',
    'ne_cache_remove', 'ne_cache_clear', 'ne_cache_touch', 'ne_cache_touch_lazy', 'ne_cache_flush', 'ne_cache_total', 'ne_cache_adopt_stream', 'ne_cache_adopt_download', 'ne_cache_download_cap', 'ne_cache_reserved', 'ne_cache_set_reserved', 'ne_cache_export_protect', 'ne_cache_export_clear',
    'ne_dl_add', 'ne_dl_pause', 'ne_dl_resume', 'ne_dl_cancel', 'ne_dl_state', 'ne_dl_error', 'ne_dl_progress', 'ne_dl_rows', 'ne_dl_count', 'ne_dl_version', 'ne_dl_step', 'ne_dl_boot', 'ne_dl_clear',
    'ne_stream_enable', 'ne_stream_disable', 'ne_stream_gen',
    'ne_stream_budget_add', 'ne_stream_boot', 'ne_play_stream_watch_count', 'ne_play_stream_watch_id',
    'pod_queue_replace_path', 'pod_queue_remove_netease', 'pod_queue_id_at',
    'pod_queue_fix_after_replace', 'pod_queue_fix_after_remove', 'queuepage_refresh',
    'ne_export_arm', 'ne_export_begin', 'ne_export_disarm', 'ne_export_active', 'ne_export_count', 'ne_export_row',
    'ne_export_fail_count', 'ne_export_warn_count', 'ne_export_cancel', 'ne_export_close', 'ne_export_err_key',
    'ne_export_component', 'ne_export_paths', 'ne_export_target', 'ne_export_retry', 'nt_write', 'nt_write_step', 'nt_type_of',
    'ne_api_uid', 'ne_cache_cancel', 'ne_cache_index_unreadable', 'ne_cache_lookup', 'ne_cache_mode', 'ne_cache_mode_key', 'ne_cache_path_for',
    'ne_cache_path_ours', 'ne_cache_protect_set', 'ne_cache_rows', 'ne_cache_set', 'ne_cache_take_saved', 'ne_cover_cancel_queued', 'ne_cache_usage_line',
    'ne_likes_sync', 'ne_lyric_state', 'ne_lyric_retry', 'ne_parse_playlist_info', 'ne_play_start_cached', 'ne_play_timer_active',
    'ne_playlist_info_free', 'ne_quality_get', 'ne_quality_set', 'ne_rec_song_id', 'ne_stream_budget_shrink', 'ne_stream_disk_bytes',
    'stock_start_playqueue_trampoline',
    'ext_rec_owned', 'ext_path_owned', 'ext_rec_remote', 'ext_rec_server', 'ext_rec_fav', 'ext_path_fav',
    'ext_rec_fav_gen', 'ext_rec_likes_needed', 'ext_likes_sync', 'ext_likes_gen', 'ext_rec_likes_sync',
    'ext_rec_fav_toggle', 'ext_rec_lookup', 'ext_rec_lookup_available', 'ext_rec_cover', 'ext_rec_now_cover',
    'ext_rec_thumb', 'ext_cover_gen', 'ext_rec_cover_ver', 'ext_rec_song_id', 'ext_rec_size', 'ext_rec_level',
    'ext_level_label', 'ext_rec_info_ver', 'ext_rec_info_place', 'ext_lyric_state', 'ext_lyric_request',
    'ext_lyric_retry', 'ext_lyric_resolve', 'ext_boot_early', 'ext_boot_ready', 'ext_play_retime', 'ext_open_row',
    'ext_destination_closed', 'ext_setting_file_count', 'ext_setting_file_path',
]

FUNCTIONS = {}
DATA = {}
LIBC = {
    'pthread_self': ('unsigned long', 'void'),
}

STOCK_H = [
    'extern int stock_start_playqueue_trampoline(int);',
]

HOOKS = [
    {
        'key': 'hook_start_playqueue',
        'addr': 0x4e4c00,
        'prologue': (0x3c1c0052, 0x279c3950, 0x0399e021),
        'target': 'ne_start_playqueue',
        'trampoline': 'stock_start_playqueue_trampoline',
        'resume': 0x4e4c00 + 12,
    },
]


def gen_asm(gp):
    lines = []
    for h in HOOKS:
        lines += [
            f'.globl {h["trampoline"]}', f'{h["trampoline"]}:',
            f'lui $gp, {gp >> 16}', f'ori $gp, $gp, {gp & 0xffff}',
            f'j 0x{h["resume"]:x}', 'nop',
        ]
    return lines


def install_hooks(patched, ps, payload_len, pod_module):
    entries = []
    for h in HOOKS:
        target = h['target']
        pod_module.check(pod_module.BASE <= ps[target] < pod_module.BASE + payload_len, f'{target} outside payload')
        pod_module.hook(patched, h['addr'], h['prologue'], ps[target], target)
        entries.append({'key': h['key'], 'addr': h['addr'], 'target': ps[target]})
    return entries


def pin_skipped(addr):
    return any(h['addr'] <= addr < h['addr'] + 12 for h in HOOKS)


def harness_handlers():
    out = {}
    for h in HOOKS:
        name = h['target'][3:] if h['target'].startswith('ne_') else h['target']
        out[hex(h['resume'])] = name
    return out


def manifest_hooks(ps):
    return {h['key']: {'addr': h['addr'], 'target': ps[h['target']]} for h in HOOKS}
