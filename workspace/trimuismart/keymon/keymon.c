// keymon: runs in the background and watches the buttons: the volume and
// brightness hotkeys, and force quit (MENU + START + SELECT for 3 seconds).

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <msettings.h>
#include <signal.h>
#include <sys/time.h>
#include <time.h>

#include "defines.h"

#define FORCE_QUIT_HOLD_MS 3000U
#define FORCE_QUIT_GRACE_MS 3000
#define MAX_PROCS 512
#define TIME_NOT_NEGATIVE 0x80000000U
#define STOP_POLL_MS 100
#define STOP_POLL_US 100000U
#define KILL_GRACE_MS 1000
#define MS_PER_SECOND 1000U
#define US_PER_MS 1000U
#define US_PER_SECOND 1000000U
#define NS_PER_US 1000
#define REPEAT_DELAY_MS 300U
#define REPEAT_INTERVAL_MS 100U
#define FRAME_US 16666U

static bool readEvent(int32_t fd, struct input_event *ev)
{
    ssize_t got = read(fd, ev, sizeof(*ev));
    return (got >= 0) && ((size_t) got == sizeof(*ev));
}

static int32_t get_ppid(int32_t pid)
{
    char path[64];
    char buf[512];
    (void) snprintf(path, sizeof(path), "/proc/%d/stat", pid);
    FILE *f = fopen(path, "r");
    int32_t ppid = -1;
    if (f != NULL)
    {
        size_t n = fread(buf, 1, sizeof(buf) - 1U, f);
        (void) fclose(f);
        if (n != 0U)
        {
            buf[n] = '\0';
            char *p = strrchr(buf, ')');
            if ((p != NULL) && (p[1] == ' ') && (p[2] != '\0'))
            {
                char *end = NULL;
                errno = 0;
                int32_t value = strtol(&p[3], &end, 10);
                if ((end != &p[3]) && (errno == 0) && (value >= 0))
                {
                    ppid = (int32_t) value;
                }
            }
        }
    }
    return ppid;
}

static int32_t is_user_app(int32_t pid)
{
    char path[64];
    char cmd[1024];
    (void) snprintf(path, sizeof(path), "/proc/%d/cmdline", pid);
    FILE *f = fopen(path, "r");
    int32_t user_app = 0;
    if (f != NULL)
    {
        size_t n = fread(cmd, 1, sizeof(cmd) - 1U, f);
        (void) fclose(f);
        if (n != 0U)
        {
            cmd[n] = '\0';
            for (size_t i = 0; i < n; i++)
            {
                if (cmd[i] == '\0')
                {
                    cmd[i] = ' ';
                }
            }
            user_app = ((strstr(cmd, "minarch.elf") != NULL) || (strstr(cmd, ".pak/launch.sh") != NULL)) ? 1 : 0;
        }
    }
    return user_app;
}

static int32_t find_app_tree(int32_t root, int32_t *pids)
{
    int32_t found = 0;
    DIR *dir = opendir("/proc");
    if (dir != NULL)
    {
        int32_t all[MAX_PROCS];
        int32_t parent[MAX_PROCS];
        int32_t count = 0;
        const struct dirent *e = readdir(dir);
        while ((e != NULL) && (count < MAX_PROCS))
        {
            errno = 0;
            int32_t value = strtol(e->d_name, NULL, 10);
            if ((errno == 0) && (value > 1))
            {
                int32_t pid = (int32_t) value;
                all[count] = pid;
                parent[count] = get_ppid(pid);
                count++;
            }
            e = readdir(dir);
        }
        (void) closedir(dir);

        for (int32_t i = 0; i < count; i++)
        {
            if ((parent[i] == root) && (is_user_app(all[i]) != 0))
            {
                pids[found] = all[i];
                found++;
            }
        }
        int32_t k = 0;
        while (k < found)
        {
            int32_t i = 0;
            while ((i < count) && (found < MAX_PROCS))
            {
                if (parent[i] == pids[k])
                {
                    pids[found] = all[i];
                    found++;
                }
                i++;
            }
            k++;
        }
    }
    return found;
}

static int32_t any_alive(const int32_t *pids, int32_t n)
{
    int32_t alive = 0;
    int32_t i = 0;
    while ((alive == 0) && (i < n))
    {
        if (kill(pids[i], 0) == 0)
        {
            alive = 1;
        }
        i++;
    }
    return alive;
}

static void sleepMicroseconds(uint32_t us)
{
    uint32_t seconds = us / US_PER_SECOND;
    uint32_t micros = us % US_PER_SECOND;
    struct timespec duration;
    duration.tv_sec = (time_t) seconds;
    duration.tv_nsec = (int32_t) micros * NS_PER_US;
    (void) nanosleep(&duration, NULL);
}

static void stop(const int32_t *pids, int32_t n)
{
    if (n != 0)
    {
        for (int32_t i = n - 1; i >= 0; i--)
        {
            (void) kill(pids[i], SIGTERM);
        }
        int32_t waited = 0;
        while ((waited < FORCE_QUIT_GRACE_MS) && (any_alive(pids, n) != 0))
        {
            sleepMicroseconds(STOP_POLL_US);
            waited += STOP_POLL_MS;
        }
        if (any_alive(pids, n) != 0)
        {
            for (int32_t i = n - 1; i >= 0; i--)
            {
                (void) kill(pids[i], SIGKILL);
            }
            waited = 0;
            while ((waited < KILL_GRACE_MS) && (any_alive(pids, n) != 0))
            {
                sleepMicroseconds(STOP_POLL_US);
                waited += STOP_POLL_MS;
            }
        }
    }
}

