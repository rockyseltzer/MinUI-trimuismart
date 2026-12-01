// minui: the launcher. Lists consoles, games, recents and tools, and starts
// the chosen game or tool.

#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include <dirent.h>
#include <fcntl.h>
#include <msettings.h>
#include <sys/types.h>

#include "api.h"
#include "defines.h"
#include "utils.h"

#define MS_PER_SECOND     (1000)
#define SCROLL_HOLD_MS    (1000)
#define SCROLL_SPEED      (60)
#define SCROLL_OFFSET_MAX INT16_MAX

typedef struct
{
    int32_t count;
    int32_t capacity;
    void **items;
} Array;

static Array *Array_new(void)
{
    Array *self = safeMalloc(sizeof(Array));
    self->count = 0;
    self->capacity = 8;
    self->items = safeMalloc(sizeof(void *) * (size_t) self->capacity);
    return self;
}
static void Array_push(Array *self, void *item)
{
    bool room = true;
    if (self->count >= self->capacity)
    {
        int32_t capacity = self->capacity;
        if ((capacity <= 0) || (capacity > (INT32_MAX / 2)))
        {
            LOG_error("Array_push: no room past %d items, one dropped\n", capacity);
            room = false;
        }
        else
        {
            capacity *= 2;
            self->capacity = capacity;
            self->items = safeRealloc(self->items, sizeof(void *) * (size_t) capacity);
        }
    }
    if (room)
    {
        self->items[self->count] = item;
        self->count++;
    }
}
static void Array_unshift(Array *self, void *item)
{
    if (self->count == 0)
    {
        Array_push(self, item);
    }
    else
    {
        Array_push(self, NULL);
        for (int32_t i = self->count - 2; i >= 0; i--)
        {
            self->items[i + 1] = self->items[i];
        }
        self->items[0] = item;
    }
}
static void *Array_pop(Array *self)
{
    void *item = NULL;
    if (self->count != 0)
    {
        self->count--;
        item = self->items[self->count];
    }
    return item;
}
static void Array_free(Array *self)
{
    free(self->items);
    free(self);
}

static int32_t StringArray_indexOf(const Array *self, const char *str)
{
    int32_t index = -1;
    int32_t i = 0;
    while ((index == -1) && (i < self->count))
    {
        if (exactMatch(self->items[i], str) != 0)
        {
            index = i;
        }
        i++;
    }
    return index;
}
static void StringArray_free(Array *self)
{
    for (int32_t i = 0; i < self->count; i++)
    {
        free(self->items[i]);
    }
    Array_free(self);
}

typedef struct
{
    Array *keys;
    Array *values;
} Hash;

static Hash *Hash_new(void)
{
    Hash *self = safeMalloc(sizeof(Hash));
    self->keys = Array_new();
    self->values = Array_new();
    return self;
}
static void Hash_free(Hash *self)
{
    StringArray_free(self->keys);
    StringArray_free(self->values);
    free(self);
}
static void Hash_set(Hash *self, const char *key, const char *value)
{
    Array_push(self->keys, safeStrdup(key));
    Array_push(self->values, safeStrdup(value));
}
static char *Hash_get(Hash *self, const char *key)
{
    int32_t i = StringArray_indexOf(self->keys, key);
    char *value = NULL;
    if (i != -1)
    {
        value = self->values->items[i];
    }
    return value;
}

enum
{
    ENTRY_DIR,
    ENTRY_PAK,
    ENTRY_ROM,
};
typedef struct
{
    char *path;
    char *name;
    char *unique;
    int32_t type;
    int32_t alpha;
} Entry;

static Entry *Entry_new(const char *path, int32_t type)
{
    char display_name[256];
    getDisplayName(path, display_name, sizeof(display_name));
    Entry *self = safeMalloc(sizeof(Entry));
    self->path = safeStrdup(path);
    self->name = safeStrdup(display_name);
    self->unique = NULL;
    self->type = type;
    self->alpha = 0;
    return self;
}
static void Entry_free(Entry *self)
{
    free(self->path);
    free(self->name);
    if (self->unique != NULL)
    {
        free(self->unique);
    }
    free(self);
}

static int32_t EntryArray_sortEntry(const void *a, const void *b)
{
    const Entry *item1 = a;
    const Entry *item2 = b;
    return strcasecmp(item1->name, item2->name);
}
static void EntryArray_sort(Array *self)
{
    size_t count = (self->count > 0) ? (size_t) self->count : 0U;
    if (count > 1U)
    {
        void **items = self->items;
        void **merged = safeMalloc(count * sizeof(void *));
        for (size_t width = 1U; width < count; width *= 2U)
        {
            for (size_t lo = 0U; lo < count; lo += 2U * width)
            {
                size_t mid = ((count - lo) > width) ? (lo + width) : count;
                size_t hi = ((count - mid) > width) ? (mid + width) : count;
                size_t left = lo;
                size_t right = mid;
                for (size_t k = lo; k < hi; k++)
                {
                    if ((left < mid) && ((right >= hi) || (EntryArray_sortEntry(items[right], items[left]) >= 0)))
                    {
                        merged[k] = items[left];
                        left++;
                    }
                    else
                    {
                        merged[k] = items[right];
                        right++;
                    }
                }
            }
            (void) memcpy(items, merged, count * sizeof(void *));
        }
        free(merged);
    }
}

static void EntryArray_free(Array *self)
{
    for (int32_t i = 0; i < self->count; i++)
    {
        Entry_free(self->items[i]);
    }
    Array_free(self);
}

#define INT_ARRAY_MAX 28
typedef struct
{
    int32_t count;
    int32_t items[INT_ARRAY_MAX];
} IntArray;
static IntArray *IntArray_new(void)
{
    IntArray *self = safeMalloc(sizeof(IntArray));
    self->count = 0;
    (void) memset(self->items, 0, sizeof(self->items));
    return self;
}
static bool IntArray_push(IntArray *self, int32_t i)
{
    bool room = (self->count >= 0) && (self->count < INT_ARRAY_MAX);
    if (room)
    {
        self->items[self->count] = i;
        self->count++;
    }
    return room;
}
static void IntArray_free(IntArray *self)
{
    free(self);
}

typedef struct
{
    char *path;
    char *name;
    Array *entries;
    IntArray *alphas;
    int32_t selected;
    int32_t start;
    int32_t end;
} Directory;

static int32_t getIndexChar(const char *str)
{
    int32_t i = 0;
    int32_t c = tolower((uint8_t) str[0]);
    if ((c >= (int32_t) 'a') && (c <= (int32_t) 'z'))
    {
        i = (c - (int32_t) 'a') + 1;
    }
    return i;
}

static void getUniqueName(const Entry *entry, char *out_name, size_t out_size)
{
    char emu_tag[256];
    getEmuName(entry->path, emu_tag, sizeof(emu_tag));

    (void) snprintf(out_name, out_size, "%s (%s)", entry->name, emu_tag);
}

static char *fileName(char *path)
{
    char *slash = strrchr(path, '/');
    return (slash != NULL) ? &slash[1] : path;
}
static uint32_t statusIcons(void)
{
    uint32_t online = (PLAT_isOnline() != 0) ? 1U : 0U;
    uint32_t bluetooth = (PLAT_isBluetoothOn() != 0) ? 2U : 0U;
    return online | bluetooth;
}
static size_t roomFrom(const char *buf, size_t buf_size, const char *pos)
{
    ptrdiff_t used = pos - buf;
    size_t room = 0U;
    if ((used >= 0) && ((size_t) used <= buf_size))
    {
        room = buf_size - (size_t) used;
    }
    return room;
}
static void Directory_index(Directory *self)
{
    int32_t is_collection = prefixMatch(COLLECTIONS_PATH, self->path);
    bool skip_index = (exactMatch(FAUX_RECENT_PATH, self->path) != 0) || (is_collection != 0);

    Hash *map = NULL;
    char map_path[256];
    (void) snprintf(map_path, sizeof(map_path), "%s/map.txt", (is_collection != 0) ? COLLECTIONS_PATH : self->path);
    if (exists(map_path) != 0)
    {
        FILE *file = fopen(map_path, "r");
        if (file != NULL)
        {
            map = Hash_new();
            char line[256];
            while (fgets(line, sizeof(line), file) != NULL)
            {
                normalizeNewline(line);
                trimTrailingNewlines(line);
                if (strlen(line) == 0U)
                {
                    continue;
                }

                char *tmp = strchr(line, '\t');
                if ((tmp != NULL) && (tmp[1] != '\0'))
                {
                    tmp[0] = '\0';
                    const char *key = line;
                    const char *value = &tmp[1];
                    Hash_set(map, key, value);
                }
            }
            (void) fclose(file);

            bool resort = false;
            bool filter = false;
            for (int32_t i = 0; i < self->entries->count; i++)
            {
                Entry *entry = self->entries->items[i];
                const char *filename = fileName(entry->path);
                const char *alias = Hash_get(map, filename);
                if (alias != NULL)
                {
                    free(entry->name);
                    entry->name = safeStrdup(alias);
                    resort = true;
                    if (!filter && (hide(entry->name) != 0))
                    {
                        filter = true;
                    }
                }
            }

            if (filter)
            {
                Array *entries = Array_new();
                for (int32_t i = 0; i < self->entries->count; i++)
                {
                    Entry *entry = self->entries->items[i];
                    if (hide(entry->name) != 0)
                    {
                        Entry_free(entry);
                    }
                    else
                    {
                        Array_push(entries, entry);
                    }
                }
                Array_free(self->entries);
                self->entries = entries;
            }
            if (resort)
            {
                EntryArray_sort(self->entries);
            }
        }
    }

    Entry *prior = NULL;
    int32_t alpha = -1;
    int32_t index = 0;
    for (int32_t i = 0; i < self->entries->count; i++)
    {
        Entry *entry = self->entries->items[i];
        if (map != NULL)
        {
            const char *filename = fileName(entry->path);
            const char *alias = Hash_get(map, filename);
            if (alias != NULL)
            {
                free(entry->name);
                entry->name = safeStrdup(alias);
            }
        }

        if ((prior != NULL) && (exactMatch(prior->name, entry->name) != 0))
        {
            if (prior->unique != NULL)
            {
                free(prior->unique);
            }
            if (entry->unique != NULL)
            {
                free(entry->unique);
            }

            const char *prior_filename = fileName(prior->path);
            const char *entry_filename = fileName(entry->path);
            if (exactMatch(prior_filename, entry_filename) != 0)
            {
                char prior_unique[256];
                char entry_unique[256];
                getUniqueName(prior, prior_unique, sizeof(prior_unique));
                getUniqueName(entry, entry_unique, sizeof(entry_unique));

                prior->unique = safeStrdup(prior_unique);
                entry->unique = safeStrdup(entry_unique);
            }
            else
            {
                prior->unique = safeStrdup(prior_filename);
                entry->unique = safeStrdup(entry_filename);
            }
        }

        if (!skip_index)
        {
            int32_t a = getIndexChar(entry->name);
            if (a != alpha)
            {
                int32_t next = self->alphas->count;
                if (IntArray_push(self->alphas, i))
                {
                    index = next;
                    alpha = a;
                }
            }
            entry->alpha = index;
        }

        prior = entry;
    }

    if (map != NULL)
    {
        Hash_free(map);
    }
}

