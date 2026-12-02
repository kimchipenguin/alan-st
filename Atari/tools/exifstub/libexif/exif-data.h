/* Stand-in for libexif, so zView's JPG codec builds without it: no EXIF
   data is ever found (only picture info and thumbnails use it). */
#ifndef EXIF_STUB_H
#define EXIF_STUB_H
#define EXIF_IFD_COUNT 5
typedef struct { int tag; } ExifEntry;
typedef struct { ExifEntry **entries; unsigned int count; } ExifContent;
typedef struct { ExifContent *ifd[EXIF_IFD_COUNT]; unsigned char *data; unsigned int size; } ExifData;
static inline ExifData *exif_data_new_from_data(const char *d, unsigned int n) { (void)d; (void)n; return 0; }
static inline void exif_data_unref(ExifData *e) { (void)e; }
static inline const char *exif_tag_get_name(int t) { (void)t; return ""; }
static inline const char *exif_entry_get_value(ExifEntry *e, char *v, unsigned int n) { (void)e; if (n) *v = 0; return v; }
#endif
