// utils: string, file and process helpers (implemented in utils.c).

#ifndef UTILS_H
#define UTILS_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define UTF8_CONTINUATION_MASK  (0xC0U)
#define UTF8_CONTINUATION       (0x80U)
#define MICROSECONDS_PER_SECOND (1000000U)

int32_t prefixMatch(const char *pre, const char *str);
int32_t suffixMatch(const char *suf, const char *str);
int32_t exactMatch(const char *str1, const char *str2);
int32_t hide(const char *file_name);

void getDisplayName(const char *in_name, char *out_name, size_t out_size);
void getEmuName(const char *in_name, char *out_name, size_t out_size);
void getEmuPath(const char *emu_name, char *pak_path, size_t pak_size);

void normalizeNewline(char *line);
void trimTrailingNewlines(char *line);
void trimSortingMeta(char **str);

int32_t exists(const char *path);
void touch(const char *path);
int32_t putFile(const char *path, const char *contents);
char *allocFile(const char *path);
void getFile(const char *path, char *buffer, size_t buffer_size);
int32_t putInt(const char *path, int32_t value);
int32_t getInt(const char *path);

uint64_t getMicroseconds(void);

void truncateString(char *string, size_t max_len);
void *safeMalloc(size_t size);
void *safeCalloc(size_t count, size_t size);
void *safeRealloc(void *ptr, size_t size);
char *safeStrdup(const char *str);
int32_t writeFileAtomic(const char *path, const void *data, size_t size);
FILE *startFileAtomic(const char *path, char *tmp_path, size_t tmp_size);
int32_t finishFileAtomic(FILE *file, const char *tmp_path, const char *path, int32_t ok);
void wrapString(char *string, size_t max_len, size_t max_lines);

int32_t mkdirs(const char *path);
int32_t runCommand(char *const argv[]);
int32_t signalProcesses(const char *name, int32_t sig);
const char *errorText(int32_t err, char *buffer, size_t size);
#define ERROR_TEXT_SIZE (128)

#endif
