// ma_cheats: reads RetroArch .cht cheat files for minarch and applies the
// enabled codes.

#include "ma_cheats.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glob.h>

#include "api.h"
#include "utils.h"

struct Cheats cheatcodes;

#define CHEAT_MAX_DESC_LEN 27U
#define CHEAT_MAX_LINE_LEN 52U
#define CHEAT_MAX_LINES    3U

static int32_t cheat_index(const char *ptr)
{
    int32_t index = -1;
    if (isdigit((uint8_t) ptr[5]) != 0)
    {
        char *end = NULL;
        errno = 0;
        int32_t value = strtol(&ptr[5], &end, 10);
        if ((errno == 0) && (value >= 0))
        {
            index = (int32_t) value;
        }
    }
    return index;
}

static size_t parse_count(FILE *file)
{
    size_t count = 0;
    errno = 0;
    int32_t pos = ftell(file);
    if (pos < 0)
    {
        LOG_warn("cheats: can't tell the file position\n");
    }
    else
    {
        char line[512];
        while (fgets(line, sizeof(line), file) != NULL)
        {
            const char *ptr = strstr(line, "cheat");
            if (ptr != NULL)
            {
                int32_t index = cheat_index(ptr);
                if (index >= 0)
                {
                    size_t needed = (size_t) index + 1U;
                    if (needed > count)
                    {
                        count = needed;
                    }
                }
            }
        }
        if (fseek(file, pos, SEEK_SET) != 0)
        {
            LOG_warn("cheats: can't rewind the file\n");
            count = 0;
        }
    }
    return count;
}

static const char *find_val(const char *start)
{
    const char *val = NULL;
    size_t i = 0;
    while ((start[i] != '\0') && (isspace((uint8_t) start[i]) == 0))
    {
        i++;
    }
    if (start[i] != '\0')
    {
        do
        {
            i++;
        } while (isspace((uint8_t) start[i]) != 0);

        if (start[i] == '=')
        {
            do
            {
                i++;
            } while (isspace((uint8_t) start[i]) != 0);
            val = &start[i];
        }
    }
    return val;
}

static int32_t parse_bool(const char *ptr, int32_t *out)
{
    int32_t result = 0;
    if (strncasecmp(ptr, "true", 4) == 0)
    {
        *out = 1;
    }
    else if (strncasecmp(ptr, "false", 5) == 0)
    {
        *out = 0;
    }
    else
    {
        result = -1;
    }
    return result;
}

static int32_t parse_string(const char *ptr, char *buf, size_t len)
{
    size_t p = 0U;

    int32_t result = -1;

    buf[0] = '\0';

    if (ptr[p] == '"')
    {
        size_t index = 0U;
        p++;

        while ((ptr[p] != '\0') && (ptr[p] != '"') && (index < (len - 1U)))
        {
            if ((ptr[p] == '\\') && (ptr[p + 1U] != '\0'))
            {
                buf[index] = ptr[p + 1U];
                p += 2U;
            }
            else if ((ptr[p] == '&') && (strncmp(&ptr[p], "&quot;", 6) == 0))
            {
                buf[index] = '"';
                p += 6U;
            }
            else
            {
                buf[index] = ptr[p];
                p++;
            }
            index++;
        }

        if (ptr[p] != '"')
        {
            buf[0] = '\0';
        }
        else
        {
            buf[index] = '\0';
            result = 0;
        }
    }
    return result;
}

