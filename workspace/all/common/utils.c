// utils: string, file and process helpers: allocation that stops on failure,
// atomic file writes, mkdirs, running a command without a shell, and
// signalling processes by name.

#define _GNU_SOURCE
#include "utils.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>

#include "defines.h"

#define TOUCH_MODE (S_IRWXU | S_IRWXG | S_IRWXO)
#define EXEC_FAILED (127)
#define PROC_PATH   "/proc"
#define PROC_NAME_SIZE (32)

int32_t prefixMatch(const char *pre, const char *str)
{
    return (strncasecmp(pre, str, strlen(pre)) == 0) ? 1 : 0;
}
int32_t suffixMatch(const char *suf, const char *str)
{
    int32_t match = 0;
    if ((suf != NULL) && (str != NULL))
    {
        size_t len = strlen(suf);
        size_t str_len = strlen(str);
        match = ((str_len >= len) && (strncasecmp(suf, &str[str_len - len], len) == 0)) ? 1 : 0;
    }
    return match;
}
int32_t exactMatch(const char *str1, const char *str2)
{
    int32_t match = 0;
    if ((str1 != NULL) && (str2 != NULL))
    {
        size_t len1 = strlen(str1);
        if (len1 == strlen(str2))
        {
            match = (strncmp(str1, str2, len1) == 0) ? 1 : 0;
        }
    }
    return match;
}
int32_t hide(const char *file_name)
{
    return ((file_name != NULL) && ((file_name[0] == '.') || (suffixMatch(".disabled", file_name) != 0) ||
                                    (exactMatch("map.txt", file_name) != 0)))
               ? 1
               : 0;
}

void getDisplayName(const char *in_name, char *out_name, size_t out_size)
{
    char *tmp;
    char work_name[MAX_PATH];
    if (out_size != 0U)
    {
        (void) snprintf(work_name, sizeof(work_name), "%s", in_name);

        if (suffixMatch("/" PLATFORM, work_name) != 0)
        {
            tmp = strrchr(work_name, '/');
            if (tmp != NULL)
            {
                tmp[0] = '\0';
            }
        }

        tmp = strrchr(work_name, '/');
        (void) snprintf(out_name, out_size, "%s", (tmp != NULL) ? &tmp[1] : work_name);

        for (tmp = strrchr(out_name, '.'); tmp != NULL; tmp = strrchr(out_name, '.'))
        {
            size_t len = strlen(tmp);
            if ((len > 2U) && (len <= 5U))
            {
                tmp[0] = '\0';
            }
            else
            {
                break;
            }
        }

        (void) snprintf(work_name, sizeof(work_name), "%s", out_name);
        tmp = strrchr(out_name, '(');
        if (tmp == NULL)
        {
            tmp = strrchr(out_name, '[');
        }
        while ((tmp != NULL) && (tmp != out_name))
        {
            tmp[0] = '\0';
            tmp = strrchr(out_name, '(');
            if (tmp == NULL)
            {
                tmp = strrchr(out_name, '[');
            }
        }

        if (out_name[0] == '\0')
        {
            (void) snprintf(out_name, out_size, "%s", work_name);
        }

        if (out_name[0] != '\0')
        {
            tmp = &out_name[strlen(out_name) - 1U];
            while ((tmp > out_name) && (isspace((uint8_t) *tmp) != 0))
            {
                tmp--;
            }
            tmp[1] = '\0';
        }
    }
}
void getEmuName(const char *in_name, char *out_name, size_t out_size)
{
    if (out_size != 0U)
    {
        char work[MAX_PATH];
        (void) snprintf(work, sizeof(work), "%s", in_name);
        char *tmp = work;

        if (prefixMatch(ROMS_PATH "/", tmp) != 0)
        {
            tmp = &tmp[strlen(ROMS_PATH) + 1U];
            char *tmp2 = strchr(tmp, '/');
            if (tmp2 != NULL)
            {
                tmp2[0] = '\0';
            }
        }

        char *open = strrchr(tmp, '(');
        if (open != NULL)
        {
            tmp = &open[1];
            char *close = strchr(tmp, ')');
            if (close != NULL)
            {
                close[0] = '\0';
            }
        }
        (void) snprintf(out_name, out_size, "%s", tmp);
    }
}
void getEmuPath(const char *emu_name, char *pak_path, size_t pak_size)
{
    (void) snprintf(pak_path, pak_size, "%s/Emus/%s/%s.pak/launch.sh", SDCARD_PATH, PLATFORM, emu_name);
    if (exists(pak_path) == 0)
    {
        (void) snprintf(pak_path, pak_size, "%s/Emus/%s.pak/launch.sh", PAKS_PATH, emu_name);
    }
}

