/* Update Library > Choose Folders picker (patch/lupick.c): the single-folder move destination mode. */
#pragma once

/* Open the picker in move mode: 0 once it is up, -1 when it could not open, -2 when the asset is not ours. */
int lupick_open_move(void);