static Array *getRoot(void);
static Array *getRecents(void);
static Array *getCollection(const char *path);
static Array *getDiscs(const char *path);
static Array *getEntries(const char *path);
static Array *getSearchResults(void);

#define FAUX_SEARCH_PATH    SDCARD_PATH "/Search"
#define SEARCH_RESULTS_PATH SDCARD_PATH "/Search Results"
#define SEARCH_QUERY_PATH   "/tmp/minui_search_query"
static char search_query[256] = "";

static Directory *Directory_start(const char *path)
{
    char display_name[256];
    getDisplayName(path, display_name, sizeof(display_name));

    Directory *self = safeMalloc(sizeof(Directory));
    self->path = safeStrdup(path);
    self->name = safeStrdup(display_name);
    return self;
}
static void Directory_finish(Directory *self, int32_t selected)
{
    self->alphas = IntArray_new();
    self->selected = selected;
    Directory_index(self);
}
static Array *getFolderEntries(const char *path)
{
    Array *entries;
    if (suffixMatch(".m3u", path) != 0)
    {
        entries = getDiscs(path);
    }
    else
    {
        entries = getEntries(path);
    }
    return entries;
}
static Directory *Directory_new(const char *path, int32_t selected)
{
    Directory *self = Directory_start(path);
    if (exactMatch(path, SDCARD_PATH) != 0)
    {
        self->entries = getRoot();
    }
    else if (exactMatch(path, FAUX_RECENT_PATH) != 0)
    {
        self->entries = getRecents();
    }
    else if (exactMatch(path, SEARCH_RESULTS_PATH) != 0)
    {
        self->entries = getSearchResults();
    }
    else if ((exactMatch(path, COLLECTIONS_PATH) == 0) && (prefixMatch(COLLECTIONS_PATH, path) != 0) &&
             (suffixMatch(".txt", path) != 0))
    {
        self->entries = getCollection(path);
    }
    else
    {
        self->entries = getFolderEntries(path);
    }
    Directory_finish(self, selected);
    return self;
}
static void Directory_free(Directory *self)
{
    free(self->path);
    free(self->name);
    EntryArray_free(self->entries);
    IntArray_free(self->alphas);
    free(self);
}

static void DirectoryArray_pop(Array *self)
{
    Directory_free(Array_pop(self));
}
static void DirectoryArray_free(Array *self)
{
    for (int32_t i = 0; i < self->count; i++)
    {
        Directory_free(self->items[i]);
    }
    Array_free(self);
}

typedef struct
{
    char *path;
    char *alias;
    int32_t available;
} Recent;
static char *recent_alias = NULL;

static int32_t hasEmu(const char *emu_name);
static Recent *Recent_new(const char *path, const char *alias)
{
    Recent *self = safeMalloc(sizeof(Recent));

    char sd_path[256];
    (void) snprintf(sd_path, sizeof(sd_path), "%s%s", SDCARD_PATH, path);

    char emu_name[256];
    getEmuName(sd_path, emu_name, sizeof(emu_name));

    self->path = safeStrdup(path);
    self->alias = (alias != NULL) ? safeStrdup(alias) : NULL;
    self->available = hasEmu(emu_name);
    return self;
}
static void Recent_free(Recent *self)
{
    free(self->path);
    if (self->alias != NULL)
    {
        free(self->alias);
    }
    free(self);
}

static int32_t RecentArray_indexOf(Array *self, const char *str)
{
    int32_t index = -1;
    int32_t i = 0;
    while ((index == -1) && (i < self->count))
    {
        const Recent *item = self->items[i];
        if (exactMatch(item->path, str) != 0)
        {
            index = i;
        }
        i++;
    }
    return index;
}
static void RecentArray_free(Array *self)
{
    for (int32_t i = 0; i < self->count; i++)
    {
        Recent_free(self->items[i]);
    }
    Array_free(self);
}

static Directory *top;
static Array *stack;
static Array *recents;

static int32_t quit = 0;
static int32_t can_resume = 0;
static int32_t should_resume = 0;
static int32_t simple_mode = 0;
static char slot_path[256];

static int32_t restore_depth = -1;
static int32_t restore_relative = -1;
static int32_t restore_selected = 0;
static int32_t restore_start = 0;
static int32_t restore_end = 0;

#define MAX_RECENTS 24
static void saveRecents(void)
{
    char tmp_path[MAX_PATH];
    FILE *file = startFileAtomic(RECENT_PATH, tmp_path, sizeof(tmp_path));
    if (file != NULL)
    {
        for (int32_t i = 0; i < recents->count; i++)
        {
            Recent *recent = recents->items[i];
            const char *tab = (recent->alias != NULL) ? "\t" : "";
            const char *alias = (recent->alias != NULL) ? recent->alias : "";
            if (fprintf(file, "%s%s%s\n", recent->path, tab, alias) < 0)
            {
                break;
            }
        }
        if (finishFileAtomic(file, tmp_path, RECENT_PATH, 1) == 0)
        {
            LOG_error("recents: saving failed\n");
        }
    }
}
static void addRecent(char *path_arg, const char *alias)
{
    char *path = path_arg;
    path = &path[strlen(SDCARD_PATH)];
    int32_t id = RecentArray_indexOf(recents, path);
    if (id == -1)
    {
        while (recents->count >= MAX_RECENTS)
        {
            Recent_free(Array_pop(recents));
        }
        Array_unshift(recents, Recent_new(path, alias));
    }
    else if (id > 0)
    {
        for (int32_t i = id; i > 0; i--)
        {
            void *tmp = recents->items[i - 1];
            recents->items[i - 1] = recents->items[i];
            recents->items[i] = tmp;
        }
    }
    else
    {
    }
    saveRecents();
}

static int32_t hasEmu(const char *emu_name)
{
    char pak_path[256];
    (void) snprintf(pak_path, sizeof(pak_path), "%s/Emus/%s.pak/launch.sh", PAKS_PATH, emu_name);
    int32_t has = 1;
    if (exists(pak_path) == 0)
    {
        (void) snprintf(pak_path, sizeof(pak_path), "%s/Emus/%s/%s.pak/launch.sh", SDCARD_PATH, PLATFORM, emu_name);
        has = exists(pak_path);
    }
    return has;
}
static int32_t hasCue(const char *dir_path, char *cue_path, size_t cue_size)
{
    const char *tmp = strrchr(dir_path, '/');
    tmp = (tmp != NULL) ? &tmp[1] : dir_path;
    (void) snprintf(cue_path, cue_size, "%s/%s.cue", dir_path, tmp);
    return exists(cue_path);
}
static int32_t hasM3u(const char *rom_path, char *m3u_path, size_t m3u_size)
{
    char *tmp;

    (void) snprintf(m3u_path, m3u_size, "%s", rom_path);
    tmp = strrchr(m3u_path, '/');
    if (tmp != NULL)
    {
        tmp[1] = '\0';
    }

    char base_path[256];
    (void) snprintf(base_path, sizeof(base_path), "%s", m3u_path);

    tmp = strrchr(m3u_path, '/');
    if (tmp != NULL)
    {
        tmp[0] = '\0';
    }

    char dir_name[256];
    tmp = strrchr(m3u_path, '/');
    (void) snprintf(dir_name, sizeof(dir_name), "%s", (tmp != NULL) ? tmp : "");

    size_t m3u_len = strlen(m3u_path);
    (void) snprintf(&m3u_path[m3u_len], m3u_size - m3u_len, "%s.m3u", dir_name);

    return exists(m3u_path);
}

