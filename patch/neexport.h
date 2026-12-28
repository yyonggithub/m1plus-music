/* NetEase cache export session (patch/neexport.c; docs/modules/neexport.md). */
#pragma once

/* Start the export session into target; 0 on success. */
int ne_export_begin(const char *target);
/* Cancel an armed session that never began (the move picker was closed without choosing). */
void ne_export_disarm(void);
