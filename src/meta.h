/* SPDX-License-Identifier: GPL-3.0-or-later */
/* colour profile and print resolution: read from the source, written into the saved file */
#ifndef META_H
#define META_H
#include <stdio.h>
#include "app.h"
typedef struct { unsigned char *icc; size_t icc_len; double xdpi, ydpi; } Meta;
void meta_read(const char *path, Meta *m);   /* path may be NULL */
void meta_free(Meta *m);
/* copies the encoded JPEG or PNG in "in" to out, adding EXIF ("Exif\0\0" block, may be NULL) and m */
int meta_write(FILE *out, const unsigned char *in, size_t n, int jpg,
               const unsigned char *exif, unsigned exif_len, const Meta *m);
#endif