static int32_t hasRecents(void)
{
    LOG_info("hasRecents %s\n", RECENT_PATH);
    int32_t has = 0;

    Array *parent_paths = Array_new();
    if (exists(CHANGE_DISC_PATH) != 0)
    {
        char sd_path[256];
        getFile(CHANGE_DISC_PATH, sd_path, sizeof(sd_path));
        if (exists(sd_path) != 0)
        {
            const char *disc_path = &sd_path[strlen(SDCARD_PATH)];
            Recent *recent = Recent_new(disc_path, NULL);
            if (recent->available != 0)
            {
                has += 1;
            }
            Array_push(recents, recent);

            char parent_path[256];
            (void) snprintf(parent_path, sizeof(parent_path), "%s", disc_path);
            char *tmp = strrchr(parent_path, '/');
            if (tmp != NULL)
            {
                tmp[1] = '\0';
            }
            Array_push(parent_paths, safeStrdup(parent_path));
        }
        (void) unlink(CHANGE_DISC_PATH);
    }

    FILE *file = fopen(RECENT_PATH, "r");
    if (file != NULL)
    {
        char line[256];
        while (fgets(line, sizeof(line), file) != NULL)
        {
            normalizeNewline(line);
            trimTrailingNewlines(line);
            if (strlen(line) == 0U)
            {
                continue;
            }

            const char *path = line;
            const char *alias = NULL;
            char *tmp = strchr(line, '\t');
            if (tmp != NULL)
            {
                tmp[0] = '\0';
                alias = &tmp[1];
            }

            char sd_path[256];
            (void) snprintf(sd_path, sizeof(sd_path), "%s%s", SDCARD_PATH, path);
            if (exists(sd_path) != 0)
            {
                if (recents->count < MAX_RECENTS)
                {
                    char m3u_path[256];
                    if (hasM3u(sd_path, m3u_path, sizeof(m3u_path)) != 0)
                    {
                        char parent_path[256];
                        (void) snprintf(parent_path, sizeof(parent_path), "%s", path);
                        char *name_start = strrchr(parent_path, '/');
                        if (name_start != NULL)
                        {
                            name_start[1] = '\0';
                        }

                        int32_t found = 0;
                        for (int32_t i = 0; i < parent_paths->count; i++)
                        {
                            const char *parent = parent_paths->items[i];
                            if (prefixMatch(parent, parent_path) != 0)
                            {
                                found = 1;
                                break;
                            }
                        }
                        if (found != 0)
                        {
                            continue;
                        }

                        Array_push(parent_paths, safeStrdup(parent_path));
                    }

                    Recent *recent = Recent_new(path, alias);
                    if (recent->available != 0)
                    {
                        has += 1;
                    }
                    Array_push(recents, recent);
                }
            }
        }
        (void) fclose(file);
    }

    saveRecents();

    StringArray_free(parent_paths);
    return (has > 0) ? 1 : 0;
}
static int32_t hasCollections(void)
{
    int32_t has = 0;
    if (exists(COLLECTIONS_PATH) != 0)
    {
        DIR *dh = opendir(COLLECTIONS_PATH);
        if (dh != NULL)
        {
            const struct dirent *dp;
            for (dp = readdir(dh); dp != NULL; dp = readdir(dh))
            {
                if (hide(dp->d_name) != 0)
                {
                    continue;
                }
                has = 1;
                break;
            }
            (void) closedir(dh);
        }
    }
    return has;
}
static int32_t hasRoms(const char *dir_name)
{
    int32_t has = 0;
    char emu_name[MAX_PATH];
    char rom_path[MAX_PATH];

    getEmuName(dir_name, emu_name, sizeof(emu_name));

    if (hasEmu(emu_name) != 0)
    {
        (void) snprintf(rom_path, sizeof(rom_path), "%s/%s/", ROMS_PATH, dir_name);
        DIR *dh = opendir(rom_path);
        if (dh != NULL)
        {
            const struct dirent *dp;
            for (dp = readdir(dh); dp != NULL; dp = readdir(dh))
            {
                if (hide(dp->d_name) != 0)
                {
                    continue;
                }
                has = 1;
                break;
            }
            (void) closedir(dh);
        }
    }
    return has;
}
static Array *getRoot(void)
{
    Array *root = Array_new();

    if (hasRecents() != 0)
    {
        Array_push(root, Entry_new(FAUX_RECENT_PATH, ENTRY_DIR));
    }

    Array *entries = Array_new();
    DIR *dh = opendir(ROMS_PATH);
    if (dh != NULL)
    {
        const struct dirent *dp;
        char *tmp;
        char full_path[256];
        (void) snprintf(full_path, sizeof(full_path), "%s/", ROMS_PATH);
        tmp = &full_path[strlen(full_path)];
        Array *emus = Array_new();
        for (dp = readdir(dh); dp != NULL; dp = readdir(dh))
        {
            if (hide(dp->d_name) != 0)
            {
                continue;
            }
            if (hasRoms(dp->d_name) != 0)
            {
                (void) snprintf(tmp, roomFrom(full_path, sizeof(full_path), tmp), "%s", dp->d_name);
                Array_push(emus, Entry_new(full_path, ENTRY_DIR));
            }
        }
        EntryArray_sort(emus);
        const Entry *prev_entry = NULL;
        for (int32_t i = 0; i < emus->count; i++)
        {
            Entry *entry = emus->items[i];
            if (prev_entry != NULL)
            {
                if (exactMatch(prev_entry->name, entry->name) != 0)
                {
                    Entry_free(entry);
                    continue;
                }
            }
            Array_push(entries, entry);
            prev_entry = entry;
        }
        Array_free(emus);
        (void) closedir(dh);
    }

    char map_path[256];
    (void) snprintf(map_path, sizeof(map_path), "%s/map.txt", ROMS_PATH);
    if ((entries->count > 0) && (exists(map_path) != 0))
    {
        FILE *file = fopen(map_path, "r");
        if (file != NULL)
        {
            Hash *map = Hash_new();
            char line[256];
            while (fgets(line, sizeof(line), file) != NULL)
            {
                normalizeNewline(line);
                trimTrailingNewlines(line);
                if (strlen(line) == 0U)
                {
                    continue;
                }

                char *tmp = strchr(line, '\t');
                if ((tmp != NULL) && (tmp[1] != '\0'))
                {
                    tmp[0] = '\0';
                    const char *key = line;
                    const char *value = &tmp[1];
                    Hash_set(map, key, value);
                }
            }
            (void) fclose(file);

            int32_t resort = 0;
            for (int32_t i = 0; i < entries->count; i++)
            {
                Entry *entry = entries->items[i];
                const char *filename = fileName(entry->path);
                const char *alias = Hash_get(map, filename);
                if (alias != NULL)
                {
                    free(entry->name);
                    entry->name = safeStrdup(alias);
                    resort = 1;
                }
            }
            if (resort != 0)
            {
                EntryArray_sort(entries);
            }
            Hash_free(map);
        }
    }

    if (entries->count != 0)
    {
        Array_push(root, Entry_new(FAUX_SEARCH_PATH, ENTRY_DIR));
    }

    if (hasCollections() != 0)
    {
        if (entries->count != 0)
        {
            Array_push(root, Entry_new(COLLECTIONS_PATH, ENTRY_DIR));
        }
        else
        {
            dh = opendir(COLLECTIONS_PATH);
            if (dh != NULL)
            {
                const struct dirent *dp;
                char *tmp;
                char full_path[256];
                (void) snprintf(full_path, sizeof(full_path), "%s/", COLLECTIONS_PATH);
                tmp = &full_path[strlen(full_path)];
                Array *collections = Array_new();
                for (dp = readdir(dh); dp != NULL; dp = readdir(dh))
                {
                    if (hide(dp->d_name) != 0)
                    {
                        continue;
                    }
                    (void) snprintf(tmp, roomFrom(full_path, sizeof(full_path), tmp), "%s", dp->d_name);
                    Array_push(collections, Entry_new(full_path, ENTRY_DIR));
                }
                EntryArray_sort(collections);
                for (int32_t i = 0; i < collections->count; i++)
                {
                    Array_push(entries, collections->items[i]);
                }
                Array_free(collections);
                (void) closedir(dh);
            }
        }
    }

    for (int32_t i = 0; i < entries->count; i++)
    {
        Array_push(root, entries->items[i]);
    }
    Array_free(entries);

    const char *tools_path = SDCARD_PATH "/Tools/" PLATFORM;
    if ((exists(tools_path) != 0) && (simple_mode == 0))
    {
        Array_push(root, Entry_new(tools_path, ENTRY_DIR));
    }

    return root;
}
static char *mappedName(const char *path)
{
    char map_path[256];
    const char *slash = strrchr(path, '/');
    char *alias = NULL;
    FILE *file = NULL;
    if ((slash != NULL) && (slash - path + sizeof("/map.txt") <= sizeof(map_path)))
    {
        (void) snprintf(map_path, sizeof(map_path), "%.*s/map.txt", (int32_t) (slash - path), path);
        file = fopen(map_path, "r");
    }
    if (file != NULL)
    {
        const char *filename = &slash[1];
        char line[256];
        while (fgets(line, sizeof(line), file) != NULL)
        {
            normalizeNewline(line);
            trimTrailingNewlines(line);
            char *tab = strchr(line, '\t');
            if (tab != NULL)
            {
                *tab = '\0';
                if ((exactMatch(line, filename) != 0) && (tab[1] != '\0'))
                {
                    char *previous = alias;
                    alias = safeStrdup(&tab[1]);
                    free(previous);
                }
            }
        }
        (void) fclose(file);
        if ((alias != NULL) && (hide(alias) != 0))
        {
            free(alias);
            alias = NULL;
        }
    }
    return alias;
}