static void force_quit(void)
{
    int32_t pids[MAX_PROCS];
    int32_t n = find_app_tree(getppid(), pids);
    if (n != 0)
    {
        int32_t ppids[MAX_PROCS] = {0}, inner[MAX_PROCS] = {0}, outer[MAX_PROCS] = {0}, ni = 0, no = 0;
        for (int32_t i = 0; i < n; i++)
        {
            ppids[i] = get_ppid(pids[i]);
        }
        for (int32_t i = 0; i < n; i++)
        {
            int32_t has_child = 0;
            for (int32_t j = 0; j < n; j++)
            {
                if (ppids[j] == pids[i])
                {
                    has_child = 1;
                }
            }
            if (has_child != 0)
            {
                outer[no] = pids[i];
                no++;
            }
            else
            {
                inner[ni] = pids[i];
                ni++;
            }
        }
        (void) printf("keymon: force quit, %d processes (%d innermost)\n", n, ni);
        (void) fflush(stdout);
        stop(inner, ni);
        stop(outer, no);
    }
}

int main(void)
{
    static struct input_event ev;
    static int32_t input_fd = 0;
    InitSettings();

    input_fd = open("/dev/input/event0", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    int32_t status = EXIT_FAILURE;
    if (input_fd < 0)
    {
        perror("keymon: /dev/input/event0");
    }
    else
    {
        uint32_t val;
        uint32_t start_pressed = 0;
        uint32_t select_pressed = 0;
        uint32_t menu_pressed = 0;
        uint32_t combo_since = 0;
        int32_t combo_held = 0;

        uint32_t up_pressed = 0;
        uint32_t up_just_pressed = 0;
        uint32_t up_repeat_at = 0;

        uint32_t down_pressed = 0;
        uint32_t down_just_pressed = 0;
        uint32_t down_repeat_at = 0;

        struct timeval tod;

        while (true)
        {
            (void) gettimeofday(&tod, NULL);
            uint32_t now = ((uint32_t) tod.tv_sec * MS_PER_SECOND) + ((uint32_t) tod.tv_usec / US_PER_MS);

            while (readEvent(input_fd, &ev))
            {
                if (ev.type != EV_KEY)
                {
                    continue;
                }
                val = ev.value;

                switch (ev.code)
                {
                    case CODE_START:
                        start_pressed = val;
                        break;
                    case CODE_SELECT:
                        select_pressed = val;
                        break;
                    case CODE_MENU:
                        menu_pressed = val;
                        break;
                    case CODE_R1:
                        up_pressed = up_just_pressed = val;
                        if (val != 0U)
                        {
                            up_repeat_at = now + REPEAT_DELAY_MS;
                        }
                        break;
                    case CODE_L1:
                        down_pressed = down_just_pressed = val;
                        if (val != 0U)
                        {
                            down_repeat_at = now + REPEAT_DELAY_MS;
                        }
                        break;
                    default:
                        break;
                }
            }

            uint32_t up_wait = now - up_repeat_at;
            if ((up_just_pressed != 0U) || ((up_pressed != 0U) && (up_wait < TIME_NOT_NEGATIVE)))
            {
                if (start_pressed != 0U)
                {
                    int32_t level = GetBrightness();
                    if ((level >= 0) && (level < BRIGHTNESS_MAX))
                    {
                        SetBrightness(level + 1);
                    }
                }
                else if (select_pressed != 0U)
                {
                    int32_t level = GetVolume();
                    if ((level >= 0) && (level < VOLUME_MAX))
                    {
                        SetVolume(level + 1);
                    }
                }
                else
                {
                }

                if (up_just_pressed != 0U)
                {
                    up_just_pressed = 0;
                }
                else
                {
                    up_repeat_at += REPEAT_INTERVAL_MS;
                }
            }

            uint32_t down_wait = now - down_repeat_at;
            if ((down_just_pressed != 0U) || ((down_pressed != 0U) && (down_wait < TIME_NOT_NEGATIVE)))
            {
                if (start_pressed != 0U)
                {
                    int32_t level = GetBrightness();
                    if ((level < 0) || (level > BRIGHTNESS_MIN))
                    {
                        SetBrightness((level == INT32_MIN) ? INT32_MAX : (level - 1));
                    }
                }
                else if (select_pressed != 0U)
                {
                    int32_t level = GetVolume();
                    if ((level < 0) || (level > VOLUME_MIN))
                    {
                        SetVolume((level == INT32_MIN) ? INT32_MAX : (level - 1));
                    }
                }
                else
                {
                }

                if (down_just_pressed != 0U)
                {
                    down_just_pressed = 0;
                }
                else
                {
                    down_repeat_at += REPEAT_INTERVAL_MS;
                }
            }

            if ((menu_pressed != 0U) && (start_pressed != 0U) && (select_pressed != 0U))
            {
                uint32_t combo_wait = now - combo_since;
                if (combo_held == 0)
                {
                    combo_held = 1;
                    combo_since = now;
                }
                else if ((combo_held == 1) && (combo_wait >= FORCE_QUIT_HOLD_MS) && (combo_wait < TIME_NOT_NEGATIVE))
                {
                    combo_held = 2;
                    force_quit();
                }
                else
                {
                }
            }
            else
            {
                combo_held = 0;
            }

            sleepMicroseconds(FRAME_US);
        }
    }
    return status;
}