static int32_t parse_cheats(struct Cheats *cheats, FILE *file)
{
    int32_t ret = -1;
    char line[512];
    char buf[512];
    const char *ptr;

    bool done = false;
    while (!done)
    {
        if (fgets(line, sizeof(line), file) == NULL)
        {
            ret = 0;
            done = true;
            continue;
        }

        size_t line_len = strlen(line);
        if (line_len == 0U)
        {
            continue;
        }
        if ((line[line_len - 1U] != '\n') && (feof(file) == 0))
        {
            LOG_warn("Cheat line too long\n");
            continue;
        }

        ptr = strstr(line, "cheat");
        if (ptr != NULL)
        {
            int32_t index = cheat_index(ptr);
            struct Cheat *cheat;
            size_t len;

            if ((index < 0) || ((size_t) index >= cheats->count))
            {
                continue;
            }
            cheat = &cheats->cheats[index];

            if (strstr(ptr, "_desc") != NULL)
            {
                ptr = find_val(ptr);
                if ((ptr == NULL) || (parse_string(ptr, buf, sizeof(buf)) != 0))
                {
                    LOG_warn("Couldn't parse cheat %d description\n", index);
                    continue;
                }

                len = strlen(buf);
                if (len == 0U)
                {
                    continue;
                }

                cheat->name = safeCalloc(len + 1U, sizeof(char));
                if (cheat->name == NULL)
                {
                    done = true;
                    continue;
                }

                (void) strncpy(cheat->name, buf, len);
                truncateString(cheat->name, CHEAT_MAX_DESC_LEN);

                if (len >= CHEAT_MAX_DESC_LEN)
                {
                    cheat->info = safeCalloc(len + 1U, sizeof(char));
                    if (cheat->info == NULL)
                    {
                        done = true;
                        continue;
                    }

                    (void) strncpy(cheat->info, buf, len);
                    wrapString(cheat->info, CHEAT_MAX_LINE_LEN, CHEAT_MAX_LINES);
                }
            }
            else if (strstr(ptr, "_code") != NULL)
            {
                ptr = find_val(ptr);
                if ((ptr == NULL) || (parse_string(ptr, buf, sizeof(buf)) != 0))
                {
                    LOG_warn("Couldn't parse cheat %d code\n", index);
                    continue;
                }

                len = strlen(buf);
                if (len == 0U)
                {
                    continue;
                }

                cheat->code = safeCalloc(len + 1U, sizeof(char));
                if (cheat->code == NULL)
                {
                    done = true;
                    continue;
                }

                (void) strncpy(cheat->code, buf, len);
            }
            else if (strstr(ptr, "_enable") != NULL)
            {
                ptr = find_val(ptr);
                if ((ptr == NULL) || (parse_bool(ptr, &cheat->enabled) != 0))
                {
                    LOG_warn("Couldn't parse cheat %d enabled\n", index);
                    continue;
                }
            }
            else
            {
            }
        }
    }

    return ret;
}

static void Cheat_getPaths(const struct CheatContext *ctx, char paths[CHEAT_MAX_PATHS][MAX_PATH], size_t *count)
{
    const size_t sanitized_paths_count = 3U;

    (void) snprintf(paths[(*count)++], sizeof(paths[0]), "%s/%s.cht", ctx->cheats_dir,
             ctx->name);

    bool exts_ok = true;
    {
        char exts[128];
        if ((ctx->extensions == NULL) || (strlen(ctx->extensions) >= sizeof(exts)))
        {
            LOG_info("Invalid or too long ctx->extensions\n");
            exts_ok = false;
        }
        else
        {
            (void) snprintf(exts, sizeof(exts), "%s", ctx->extensions);
            char *ext;
            bool full = false;
            char *ext_save = NULL;
            ext = strtok_r(exts, "|", &ext_save);
            while ((ext != NULL) && !full)
            {
                if (*count >= ((size_t) CHEAT_MAX_PATHS - sanitized_paths_count))
                {
                    LOG_info("Maximum cheat paths reached, stopping\n");
                    full = true;
                }
                else
                {
                    char rom_name[MAX_PATH];
                    if (strlen(ctx->alt_name) >= sizeof(rom_name))
                    {
                        LOG_info("ctx->alt_name too long, skipping\n");
                    }
                    else
                    {
                        (void) snprintf(rom_name, sizeof(rom_name), "%s", ctx->alt_name);
                        char *tmp = strrchr(rom_name, '.');
                        if ((tmp != NULL) && (strlen(tmp) > 2U) && (strlen(tmp) <= 5U))
                        {
                            tmp[0] = '\0';

                            size_t needed_len =
                                strlen(ctx->cheats_dir) + strlen(rom_name) + strlen(ext) + 10U;
                            if (needed_len < sizeof(paths[0]))
                            {
                                (void) snprintf(paths[(*count)++], sizeof(paths[0]), "%s/%s.%s.cht", ctx->cheats_dir, rom_name, ext);
                            }
                            else
                            {
                                LOG_info("Path too long, skipping: %s/%s.%s.cht\n", ctx->cheats_dir, rom_name, ext);
                            }
                        }
                    }
                    ext = strtok_r(NULL, "|", &ext_save);
                }
            }
        }
    }

    if (exts_ok)
    {
        char rom_name[MAX_PATH];
        getDisplayName(ctx->alt_name, rom_name, sizeof(rom_name));
        (void) snprintf(paths[(*count)++], sizeof(paths[0]), "%s/%s.cht", ctx->cheats_dir, rom_name);
        if (ctx->alias != NULL)
        {
            (void) snprintf(rom_name, sizeof(rom_name), "%s", ctx->alias);
            (void) snprintf(paths[(*count)++], sizeof(paths[0]), "%s/%s.cht", ctx->cheats_dir,
                     rom_name);
        }

        (void) snprintf(paths[(*count)++], sizeof(paths[0]), "%s/%s*.cht", ctx->cheats_dir,
                 rom_name);
    }
}