static Array *getRecents(void)
{
    Array *entries = Array_new();
    for (int32_t i = 0; i < recents->count; i++)
    {
        const Recent *recent = recents->items[i];
        if (recent->available == 0)
        {
            continue;
        }

        char sd_path[256];
        (void) snprintf(sd_path, sizeof(sd_path), "%s%s", SDCARD_PATH, recent->path);
        int32_t type = (suffixMatch(".pak", sd_path) != 0) ? ENTRY_PAK : ENTRY_ROM;
        Entry *entry = Entry_new(sd_path, type);
        char *mapped = mappedName(sd_path);
        if (mapped != NULL)
        {
            free(entry->name);
            entry->name = mapped;
        }
        else if (recent->alias != NULL)
        {
            free(entry->name);
            entry->name = safeStrdup(recent->alias);
        }
        else
        {
        }
        Array_push(entries, entry);
    }
    return entries;
}
static Array *getCollection(const char *path)
{
    Array *entries = Array_new();
    FILE *file = fopen(path, "r");
    if (file != NULL)
    {
        char line[256];
        while (fgets(line, sizeof(line), file) != NULL)
        {
            normalizeNewline(line);
            trimTrailingNewlines(line);
            if (strlen(line) == 0U)
            {
                continue;
            }

            char sd_path[256];
            (void) snprintf(sd_path, sizeof(sd_path), "%s%s", SDCARD_PATH, line);
            if (exists(sd_path) != 0)
            {
                int32_t type = (suffixMatch(".pak", sd_path) != 0) ? ENTRY_PAK : ENTRY_ROM;
                Array_push(entries, Entry_new(sd_path, type));
            }
        }
        (void) fclose(file);
    }
    return entries;
}
static Array *getDiscs(const char *path)
{
    Array *entries = Array_new();

    char base_path[256];
    (void) snprintf(base_path, sizeof(base_path), "%s", path);
    char *tmp = strrchr(base_path, '/');
    if (tmp != NULL)
    {
        tmp[1] = '\0';
    }

    FILE *file = fopen(path, "r");
    if (file != NULL)
    {
        char line[256];
        int32_t disc = 0;
        while (fgets(line, sizeof(line), file) != NULL)
        {
            normalizeNewline(line);
            trimTrailingNewlines(line);
            if (strlen(line) == 0U)
            {
                continue;
            }

            char disc_path[256];
            (void) snprintf(disc_path, sizeof(disc_path), "%s%s", base_path, line);

            if (exists(disc_path) != 0)
            {
                disc += 1;
                Entry *entry = Entry_new(disc_path, ENTRY_ROM);
                free(entry->name);
                char name[16];
                (void) snprintf(name, sizeof(name), "Disc %i", disc);
                entry->name = safeStrdup(name);
                Array_push(entries, entry);
            }
        }
        (void) fclose(file);
    }
    return entries;
}
static int32_t getFirstDisc(const char *m3u_path, char *disc_path, size_t disc_size)
{
    int32_t found = 0;

    char base_path[256];
    (void) snprintf(base_path, sizeof(base_path), "%s", m3u_path);
    char *tmp = strrchr(base_path, '/');
    if (tmp != NULL)
    {
        tmp[1] = '\0';
    }

    FILE *file = fopen(m3u_path, "r");
    if (file != NULL)
    {
        char line[256];
        while (fgets(line, sizeof(line), file) != NULL)
        {
            normalizeNewline(line);
            trimTrailingNewlines(line);
            if (strlen(line) == 0U)
            {
                continue;
            }

            (void) snprintf(disc_path, disc_size, "%s%s", base_path, line);

            if (exists(disc_path) != 0)
            {
                found = 1;
            }
            break;
        }
        (void) fclose(file);
    }
    return found;
}

static void addEntries(Array *entries, const char *path)
{
    DIR *dh = opendir(path);
    if (dh != NULL)
    {
        const struct dirent *dp;
        char *tmp;
        char full_path[256];
        (void) snprintf(full_path, sizeof(full_path), "%s/", path);
        tmp = &full_path[strlen(full_path)];
        for (dp = readdir(dh); dp != NULL; dp = readdir(dh))
        {
            if (hide(dp->d_name) != 0)
            {
                continue;
            }
            (void) snprintf(tmp, roomFrom(full_path, sizeof(full_path), tmp), "%s", dp->d_name);
            bool is_dir = (dp->d_type == DT_DIR);
            int32_t type;
            if (is_dir)
            {
                if (suffixMatch(".pak", dp->d_name) != 0)
                {
                    type = ENTRY_PAK;
                }
                else
                {
                    type = ENTRY_DIR;
                }
            }
            else
            {
                if (prefixMatch(COLLECTIONS_PATH, full_path) != 0)
                {
                    type = ENTRY_DIR;
                }
                else
                {
                    type = ENTRY_ROM;
                }
            }
            Array_push(entries, Entry_new(full_path, type));
        }
        (void) closedir(dh);
    }
}

static int32_t isConsoleDir(const char *path)
{
    char *tmp;
    char parent_dir[256];
    (void) snprintf(parent_dir, sizeof(parent_dir), "%s", path);
    tmp = strrchr(parent_dir, '/');
    tmp[0] = '\0';

    return exactMatch(parent_dir, ROMS_PATH);
}

static Array *getEntries(const char *path)
{
    Array *entries = Array_new();

    if (isConsoleDir(path) != 0)
    {
        char collated_path[256];
        (void) snprintf(collated_path, sizeof(collated_path), "%s", path);
        char *tmp = strrchr(collated_path, '(');
        if (tmp != NULL)
        {
            tmp[1] = '\0';
        }

        DIR *dh = opendir(ROMS_PATH);
        if (dh != NULL)
        {
            const struct dirent *dp;
            char full_path[256];
            (void) snprintf(full_path, sizeof(full_path), "%s/", ROMS_PATH);
            tmp = &full_path[strlen(full_path)];
            for (dp = readdir(dh); dp != NULL; dp = readdir(dh))
            {
                if (hide(dp->d_name) != 0)
                {
                    continue;
                }
                if (dp->d_type != DT_DIR)
                {
                    continue;
                }
                (void) snprintf(tmp, roomFrom(full_path, sizeof(full_path), tmp), "%s", dp->d_name);

                if (prefixMatch(collated_path, full_path) == 0)
                {
                    continue;
                }
                addEntries(entries, full_path);
            }
            (void) closedir(dh);
        }
    }
    else
    {
        addEntries(entries, path);
    }

    EntryArray_sort(entries);
    return entries;
}

static void queueNext(const char *cmd)
{
    LOG_info("cmd: %s\n", cmd);
    if (putFile("/tmp/next", cmd) != 0)
    {
        quit = 1;
    }
    else
    {
        LOG_error("can't write /tmp/next: not launching\n");
    }
}

static int32_t replaceString(char *line, const char *search, const char *replace)
{
    int32_t count = 0;
    size_t s_len = strlen(search);
    size_t r_len = strlen(replace);
    size_t i = 0;
    while (line[i] != '\0')
    {
        if (strncmp(&line[i], search, s_len) == 0)
        {
            size_t tail = strlen(&line[i + s_len]);
            (void) memmove(&line[i + r_len], &line[i + s_len], tail + 1U);
            (void) memcpy(&line[i], replace, r_len);
            i += r_len;
            count += 1;
        }
        else
        {
            i += 1U;
        }
    }
    return count;
}
static char *escapeSingleQuotes(char *str)
{
    (void) replaceString(str, "'", "'\\''");
    return str;
}

static void readyResumePath(const char *rom_path, int32_t type)
{
    char *tmp;
    can_resume = 0;
    char path[256];
    (void) snprintf(path, sizeof(path), "%s", rom_path);

    bool resumable = (prefixMatch(ROMS_PATH, path) != 0);

    char auto_path[256];
    if (resumable && (type == ENTRY_DIR))
    {
        if (hasCue(path, auto_path, sizeof(auto_path)) == 0)
        {
            tmp = strrchr(auto_path, '.');
            if (tmp != NULL)
            {
                (void) snprintf(&tmp[1], roomFrom(auto_path, sizeof(auto_path), &tmp[1]), "m3u");
            }
            if ((tmp == NULL) || (exists(auto_path) == 0))
            {
                resumable = false;
            }
        }
        if (resumable)
        {
            (void) snprintf(path, sizeof(path), "%s", auto_path);
        }
    }

    if (resumable)
    {
        if (suffixMatch(".m3u", path) == 0)
        {
            char m3u_path[256];
            if (hasM3u(path, m3u_path, sizeof(m3u_path)) != 0)
            {
                (void) snprintf(path, sizeof(path), "%s", m3u_path);
            }
        }

        char emu_name[256];
        getEmuName(path, emu_name, sizeof(emu_name));

        char rom_file[256];
        tmp = strrchr(path, '/');
        (void) snprintf(rom_file, sizeof(rom_file), "%s", (tmp != NULL) ? &tmp[1] : path);

        (void) snprintf(slot_path, sizeof(slot_path), "%s/.minui/%s/%s.txt", SHARED_USERDATA_PATH, emu_name,
                 rom_file);

        can_resume = exists(slot_path);
    }
}
static void readyResume(const Entry *entry)
{
    readyResumePath(entry->path, entry->type);
}