void normalizeNewline(char *line)
{
    size_t len = (line != NULL) ? strlen(line) : 0U;
    if ((len > 1U) && (line[len - 1U] == '\n') && (line[len - 2U] == '\r'))
    {
        line[len - 2U] = '\n';
        line[len - 1U] = '\0';
    }
}
void trimTrailingNewlines(char *line)
{
    size_t len = (line != NULL) ? strlen(line) : 0U;
    while ((len > 0U) && (line[len - 1U] == '\n'))
    {
        line[len - 1U] = '\0';
        len -= 1U;
    }
}
void trimSortingMeta(char **str)
{
    char *s = (str != NULL) ? *str : NULL;
    if (s != NULL)
    {
        size_t i = 0;
        while (isdigit((uint8_t) s[i]) != 0)
        {
            i++;
        }
        if (s[i] == ')')
        {
            i++;
            while (isblank((uint8_t) s[i]) != 0)
            {
                i++;
            }
            *str = &s[i];
        }
    }
}

int32_t exists(const char *path)
{
    return (access(path, F_OK) == 0) ? 1 : 0;
}
void touch(const char *path)
{
    int32_t fd = open(path, O_RDWR | O_CREAT, TOUCH_MODE);
    if (fd >= 0)
    {
        (void) close(fd);
    }
}
int32_t putFile(const char *path, const char *contents)
{
    int32_t ok = 1;
    if (prefixMatch(SDCARD_PATH "/", path) != 0)
    {
        ok = writeFileAtomic(path, contents, strlen(contents));
    }
    else
    {
        FILE *file = fopen(path, "w");
        if (file == NULL)
        {
            ok = 0;
        }
        else
        {
            if (fputs(contents, file) < 0)
            {
                ok = 0;
            }
            if (fclose(file) != 0)
            {
                ok = 0;
            }
        }
    }
    return ok;
}
static FILE *openRegularFile(const char *path)
{
    FILE *file = NULL;
    int32_t fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd >= 0)
    {
        struct stat st;
        if ((fstat(fd, &st) == 0) && ((st.st_mode & (mode_t) S_IFMT) == (mode_t) S_IFREG))
        {
            file = fdopen(fd, "r");
        }
        if (file == NULL)
        {
            (void) close(fd);
        }
    }
    return file;
}
void getFile(const char *path, char *buffer, size_t buffer_size)
{
    FILE *file = ((buffer != NULL) && (buffer_size > 0U)) ? openRegularFile(path) : NULL;
    if (file != NULL)
    {
        size_t size = buffer_size - 1U;
        if (fseek(file, 0L, SEEK_END) == 0)
        {
            errno = 0;
            int32_t end = ftell(file);
            if ((end >= 0) && ((size_t) end < size))
            {
                size = (size_t) end;
            }
        }
        rewind(file);
        size_t got = fread(buffer, sizeof(char), size, file);
        (void) fclose(file);
        buffer[got] = '\0';
    }
}
char *allocFile(const char *path)
{
    char *contents = NULL;
    FILE *file = openRegularFile(path);
    if (file != NULL)
    {
        int32_t end = -1;
        if (fseek(file, 0L, SEEK_END) == 0)
        {
            errno = 0;
            end = ftell(file);
        }
        if (end >= 0)
        {
            size_t size = (size_t) end;
            contents = calloc(size + 1U, sizeof(char));
            if (contents != NULL)
            {
                size_t got = 0;
                if (fseek(file, 0L, SEEK_SET) == 0)
                {
                    got = fread(contents, sizeof(char), size, file);
                }
                contents[got] = '\0';
            }
        }
        (void) fclose(file);
    }
    return contents;
}
int32_t getInt(const char *path)
{
    int32_t i = 0;
    FILE *file = openRegularFile(path);
    if (file != NULL)
    {
        char buffer[32];
        if (fgets(buffer, sizeof(buffer), file) != NULL)
        {
            char *end = NULL;
            errno = 0;
            int32_t value = strtol(buffer, &end, 0);
            if ((end != buffer) && (errno == 0))
            {
                i = (int32_t) value;
            }
        }
        (void) fclose(file);
    }
    return i;
}
int32_t putInt(const char *path, int32_t value)
{
    char buffer[16];
    (void) snprintf(buffer, sizeof(buffer), "%d", value);
    return putFile(path, buffer);
}

