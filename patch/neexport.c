/* NetEase cache export session and move destination (patch/neexport.h; docs/modules/neexport.md).
 *
 * Copyright (c) 2026 Xin. MIT licence (see LICENSE).
 */
#include "neexport.h"

int ne_export_begin(const char *target) {
    (void)target;
    return 0;
}

void ne_export_disarm(void) {}