static void saveLast(const char *path_arg);
static void loadLast(void);

static int32_t autoResume(void)
{
    int32_t resumed = 0;
    if (exists(AUTO_RESUME_PATH) != 0)
    {
        char path[256];
        getFile(AUTO_RESUME_PATH, path, sizeof(path));
        if (unlink(AUTO_RESUME_PATH) != 0)
        {
            LOG_warn("can't delete %s: the next boot resumes this game again\n", AUTO_RESUME_PATH);
        }
        sync();

        char sd_path[256];
        (void) snprintf(sd_path, sizeof(sd_path), "%s%s", SDCARD_PATH, path);
        if (exists(sd_path) != 0)
        {
            char emu_name[256];
            getEmuName(sd_path, emu_name, sizeof(emu_name));

            char emu_path[256];
            getEmuPath(emu_name, emu_path, sizeof(emu_path));

            if (exists(emu_path) != 0)
            {
                char cmd[256];
                (void) snprintf(cmd, sizeof(cmd), "'%s' '%s'", escapeSingleQuotes(emu_path), escapeSingleQuotes(sd_path));
                if (putInt(RESUME_SLOT_PATH, AUTO_RESUME_SLOT) == 0)
                {
                    LOG_warn("can't write %s: the game starts without resuming\n", RESUME_SLOT_PATH);
                }
                queueNext(cmd);
                resumed = 1;
            }
        }
    }
    return resumed;
}

static void openPak(char *path)
{
    if (prefixMatch(ROMS_PATH, path) != 0)
    {
        addRecent(path, NULL);
    }
    saveLast(path);

    char cmd[256];
    (void) snprintf(cmd, sizeof(cmd), "'%s/launch.sh'", escapeSingleQuotes(path));
    queueNext(cmd);
}
static void openRom(const char *path, const char *last)
{
    LOG_info("openRom(%s,%s)\n", path, last);

    char sd_path[256];
    (void) snprintf(sd_path, sizeof(sd_path), "%s", path);

    char m3u_path[256];
    int32_t has_m3u = hasM3u(sd_path, m3u_path, sizeof(m3u_path));

    char recent_path[256];
    (void) snprintf(recent_path, sizeof(recent_path), "%s", (has_m3u != 0) ? m3u_path : sd_path);

    if ((has_m3u != 0) && (suffixMatch(".m3u", sd_path) != 0))
    {
        if (getFirstDisc(m3u_path, sd_path, sizeof(sd_path)) == 0)
        {
            LOG_warn("no disc of %s was found\n", m3u_path);
        }
    }

    char emu_name[256];
    getEmuName(sd_path, emu_name, sizeof(emu_name));

    if (should_resume != 0)
    {
        char slot[16];
        getFile(slot_path, slot, sizeof(slot));
        if (putFile(RESUME_SLOT_PATH, slot) == 0)
        {
            LOG_warn("can't write %s: the game starts without resuming\n", RESUME_SLOT_PATH);
        }
        should_resume = 0;

        if (has_m3u != 0)
        {
            char rom_file[256];
            const char *m3u_name = strrchr(m3u_path, '/');
            (void) snprintf(rom_file, sizeof(rom_file), "%s", (m3u_name != NULL) ? &m3u_name[1] : m3u_path);

            char disc_path_path[256];
            (void) snprintf(disc_path_path, sizeof(disc_path_path), "%s/.minui/%s/%s.%s.txt", SHARED_USERDATA_PATH,
                     emu_name, rom_file, slot);

            if (exists(disc_path_path) != 0)
            {
                char disc_path[256];
                getFile(disc_path_path, disc_path, sizeof(disc_path));
                if (disc_path[0] == '/')
                {
                    (void) snprintf(sd_path, sizeof(sd_path), "%s", disc_path);
                }
                else
                {
                    (void) snprintf(sd_path, sizeof(sd_path), "%s", m3u_path);
                    char *tmp = strrchr(sd_path, '/');
                    tmp = (tmp != NULL) ? &tmp[1] : sd_path;
                    (void) snprintf(tmp, roomFrom(sd_path, sizeof(sd_path), tmp), "%s", disc_path);
                }
            }
        }
    }
    else
    {
        if (putInt(RESUME_SLOT_PATH, 8) == 0)
        {
            LOG_warn("can't write %s\n", RESUME_SLOT_PATH);
        }
    }

    char emu_path[256];
    getEmuPath(emu_name, emu_path, sizeof(emu_path));

    addRecent(recent_path, recent_alias);
    saveLast((last == NULL) ? sd_path : last);

    char cmd[256];
    (void) snprintf(cmd, sizeof(cmd), "'%s' '%s'", escapeSingleQuotes(emu_path), escapeSingleQuotes(sd_path));
    queueNext(cmd);
}
static void openDirectory(const char *path, int32_t auto_launch)
{
    char auto_path[256];
    if ((hasCue(path, auto_path, sizeof(auto_path)) != 0) && (auto_launch != 0))
    {
        openRom(auto_path, path);
    }
    else
    {
        char m3u_path[256];
        (void) snprintf(m3u_path, sizeof(m3u_path), "%s", auto_path);
        char *tmp = strrchr(m3u_path, '.');
        if (tmp != NULL)
        {
            (void) snprintf(&tmp[1], roomFrom(m3u_path, sizeof(m3u_path), &tmp[1]), "m3u");
        }
        else
        {
            m3u_path[0] = '\0';
        }
        bool launched = false;
        if ((exists(m3u_path) != 0) && (auto_launch != 0))
        {
            auto_path[0] = '\0';
            if (getFirstDisc(m3u_path, auto_path, sizeof(auto_path)) != 0)
            {
                openRom(auto_path, path);
                launched = true;
            }
        }

        if (!launched)
        {
            int32_t selected = 0;
            int32_t start = selected;
            int32_t end = 0;
            if ((top != NULL) && (top->entries->count > 0))
            {
                if ((restore_depth == stack->count) && (top->selected == restore_relative))
                {
                    selected = restore_selected;
                    start = restore_start;
                    end = restore_end;
                }
            }

            top = Directory_new(path, selected);
            top->start = start;
            top->end = (end != 0) ? end : ((top->entries->count < MAIN_ROW_COUNT) ? top->entries->count : MAIN_ROW_COUNT);

            Array_push(stack, top);
        }
    }
}
static void closeDirectory(void)
{
    restore_selected = top->selected;
    restore_start = top->start;
    restore_end = top->end;
    DirectoryArray_pop(stack);
    restore_depth = stack->count;
    top = stack->items[stack->count - 1];
    restore_relative = top->selected;
}

static void Entry_open(Entry *self)
{
    if (exactMatch(self->path, FAUX_SEARCH_PATH) != 0)
    {
        saveLast(FAUX_SEARCH_PATH);
        queueNext("search.sh");
    }
    else
    {
        recent_alias = self->name;
        if (self->type == ENTRY_ROM)
        {
            const char *last = NULL;
            char last_path[MAX_PATH];
            if (prefixMatch(COLLECTIONS_PATH, top->path) != 0)
            {
                const char *tmp = strrchr(self->path, '/');
                (void) snprintf(last_path, sizeof(last_path), "%s/%s", top->path, (tmp != NULL) ? &tmp[1] : self->path);
                last = last_path;
            }
            openRom(self->path, last);
        }
        else if (self->type == ENTRY_PAK)
        {
            openPak(self->path);
        }
        else if (self->type == ENTRY_DIR)
        {
            openDirectory(self->path, 1);
        }
        else
        {
        }
    }
}

static int32_t isGameDir(const char *path)
{
    char auto_path[256];
    int32_t game_dir = 1;
    if (hasCue(path, auto_path, sizeof(auto_path)) == 0)
    {
        char *tmp = strrchr(auto_path, '.');
        if (tmp != NULL)
        {
            (void) snprintf(&tmp[1], roomFrom(auto_path, sizeof(auto_path), &tmp[1]), "m3u");
        }
        game_dir = (tmp != NULL) ? exists(auto_path) : 0;
    }
    return game_dir;
}

