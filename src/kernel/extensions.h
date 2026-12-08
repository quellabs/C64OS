/*
 * The KERNAL's side of KERNAL extensions (docs/extensions.md): the table
 * of entry points every extension gets (kxt_api.c), and loading the .KXT
 * files the loader read from the extensions folder into the extension
 * area (kxt_load.c). The list of extensions and devices, matching and
 * requests are below it, in drivers/kxt.c.
 */
#ifndef SIXTYFOUR_EXTENSIONS_H
#define SIXTYFOUR_EXTENSIONS_H

#include "shared/boot_info.h"
#include "shared/kxt.h"

/* Where KERNAL extensions are mapped: kernel-only, in the top 2 GiB with the
 * KERNAL. */
#define KXT_BASE 0xFFFFFFFFC0000000ULL
#define KXT_END  0xFFFFFFFFE0000000ULL

extern const kxt_api_t kxt_api;

void kxt_load_files(const boot_info_t *info);

#endif
