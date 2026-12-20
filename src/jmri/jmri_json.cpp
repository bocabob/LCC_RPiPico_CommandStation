/*
 * jmri_json.cpp -- a small streaming JSON reader. See jmri_json.h.
 *
 * Not vendored; CommandStation's own code.
 */

#include "jmri_json.h"

#include <string.h>

enum {
    S_VALUE,          // a value is due (or, in an object, a key; or the container may close)
    S_STRING,         // inside a string
    S_ESCAPE,         // after a backslash in a string
    S_UNICODE,        // inside \uXXXX
    S_LITERAL,        // inside a number, true, false or null
    S_AFTER_KEY,      // a key has been read, ':' is due
    S_AFTER_VALUE,    // a value has ended, ',' or the container's close is due
};


static void _fail(json_reader_t *r) {

    r->error = true;
}

static bool _in_object(const json_reader_t *r) {

    return r->depth > 0 && r->is_object[r->depth];
}

static void _append(json_reader_t *r, char c) {

    if (r->text_len < JSON_VALUE_LEN - 1) {

        r->text[r->text_len++] = c;

    }
}

static void _emit_value(json_reader_t *r, json_kind_t kind) {

    r->text[r->text_len] = '\0';

    if (r->handler->on_value) {

        r->handler->on_value(r->context, r->key, kind, r->text, r->depth);

    }

    r->key[0] = '\0';

    if (r->depth == 0) {

        r->done = true;

    }

    r->state = S_AFTER_VALUE;
}

static void _open(json_reader_t *r, bool is_object) {

    if (r->depth >= JSON_MAX_DEPTH) {

        _fail(r);
        return;

    }

    r->depth++;
    r->is_object[r->depth] = is_object;

    if (r->handler->on_open) {

        r->handler->on_open(r->context, is_object, r->key, r->depth);

    }

    r->key[0] = '\0';
    r->expect_key = is_object;
    r->state = S_VALUE;
}

static void _close(json_reader_t *r, bool is_object) {

    if (r->depth == 0 || r->is_object[r->depth] != is_object) {

        _fail(r);
        return;

    }

    if (r->handler->on_close) {

        r->handler->on_close(r->context, is_object, r->depth);

    }

    r->depth--;
    r->key[0] = '\0';
    r->state = S_AFTER_VALUE;

    if (r->depth == 0) {

        r->done = true;

    }
}

static bool _is_space(char c) {

    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool _is_literal_char(char c) {

    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '+' || c == '-';
}

static void _end_literal(json_reader_t *r) {

    r->text[r->text_len] = '\0';

    if (strcmp(r->text, "true") == 0) {

        _emit_value(r, JSON_TRUE);

    } else if (strcmp(r->text, "false") == 0) {

        _emit_value(r, JSON_FALSE);

    } else if (strcmp(r->text, "null") == 0) {

        _emit_value(r, JSON_NULL);

    } else if (r->text[0] == '-' || (r->text[0] >= '0' && r->text[0] <= '9')) {

        _emit_value(r, JSON_NUMBER);

    } else {

        _fail(r);

    }
}

void json_reader_reset(json_reader_t *reader, const json_handler_t *handler, void *context) {

    memset(reader, 0, sizeof(*reader));
    reader->handler = handler;
    reader->context = context;
    reader->state = S_VALUE;
}

bool json_reader_feed(json_reader_t *r, char c) {

    if (r->error) {

        return false;

    }

    if (r->done) {

        if (!_is_space(c)) {

            _fail(r);   // anything after the document

        }

        return !r->error;

    }

    switch (r->state) {

        case S_VALUE:

            if (_is_space(c)) {

                break;

            }

            if (_in_object(r) && r->expect_key) {

                if (c == '"') {

                    r->string_is_key = true;
                    r->text_len = 0;
                    r->state = S_STRING;

                } else if (c == '}') {

                    _close(r, true);   // an empty object (or a trailing comma, tolerated)

                } else {

                    _fail(r);

                }

                break;

            }

            if (c == '{') {

                _open(r, true);

            } else if (c == '[') {

                _open(r, false);

            } else if (c == ']' && r->depth > 0 && !r->is_object[r->depth]) {

                _close(r, false);   // an empty array

            } else if (c == '"') {

                r->string_is_key = false;
                r->text_len = 0;
                r->state = S_STRING;

            } else if (_is_literal_char(c)) {

                r->text_len = 0;
                _append(r, c);
                r->state = S_LITERAL;

            } else {

                _fail(r);

            }

            break;

        case S_STRING:

            if (c == '\\') {

                r->state = S_ESCAPE;

            } else if (c == '"') {

                r->text[r->text_len] = '\0';

                if (r->string_is_key) {

                    strncpy(r->key, r->text, JSON_KEY_LEN - 1);
                    r->key[JSON_KEY_LEN - 1] = '\0';
                    r->expect_key = false;
                    r->state = S_AFTER_KEY;

                } else {

                    _emit_value(r, JSON_STRING);

                }

            } else {

                _append(r, ((unsigned char) c < 0x80) ? c : '?');   // UTF-8 bytes of a non-ASCII character

            }

            break;

        case S_ESCAPE:

            switch (c) {

                case 'n': _append(r, ' '); break;
                case 't': _append(r, ' '); break;
                case 'r': break;
                case 'b': break;
                case 'f': break;
                case 'u': r->unicode_digits = 4; r->state = S_UNICODE; return true;
                default:  _append(r, c); break;   // \" \\ \/

            }

            r->state = S_STRING;
            break;

        case S_UNICODE:

            if (--r->unicode_digits == 0) {

                _append(r, '?');   // not kept: the display's fonts are ASCII
                r->state = S_STRING;

            }

            break;

        case S_LITERAL:

            if (_is_literal_char(c)) {

                _append(r, c);
                break;

            }

            _end_literal(r);

            if (!r->error && !r->done) {

                return json_reader_feed(r, c);   // this character belongs to what follows

            }

            if (r->done && !_is_space(c)) {

                _fail(r);

            }

            break;

        case S_AFTER_KEY:

            if (_is_space(c)) {

                break;

            }

            if (c == ':') {

                r->state = S_VALUE;

            } else {

                _fail(r);

            }

            break;

        case S_AFTER_VALUE:

            if (_is_space(c)) {

                break;

            }

            if (c == ',' && r->depth > 0) {

                r->expect_key = _in_object(r);
                r->state = S_VALUE;

            } else if (c == '}') {

                _close(r, true);

            } else if (c == ']') {

                _close(r, false);

            } else {

                _fail(r);

            }

            break;

        default:

            _fail(r);
            break;

    }

    return !r->error;
}