#define COLLECT_DEPTH_MAX 8
typedef struct
{
    Directory *dir;
    Array *entries;
    int32_t next;
    int32_t depth;
} CollectFrame;
static void collectGames(Array *out, Array *entries, int32_t depth)
{
    CollectFrame frames[COLLECT_DEPTH_MAX + 1];
    frames[0] = (CollectFrame) {NULL, entries, 0, depth};
    int32_t open_frames = 1;
    while (open_frames > 0)
    {
        CollectFrame *frame = &frames[open_frames - 1];
        if (frame->next >= frame->entries->count)
        {
            if (frame->dir != NULL)
            {
                Directory_free(frame->dir);
            }
            open_frames--;
        }
        else
        {
            const Entry *entry = frame->entries->items[frame->next];
            frame->next++;
            if ((entry->type == ENTRY_ROM) || (entry->type == ENTRY_PAK))
            {
                if ((entry->type == ENTRY_ROM) || (prefixMatch(ROMS_PATH, entry->path) != 0))
                {
                    Entry *copy = Entry_new(entry->path, entry->type);
                    free(copy->name);
                    copy->name = safeStrdup(entry->name);
                    Array_push(out, copy);
                }
            }
            else if ((entry->type == ENTRY_DIR) && (prefixMatch(ROMS_PATH "/", entry->path) != 0))
            {
                if (isGameDir(entry->path) != 0)
                {
                    Entry *copy = Entry_new(entry->path, ENTRY_DIR);
                    free(copy->name);
                    copy->name = safeStrdup(entry->name);
                    Array_push(out, copy);
                }
                else if ((frame->depth < COLLECT_DEPTH_MAX) && (open_frames < (COLLECT_DEPTH_MAX + 1)))
                {
                    Directory *dir = Directory_start(entry->path);
                    dir->entries = getFolderEntries(entry->path);
                    Directory_finish(dir, 0);
                    frames[open_frames] = (CollectFrame) {dir, dir->entries, 0, frame->depth + 1};
                    open_frames++;
                }
                else
                {
                }
            }
            else
            {
            }
        }
    }
}

static Array *getAllGames(void)
{
    Array *games = Array_new();
    Array *root = getRoot();
    collectGames(games, root, 0);
    EntryArray_free(root);
    return games;
}

static char lowerChar(char c)
{
    return (char) tolower((uint8_t) c);
}
static int32_t matchesQuery(const char *name, const char *query)
{
    char hay[256];
    char words[256];
    size_t i;
    for (i = 0; (i < (sizeof(hay) - 1U)) && (name[i] != '\0'); i++)
    {
        hay[i] = lowerChar(name[i]);
    }
    hay[i] = '\0';
    for (i = 0; (i < (sizeof(words) - 1U)) && (query[i] != '\0'); i++)
    {
        words[i] = lowerChar(query[i]);
    }
    words[i] = '\0';
    int32_t matched_any = 0;
    bool missed = false;
    char *word_save = NULL;
    const char *word = strtok_r(words, " ", &word_save);
    while ((word != NULL) && !missed)
    {
        if (strstr(hay, word) == NULL)
        {
            missed = true;
        }
        else
        {
            matched_any = 1;
            word = strtok_r(NULL, " ", &word_save);
        }
    }
    return missed ? 0 : matched_any;
}

static Array *getSearchResults(void)
{
    Array *results = Array_new();
    if (search_query[0] != '\0')
    {
        Array *games = getAllGames();
        for (int32_t i = 0; i < games->count; i++)
        {
            Entry *game = games->items[i];
            if (matchesQuery(game->name, search_query) != 0)
            {
                Array_push(results, game);
            }
            else
            {
                Entry_free(game);
            }
        }
        Array_free(games);
        EntryArray_sort(results);
    }
    return results;
}

static uint32_t random_state = 1U;
static void seedRandom(uint32_t seed)
{
    random_state = (seed != 0U) ? seed : 1U;
}
static int32_t randomNumber(void)
{
    uint32_t x = random_state;
    x ^= x << 13U;
    x ^= x >> 17U;
    x ^= x << 5U;
    random_state = x;
    uint32_t value = x >> 1U;
    return (int32_t) value;
}

static void openRandomGame(void)
{
    Array *games = Array_new();
    if (stack->count == 1)
    {
        Array *all = getAllGames();
        for (int32_t i = 0; i < all->count; i++)
        {
            Array_push(games, all->items[i]);
        }
        Array_free(all);
    }
    else
    {
        for (int32_t i = 0; i < top->entries->count; i++)
        {
            Entry *entry = top->entries->items[i];
            if ((entry->type == ENTRY_DIR) &&
                !((prefixMatch(ROMS_PATH "/", entry->path) != 0) && (isGameDir(entry->path) != 0)))
            {
                Directory *dir = Directory_new(entry->path, 0);
                collectGames(games, dir->entries, 1);
                Directory_free(dir);
            }
            else
            {
                Array one = {.count = 1, .items = (void **) &entry};
                collectGames(games, &one, 0);
            }
        }
    }
    if (games->count != 0)
    {
        Entry *pick = games->items[randomNumber() % games->count];
        LOG_info("random game: %s\n", pick->path);
        if (pick->type == ENTRY_DIR)
        {
            recent_alias = pick->name;
            openDirectory(pick->path, 1);
        }
        else
        {
            Entry_open(pick);
        }
    }
    EntryArray_free(games);
}

static void saveLast(const char *path_arg)
{
    const char *path = path_arg;
    if (exactMatch(top->path, FAUX_RECENT_PATH) != 0)
    {
        path = FAUX_RECENT_PATH;
    }
    if (putFile(LAST_PATH, path) == 0)
    {
        LOG_warn("can't save the selection to %s\n", LAST_PATH);
    }
}
static void loadLast(void)
{
    if (exists(LAST_PATH) != 0)
    {
        char last_path[256];
        getFile(LAST_PATH, last_path, sizeof(last_path));

        char full_path[256];
        (void) snprintf(full_path, sizeof(full_path), "%s", last_path);

        char *tmp;
        char filename[256];
        tmp = strrchr(last_path, '/');
        if (tmp != NULL)
        {
            (void) snprintf(filename, sizeof(filename), "%s", tmp);
        }

        Array *last = Array_new();
        while (exactMatch(last_path, SDCARD_PATH) == 0)
        {
            Array_push(last, safeStrdup(last_path));

            char *slash = strrchr(last_path, '/');
            if (slash == NULL)
            {
                break;
            }
            *slash = '\0';
        }

        while (last->count > 0)
        {
            char *path = Array_pop(last);
            if (exactMatch(path, ROMS_PATH) == 0)
            {
                char collated_path[256];
                collated_path[0] = '\0';
                if ((suffixMatch(")", path) != 0) && (isConsoleDir(path) != 0))
                {
                    (void) snprintf(collated_path, sizeof(collated_path), "%s", path);
                    tmp = strrchr(collated_path, '(');
                    if (tmp != NULL)
                    {
                        tmp[1] = '\0';
                    }
                }

                bool done = false;
                for (int32_t i = 0; !done && (i < top->entries->count); i++)
                {
                    const Entry *entry = top->entries->items[i];

                    if ((exactMatch(entry->path, path) != 0) ||
                        ((strlen(collated_path) != 0U) && (prefixMatch(collated_path, entry->path) != 0)) ||
                        ((prefixMatch(COLLECTIONS_PATH, full_path) != 0) && (suffixMatch(filename, entry->path) != 0)))
                    {
                        top->selected = i;
                        if (i >= top->end)
                        {
                            top->start = i;
                            top->end = top->start + MAIN_ROW_COUNT;
                            if (top->end > top->entries->count)
                            {
                                top->end = top->entries->count;
                                top->start = top->end - MAIN_ROW_COUNT;
                            }
                        }
                        if (exactMatch(entry->path, FAUX_SEARCH_PATH) != 0)
                        {
                            done = true;
                        }
                        else if ((last->count == 0) && (exactMatch(entry->path, FAUX_RECENT_PATH) == 0) &&
                                 !((exactMatch(entry->path, COLLECTIONS_PATH) == 0) &&
                                   (prefixMatch(COLLECTIONS_PATH, entry->path) != 0)))
                        {
                            done = true;
                        }
                        else if (entry->type == ENTRY_DIR)
                        {
                            openDirectory(entry->path, 0);
                            done = true;
                        }
                        else
                        {
                        }
                    }
                }
            }
            free(path);
        }

        StringArray_free(last);
    }
}

static void Menu_init(void)
{
    stack = Array_new();
    recents = Array_new();

    openDirectory(SDCARD_PATH, 0);
    loadLast();
}
static void Menu_quit(void)
{
    RecentArray_free(recents);
    DirectoryArray_free(stack);
}