uint64_t getMicroseconds(void)
{
    uint64_t ret;
    struct timeval tv;

    (void) gettimeofday(&tv, NULL);

    ret = (uint64_t) tv.tv_sec * MICROSECONDS_PER_SECOND;
    ret += (uint64_t) tv.tv_usec;

    return ret;
}
void truncateString(char *string, size_t max_len)
{
    size_t len = ((string != NULL) && (max_len > 0U)) ? (strlen(string) + 1U) : 0U;
    if (len > max_len)
    {
        if (max_len < 4U)
        {
            string[max_len - 1U] = '\0';
        }
        else
        {
            (void) strncpy(&string[max_len - 4U], "...\0", 4);
        }
    }
}
void wrapString(char *string, size_t max_len, size_t max_lines)
{
    if (string != NULL)
    {
        size_t line = 0;
        bool done = false;
        for (size_t i = 1; (i < max_lines) && !done; i++)
        {
            if (string[line] == '\0')
            {
                done = true;
            }
            else
            {
                size_t p = line;
                size_t prev;
                bool found;
                do
                {
                    prev = p;
                    p = prev + 1U + strcspn(&string[prev + 1U], " ");
                    found = (string[p] == ' ');
                } while (found && ((p - line) < max_len));
                if (!found && (strlen(&string[line]) < max_len))
                {
                    done = true;
                }
                else if (prev != line)
                {
                    line = prev + 1U;
                    string[prev] = '\n';
                }
                else
                {
                }
            }
        }
        truncateString(&string[line], max_len);
    }
}
void *safeMalloc(size_t size)
{
    void *ptr = malloc(size);
    if (ptr == NULL)
    {
        (void) fprintf(stderr, "out of memory (%zu bytes)\n", size);
        exit(EXIT_FAILURE);
    }
    return ptr;
}
void *safeCalloc(size_t count, size_t size)
{
    void *ptr = calloc(count, size);
    if (ptr == NULL)
    {
        (void) fprintf(stderr, "out of memory (%zu x %zu bytes)\n", count, size);
        exit(EXIT_FAILURE);
    }
    return ptr;
}
void *safeRealloc(void *ptr, size_t size)
{
    void *grown = realloc(ptr, size);
    if (grown == NULL)
    {
        (void) fprintf(stderr, "out of memory (%zu bytes)\n", size);
        exit(EXIT_FAILURE);
    }
    return grown;
}
char *safeStrdup(const char *str)
{
    char *copy = strdup(str);
    if (copy == NULL)
    {
        (void) fprintf(stderr, "out of memory (strdup)\n");
        exit(EXIT_FAILURE);
    }
    return copy;
}
FILE *startFileAtomic(const char *path, char *tmp_path, size_t tmp_size)
{
    FILE *file = NULL;
    if ((tmp_size <= (size_t) INT32_MAX) && (snprintf(tmp_path, tmp_size, "%s.tmp", path) < (int32_t) tmp_size))
    {
        file = fopen(tmp_path, "wb");
    }
    return file;
}
int32_t finishFileAtomic(FILE *file, const char *tmp_path, const char *path, int32_t ok)
{
    bool good = (ferror(file) == 0) && (ok != 0);
    if (fflush(file) != 0)
    {
        good = false;
    }
    good = (fsync(fileno(file)) == 0) && good;
    if (fclose(file) != 0)
    {
        good = false;
    }
    if (good && (rename(tmp_path, path) != 0))
    {
        good = false;
    }
    if (!good)
    {
        (void) unlink(tmp_path);
    }
    return good ? 1 : 0;
}
int32_t writeFileAtomic(const char *path, const void *data, size_t size)
{
    char tmp_path[MAX_PATH];
    FILE *file = startFileAtomic(path, tmp_path, sizeof(tmp_path));
    int32_t result = 0;
    if (file != NULL)
    {
        int32_t ok = 1;
        if (fwrite(data, 1, size, file) != size)
        {
            ok = 0;
        }
        result = finishFileAtomic(file, tmp_path, path, ok);
    }
    return result;
}

