"""Fork-owned icon table additions for the NetEase pages and select mode."""

CARD_GLYPHS = {
    'NetEase Cache': 'hard-drive', 'Audio Quality': 'sliders-vertical',
}

POD_ROWS = {
    'NetEase Cloud Music': ('pod_ic_netease', 'music'),
}


def selbar_pieces(mod_icons):
    """NetEase select-bar pieces: Download, Play Next, Play After (three slots)."""
    slot = mod_icons.SELBAR_SLOT
    nebar = 3 * slot
    return {
        'sg_bar_dl': ('download', mod_icons.WHITE, (0, nebar)),
        'sg_bar_next': ('list-start', mod_icons.WHITE, (-slot, nebar - slot)),
        'sg_bar_after': ('list-end', mod_icons.WHITE, (-2 * slot, nebar - 2 * slot)),
    }
