/* A shared reader for SnipLite's INI. Updates leave other keys and sections in place. */
#pragma once
#include "common.h"

enum { INI_MAX_EDITS = 64 };

typedef struct {
    WCHAR *text;
    int length, encoding;
} Ini;

typedef struct {
    const WCHAR *next, *end;
} IniCursor;

typedef struct {
    const WCHAR *key, *value;
    int key_length, value_length;
    /* The stored value, including any quotes. Used only when applying an edit. */
    const WCHAR *raw, *raw_end;
} IniEntry;

typedef struct {
    const WCHAR *key, *value;
} IniEdit;

void ini_path(WCHAR *out, int cap);
void ini_resolve(WCHAR *default_file, int cap);
bool ini_use_dir(const WCHAR *dir);
bool ini_update_active(const WCHAR *header, const IniEdit *edits, int count, bool create_only);
bool ini_read(const WCHAR *path, Ini *ini);
void ini_free(Ini *ini);
IniCursor ini_section(const Ini *ini);
bool ini_next(IniCursor *cursor, IniEntry *entry);
bool ini_key_is(const IniEntry *entry, const WCHAR *key);
bool ini_value(const IniEntry *entry, WCHAR *out, int cap);
bool ini_get(const Ini *ini, const WCHAR *key, WCHAR *out, int cap);

/* A standalone update is serialized per file with all other SnipLite writers.
 * When create_only is true, existing contents are left untouched. */
bool ini_update(const WCHAR *path, const WCHAR *header, const IniEdit *edits, int count, bool create_only);
