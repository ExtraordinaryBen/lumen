#ifndef AGS_JSON_H
#define AGS_JSON_H

#include <stddef.h>
#include <stdint.h>

/* Append-only JSON writer into a growing heap buffer. Commas are inserted automatically.
 * On allocation failure `failed` is set and further writes are ignored. */
typedef struct {
    char *buf;
    size_t len;
    size_t cap;
    int need_comma;
    int failed;
} ags_json;

void ags_json_init(ags_json *j);
void ags_json_free(ags_json *j);
void ags_json_obj_begin(ags_json *j);
void ags_json_obj_end(ags_json *j);
void ags_json_arr_begin(ags_json *j);
void ags_json_arr_end(ags_json *j);
void ags_json_key(ags_json *j, const char *key);
void ags_json_str(ags_json *j, const char *value);
void ags_json_strn(ags_json *j, const char *value, size_t len);
void ags_json_u64(ags_json *j, uint64_t value);
void ags_json_bool(ags_json *j, int value);
void ags_json_null(ags_json *j);

#endif
