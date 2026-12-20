/*
 * jmri_json.h -- a small streaming JSON reader for what JMRI's JSON server sends (Phase 15).
 *
 * Fed one byte at a time, as the bytes arrive, so a large reply never has to be held in RAM and
 * never blocks the loop. It reports what it sees to a handler: a container opening or closing,
 * and every scalar value, each with the key it sits under and its depth (the number of open
 * containers: a scalar directly inside the top-level array is at depth 1, one inside an object
 * in that array at depth 2). Strings are kept as ASCII: an escaped character outside it becomes
 * '?'. Keys longer than JSON_KEY_LEN - 1 and values longer than JSON_VALUE_LEN - 1 are cut.
 * Nesting deeper than JSON_MAX_DEPTH, or anything that is not JSON, stops the reader with an
 * error; it then ignores the rest until json_reader_reset().
 *
 * Not vendored; CommandStation's own code.
 */

#ifndef __JMRI_JSON__
#define __JMRI_JSON__

#include <stdbool.h>
#include <stdint.h>

#define JSON_MAX_DEPTH  8
#define JSON_KEY_LEN    24
#define JSON_VALUE_LEN  64      // an LCC turnout's system name, "MT<8 dotted bytes>;<8 dotted bytes>", is 49

typedef enum {
    JSON_STRING,
    JSON_NUMBER,
    JSON_TRUE,
    JSON_FALSE,
    JSON_NULL,
} json_kind_t;

typedef struct {

    // A container opened: object (true) or array (false). key is the key it sits under in its
    // parent object ("" in an array or at the top); depth counts it.
    void (*on_open)(void *context, bool is_object, const char *key, uint8_t depth);

    // A container closed; depth still counts it.
    void (*on_close)(void *context, bool is_object, uint8_t depth);

    // A scalar value inside the container at depth; key as for on_open.
    void (*on_value)(void *context, const char *key, json_kind_t kind, const char *value, uint8_t depth);

} json_handler_t;

typedef struct {

    const json_handler_t *handler;
    void *context;

    uint8_t state;
    uint8_t depth;
    bool is_object[JSON_MAX_DEPTH + 1];          // [d]: the container at depth d is an object
    bool expect_key;                             // inside an object, the next string is a key
    bool string_is_key;                          // the string being read is a key

    char key[JSON_KEY_LEN];                      // the key the next value sits under
    char text[JSON_VALUE_LEN];                   // the string or literal being read
    uint8_t text_len;
    uint8_t unicode_digits;                      // \uXXXX: hex digits still to come

    bool done;                                   // the top-level value has ended
    bool error;

} json_reader_t;

void json_reader_reset(json_reader_t *reader, const json_handler_t *handler, void *context);

// One byte of the document. False once the reader has stopped on an error.
bool json_reader_feed(json_reader_t *reader, char c);

#endif /* __JMRI_JSON__ */
