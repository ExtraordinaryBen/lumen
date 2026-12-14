#ifndef LGS_JSON_H
#define LGS_JSON_H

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
} lgs_json;

void lgs_json_init(lgs_json *j);
void lgs_json_free(lgs_json *j);
void lgs_json_obj_begin(lgs_json *j);
void lgs_json_obj_end(lgs_json *j);
void lgs_json_arr_begin(lgs_json *j);
void lgs_json_arr_end(lgs_json *j);
void lgs_json_key(lgs_json *j, const char *key);
void lgs_json_str(lgs_json *j, const char *value);
void lgs_json_strn(lgs_json *j, const char *value, size_t len);
void lgs_json_u64(lgs_json *j, uint64_t value);
void lgs_json_bool(lgs_json *j, int value);
void lgs_json_null(lgs_json *j);

#endif
