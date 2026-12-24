#pragma once

/* Reports the runtime writes without being asked (the run report, the freeze
 * heartbeat, psx_crash.txt) go to the working folder, or to the run's data
 * folder when there is one. main() leaves RECOMP_DATA_DIR naming a usable
 * absolute folder or unset (host_data_dir.h). Header-only, so the many tests
 * that link one runtime source need nothing more. */

#include <stdio.h>
#include <stdlib.h>

/* `leaf` itself, or "<data folder>/<leaf>" written to `out`. */
static inline const char *psx_host_report_path(const char *leaf, char *out, size_t cap) {
    const char *folder = getenv("RECOMP_DATA_DIR");
    int n;
    if (!folder || !folder[0]) return leaf;
    n = snprintf(out, cap, "%s/%s", folder, leaf);
    return n > 0 && (size_t)n < cap ? out : leaf;
}
