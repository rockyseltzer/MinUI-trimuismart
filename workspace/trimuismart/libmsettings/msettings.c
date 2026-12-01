// msettings (libmsettings.so): volume, brightness and speaker or headphone
// output, shared by every program and saved to the card.

#include "msettings.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <dlfcn.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#include "../platform/sunxi_display2.h"

#define SETTINGS_VERSION 1

#define SETTINGS_FILE_MODE (S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH)
#define EXEC_FAILED (127)
#define BRIGHTNESS_LEVEL_MAX (10)
#define VOLUME_LEVEL_MAX (20)
#define RAW_VOLUME_MAX   (31)
typedef struct
{
    int32_t version;
    int32_t brightness;
    int32_t headphones;
    int32_t speaker;
    int32_t unused[2];
    int32_t jack;
} Settings;
static Settings *settings;

#define SHM_KEY "/SharedSettings"
static char SettingsPath[256];
static int32_t disp_fd = -1;
static int32_t is_host = 0;
static int32_t shm_size = sizeof(Settings);
static int32_t mapped = 0;

void InitSettings(void)
{
    static Settings local_settings;
    static int32_t shm_fd = -1;
    static Settings DefaultSettings = {
        .version = SETTINGS_VERSION,
        .brightness = 3,
        .headphones = 4,
        .speaker = 8,
        .jack = 0,
    };
    const char *userdata = getenv("USERDATA_PATH");
    (void) snprintf(SettingsPath, sizeof(SettingsPath), "%s/msettings.bin", (userdata != NULL) ? userdata : "/tmp");

    errno = 0;
    shm_fd = shm_open(SHM_KEY, O_RDWR | O_CREAT | O_EXCL, SETTINGS_FILE_MODE);
    if ((shm_fd == -1) && (errno == EEXIST))
    {
        (void) puts("Settings client");
        shm_fd = shm_open(SHM_KEY, O_RDWR, SETTINGS_FILE_MODE);
        settings = mmap(NULL, shm_size, PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
    }
    else
    {
        (void) puts("Settings host");
        is_host = 1;
        if (ftruncate(shm_fd, shm_size) == 0)
        {
            settings = mmap(NULL, shm_size, PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
        }
        else
        {
            (void) puts("Settings: can't size the shared memory");
            settings = NULL;
        }
        if ((settings == MAP_FAILED) || (settings == NULL))
        {
            settings = &local_settings;
        }

        int32_t fd = open(SettingsPath, O_RDONLY);
        if (fd >= 0)
        {
            if (read(fd, settings, shm_size) != shm_size)
            {
                (void) puts("Settings: can't read msettings.bin, using defaults");
                *settings = DefaultSettings;
            }
            (void) close(fd);
        }
        else
        {
            *settings = DefaultSettings;
        }
    }
    if ((settings == MAP_FAILED) || (settings == NULL))
    {
        local_settings = DefaultSettings;
        settings = &local_settings;
    }
    mapped = (settings != &local_settings) ? 1 : 0;
    (void) printf("brightness: %i\nspeaker: %i \n", settings->brightness, settings->speaker);

    disp_fd = open("/dev/disp", O_RDWR);

    SetVolume(GetVolume());
    SetBrightness(GetBrightness());
}
void QuitSettings(void)
{
    (void) close(disp_fd);
    if (mapped != 0)
    {
        (void) munmap(settings, shm_size);
    }
    if (is_host != 0)
    {
        shm_unlink(SHM_KEY);
    }
}
static inline void SaveSettings(void)
{
    char tmp_path[sizeof(SettingsPath) + 4U];
    (void) snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", SettingsPath);
    int32_t fd = open(tmp_path, O_CREAT | O_WRONLY | O_TRUNC, SETTINGS_FILE_MODE);
    if (fd >= 0)
    {
        int32_t ok = (write(fd, settings, shm_size) == shm_size) ? 1 : 0;
        ok = ((fsync(fd) == 0) && (ok != 0)) ? 1 : 0;
        ok = ((close(fd) == 0) && (ok != 0)) ? 1 : 0;
        if ((ok == 0) || (rename(tmp_path, SettingsPath) != 0))
        {
            (void) unlink(tmp_path);
        }
        sync();
    }
}

int32_t GetBrightness(void)
{
    return settings->brightness;
}
void SetBrightness(int32_t value)
{
    int32_t level = value;
    if (level < 0)
    {
        level = 0;
    }
    else if (level > BRIGHTNESS_LEVEL_MAX)
    {
        level = BRIGHTNESS_LEVEL_MAX;
    }
    else
    {
    }
    settings->brightness = level;

    static const int32_t brightness_raw[BRIGHTNESS_LEVEL_MAX + 1] = {8, 12, 16, 24, 32, 48, 64, 96, 128, 192, 256};
    int32_t raw = brightness_raw[level];

    SetRawBrightness(raw);
    SaveSettings();
}

int32_t GetVolume(void)
{
    return (settings->jack != 0) ? settings->headphones : settings->speaker;
}
void SetVolume(int32_t value)
{
    if (settings->jack != 0)
    {
        settings->headphones = value;
    }
    else
    {
        settings->speaker = value;
    }

    int32_t level = value;
    if (level < 0)
    {
        level = 0;
    }
    else if (level > VOLUME_LEVEL_MAX)
    {
        level = VOLUME_LEVEL_MAX;
    }
    else
    {
    }
    int32_t raw = level * RAW_VOLUME_MAX / VOLUME_LEVEL_MAX;
    SetRawVolume(raw);
    SaveSettings();
}

static int32_t runMixer(char *const argv[])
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

void SetRawBrightness(int32_t value)
{
    u32 args[4] = {0};
    args[1] = (value > 0) ? (u32) value : 0U;
    ioctl(disp_fd, DISP_LCD_SET_BRIGHTNESS, args);
}
void SetRawVolume(int32_t value)
{
    char level[16];
    (void) snprintf(level, sizeof(level), "%i", value);
    char amixer[] = "amixer";
    char sset[] = "sset";
    char control[] = "Lineout volume";
    char *const argv[] = {amixer, sset, control, level, NULL};
    (void) runMixer(argv);
}

int32_t GetHDMI(void)
{
    return 0;
}

int32_t GetMute(void)
{
    return 0;
}
