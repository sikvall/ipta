/*
 * cfg2
 * a simplistic configuration parser for INI like syntax in ANSI C
 *
 * author: lubomir i. ivanov (neolit123 at gmail)
 * this code is released in the public domain without warranty of any kind.
 * providing credit to the original author is recommended but not mandatory.
 *
 * cfg2.c:
 *	this file holds the library definitions
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "cfg2.h"

void cfg_cache_clear(cfg_t *st)
{
	// Clearing the cache buffers technically sets them to the first index (0)
	if (st->cache_size && st->init == CFG_TRUE) {
		memset((void *)st->cache_keys_hash, 0, st->cache_size * sizeof(cfg_uint32));
		memset((void *)st->cache_keys_index, 0, st->cache_size * sizeof(cfg_int));
	}
}

cfg_error_t cfg_cache_size_set(cfg_t *st, cfg_int size)
{
	int diff;
	cfg_uint32 *new_hash;
	cfg_int *new_index;

	if (st->init != CFG_TRUE)
		return CFG_ERROR_INIT;
	if (size < 0)
		return CFG_ERROR_CRITICAL;
	// Check if we are setting the buffers to zero length
	if (size == 0) {
		free(st->cache_keys_hash);
		st->cache_keys_hash = NULL;
		free(st->cache_keys_index);
		st->cache_keys_index = NULL;
	} else {
		new_hash = (cfg_uint32 *)realloc(st->cache_keys_hash, (size_t)size * sizeof(cfg_uint32));
		if (!new_hash)
			return CFG_ERROR_ALLOC;
		st->cache_keys_hash = new_hash;

		new_index = (cfg_int *)realloc(st->cache_keys_index, (size_t)size * sizeof(cfg_int));
		if (!new_index)
			return CFG_ERROR_ALLOC;
		st->cache_keys_index = new_index;

		// if the new buffers are larger, lets fill the extra indexes with zeroes
		if (size > st->cache_size) {
			diff = size - st->cache_size;
			memset((void *)&st->cache_keys_hash[st->cache_size], 0, (size_t)diff * sizeof(cfg_uint32));
			memset((void *)&st->cache_keys_index[st->cache_size], 0, (size_t)diff * sizeof(cfg_int));
		}
	}
	st->cache_size = size;
	return CFG_ERROR_OK;
}

cfg_error_t cfg_init(cfg_t *st, cfg_int cache_size)
{
	st->entry = NULL;
	st->buf = NULL;
	st->file = NULL;
	st->nkeys = 0;
	st->buf_size = 0;
	st->cache_keys_index = NULL;
	st->cache_keys_hash = NULL;
	st->init = CFG_TRUE;
	if (cache_size < 0)
		st->cache_size = CFG_CACHE_SIZE;
	else
		st->cache_size = cache_size;
	return CFG_ERROR_OK;
}

// fast fnv-1a 32-bit hash
static cfg_uint32 cfg_hash_get(cfg_char *str)
{
	cfg_uint32 hash = 0x811c9dc5u;
	if (str)
		while (*str) {
			hash ^= (unsigned char)*str++;
			hash *= 0x01000193u;
		}
	return hash;
}

#define cfg_escape_char_trim(c, p, end)				\
	do {							\
		*(p) = (c);					\
		memmove((p) + 1, (p) + 2,			\
			(size_t)((end) - ((p) + 2)) + 1);	\
		(end)--;					\
	} while (0)

#define cfg_multi_line_trim(p, end)				\
	do {							\
		memmove((p), (p) + 2,				\
			(size_t)((end) - ((p) + 2)) + 1);	\
		(end) -= 2;					\
	} while (0)

// escape all special characters (like \n) in a string
static cfg_char *cfg_value_escape(cfg_char *str) {
	cfg_char *p = str, *end = str + strlen(str);
	cfg_char next;

	while (*p) {
		if (*p == '\\') {
			next = *(p + 1);
			switch (next) {
			case '\n': // multi-line value: remove the \\ and \n characters
				cfg_multi_line_trim(p, end);
				continue;
			case 'n':
				cfg_escape_char_trim('\n', p, end);
				break;
			case 't':
				cfg_escape_char_trim('\t', p, end);
				break;
			case 'r':
				cfg_escape_char_trim('\r', p, end);
				break;
			case 'v':
				cfg_escape_char_trim('\v', p, end);
				break;
			case 'f':
				cfg_escape_char_trim('\f', p, end);
				break;
			case 'b':
				cfg_escape_char_trim('\b', p, end);
				break;
			default:
				break;
			}
		}
		p++;
	}
	return str;
}

cfg_entry_t *cfg_entry_nth(cfg_t *st, cfg_int n)
{
	if (n < 0 || n > st->nkeys - 1 || !st->nkeys)
		return NULL;
	return &(st->entry[n]);
}

cfg_char* cfg_key_nth(cfg_t *st, cfg_int n)
{
	if (n < 0 || n > st->nkeys - 1 || !st->nkeys)
		return NULL;
	return st->entry[n].key;
}

cfg_char* cfg_value_nth(cfg_t *st, cfg_int n)
{
	if (n < 0 || n > st->nkeys - 1 || !st->nkeys)
		return NULL;
	return st->entry[n].value;
}

cfg_int cfg_key_get_index(cfg_t *st, cfg_char *key)
{
	cfg_int i = 0;
	cfg_uint32 hash;

	if (!key || !st->nkeys)
		return -1;
	hash = cfg_hash_get(key);
	while (i < st->nkeys) {
		if (hash == st->entry[i].key_hash &&
		    st->entry[i].key && !strcmp(st->entry[i].key, key))
			return i;
		i++;
	}
	return -1;
}

cfg_char* cfg_key_get(cfg_t *st, cfg_char *value)
{
	cfg_int i = 0;
	cfg_uint32 hash;

	if (!value || !st->nkeys)
		return NULL;
	hash = cfg_hash_get(value);
	while (i < st->nkeys) {
		if (hash == st->entry[i].value_hash &&
		    st->entry[i].value && !strcmp(st->entry[i].value, value))
			return st->entry[i].key;
		i++;
	}
	return NULL;
}

cfg_char* cfg_value_get(cfg_t *st, cfg_char *key)
{
	cfg_int i;
	cfg_uint32 hash;

	if (!key || !st->nkeys)
		return NULL;
	hash = cfg_hash_get(key);

	// check for value in cache first
	if (st->cache_size > 0 && st->cache_keys_hash && st->cache_keys_index) {
		i = 0;
		while (i < st->cache_size) {
			if (hash == st->cache_keys_hash[i]) {
				cfg_int idx = st->cache_keys_index[i];
				if (idx >= 0 && idx < st->nkeys &&
				    st->entry[idx].key && !strcmp(st->entry[idx].key, key))
					return st->entry[idx].value;
			}
			i++;
		}
	}

	// check for value in main list
	i = 0;
	while (i < st->nkeys) {
		if (hash == st->entry[i].key_hash &&
		    st->entry[i].key && !strcmp(st->entry[i].key, key)) {
			if (st->cache_size > 0 && st->cache_keys_hash && st->cache_keys_index) {
				// lets add to the cache
				if (st->cache_size > 1) {
					memmove((void *)(st->cache_keys_hash + 1), (void *)st->cache_keys_hash,
					        (size_t)(st->cache_size - 1) * sizeof(cfg_uint32));
					memmove((void *)(st->cache_keys_index + 1), (void *)st->cache_keys_index,
					        (size_t)(st->cache_size - 1) * sizeof(cfg_int));
				}
				st->cache_keys_hash[0] = hash;
				st->cache_keys_index[0] = i;
			}
			return st->entry[i].value;
		}
		i++;
	}
	return NULL;
}

cfg_long cfg_value_get_long(cfg_t *st, cfg_char *key, cfg_int base)
{
	cfg_char *str = cfg_value_get(st, key);
	if (str)
		return strtol(str, NULL, base);
	return 0;
}

cfg_ulong cfg_value_get_ulong(cfg_t *st, cfg_char *key, cfg_int base)
{
	cfg_char *str = cfg_value_get(st, key);
	if (str)
		return strtoul(str, NULL, base);
	return 0;
}

// msvcr does not support strtof so we only use strtod for doubles
cfg_double cfg_value_get_double(cfg_t *st, cfg_char *key)
{
	cfg_char *str = cfg_value_get(st, key);
	if (str)
		return strtod(str, NULL);
	return 0.0;
}

cfg_error_t cfg_value_set(cfg_t *st, cfg_char *key, cfg_char *value)
{
	cfg_int i = 0;
	size_t len;
	cfg_uint32 hash_key;
	cfg_char *new_val;

	if (!st || !value || !key || st->nkeys == 0)
		return CFG_ERROR_CRITICAL;
	len = strlen(value);
	hash_key = cfg_hash_get(key);
	while (i < st->nkeys) {
		if (hash_key == st->entry[i].key_hash &&
		    st->entry[i].key && !strcmp(st->entry[i].key, key)) {
			new_val = (cfg_char *)malloc((len + 1) * sizeof(cfg_char));
			if (!new_val)
				return CFG_ERROR_ALLOC;
			memcpy(new_val, value, len + 1);
			cfg_value_escape(new_val);
			free(st->entry[i].value);
			st->entry[i].value = new_val;
			st->entry[i].value_hash = cfg_hash_get(new_val);
			return CFG_ERROR_OK;
		}
		i++;
	}
	return CFG_ERROR_KEY_NOT_FOUND;
}

static cfg_error_t cfg_free_memory(cfg_t *st)
{
	cfg_int i = 0;

	if (!st->entry && st->nkeys)
		return CFG_ERROR_CRITICAL;

	while (i < st->nkeys) {
		if (!st->entry[i].key) {
			return CFG_ERROR_NULL_KEY;
		} else {
			free(st->entry[i].key);
			st->entry[i].key = NULL;
		}
		if (st->entry[i].value) {
			free(st->entry[i].value);
			st->entry[i].value = NULL;
		}
		i++;
	}
	free(st->entry);
	st->entry = NULL;
	free(st->cache_keys_index);
	st->cache_keys_index = NULL;
	free(st->cache_keys_hash);
	st->cache_keys_hash = NULL;
	st->nkeys = 0;
	return CFG_ERROR_OK;
}

cfg_error_t cfg_free(cfg_t *st)
{
	cfg_int ret;

	if (st->init != CFG_TRUE)
		return CFG_ERROR_INIT;

	ret = cfg_free_memory(st);
	if (ret > 0)
		return ret;

	st->buf = NULL;
	st->buf_size = 0;

	if (st->file) {
		fclose(st->file);
		st->file = NULL;
	}

	memset((void *)st, 0, sizeof(*st));
	st->init = CFG_FALSE; // not needed if CFG_FALSE is zero
	return CFG_ERROR_OK;
}

static cfg_char *cfg_find_line_end(cfg_char *ls, cfg_char *bend)
{
	cfg_char *bp = ls;
	while (bp < bend) {
		if (*bp == '\n' && !(bp > ls && *(bp - 1) == '\\'))
			return bp;
		bp++;
	}
	return bend;
}

cfg_error_t cfg_parse_buffer(cfg_t *st, cfg_char *buf, cfg_int sz)
{
	cfg_int n, ret, nkeys;
	cfg_char *bp, *bend, *ls, *line_end, *ec;

	if (st->init != CFG_TRUE)
		return CFG_ERROR_INIT;

	// set buffer
	st->buf = buf;
	st->buf_size = sz;

	// clear old keys
	ret = cfg_free_memory(st);
	if (ret > 0)
		return ret;
	ret = cfg_cache_size_set(st, st->cache_size);
	if (ret > 0)
		return ret;
	cfg_cache_clear(st);

	if (!buf || sz <= 0)
		return CFG_ERROR_OK;

	// find the number of keys by going through the entire buffer initially.
	ls = st->buf;
	bend = st->buf + sz;
	nkeys = 0;
	while (ls < bend) {
		bp = cfg_find_line_end(ls, bend);
		line_end = (bp > ls && *(bp - 1) == '\r') ? bp - 1 : bp;
		if (line_end > ls && *ls != '#') {
			ec = (cfg_char *)memchr(ls, '=', (size_t)(line_end - ls));
			if (ec)
				nkeys++;
		}
		ls = (bp < bend) ? bp + 1 : bend;
	}

	if (nkeys == 0) {
		st->entry = NULL;
		st->nkeys = 0;
		return CFG_ERROR_OK;
	}

	// allocate memory for the list
	st->entry = (cfg_entry_t *)calloc((size_t)nkeys, sizeof(cfg_entry_t));
	if (!st->entry)
		return CFG_ERROR_ALLOC;

	// fill keys and values
	ls = st->buf;
	n = 0;
	while (ls < bend && n < nkeys) {
		bp = cfg_find_line_end(ls, bend);
		line_end = (bp > ls && *(bp - 1) == '\r') ? bp - 1 : bp;
		if (line_end > ls && *ls != '#') {
			ec = (cfg_char *)memchr(ls, '=', (size_t)(line_end - ls));
			if (ec) {
				size_t klen = (size_t)(ec - ls);
				size_t vlen = (size_t)(line_end - (ec + 1));

				st->entry[n].key = (cfg_char *)malloc((klen + 1) * sizeof(cfg_char));
				if (!st->entry[n].key) {
					st->nkeys = n;
					cfg_free_memory(st);
					return CFG_ERROR_ALLOC;
				}
				memcpy(st->entry[n].key, ls, klen);
				st->entry[n].key[klen] = '\0';
				st->entry[n].key_hash = cfg_hash_get(st->entry[n].key);

				if (vlen == 0) { // empty value
					st->entry[n].value = NULL;
					st->entry[n].value_hash = cfg_hash_get(NULL);
				} else {
					st->entry[n].value = (cfg_char *)malloc((vlen + 1) * sizeof(cfg_char));
					if (!st->entry[n].value) {
						free(st->entry[n].key);
						st->entry[n].key = NULL;
						st->nkeys = n;
						cfg_free_memory(st);
						return CFG_ERROR_ALLOC;
					}
					memcpy(st->entry[n].value, ec + 1, vlen);
					st->entry[n].value[vlen] = '\0';
					st->entry[n].value_hash = cfg_hash_get(cfg_value_escape(st->entry[n].value));
				}
				n++;
			}
		}
		ls = (bp < bend) ? bp + 1 : bend;
	}
	st->nkeys = n;
	return CFG_ERROR_OK;
}

cfg_error_t cfg_parse_file(cfg_t *st, cfg_char *filename)
{
	FILE *f;
	cfg_char *buf = NULL;
	cfg_int sz = 0, ret;

	if (st->init != CFG_TRUE)
		return CFG_ERROR_INIT;

	// read file
	f = fopen(filename, "r");
	if (!f)
		return CFG_ERROR_FOPEN;
	st->file = f;

	// get file size
	while (fgetc(f) != EOF)
		sz++;
	rewind(f);

	if (sz > 0) {
		buf = (cfg_char *)malloc((size_t)sz * sizeof(cfg_char));
		if (!buf) {
			fclose(f);
			st->file = NULL;
			return CFG_ERROR_ALLOC;
		}
		if (fread(buf, sizeof(cfg_char), (size_t)sz, f) != (size_t)sz) {
			free(buf);
			fclose(f);
			st->file = NULL;
			return CFG_ERROR_FREAD;
		}
	}
	fclose(f);
	st->file = NULL;

	ret = cfg_parse_buffer(st, buf, sz);
	free(buf);
	st->buf = NULL;
	return ret;
}