int32_t mkdirs(const char *path)
{
    char buffer[MAX_PATH];
    int32_t result = 0;
    size_t len = strlen(path);
    if ((len == 0U) || (len >= sizeof(buffer)))
    {
        result = -1;
    }
    else
    {
        (void) memcpy(buffer, path, len + 1U);
        size_t i = 1U;
        while ((i < len) && (result == 0))
        {
            if (buffer[i] == '/')
            {
                buffer[i] = '\0';
                if ((mkdir(buffer, TOUCH_MODE) != 0) && (errno != EEXIST))
                {
                    result = -1;
                }
                buffer[i] = '/';
            }
            i++;
        }
        if ((result == 0) && (mkdir(buffer, TOUCH_MODE) != 0))
        {
            struct stat info;
            if ((errno != EEXIST) || (stat(buffer, &info) != 0) || (S_ISDIR(info.st_mode) == 0))
            {
                result = -1;
            }
        }
    }
    return result;
}

int32_t runCommand(char *const argv[])
{
    int32_t result = -1;
    pid_t pid = ((argv != NULL) && (argv[0] != NULL)) ? fork() : -1;
    if (pid == 0)
    {
        (void) execvp(argv[0], argv);
        _exit(EXEC_FAILED);
    }
    else if (pid > 0)
    {
        siginfo_t info;
        (void) memset(&info, 0, sizeof(info));
        int32_t waited = waitid(P_PID, (id_t) pid, &info, WEXITED);
        while ((waited != 0) && (errno == EINTR))
        {
            waited = waitid(P_PID, (id_t) pid, &info, WEXITED);
        }
        if ((waited == 0) && (info.si_code == CLD_EXITED))
        {
            result = info.si_status;
        }
    }
    else
    {
    }
    return result;
}

int32_t signalProcesses(const char *name, int32_t sig)
{
    int32_t result = -1;
    DIR *dir = opendir(PROC_PATH);
    if (dir != NULL)
    {
        pid_t self = getpid();
        const struct dirent *entry = readdir(dir);
        while (entry != NULL)
        {
            char *end = NULL;
            errno = 0;
            int32_t value = strtol(entry->d_name, &end, 10);
            if ((errno == 0) && (end != entry->d_name) && (*end == '\0') && (value > 0) && ((pid_t) value != self))
            {
                char comm_path[MAX_PATH];
                char comm[PROC_NAME_SIZE];
                (void) snprintf(comm_path, sizeof(comm_path), PROC_PATH "/%s/comm", entry->d_name);
                comm[0] = '\0';
                int32_t fd = open(comm_path, O_RDONLY);
                if (fd >= 0)
                {
                    ssize_t got = read(fd, comm, sizeof(comm) - 1U);
                    comm[(got > 0) ? (size_t) got : 0U] = '\0';
                    (void) close(fd);
                }
                trimTrailingNewlines(comm);
                if ((exactMatch(comm, name) != 0) && (kill((pid_t) value, sig) == 0))
                {
                    result = 0;
                }
            }
            entry = readdir(dir);
        }
        (void) closedir(dir);
    }
    return result;
}

const char *errorText(int32_t err, char *buffer, size_t size)
{
    const char *text = strerror_r(err, buffer, size);
    return (text != NULL) ? text : "unknown error";
}