void Cheats_free(void)
{
    size_t i;
    for (i = 0; i < cheatcodes.count; i++)
    {
        struct Cheat *cheat = &cheatcodes.cheats[i];
        free(cheat->name);
        free(cheat->info);
        free(cheat->code);
    }
    free(cheatcodes.cheats);
    cheatcodes.count = 0;
}

bool Cheats_load(const struct CheatContext *ctx)
{
    bool success = false;
    FILE *file = NULL;
    size_t i;

    char paths[CHEAT_MAX_PATHS][MAX_PATH];
    size_t path_count = 0U;
    Cheat_getPaths(ctx, paths, &path_count);
    char filename[MAX_PATH] = {0};
    for (i = 0; i < path_count; i++)
    {
        LOG_info("Checking cheat path: %s\n", paths[i]);
        if (strchr(paths[i], '*') != NULL)
        {
            char glob_pattern[MAX_PATH];
            (void) snprintf(glob_pattern, sizeof(glob_pattern), "%s", paths[i]);

            glob_t glob_results;
            (void) memset(&glob_results, 0, sizeof(glob_t));
            int32_t glob_ret = glob(glob_pattern, 0, NULL, &glob_results);

            if ((glob_ret == 0) && (glob_results.gl_pathc > 0U))
            {
                for (size_t gi = 0; gi < glob_results.gl_pathc; ++gi)
                {
                    if (suffixMatch(".cht", glob_results.gl_pathv[gi]) == 0)
                    {
                        continue;
                    }
                    (void) snprintf(filename, sizeof(filename), "%s", glob_results.gl_pathv[gi]);
                    if (exists(filename) != 0)
                    {
                        LOG_info("Found potential cheat file: %s\n", filename);
                        break;
                    }
                    filename[0] = '\0';
                }
            }
            globfree(&glob_results);
            if (filename[0] == '\0')
            {
                continue;
            }
        }
        else
        {
            (void) snprintf(filename, sizeof(filename), "%s", paths[i]);
            if (exists(filename) == 0)
            {
                filename[0] = '\0';
                continue;
            }
        }
        break;
    }
    if (filename[0] == '\0')
    {
        LOG_info("No cheat file found\n");
    }
    else
    {
        LOG_info("Loading cheats from %s\n", filename);

        file = fopen(filename, "r");
        if (file == NULL)
        {
            LOG_error("Couldn't open cheat file: %s\n", filename);
        }
        else
        {
            cheatcodes.count = parse_count(file);
            if (cheatcodes.count == 0U)
            {
                LOG_error("Couldn't read cheat count\n");
            }
            else
            {
                cheatcodes.cheats = safeCalloc(cheatcodes.count, sizeof(struct Cheat));
                if (cheatcodes.cheats == NULL)
                {
                    LOG_error("Couldn't allocate memory for cheats\n");
                }
                else if (parse_cheats(&cheatcodes, file) != 0)
                {
                    LOG_error("Error reading cheat %d\n", i);
                }
                else
                {
                    LOG_info("Found %i cheats for the current game.\n", cheatcodes.count);

                    success = true;
                }
            }
        }
    }

    if (!success)
    {
        Cheats_free();
    }

    if (file != NULL)
    {
        (void) fclose(file);
    }
    return success;
}