int main(void)
{
    if (autoResume() == 0)
    {
        simple_mode = exists(SIMPLE_MODE_PATH);

        LOG_info("MinUI\n");
        InitSettings();

        SDL_Surface *screen = GFX_init(MODE_MAIN);

        PAD_init();

        PWR_init();
        if (!HAS_POWER_BUTTON && (simple_mode == 0))
        {
            PWR_disableSleep();
        }

        SDL_Surface *version = NULL;

        Menu_init();

        time_t seed = time(NULL);
        seedRandom(((seed != (time_t) -1) ? (uint32_t) seed : 0U) ^ (uint32_t) getpid());

        if (exists(SEARCH_QUERY_PATH) != 0)
        {
            getFile(SEARCH_QUERY_PATH, search_query, sizeof(search_query));
            (void) unlink(SEARCH_QUERY_PATH);
            normalizeNewline(search_query);
            trimTrailingNewlines(search_query);
            if (search_query[0] != '\0')
            {
                while (stack->count > 1)
                {
                    DirectoryArray_pop(stack);
                }
                top = stack->items[0];
                openDirectory(SEARCH_RESULTS_PATH, 0);
            }
        }

        PWR_setCPUSpeed(CPU_SPEED_MENU);
        GFX_setVsync(VSYNC_STRICT);

        PAD_reset();
        int32_t dirty = 1;
        int32_t is_scrolling = 0;
        int32_t show_version = 0;
        int32_t show_setting = 0;
        uint32_t was_status = statusIcons();

        while (quit == 0)
        {
            GFX_startFrame();
            uint32_t now = SDL_GetTicks();

            PAD_poll();

            int32_t selected = top->selected;
            int32_t total = top->entries->count;

            PWR_update(&dirty, &show_setting, NULL, NULL);

            uint32_t status = statusIcons();
            if (status != was_status)
            {
                dirty = 1;
            }
            was_status = status;

            if (show_version != 0)
            {
                bool tapped_menu = (PAD_tappedMenu(now) != 0);
                if ((PAD_justPressed(BTN_B) != 0) || tapped_menu)
                {
                    show_version = 0;
                    dirty = 1;
                    if (!HAS_POWER_BUTTON && (simple_mode == 0))
                    {
                        PWR_disableSleep();
                    }
                }
            }
            else
            {
                if (PAD_tappedMenu(now) != 0)
                {
                    show_version = 1;
                    dirty = 1;
                    if (!HAS_POWER_BUTTON && (simple_mode == 0))
                    {
                        PWR_enableSleep();
                    }
                }
                else if (total > 0)
                {
                    if (PAD_justRepeated(BTN_UP) != 0)
                    {
                        if ((selected == 0) && (PAD_justPressed(BTN_UP) == 0))
                        {
                        }
                        else
                        {
                            selected -= 1;
                            if (selected < 0)
                            {
                                selected = total - 1;
                                int32_t start = total - MAIN_ROW_COUNT;
                                top->start = (start < 0) ? 0 : start;
                                top->end = total;
                            }
                            else if (selected < top->start)
                            {
                                top->start -= 1;
                                top->end -= 1;
                            }
                            else
                            {
                            }
                        }
                    }
                    else if (PAD_justRepeated(BTN_DOWN) != 0)
                    {
                        if ((selected == (total - 1)) && (PAD_justPressed(BTN_DOWN) == 0))
                        {
                        }
                        else
                        {
                            selected += 1;
                            if (selected >= total)
                            {
                                selected = 0;
                                top->start = 0;
                                top->end = (total < MAIN_ROW_COUNT) ? total : MAIN_ROW_COUNT;
                            }
                            else if (selected >= top->end)
                            {
                                top->start += 1;
                                top->end += 1;
                            }
                            else
                            {
                            }
                        }
                    }
                    else
                    {
                    }
                    if (PAD_justRepeated(BTN_LEFT) != 0)
                    {
                        selected -= MAIN_ROW_COUNT;
                        if (selected < 0)
                        {
                            selected = 0;
                            top->start = 0;
                            top->end = (total < MAIN_ROW_COUNT) ? total : MAIN_ROW_COUNT;
                        }
                        else if (selected < top->start)
                        {
                            top->start -= MAIN_ROW_COUNT;
                            if (top->start < 0)
                            {
                                top->start = 0;
                            }
                            top->end = top->start + MAIN_ROW_COUNT;
                        }
                        else
                        {
                        }
                    }
                    else if (PAD_justRepeated(BTN_RIGHT) != 0)
                    {
                        selected += MAIN_ROW_COUNT;
                        if (selected >= total)
                        {
                            selected = total - 1;
                            int32_t start = total - MAIN_ROW_COUNT;
                            top->start = (start < 0) ? 0 : start;
                            top->end = total;
                        }
                        else if (selected >= top->end)
                        {
                            top->end += MAIN_ROW_COUNT;
                            if (top->end > total)
                            {
                                top->end = total;
                            }
                            top->start = top->end - MAIN_ROW_COUNT;
                        }
                        else
                        {
                        }
                    }
                    else
                    {
                    }
                }
                else
                {
                }

                if ((PAD_justRepeated(BTN_L1) != 0) && (PAD_isPressed(BTN_R1) == 0) &&
                    (PWR_ignoreSettingInput(BTN_L1, show_setting) == 0))
                {
                    const Entry *entry = top->entries->items[selected];
                    int32_t i = entry->alpha - 1;
                    if (i >= 0)
                    {
                        selected = top->alphas->items[i];
                        if (total > MAIN_ROW_COUNT)
                        {
                            top->start = selected;
                            top->end = top->start + MAIN_ROW_COUNT;
                            if (top->end > total)
                            {
                                top->end = total;
                            }
                            top->start = top->end - MAIN_ROW_COUNT;
                        }
                    }
                }
                else if ((PAD_justRepeated(BTN_R1) != 0) && (PAD_isPressed(BTN_L1) == 0) &&
                         (PWR_ignoreSettingInput(BTN_R1, show_setting) == 0))
                {
                    const Entry *entry = top->entries->items[selected];
                    int32_t i = entry->alpha + 1;
                    if (i < top->alphas->count)
                    {
                        selected = top->alphas->items[i];
                        if (total > MAIN_ROW_COUNT)
                        {
                            top->start = selected;
                            top->end = top->start + MAIN_ROW_COUNT;
                            if (top->end > total)
                            {
                                top->end = total;
                            }
                            top->start = top->end - MAIN_ROW_COUNT;
                        }
                    }
                }
                else
                {
                }

                if (selected != top->selected)
                {
                    top->selected = selected;
                    dirty = 1;
                }

                if ((dirty != 0) && (total > 0))
                {
                    readyResume(top->entries->items[top->selected]);
                }

                if ((total > 0) && (can_resume != 0) && (PAD_justReleased(BTN_RESUME) != 0))
                {
                    should_resume = 1;
                    Entry_open(top->entries->items[top->selected]);
                    dirty = 1;
                }
                else if ((total > 0) && (PAD_justPressed(BTN_A) != 0))
                {
                    Entry_open(top->entries->items[top->selected]);
                    total = top->entries->count;
                    dirty = 1;

                    if (total > 0)
                    {
                        readyResume(top->entries->items[top->selected]);
                    }
                }
                else if (PAD_justPressed(BTN_Y) != 0)
                {
                    openRandomGame();
                    total = top->entries->count;
                    dirty = 1;
                }
                else if ((PAD_justPressed(BTN_B) != 0) && (stack->count > 1))
                {
                    closeDirectory();
                    total = top->entries->count;
                    dirty = 1;
                    if (total > 0)
                    {
                        readyResume(top->entries->items[top->selected]);
                    }
                }
                else
                {
                }
            }

            if (dirty != 0)
            {
                GFX_clear(screen);
                is_scrolling = 0;
                static int32_t scroll_sel = -1;
                static uint32_t scroll_t0 = 0;
                if (top->selected != scroll_sel)
                {
                    scroll_sel = top->selected;
                    scroll_t0 = now;
                }

                int32_t ow = GFX_blitHardwareGroup(screen, show_setting);

                if (show_version != 0)
                {
                    if (!version)
                    {
                        char release[256];
                        getFile(ROOT_SYSTEM_PATH "/version.txt", release, sizeof(release));

                        const char *commit = "";
                        char *tmp = strchr(release, '\n');
                        if (tmp != NULL)
                        {
                            tmp[0] = '\0';
                            char *commit_line = &tmp[1];
                            tmp = strchr(commit_line, '\n');
                            if (tmp != NULL)
                            {
                                tmp[0] = '\0';
                            }
                            commit = commit_line;
                        }

                        const char *long_prefix = "MinUI-" PLATFORM "-";
                        if (prefixMatch(long_prefix, release) != 0)
                        {
                            (void) memmove(release, &release[strlen(long_prefix)], strlen(release) - strlen(long_prefix) + 1U);
                        }

                        const char *keys[] = {"Project", "Release", "Commit", "Model"};
                        const char *model = PLAT_getModel();
                        const char *values[] = {"MinUI Advance", release, commit, model};
    #define VERSION_LINES 4
                        SDL_Surface *key_txt[VERSION_LINES];
                        SDL_Surface *val_txt[VERSION_LINES];
                        int32_t l_width = 0;
                        int32_t r_width = 0;
                        for (int32_t i = 0; i < VERSION_LINES; i++)
                        {
                            key_txt[i] = TTF_RenderUTF8_Blended(font.large, keys[i], COLOR_DARK_TEXT);
                            val_txt[i] = TTF_RenderUTF8_Blended(font.large, values[i], COLOR_WHITE);
                            l_width = MAX(l_width, key_txt[i]->w);
                            r_width = MAX(r_width, val_txt[i]->w);
                        }

    #define VERSION_LINE_HEIGHT 24
                        int32_t x = l_width + SCALE1(8);
                        int32_t w = x + r_width;
                        int32_t h = SCALE1(VERSION_LINE_HEIGHT * VERSION_LINES);
                        version = SDL_CreateRGBSurface(0, w, h, FIXED_DEPTH, 0, 0, 0, 0);

                        for (int32_t i = 0; i < VERSION_LINES; i++)
                        {
                            (void) SDL_BlitSurface(key_txt[i], NULL, version,
                                            &(SDL_Rect) {0, SCALE1(VERSION_LINE_HEIGHT * i), 0, 0});
                            (void) SDL_BlitSurface(val_txt[i], NULL, version,
                                            &(SDL_Rect) {x, SCALE1(VERSION_LINE_HEIGHT * i), 0, 0});
                            SDL_FreeSurface(key_txt[i]);
                            SDL_FreeSurface(val_txt[i]);
                        }
                    }
                    int32_t area_top = SCALE1(PADDING);
                    int32_t area_h = screen->h - SCALE1(PADDING + PILL_SIZE) - area_top;
                    if (area_h < 0)
                    {
                        area_h = 0;
                    }
                    int32_t text_y = GFX_textY(font.large, area_h - SCALE1(VERSION_LINE_HEIGHT * (VERSION_LINES - 1)));
                    int32_t version_y = area_top + text_y;
                    (void) SDL_BlitSurface(version, NULL, screen,
                                           &(SDL_Rect) {(screen->w - version->w) / 2, version_y, 0, 0});

                    if ((show_setting != 0) && (GetHDMI() == 0))
                    {
                        GFX_blitHardwareHints(screen, show_setting);
                    }
                    else
                    {
                        (void) GFX_blitButtonGroup((const char *[]) {(BTN_SLEEP == BTN_POWER) ? "POWER" : "MENU", "SLEEP", NULL}, 0,
                                            screen, 0);
                    }

                    (void) GFX_blitButtonGroup((const char *[]) {"B", "BACK", NULL}, 0, screen, 1);
                }
                else
                {
                    if (total > 0)
                    {
                        int32_t selected_row = top->selected - top->start;
                        for (int32_t i = top->start; i < top->end; i++)
                        {
                            int32_t j = i - top->start;
                            Entry *entry = top->entries->items[i];
                            char *entry_name = entry->name;
                            char *entry_unique = entry->unique;
                            int32_t available_width = screen->w - SCALE1(PADDING * 2);
                            if (i == top->start)
                            {
                                available_width -= ow;
                            }

                            SDL_Color text_color = COLOR_WHITE;

                            trimSortingMeta(&entry_name);

                            char display_name[256];
                            int32_t text_width = GFX_truncateText(font.large, (entry_unique != NULL) ? entry_unique : entry_name,
                                                              display_name, sizeof(display_name), available_width,
                                                              SCALE1(BUTTON_PADDING * 2));
                            int32_t max_width = MIN(available_width, text_width);
                            if (j == selected_row)
                            {
                                char *full_name = (entry_unique != NULL) ? entry_unique : entry_name;
                                int32_t full_w;
                                TTF_SizeUTF8(font.large, full_name, &full_w, NULL);
                                int32_t inner = available_width - SCALE1(BUTTON_PADDING * 2);
                                int32_t overflow = full_w - inner;
                                if (overflow > SCROLL_OFFSET_MAX)
                                {
                                    overflow = SCROLL_OFFSET_MAX;
                                }
                                if (overflow > 0)
                                {
                                    int32_t hold = SCROLL_HOLD_MS;
                                    int32_t speed = SCROLL_SPEED;
                                    int32_t travel = overflow * MS_PER_SECOND / speed;
                                    int32_t cycle = (2 * hold) + (2 * travel);
                                    uint32_t scroll_elapsed = now - scroll_t0;
                                    uint32_t phase = scroll_elapsed % (uint32_t) cycle;
                                    int32_t t = (int32_t) phase;
                                    int32_t offset;
                                    if (t < hold)
                                    {
                                        offset = 0;
                                    }
                                    else if (t < (hold + travel))
                                    {
                                        offset = (t - hold) * overflow / travel;
                                    }
                                    else if (t < ((2 * hold) + travel))
                                    {
                                        offset = overflow;
                                    }
                                    else
                                    {
                                        offset = overflow - ((t - ((2 * hold) + travel)) * overflow / travel);
                                    }
                                    GFX_blitPill(ASSET_WHITE_PILL, screen,
                                                 &(SDL_Rect) {SCALE1(PADDING), SCALE1(PADDING + (j * PILL_SIZE)),
                                                              available_width, SCALE1(PILL_SIZE)});
                                    SDL_Surface *mtext = TTF_RenderUTF8_Blended(font.large, full_name, COLOR_BLACK);
                                    if (mtext != NULL)
                                    {
                                        int32_t mtext_y = SCALE1(PADDING + (j * PILL_SIZE)) + GFX_textY(font.large, SCALE1(PILL_SIZE));
                                        (void) SDL_BlitSurface(mtext, &(SDL_Rect) {offset, 0, inner, mtext->h}, screen,
                                                        &(SDL_Rect) {SCALE1(PADDING + BUTTON_PADDING), mtext_y, 0, 0});
                                        SDL_FreeSurface(mtext);
                                    }
                                    is_scrolling = 1;
                                    continue;
                                }
                                GFX_blitPill(ASSET_WHITE_PILL, screen,
                                             &(SDL_Rect) {SCALE1(PADDING), SCALE1(PADDING + (j * PILL_SIZE)), max_width,
                                                          SCALE1(PILL_SIZE)});
                                text_color = COLOR_BLACK;
                            }
                            else if (entry->unique != NULL)
                            {
                                trimSortingMeta(&entry_unique);
                                char unique_name[256];
                                (void) GFX_truncateText(font.large, entry_unique, unique_name, sizeof(unique_name),
                                                 available_width, SCALE1(BUTTON_PADDING * 2));

                                SDL_Surface *text = TTF_RenderUTF8_Blended(font.large, unique_name, COLOR_DARK_TEXT);
                                if (text != NULL)
                                {
                                    int32_t text_y = SCALE1(PADDING + (j * PILL_SIZE)) + GFX_textY(font.large, SCALE1(PILL_SIZE));
                                    (void) SDL_BlitSurface(text, &(SDL_Rect) {0, 0, max_width - SCALE1(BUTTON_PADDING * 2), text->h},
                                                    screen, &(SDL_Rect) {SCALE1(PADDING + BUTTON_PADDING), text_y, 0, 0});
                                    SDL_FreeSurface(text);
                                }

                                (void) GFX_truncateText(font.large, entry_name, display_name, sizeof(display_name),
                                                 available_width, SCALE1(BUTTON_PADDING * 2));
                            }
                            else
                            {
                            }
                            SDL_Surface *text = TTF_RenderUTF8_Blended(font.large, display_name, text_color);
                            if (text != NULL)
                            {
                                int32_t text_y = SCALE1(PADDING + (j * PILL_SIZE)) + GFX_textY(font.large, SCALE1(PILL_SIZE));
                                (void) SDL_BlitSurface(text, &(SDL_Rect) {0, 0, max_width - SCALE1(BUTTON_PADDING * 2), text->h},
                                                screen, &(SDL_Rect) {SCALE1(PADDING + BUTTON_PADDING), text_y, 0, 0});
                                SDL_FreeSurface(text);
                            }
                        }
                    }
                    else
                    {
                        GFX_blitMessage(font.large,
                                        (exactMatch(top->path, SEARCH_RESULTS_PATH) != 0) ? "No games found" : "Empty folder",
                                        screen, &(SDL_Rect) {0, 0, screen->w, screen->h});
                    }

                    if ((show_setting != 0) && (GetHDMI() == 0))
                    {
                        GFX_blitHardwareHints(screen, show_setting);
                    }
                    else if (can_resume != 0)
                    {
                        (void) GFX_blitButtonGroup((const char *[]) {"X", "RESUME", NULL}, 0, screen, 0);
                    }
                    else
                    {
                        (void) GFX_blitButtonGroup((const char *[]) {(BTN_SLEEP == BTN_POWER) ? "POWER" : "MENU",
                                                              ((BTN_SLEEP == BTN_POWER) || (simple_mode != 0)) ? "SLEEP" : "INFO",
                                                              NULL},
                                            0, screen, 0);
                    }

                    if (total == 0)
                    {
                        if (stack->count > 1)
                        {
                            (void) GFX_blitButtonGroup((const char *[]) {"B", "BACK", NULL}, 0, screen, 1);
                        }
                    }
                    else
                    {
                        if (stack->count > 1)
                        {
                            (void) GFX_blitButtonGroup((const char *[]) {"B", "BACK", "A", "OPEN", NULL}, 1, screen, 1);
                        }
                        else
                        {
                            (void) GFX_blitButtonGroup((const char *[]) {"A", "OPEN", NULL}, 0, screen, 1);
                        }
                    }
                }

                GFX_flip(screen);
                dirty = 0;
            }
            else
            {
                GFX_sync();
            }
            if (is_scrolling != 0)
            {
                dirty = 1;
            }

            static int32_t had_hdmi = -1;
            int32_t has_hdmi = GetHDMI();
            if (had_hdmi == -1)
            {
                had_hdmi = has_hdmi;
            }
            if (has_hdmi != had_hdmi)
            {
                had_hdmi = has_hdmi;

                Entry *entry = top->entries->items[top->selected];
                LOG_info("restarting after HDMI change... (%s)\n", entry->path);
                saveLast(entry->path);
                (void) sleep(4);
                quit = 1;
            }
        }

        if (version != NULL)
        {
            SDL_FreeSurface(version);
        }

        Menu_quit();
        PWR_quit();
        PAD_quit();
        GFX_quit();
        QuitSettings();
    }
    return 0;
}
