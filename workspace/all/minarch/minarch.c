// minarch: the libretro frontend. Loads a core and a game, runs the video,
// audio and input loop, and shows the in-game menu: save states, options,
// controls, shortcuts, cheats and bezels.

#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stddef.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <libgen.h>
#include <msettings.h>
#include <pthread.h>
#include <sys/stat.h>
#include <zlib.h>

#include "libretro.h"

#include "api.h"
#include "defines.h"
#include "ma_cheats.h"
#include "scaler.h"
#include "utils.h"

static void Cheats_apply(void);
static int32_t getAlias(char *path, char *alias, size_t alias_size);
static void Cheats_loadEnabled(void);

static SDL_Surface *screen;
static volatile sig_atomic_t quit = 0;
#define CORE_RESTART_PATH "/tmp/minarch_core_restart"
static volatile sig_atomic_t show_menu = 0;
static int32_t simple_mode = 0;
static bool thread_video = false;
static bool was_threaded = false;
static int32_t should_run_core = 1;

static pthread_mutex_t core_mx;
static pthread_cond_t core_rq;
static SDL_Surface *backbuffer = NULL;
static void *coreThread(void *arg);
static void runCoreFrame(int32_t force_timer);

enum
{
    SCALE_NATIVE,
    SCALE_ASPECT,
    SCALE_FULLSCREEN,
    SCALE_CROPPED,
    SCALE_COUNT,
};

static int32_t screen_scaling = SCALE_ASPECT;
static int32_t screen_bezel = 0;
static int32_t prevent_tearing = 1;
static int32_t core_sync = 0;
static int32_t show_debug = 0;
static int32_t max_ff_speed = 3;
static bool fast_forward = false;
static int32_t overclock = 1;
static int32_t downsample = 0;

#define MASK_BITS (32)
#define JOYPAD_MASK_WRAP (65536)

#define CONFIG_VALUE_SIZE (256)
#define BITMAP_TEXT_MAX   (127U)

#define FRAME_DIM_MAX   ((uint32_t) INT16_MAX)
#define FRAME_PITCH_MAX ((size_t) UINT16_MAX)

#define DIR_MODE (S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH)

#define MS_PER_SECOND        (1000U)
#define MS_PER_MINUTE        (60000U)
#define MINUTES_PER_HOUR     (60U)
#define MICROSECONDS_PER_MS  (1000U)
#define NANOSECONDS_PER_MICROSECOND (1000)
#define PERCENT              (100U)

#define OPTION_WRAP_WIDTH (240)
#define OPTION_DESC_LINES (2)
#define OPTION_FULL_LINES (7)
#define OPTION_DESC_LEADING (12)

#define BEZEL_DEPTH      (32)
#define ARGB8888_MASKS   0x00FF0000U, 0x0000FF00U, 0x000000FFU, 0xFF000000U
#define BEZEL_WINDOW_MIN (64)

#define RGB565_WHITE       (0xFFFFU)
#define MENU_OVERLAY_ALPHA (0x80)
#define MENU_SLOT_DOT_PITCH (15)

#define FF_ELAPSED_MAX_US (0x80000U)
#define FF_DELAY_MAX_MS   (17U)

#define SCREEN_DT_MAX_US          (100000)
#define SCREEN_FPS_SMOOTHING      (0.02)
#define SCREEN_UNTHROTTLED_RATIO  (1.10)
#define SCREEN_UNTHROTTLED_FRAMES (120)
#define PACE_RESYNC_PERIODS       (2)
#define AUDIO_UNDERRUN_PCT        (25)

static void *callocList(int32_t count, size_t size)
{
    size_t n = 1U;
    if (count > 0)
    {
        n += (size_t) count;
    }
    return safeCalloc(n, size);
}
static const char **callocStrings(int32_t count)
{
    const char **list = callocList(count, sizeof(const char *));
    return list;
}

static int32_t DEVICE_WIDTH = 0;
static int32_t DEVICE_HEIGHT = 0;
static int32_t DEVICE_PITCH = 0;

static GFX_Renderer renderer;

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

#define ASPECT_PRECISION 1000.0

static struct Core
{
    int32_t initialized;
    bool need_fullpath;

    char tag[8];
    char name[128];
    char version[128];
    char extensions[128];

    char config_dir[MAX_PATH];
    char states_dir[MAX_PATH];
    char saves_dir[MAX_PATH];
    char bios_dir[MAX_PATH];
    char cheats_dir[MAX_PATH];

    double fps;
    double sample_rate;
    double aspect_ratio;

    void *handle;
    void (*init)(void);
    void (*deinit)(void);

    void (*get_system_info)(struct retro_system_info *info);
    void (*get_system_av_info)(struct retro_system_av_info *info);
    void (*set_controller_port_device)(uint32_t port, uint32_t device);

    void (*reset)(void);
    void (*run)(void);
    size_t (*serialize_size)(void);
    bool (*serialize)(void *data, size_t size);
    bool (*unserialize)(const void *data, size_t size);
    bool (*load_game)(const struct retro_game_info *game);
    bool (*load_game_special)(uint32_t game_type, const struct retro_game_info *info, size_t num_info);
    void (*unload_game)(void);
    void (*cheat_reset)(void);
    void (*cheat_set)(uint32_t index, bool enabled, const char *code);
    uint32_t (*get_region)(void);
    void *(*get_memory_data)(uint32_t id);
    size_t (*get_memory_size)(uint32_t id);

    retro_audio_buffer_status_callback_t audio_buffer_status;
} core;

#define ZIP_HEADER_SIZE    30U
#define ZIP_CHUNK_SIZE     65536U
static inline uint32_t zipRead16(const uint8_t *buf)
{
    return ((uint32_t) buf[1] << 8U) | (uint32_t) buf[0];
}
static inline uint32_t zipRead32(const uint8_t *buf)
{
    return ((uint32_t) buf[3] << 24U) | ((uint32_t) buf[2] << 16U) | ((uint32_t) buf[1] << 8U) | (uint32_t) buf[0];
}
#define ZIP_MAX_EXTENSIONS 32
typedef int32_t Zip_extract_t(FILE *zip, FILE *dst, size_t size);

static int32_t Zip_copy(FILE *zip, FILE *dst, size_t size_arg)
{
    size_t size = size_arg;
    uint8_t chunk[ZIP_CHUNK_SIZE];
    int32_t result = 0;
    while ((result == 0) && (size != 0U))
    {
        size_t sz = MIN(size, ZIP_CHUNK_SIZE);
        if (sz != fread(chunk, 1, sz, zip))
        {
            result = -1;
        }
        else if (sz != fwrite(chunk, 1, sz, dst))
        {
            result = -1;
        }
        else
        {
            size -= sz;
        }
    }
    return result;
}
static int32_t Zip_inflate(FILE *zip, FILE *dst, size_t size_arg)
{
    z_stream stream = {0};
    uint8_t in[ZIP_CHUNK_SIZE];
    uint8_t out[ZIP_CHUNK_SIZE];
    int32_t ret = -1;

    int32_t result = Z_OK;

    ret = inflateInit2(&stream, -MAX_WBITS);
    if (ret != Z_OK)
    {
        result = ret;
    }
    else
    {
        size_t size = size_arg;
        bool failed = false;
        bool more = true;
        do
        {
            size_t insize = MIN(size, ZIP_CHUNK_SIZE);

            stream.avail_in = fread(in, 1, insize, zip);
            if (ferror(zip) != 0)
            {
                (void) inflateEnd(&stream);
                result = Z_ERRNO;
                failed = true;
            }
            else if (stream.avail_in == 0U)
            {
                more = false;
            }
            else
            {
                stream.next_in = in;

                do
                {
                    stream.avail_out = ZIP_CHUNK_SIZE;
                    stream.next_out = out;

                    ret = inflate(&stream, Z_NO_FLUSH);
                    switch (ret)
                    {
                        case Z_NEED_DICT:
                        case Z_DATA_ERROR:
                        case Z_MEM_ERROR:
                            if (ret == Z_NEED_DICT)
                            {
                                ret = Z_DATA_ERROR;
                            }
                            (void) inflateEnd(&stream);
                            result = ret;
                            failed = true;
                            break;
                        default:
                            break;
                    }

                    if (!failed)
                    {
                        size_t have = ZIP_CHUNK_SIZE - stream.avail_out;
                        if ((fwrite(out, 1, have, dst) != have) || (ferror(dst) != 0))
                        {
                            (void) inflateEnd(&stream);
                            result = Z_ERRNO;
                            failed = true;
                        }
                    }
                } while (!failed && (stream.avail_out == 0U));

                if (!failed)
                {
                    size -= insize;
                }
            }
        } while (!failed && more && (size != 0U) && (ret != Z_STREAM_END));

        if (!failed)
        {
            (void) inflateEnd(&stream);

            if ((size == 0U) || (ret == Z_STREAM_END))
            {
                result = Z_OK;
            }
            else
            {
                result = Z_DATA_ERROR;
            }
        }
    }
    return result;
}

static struct Game
{
    char path[MAX_PATH];
    char name[MAX_PATH];
    char alt_name[MAX_PATH];
    char m3u_path[MAX_PATH];
    char tmp_path[MAX_PATH];
    void *data;
    size_t size;
    bool is_open;
} game;

static bool Zip_extractGame(FILE *zip, char *const *extensions)
{
    bool ok = true;
    bool scanning = true;
    uint8_t header[ZIP_HEADER_SIZE];
    uint32_t next = 0;
    char filename[MAX_PATH];
    char extension[8];
    while (scanning)
    {
        uint32_t compressed_size = 0;
        if ((next != 0U) && (fseek(zip, next, SEEK_CUR) != 0))
        {
            scanning = false;
        }
        else if (ZIP_HEADER_SIZE != fread(header, 1, ZIP_HEADER_SIZE, zip))
        {
            scanning = false;
        }
        else if (((uint16_t) (header[6]) & 0x0008U) != 0U)
        {
            scanning = false;
        }
        else
        {
            uint32_t len = zipRead16(&header[26]);
            if (len >= (uint32_t) MAX_PATH)
            {
                scanning = false;
            }
            else if (len != fread(filename, 1, len, zip))
            {
                scanning = false;
            }
            else
            {
                filename[len] = '\0';
                LOG_info("filename: %s\n", filename);

                compressed_size = zipRead32(&header[18]);
                if (compressed_size > (uint32_t) INT32_MAX)
                {
                    scanning = false;
                }
                else if (fseek(zip, zipRead16(&header[28]), SEEK_CUR) != 0)
                {
                    scanning = false;
                }
                else
                {
                    next = compressed_size;
                }
            }
        }

        bool found = false;
        if (scanning)
        {
            for (int32_t i = 0; extensions[i] != NULL; i++)
            {
                (void) snprintf(extension, sizeof(extension), ".%s", extensions[i]);
                if (suffixMatch(extension, filename) != 0)
                {
                    found = true;
                    break;
                }
            }
        }
        if (found)
        {
            scanning = false;
            char tmp_template[MAX_PATH];
            (void) snprintf(tmp_template, sizeof(tmp_template), "%s", "/tmp/minarch-XXXXXX");
            const char *tmp_dirname = mkdtemp(tmp_template);
            if (tmp_dirname == NULL)
            {
                char err_text[ERROR_TEXT_SIZE];
                LOG_error("Error extracting file: %s\n\t%s\n", filename, errorText(errno, err_text, sizeof(err_text)));
                ok = false;
            }
            else
            {
                (void) snprintf(game.tmp_path, sizeof(game.tmp_path), "%s/%s", tmp_dirname, basename(filename));

                FILE *dst = fopen(game.tmp_path, "w");
                if (dst == NULL)
                {
                    game.tmp_path[0] = '\0';
                    char err_text[ERROR_TEXT_SIZE];
                    LOG_error("Error extracting file: %s\n\t%s\n", filename, errorText(errno, err_text, sizeof(err_text)));
                    ok = false;
                }
                else
                {
                    Zip_extract_t *extract = NULL;
                    switch (zipRead16(&header[8]))
                    {
                        case 0:
                            extract = &Zip_copy;
                            break;
                        case 8:
                            extract = &Zip_inflate;
                            break;
                        default:
                            break;
                    }

                    bool failed = (extract == NULL) || (extract(zip, dst, compressed_size) != 0);
                    if (fclose(dst) != 0)
                    {
                        failed = true;
                    }
                    if (failed)
                    {
                        char err_text[ERROR_TEXT_SIZE];
                        LOG_error("Error extracting file: %s\n\t%s\n", filename, errorText(errno, err_text, sizeof(err_text)));
                        (void) unlink(game.tmp_path);
                        game.tmp_path[0] = '\0';
                        ok = false;
                    }
                }
            }
        }
    }
    return ok;
}
static void Game_open(char *path_arg)
{
    char *path = path_arg;
    bool opened = true;
    LOG_info("Game_open\n");
    (void) memset(&game, 0, sizeof(game));

    (void) snprintf(game.path, sizeof(game.path), "%s", path);
    const char *path_slash = strrchr(path, '/');
    (void) snprintf(game.name, sizeof(game.name), "%s", (path_slash != NULL) ? &path_slash[1] : path);
    (void) snprintf(game.alt_name, sizeof(game.alt_name), "%s", game.name);

    if (suffixMatch(".zip", game.path) != 0)
    {
        LOG_info("is zip file\n");
        bool supports_zip = false;
        int32_t i = 0;
        char *ext;
        char exts[sizeof(core.extensions)];
        char *extensions[ZIP_MAX_EXTENSIONS];
        (void) snprintf(exts, sizeof(exts), "%s", core.extensions);
        char *ext_save = NULL;
        ext = strtok_r(exts, "|", &ext_save);
        while (!supports_zip && (ext != NULL) && (i < (ZIP_MAX_EXTENSIONS - 1)))
        {
            extensions[i] = ext;
            i++;
            if (strcmp("zip", ext) == 0)
            {
                supports_zip = true;
            }
            else
            {
                ext = strtok_r(NULL, "|", &ext_save);
            }
        }
        extensions[i] = NULL;

        if (!supports_zip)
        {
            FILE *zip = fopen(game.path, "r");
            if (zip == NULL)
            {
                char err_text[ERROR_TEXT_SIZE];
                LOG_error("Error opening archive: %s\n\t%s\n", game.path, errorText(errno, err_text, sizeof(err_text)));
                opened = false;
            }
            else
            {
                bool extracted = Zip_extractGame(zip, extensions);
                (void) fclose(zip);
                if (!extracted)
                {
                    opened = false;
                }
            }
        }
    }

    if (opened && !core.need_fullpath)
    {
        path = (game.tmp_path[0] == '\0') ? game.path : game.tmp_path;

        FILE *file = fopen(path, "r");
        if (file == NULL)
        {
            char err_text[ERROR_TEXT_SIZE];
            LOG_error("Error opening game: %s\n\t%s\n", path, errorText(errno, err_text, sizeof(err_text)));
            opened = false;
        }
        else
        {
            int32_t end = -1;
            if (fseek(file, 0, SEEK_END) == 0)
            {
                errno = 0;
                end = ftell(file);
            }
            rewind(file);
            game.size = 0;
            game.data = NULL;
            if (end >= 0)
            {
                game.size = (size_t) end;
                game.data = malloc(game.size);
            }
            if ((game.data == NULL) || (fread(game.data, sizeof(uint8_t), game.size, file) != game.size))
            {
                LOG_error("Couldn't read file: %s\n", path);
                free(game.data);
                game.data = NULL;
                game.size = 0;
                opened = false;
            }

            (void) fclose(file);
        }
    }

    if (opened)
    {
        char *tmp;
        char m3u_path[256];
        char base_path[256];
        char dir_name[256];

        (void) snprintf(m3u_path, sizeof(m3u_path), "%s", game.path);
        tmp = strrchr(m3u_path, '/');
        if (tmp != NULL)
        {
            tmp[1] = '\0';
        }

        (void) snprintf(base_path, sizeof(base_path), "%s", m3u_path);

        tmp = strrchr(m3u_path, '/');
        if (tmp != NULL)
        {
            tmp[0] = '\0';
        }

        tmp = strrchr(m3u_path, '/');
        (void) snprintf(dir_name, sizeof(dir_name), "%s", (tmp != NULL) ? tmp : "");

        size_t m3u_len = strlen(m3u_path);
        (void) snprintf(&m3u_path[m3u_len], sizeof(m3u_path) - m3u_len, "%s.m3u", dir_name);

        if (exists(m3u_path) != 0)
        {
            (void) snprintf(game.m3u_path, sizeof(game.m3u_path), "%s", m3u_path);
            tmp = strrchr(m3u_path, '/');
            (void) snprintf(game.name, sizeof(game.name), "%s", (tmp != NULL) ? &tmp[1] : m3u_path);
        }

        game.is_open = true;
    }
}
static void Game_close(void)
{
    if (game.data != NULL)
    {
        free(game.data);
    }
    if (game.tmp_path[0] != '\0')
    {
        (void) remove(game.tmp_path);
    }
    game.is_open = false;
}

static struct retro_disk_control_ext_callback disk_control_ext;
static void Game_changeDisc(char *path)
{
    if ((exactMatch(game.path, path) == 0) && (exists(path) != 0))
    {
        Game_close();
        Game_open(path);

        struct retro_game_info game_info = {};
        game_info.path = game.path;
        game_info.data = game.data;
        game_info.size = game.size;

        if (!disk_control_ext.replace_image_index(0, &game_info))
        {
            LOG_error("Game_changeDisc: the core didn't take %s\n", path);
        }
        if (putFile(CHANGE_DISC_PATH, path) == 0)
        {
            LOG_warn("Game_changeDisc: couldn't record the disc for MinUI\n");
        }
    }
}

static void SRAM_getPath(char *filename, size_t size)
{
    (void) snprintf(filename, size, "%s/%s.sav", core.saves_dir, game.name);
}
static void SRAM_read(void)
{
    size_t sram_size = core.get_memory_size(RETRO_MEMORY_SAVE_RAM);
    if (sram_size != 0U)
    {
        char filename[MAX_PATH];
        SRAM_getPath(filename, sizeof(filename));
        (void) printf("sav path (read): %s\n", filename);

        FILE *sram_file = fopen(filename, "r");
        if (sram_file != NULL)
        {
            void *sram = core.get_memory_data(RETRO_MEMORY_SAVE_RAM);

            if ((sram == NULL) || (fread(sram, 1, sram_size, sram_file) == 0U))
            {
                LOG_error("Error reading SRAM data\n");
            }

            (void) fclose(sram_file);
        }
    }
}
static void SRAM_write(void)
{
    size_t sram_size = core.get_memory_size(RETRO_MEMORY_SAVE_RAM);
    if (sram_size != 0U)
    {
        char filename[MAX_PATH];
        SRAM_getPath(filename, sizeof(filename));
        (void) printf("sav path (write): %s\n", filename);

        const void *sram = core.get_memory_data(RETRO_MEMORY_SAVE_RAM);
        if ((sram == NULL) || (writeFileAtomic(filename, sram, sram_size) == 0))
        {
            char err_text[ERROR_TEXT_SIZE];
            LOG_error("Error writing SRAM file: %s (%s)\n", filename, errorText(errno, err_text, sizeof(err_text)));
        }

        sync();
    }
}

static void RTC_getPath(char *filename, size_t size)
{
    (void) snprintf(filename, size, "%s/%s.rtc", core.saves_dir, game.name);
}
static void RTC_read(void)
{
    size_t rtc_size = core.get_memory_size(RETRO_MEMORY_RTC);
    if (rtc_size != 0U)
    {
        char filename[MAX_PATH];
        RTC_getPath(filename, sizeof(filename));
        (void) printf("rtc path (read): %s\n", filename);

        FILE *rtc_file = fopen(filename, "r");
        if (rtc_file != NULL)
        {
            void *rtc = core.get_memory_data(RETRO_MEMORY_RTC);

            if ((rtc == NULL) || (fread(rtc, 1, rtc_size, rtc_file) == 0U))
            {
                LOG_error("Error reading RTC data\n");
            }

            (void) fclose(rtc_file);
        }
    }
}
static void RTC_write(void)
{
    size_t rtc_size = core.get_memory_size(RETRO_MEMORY_RTC);
    if (rtc_size != 0U)
    {
        char filename[MAX_PATH];
        RTC_getPath(filename, sizeof(filename));
        (void) printf("rtc path (write) size(%zu): %s\n", rtc_size, filename);

        const void *rtc = core.get_memory_data(RETRO_MEMORY_RTC);
        if ((rtc == NULL) || (writeFileAtomic(filename, rtc, rtc_size) == 0))
        {
            char err_text[ERROR_TEXT_SIZE];
            LOG_error("Error writing RTC file: %s (%s)\n", filename, errorText(errno, err_text, sizeof(err_text)));
        }

        sync();
    }
}

static int32_t state_slot = 0;
static void State_getPath(char *filename, size_t size)
{
    (void) snprintf(filename, size, "%s/%s.st%i", core.states_dir, game.name, state_slot);
}
static void State_read(void)
{
    size_t state_size = core.serialize_size();
    if (state_size != 0U)
    {
        bool was_ff = fast_forward;
        fast_forward = false;

        FILE *state_file = NULL;
        void *state = calloc(1, state_size);
        if (state == NULL)
        {
            LOG_error("Couldn't allocate memory for state\n");
        }
        else
        {
            char filename[MAX_PATH];
            State_getPath(filename, sizeof(filename));

            state_file = fopen(filename, "r");
            if (state_file == NULL)
            {
                if (state_slot != 8)
                {
                    char err_text[ERROR_TEXT_SIZE];
                    LOG_error("Error opening state file: %s (%s)\n", filename, errorText(errno, err_text, sizeof(err_text)));
                }
            }
            else if (state_size < fread(state, 1, state_size, state_file))
            {
                char err_text[ERROR_TEXT_SIZE];
                LOG_error("Error reading state data from file: %s (%s)\n", filename, errorText(errno, err_text, sizeof(err_text)));
            }
            else if (!core.unserialize(state, state_size))
            {
                char err_text[ERROR_TEXT_SIZE];
                LOG_error("Error restoring save state: %s (%s)\n", filename, errorText(errno, err_text, sizeof(err_text)));
            }
            else
            {
            }
        }

        if (state != NULL)
        {
            free(state);
        }
        if (state_file != NULL)
        {
            (void) fclose(state_file);
        }

        fast_forward = was_ff;
    }
}
static void State_write(void)
{
    size_t state_size = core.serialize_size();
    if (state_size != 0U)
    {
        bool was_ff = fast_forward;
        fast_forward = false;

        void *state = calloc(1, state_size);
        if (state == NULL)
        {
            LOG_error("Couldn't allocate memory for state\n");
        }
        else
        {
            char filename[MAX_PATH];
            State_getPath(filename, sizeof(filename));

            if (!core.serialize(state, state_size))
            {
                char err_text[ERROR_TEXT_SIZE];
                LOG_error("Error creating save state: %s (%s)\n", filename, errorText(errno, err_text, sizeof(err_text)));
            }
            else if (writeFileAtomic(filename, state, state_size) == 0)
            {
                char err_text[ERROR_TEXT_SIZE];
                LOG_error("Error writing state file: %s (%s)\n", filename, errorText(errno, err_text, sizeof(err_text)));
            }
            else
            {
            }
        }

        if (state != NULL)
        {
            free(state);
        }

        sync();

        fast_forward = was_ff;
    }
}
static void State_autosave(void)
{
    int32_t last_state_slot = state_slot;
    state_slot = AUTO_RESUME_SLOT;
    State_write();
    state_slot = last_state_slot;
}
static void State_resume(void)
{
    if (exists(CORE_RESTART_PATH) != 0)
    {
        (void) unlink(CORE_RESTART_PATH);
        (void) unlink(RESUME_SLOT_PATH);
    }
    else if (exists(RESUME_SLOT_PATH) != 0)
    {
        int32_t last_state_slot = state_slot;
        state_slot = getInt(RESUME_SLOT_PATH);
        (void) unlink(RESUME_SLOT_PATH);
        State_read();
        state_slot = last_state_slot;
    }
    else
    {
    }
}

typedef struct Option
{
    const char *key;
    const char *name;
    const char *desc;
    const char *full;
    char *var;
    int32_t default_value;
    int32_t value;
    int32_t count;
    int32_t lock;
    const char **values;
    const char **labels;
} Option;
typedef struct
{
    int32_t count;
    int32_t changed;
    Option *options;

    int32_t enabled_count;
    Option **enabled_options;
} OptionList;

static const char *onoff_labels[] = {"Off", "On", NULL};
static const char *scaling_labels[] = {"Native", "Aspect", "Fullscreen", "Cropped", NULL};
static const char *tearing_labels[] = {"Off", "Lenient", "Strict", NULL};
static const char *sync_labels[] = {"Native", "Screen", NULL};
#define BEZEL_MAX 32
static const char *bezel_labels[BEZEL_MAX + 2] = {"Off", NULL};
#define CORE_CHOICES_MAX 8
static const char *core_labels[CORE_CHOICES_MAX + 1] = {"Default", NULL};
static char *core_paks[CORE_CHOICES_MAX];
static int32_t core_choice = 0;
static int32_t core_running = 0;
static int32_t core_restart = 0;
static const char *max_ff_labels[] = {
    "None", "2x", "3x", "4x", "5x", "6x", "7x", "8x", NULL,
};

enum
{
    FE_OPT_CORE,
    FE_OPT_SCALING,
    FE_OPT_BEZEL,
    FE_OPT_TEARING,
    FE_OPT_SYNC,
    FE_OPT_OVERCLOCK,
    FE_OPT_THREAD,
    FE_OPT_DEBUG,
    FE_OPT_MAXFF,
    FE_OPT_COUNT,
};

enum
{
    SHORTCUT_SAVE_STATE,
    SHORTCUT_LOAD_STATE,
    SHORTCUT_RESET_GAME,
    SHORTCUT_SAVE_QUIT,
    SHORTCUT_CYCLE_SCALE,
    SHORTCUT_TOGGLE_FF,
    SHORTCUT_HOLD_FF,
    SHORTCUT_COUNT,
};

#define LOCAL_BUTTON_COUNT 16
#define RETRO_BUTTON_COUNT                                                                                             \
    16

typedef struct ButtonMapping
{
    const char *name;
    int32_t retro;
    int32_t local;
    int32_t mod;
    int32_t default_;
    int32_t ignore;
} ButtonMapping;

static uint32_t Mapping_mask(int32_t bit)
{
    uint32_t mask = 0U;
    if ((bit >= 0) && (bit < MASK_BITS))
    {
        mask = (uint32_t) 1U << (uint32_t) bit;
    }
    return mask;
}
static uint32_t Mapping_button(int32_t local)
{
    return Mapping_mask(local);
}

static ButtonMapping default_button_mapping[] = {
                                                 {"Up", RETRO_DEVICE_ID_JOYPAD_UP, BTN_ID_DPAD_UP, 0, 0, 0},
                                                 {"Down", RETRO_DEVICE_ID_JOYPAD_DOWN, BTN_ID_DPAD_DOWN, 0, 0, 0},
                                                 {"Left", RETRO_DEVICE_ID_JOYPAD_LEFT, BTN_ID_DPAD_LEFT, 0, 0, 0},
                                                 {"Right", RETRO_DEVICE_ID_JOYPAD_RIGHT, BTN_ID_DPAD_RIGHT, 0, 0, 0},
                                                 {"A Button", RETRO_DEVICE_ID_JOYPAD_A, BTN_ID_A, 0, 0, 0},
                                                 {"B Button", RETRO_DEVICE_ID_JOYPAD_B, BTN_ID_B, 0, 0, 0},
                                                 {"X Button", RETRO_DEVICE_ID_JOYPAD_X, BTN_ID_X, 0, 0, 0},
                                                 {"Y Button", RETRO_DEVICE_ID_JOYPAD_Y, BTN_ID_Y, 0, 0, 0},
                                                 {"Start", RETRO_DEVICE_ID_JOYPAD_START, BTN_ID_START, 0, 0, 0},
                                                 {"Select", RETRO_DEVICE_ID_JOYPAD_SELECT, BTN_ID_SELECT, 0, 0, 0},
                                                 {"L1 Button", RETRO_DEVICE_ID_JOYPAD_L, BTN_ID_L1, 0, 0, 0},
                                                 {"R1 Button", RETRO_DEVICE_ID_JOYPAD_R, BTN_ID_R1, 0, 0, 0},
                                                 {"L2 Button", RETRO_DEVICE_ID_JOYPAD_L2, BTN_ID_L2, 0, 0, 0},
                                                 {"R2 Button", RETRO_DEVICE_ID_JOYPAD_R2, BTN_ID_R2, 0, 0, 0},
                                                 {"L3 Button", RETRO_DEVICE_ID_JOYPAD_L3, BTN_ID_L3, 0, 0, 0},
                                                 {"R3 Button", RETRO_DEVICE_ID_JOYPAD_R3, BTN_ID_R3, 0, 0, 0},
                                                 {0}};
static ButtonMapping core_button_mapping[RETRO_BUTTON_COUNT + 1] = {0};

static const char *button_labels[] = {
    "NONE",
    "UP",        "DOWN",       "LEFT",    "RIGHT",   "A",       "B",      "X",          "Y",           "START",
    "SELECT",    "L1",         "R1",      "L2",      "R2",      "L3",     "R3",         "MENU+UP",     "MENU+DOWN",
    "MENU+LEFT", "MENU+RIGHT", "MENU+A",  "MENU+B",  "MENU+X",  "MENU+Y", "MENU+START", "MENU+SELECT", "MENU+L1",
    "MENU+R1",   "MENU+L2",    "MENU+R2", "MENU+L3", "MENU+R3", NULL,
};
static const char *overclock_labels[] = {
    "Off", "Auto", "Enhanced", "Unleashed", NULL,
};

enum
{
    CONFIG_NONE,
    CONFIG_CONSOLE,
    CONFIG_GAME,
};

static inline const char *getScreenScalingDesc(void)
{
    const char *desc;
    if (GFX_supportsOverscan() != 0)
    {
        desc = "Native uses integer scaling. Aspect uses the\ncore's aspect ratio. Fullscreen has "
               "non-square\npixels. Cropped is integer scaled then cropped.";
    }
    else
    {
        desc = "Native uses integer scaling.\nAspect uses the core's aspect ratio.\nFullscreen has non-square "
               "pixels.";
    }
    return desc;
}
static inline int32_t getScreenScalingCount(void)
{
    return (GFX_supportsOverscan() != 0) ? 4 : 3;
}

static struct Config
{
    char *system_cfg;
    char *default_cfg;
    char *user_cfg;
    const char *device_tag;
    OptionList frontend;
    OptionList core;
    ButtonMapping *controls;
    ButtonMapping *shortcuts;
    int32_t loaded;
    bool initialized;
} config = {
    .frontend =
        {
            .count = FE_OPT_COUNT,
            .options =
                (Option[]) {
                    [FE_OPT_CORE] =
                        {
                            .key = "minarch_core_choice",
                            .name = "Emulator",
                            .desc = "The emulator for this game.\nA change takes effect the next\ntime the game "
                                    "starts.",
                            .default_value = 0,
                            .value = 0,
                            .count = 1,
                            .values = core_labels,
                            .labels = core_labels,
                        },
                    [FE_OPT_SCALING] =
                        {
                            .key = "minarch_screen_scaling",
                            .name = "Screen Scaling",
                            .desc = NULL,
                            .default_value = 1,
                            .value = 1,
                            .count = 3,
                            .values = scaling_labels,
                            .labels = scaling_labels,
                        },
                    [FE_OPT_BEZEL] =
                        {
                            .key = "minarch_screen_bezel",
                            .name = "Screen Bezel",
                            .desc = "A frame around the game, from\nEmus/Bezels. While one is on,\nScreen "
                                    "Scaling has no effect.",
                            .default_value = 0,
                            .value = 0,
                            .count = 1,
                            .values = bezel_labels,
                            .labels = bezel_labels,
                        },
                    [FE_OPT_TEARING] =
                        {
                            .key = "minarch_prevent_tearing",
                            .name = "Prevent Tearing",
                            .desc = "Wait for vsync before drawing the next frame.\nLenient only waits when within "
                                    "frame budget.\nStrict always waits. Screen sync only.",
                            .default_value = VSYNC_LENIENT,
                            .value = VSYNC_LENIENT,
                            .count = 3,
                            .values = tearing_labels,
                            .labels = tearing_labels,
                        },
                    [FE_OPT_SYNC] =
                        {
                            .key = "minarch_core_sync",
                            .name = "Core Sync",
                            .desc = "What sets the game's speed.\nNative runs at the emulator's own rate.\nScreen "
                                    "follows the display's refresh.",
                            .default_value = 0,
                            .value = 0,
                            .count = 2,
                            .values = sync_labels,
                            .labels = sync_labels,
                        },
                    [FE_OPT_OVERCLOCK] =
                        {
                            .key = "minarch_cpu_speed",
                            .name = "Overclock",
                            .desc = "Off: 1200 MHz. Auto: up to 1440 MHz.\nEnhanced: 1440 MHz.\nUnleashed: 1536 MHz, uses "
                                    "most battery.",
                            .default_value = 1,
                            .value = 1,
                            .count = 4,
                            .values = overclock_labels,
                            .labels = overclock_labels,
                        },
                    [FE_OPT_THREAD] =
                        {
                            .key = "minarch_thread_video",
                            .name = "Prioritize Audio",
                            .desc = "Can eliminate crackle but\nmay cause dropped frames.\nOnly turn on if necessary.",
                            .default_value = 0,
                            .value = 0,
                            .count = 2,
                            .values = onoff_labels,
                            .labels = onoff_labels,
                        },
                    [FE_OPT_DEBUG] =
                        {
                            .key = "minarch_debug_hud",
                            .name = "Debug HUD",
                            .desc = "Show frames per second, CPU load,\nresolution, and scaler information.",
                            .default_value = 0,
                            .value = 0,
                            .count = 2,
                            .values = onoff_labels,
                            .labels = onoff_labels,
                        },
                    [FE_OPT_MAXFF] =
                        {
                            .key = "minarch_max_ff_speed",
                            .name = "Max FF Speed",
                            .desc = "Fast forward will not exceed the\nselected speed (but may be less\ndepending on "
                                    "game and emulator).",
                            .default_value = 3,
                            .value = 3,
                            .count = 8,
                            .values = max_ff_labels,
                            .labels = max_ff_labels,
                        },
                    [FE_OPT_COUNT] = {0}},
            .changed = 0,
            .enabled_count = 0,
            .enabled_options = NULL,
        },
    .core =
        {
            .count = 0,
            .options =
                (Option[]) {
                    {0},
                },
            .changed = 0,
            .enabled_count = 0,
            .enabled_options = NULL,
        },
    .controls = default_button_mapping,
    .shortcuts = (ButtonMapping[]) {[SHORTCUT_SAVE_STATE] = {"Save State", -1, BTN_ID_NONE, 0, 0, 0},
                                    [SHORTCUT_LOAD_STATE] = {"Load State", -1, BTN_ID_NONE, 0, 0, 0},
                                    [SHORTCUT_RESET_GAME] = {"Reset Game", -1, BTN_ID_NONE, 0, 0, 0},
                                    [SHORTCUT_SAVE_QUIT] = {"Save & Quit", -1, BTN_ID_NONE, 0, 0, 0},
                                    [SHORTCUT_CYCLE_SCALE] = {"Cycle Scaling", -1, BTN_ID_NONE, 0, 0, 0},
                                    [SHORTCUT_TOGGLE_FF] = {"Toggle FF", -1, BTN_ID_NONE, 0, 0, 0},
                                    [SHORTCUT_HOLD_FF] = {"Hold FF", -1, BTN_ID_NONE, 0, 0, 0},
                                    {0}},
    .system_cfg = NULL,
    .default_cfg = NULL,
    .user_cfg = NULL,
    .device_tag = NULL,
    .loaded = 0,
    .initialized = false,
};
static int32_t Config_getValue(char *cfg, const char *key, char *out_value, int32_t *lock)
{
    char *tmp = strstr(cfg, key);
    bool matched = false;
    while (!matched && (tmp != NULL))
    {
        if ((lock != NULL) && (tmp > cfg) && (tmp[-1] == '-'))
        {
            *lock = 1;
        }
        tmp = &tmp[strlen(key)];
        if (strncmp(tmp, " = ", 3) == 0)
        {
            matched = true;
        }
        else
        {
            tmp = strstr(tmp, key);
        }
    }
    int32_t found = 0;
    if (tmp != NULL)
    {
        tmp = &tmp[3];

        (void) strncpy(out_value, tmp, CONFIG_VALUE_SIZE);
        out_value[CONFIG_VALUE_SIZE - 1] = '\0';
        tmp = strchr(out_value, '\n');
        if (tmp == NULL)
        {
            tmp = strchr(out_value, '\r');
        }
        if (tmp != NULL)
        {
            *tmp = '\0';
        }

        found = 1;
    }
    return found;
}

static void setOverclock(int32_t i)
{
    overclock = i;
    switch (i)
    {
        case 0:
            PWR_setCPUSpeed(CPU_SPEED_OFF);
            break;
        case 1:
            PWR_setCPUSpeed(CPU_SPEED_AUTO);
            break;
        case 2:
            PWR_setCPUSpeed(CPU_SPEED_ENHANCED);
            break;
        case 3:
            PWR_setCPUSpeed(CPU_SPEED_UNLEASHED);
            break;
        default:
            break;
    }
}
static bool toggle_thread = false;
static void Config_syncFrontend(const char *key, int32_t value_arg)
{
    int32_t value = value_arg;
    int32_t i = -1;
    if (exactMatch(key, config.frontend.options[FE_OPT_CORE].key) != 0)
    {
        value = core_choice;
        i = FE_OPT_CORE;
    }
    else if (exactMatch(key, config.frontend.options[FE_OPT_SCALING].key) != 0)
    {
        screen_scaling = value;
        renderer.dst_p = 0;
        i = FE_OPT_SCALING;
    }
    else if (exactMatch(key, config.frontend.options[FE_OPT_BEZEL].key) != 0)
    {
        screen_bezel = value;
        renderer.dst_p = 0;
        i = FE_OPT_BEZEL;
    }
    else if (exactMatch(key, config.frontend.options[FE_OPT_TEARING].key) != 0)
    {
        prevent_tearing = value;
        i = FE_OPT_TEARING;
    }
    else if (exactMatch(key, config.frontend.options[FE_OPT_SYNC].key) != 0)
    {
        core_sync = value;
        i = FE_OPT_SYNC;
    }
    else if (exactMatch(key, config.frontend.options[FE_OPT_THREAD].key) != 0)
    {
        int32_t old_value = (thread_video || was_threaded) ? 1 : 0;
        toggle_thread = (old_value != value);
        i = FE_OPT_THREAD;
    }
    else if (exactMatch(key, config.frontend.options[FE_OPT_OVERCLOCK].key) != 0)
    {
        overclock = value;
        i = FE_OPT_OVERCLOCK;
    }
    else if (exactMatch(key, config.frontend.options[FE_OPT_DEBUG].key) != 0)
    {
        show_debug = value;
        i = FE_OPT_DEBUG;
    }
    else if (exactMatch(key, config.frontend.options[FE_OPT_MAXFF].key) != 0)
    {
        max_ff_speed = value;
        i = FE_OPT_MAXFF;
    }
    else
    {
    }
    if (i != -1)
    {
        Option *option = &config.frontend.options[i];
        option->value = value;
    }
}
static void OptionList_setOptionValue(OptionList *list, const char *key, const char *value);
enum
{
    CONFIG_WRITE_ALL,
    CONFIG_WRITE_GAME,
};
static void Config_getPath(char *filename, size_t size, int32_t override)
{
    char device_tag[64] = {0};
    if (config.device_tag != NULL)
    {
        (void) snprintf(device_tag, sizeof(device_tag), "-%s", config.device_tag);
    }
    if (override != 0)
    {
        (void) snprintf(filename, size, "%s/%s%s.cfg", core.config_dir, game.name, device_tag);
    }
    else
    {
        (void) snprintf(filename, size, "%s/minarch%s.cfg", core.config_dir, device_tag);
    }
    LOG_info("Config_getPath %s\n", filename);
}
static void Config_init(void)
{
    static ButtonMapping button_label_mapping[] = {
                                                   {"NONE", -1, BTN_ID_NONE, 0, 0, 0},
                                                   {"UP", RETRO_DEVICE_ID_JOYPAD_UP, BTN_ID_DPAD_UP, 0, 0, 0},
                                                   {"DOWN", RETRO_DEVICE_ID_JOYPAD_DOWN, BTN_ID_DPAD_DOWN, 0, 0, 0},
                                                   {"LEFT", RETRO_DEVICE_ID_JOYPAD_LEFT, BTN_ID_DPAD_LEFT, 0, 0, 0},
                                                   {"RIGHT", RETRO_DEVICE_ID_JOYPAD_RIGHT, BTN_ID_DPAD_RIGHT, 0, 0, 0},
                                                   {"A", RETRO_DEVICE_ID_JOYPAD_A, BTN_ID_A, 0, 0, 0},
                                                   {"B", RETRO_DEVICE_ID_JOYPAD_B, BTN_ID_B, 0, 0, 0},
                                                   {"X", RETRO_DEVICE_ID_JOYPAD_X, BTN_ID_X, 0, 0, 0},
                                                   {"Y", RETRO_DEVICE_ID_JOYPAD_Y, BTN_ID_Y, 0, 0, 0},
                                                   {"START", RETRO_DEVICE_ID_JOYPAD_START, BTN_ID_START, 0, 0, 0},
                                                   {"SELECT", RETRO_DEVICE_ID_JOYPAD_SELECT, BTN_ID_SELECT, 0, 0, 0},
                                                   {"L1", RETRO_DEVICE_ID_JOYPAD_L, BTN_ID_L1, 0, 0, 0},
                                                   {"R1", RETRO_DEVICE_ID_JOYPAD_R, BTN_ID_R1, 0, 0, 0},
                                                   {"L2", RETRO_DEVICE_ID_JOYPAD_L2, BTN_ID_L2, 0, 0, 0},
                                                   {"R2", RETRO_DEVICE_ID_JOYPAD_R2, BTN_ID_R2, 0, 0, 0},
                                                   {"L3", RETRO_DEVICE_ID_JOYPAD_L3, BTN_ID_L3, 0, 0, 0},
                                                   {"R3", RETRO_DEVICE_ID_JOYPAD_R3, BTN_ID_R3, 0, 0, 0},
                                                   {0}};
    if ((config.default_cfg != NULL) && !config.initialized)
    {
        LOG_info("Config_init\n");
        char *tmp = config.default_cfg;
        char *tmp2;
        char *key;

        char button_name[128];
        char button_id[128];
        int32_t i = 0;
        tmp = strstr(tmp, "bind ");
        while (tmp != NULL)
        {
            tmp = &tmp[5];
            key = tmp;
            tmp = strstr(tmp, " = ");
            if (tmp != NULL)
            {
                ptrdiff_t key_len = tmp - key;
                size_t len = (size_t) key_len;
                if (len > (sizeof(button_name) - 1U))
                {
                    len = sizeof(button_name) - 1U;
                }
                (void) memcpy(button_name, key, len);
                button_name[len] = '\0';

                tmp = &tmp[3];
                (void) snprintf(button_id, sizeof(button_id), "%s", tmp);
                tmp2 = strchr(button_id, '\n');
                if (tmp2 == NULL)
                {
                    tmp2 = strchr(button_id, '\r');
                }
                if (tmp2 != NULL)
                {
                    *tmp2 = '\0';
                }

                int32_t retro_id = -1;
                int32_t local_id = -1;

                tmp2 = strrchr(button_id, ':');
                if (tmp2 != NULL)
                {
                    for (int32_t j = 0; button_label_mapping[j].name != NULL; j++)
                    {
                        const ButtonMapping *button = &button_label_mapping[j];
                        if (strcmp(&tmp2[1], button->name) == 0)
                        {
                            retro_id = button->retro;
                            break;
                        }
                    }
                    *tmp2 = '\0';
                }
                for (int32_t j = 0; button_label_mapping[j].name != NULL; j++)
                {
                    const ButtonMapping *button = &button_label_mapping[j];
                    if (strcmp(button_id, button->name) == 0)
                    {
                        local_id = button->local;
                        if (retro_id == -1)
                        {
                            retro_id = button->retro;
                        }
                        break;
                    }
                }

                tmp = &tmp[strlen(button_id)];

                LOG_info("\tbind %s (%s) %i:%i\n", button_name, button_id, local_id, retro_id);

                if (i < RETRO_BUTTON_COUNT)
                {
                    size_t tmp2_size = strlen(button_name) + 1U;
                    tmp2 = safeCalloc(tmp2_size, sizeof(char));
                    (void) snprintf(tmp2, tmp2_size, "%s", button_name);
                    ButtonMapping *button = &core_button_mapping[i];
                    i++;
                    button->name = tmp2;
                    button->retro = retro_id;
                    button->local = local_id;
                }
                else
                {
                    LOG_warn("Config: no room for bind %s, ignored\n", button_name);
                }

                tmp = strstr(tmp, "bind ");
            }
        }

        config.initialized = true;
    }
}
static void Config_quit(void)
{
    if (config.initialized)
    {
        for (int32_t i = 0; core_button_mapping[i].name != NULL; i++)
        {
            free((void *) core_button_mapping[i].name);
        }
    }
}
static void Config_readOptionsString(char *cfg)
{
    if (cfg != NULL)
    {
        LOG_info("Config_readOptions\n");
        char value[256];
        for (int32_t i = 0; config.frontend.options[i].key != NULL; i++)
        {
            Option *option = &config.frontend.options[i];
            if (Config_getValue(cfg, option->key, value, &option->lock) == 0)
            {
                continue;
            }
            OptionList_setOptionValue(&config.frontend, option->key, value);
            Config_syncFrontend(option->key, option->value);
        }

        for (int32_t i = 0; config.core.options[i].key != NULL; i++)
        {
            Option *option = &config.core.options[i];
            if (Config_getValue(cfg, option->key, value, &option->lock) == 0)
            {
                continue;
            }
            OptionList_setOptionValue(&config.core, option->key, value);
        }
    }
}
static void Config_readControlsString(char *cfg)
{
    if (cfg != NULL)
    {
        LOG_info("Config_readControlsString\n");

        char key[256];
        char value[256];
        char *tmp;
        for (int32_t i = 0; config.controls[i].name != NULL; i++)
        {
            ButtonMapping *mapping = &config.controls[i];
            (void) snprintf(key, sizeof(key), "bind %s", mapping->name);
            (void) snprintf(value, sizeof(value), "NONE");

            if (Config_getValue(cfg, key, value, NULL) == 0)
            {
                continue;
            }
            tmp = strrchr(value, ':');
            if (tmp != NULL)
            {
                *tmp = '\0';
            }

            int32_t id = -1;
            for (int32_t j = 0; button_labels[j] != NULL; j++)
            {
                if (strcmp(button_labels[j], value) == 0)
                {
                    id = j - 1;
                    break;
                }
            }

            int32_t mod = 0;
            if (id >= LOCAL_BUTTON_COUNT)
            {
                id -= LOCAL_BUTTON_COUNT;
                mod = 1;
            }

            mapping->local = id;
            mapping->mod = mod;
        }

        for (int32_t i = 0; config.shortcuts[i].name != NULL; i++)
        {
            ButtonMapping *mapping = &config.shortcuts[i];
            (void) snprintf(key, sizeof(key), "bind %s", mapping->name);
            (void) snprintf(value, sizeof(value), "NONE");

            if (Config_getValue(cfg, key, value, NULL) == 0)
            {
                continue;
            }

            int32_t id = -1;
            for (int32_t j = 0; button_labels[j] != NULL; j++)
            {
                if (strcmp(button_labels[j], value) == 0)
                {
                    id = j - 1;
                    break;
                }
            }

            int32_t mod = 0;
            if (id >= LOCAL_BUTTON_COUNT)
            {
                id -= LOCAL_BUTTON_COUNT;
                mod = 1;
            }

            mapping->local = id;
            mapping->mod = mod;
        }
    }
}

static SDL_Rect bezel_window;

static void Bezel_sort(const char **labels, int32_t count)
{
    for (int32_t i = 1; i < count; i++)
    {
        const char *label = labels[i];
        int32_t j = i;
        while ((j > 0) && (strcasecmp(labels[j - 1], label) > 0))
        {
            labels[j] = labels[j - 1];
            j--;
        }
        labels[j] = label;
    }
}

static void CoreChoice_scan(void)
{
    Option *option = &config.frontend.options[FE_OPT_CORE];
    const char *env = getenv("MINARCH_CORES");
    char *copy = (env != NULL) ? safeStrdup(env) : NULL;
    env = getenv("MINARCH_CORE_NOW");
    char *now = (env != NULL) ? safeStrdup(env) : NULL;
    int32_t count = 0;
    if ((copy != NULL) && (getenv("MINARCH_CORE_FILE") != NULL))
    {
        char *save = NULL;
        char *item = strtok_r(copy, ";", &save);
        while ((item != NULL) && (count < CORE_CHOICES_MAX))
        {
            char *eq = strchr(item, '=');
            if ((eq != NULL) && (eq != item) && (eq[1] != '\0'))
            {
                *eq = '\0';
                core_paks[count] = safeStrdup(item);
                core_labels[count] = safeStrdup(&eq[1]);
                if ((now != NULL) && (exactMatch(core_paks[count], now) != 0))
                {
                    core_choice = count;
                }
                count += 1;
            }
            item = strtok_r(NULL, ";", &save);
        }
    }
    free(copy);
    free(now);
    if (count < 2)
    {
        core_labels[0] = "Default";
        core_labels[1] = NULL;
        option->count = 1;
        option->lock = 1;
        core_choice = 0;
    }
    else
    {
        core_labels[count] = NULL;
        option->count = count;
    }
    core_running = core_choice;
    option->value = core_choice;
}

static void CoreChoice_set(int32_t i)
{
    const char *path = getenv("MINARCH_CORE_FILE");
    if ((path != NULL) && (i >= 0) && (i < config.frontend.options[FE_OPT_CORE].count) && (core_paks[i] != NULL))
    {
        core_choice = i;
        if (i == 0)
        {
            if ((unlink(path) != 0) && (errno != ENOENT))
            {
                LOG_error("emulator choice: can't delete %s\n", path);
            }
        }
        else
        {
            char text[64];
            (void) snprintf(text, sizeof(text), "%s\n", core_paks[i]);
            if (putFile(path, text) == 0)
            {
                LOG_error("emulator choice: saving %s failed\n", path);
            }
        }
        LOG_info("emulator for this game: %s\n", core_paks[i]);
    }
}

static void Bezel_scan(void)
{
    Option *option = &config.frontend.options[FE_OPT_BEZEL];
    int32_t count = 0;
    char dir_path[MAX_PATH];
    (void) snprintf(dir_path, sizeof(dir_path), SDCARD_PATH "/Emus/Bezels/%s", core.tag);
    DIR *dir = (exactMatch(core.tag, "PORTS") != 0) ? NULL : opendir(dir_path);
    if (dir != NULL)
    {
        const struct dirent *entry = readdir(dir);
        while ((entry != NULL) && (count < BEZEL_MAX))
        {
            const char *name = entry->d_name;
            size_t len = strlen(name);
            if ((name[0] != '.') && (len > 4U) && (strcasecmp(&name[len - 4U], ".png") == 0))
            {
                char *label = safeMalloc(len - 3U);
                (void) memcpy(label, name, len - 4U);
                label[len - 4U] = '\0';
                bezel_labels[1 + count] = label;
                count += 1;
            }
            entry = readdir(dir);
        }
        (void) closedir(dir);
        Bezel_sort(&bezel_labels[1], count);
    }
    bezel_labels[1 + count] = NULL;
    option->count = 1 + count;
    if (count == 0)
    {
        option->lock = 1;
    }
    LOG_info("bezels for %s: %i\n", core.tag, count);
}

static SDL_Surface *Bezel_load(const char *path, SDL_Rect *window)
{
    SDL_Surface *result = NULL;
    SDL_Surface *image = IMG_Load(path);
    if (!image)
    {
        LOG_error("bezel %s: can't load (%s)\n", path, IMG_GetError());
    }
    else if ((image->w != FIXED_WIDTH) || (image->h != FIXED_HEIGHT))
    {
        LOG_error("bezel %s: %ix%i, not %ix%i\n", path, image->w, image->h, FIXED_WIDTH, FIXED_HEIGHT);
        SDL_FreeSurface(image);
    }
    else if (!image->format->Amask && !(image->flags & SDL_SRCCOLORKEY))
    {
        LOG_error("bezel %s: no see-through pixels\n", path);
        SDL_FreeSurface(image);
    }
    else
    {
        SDL_Surface *rgba = SDL_CreateRGBSurface(SDL_SWSURFACE, FIXED_WIDTH, FIXED_HEIGHT, BEZEL_DEPTH, ARGB8888_MASKS);
        if (!rgba)
        {
            SDL_FreeSurface(image);
        }
        else
        {
            (void) SDL_FillRect(rgba, NULL, 0);
            SDL_SetAlpha(image, 0, SDL_ALPHA_OPAQUE);
            (void) SDL_BlitSurface(image, NULL, rgba, NULL);
            SDL_FreeSurface(image);

            const uint32_t *px = rgba->pixels;
            int32_t pp = rgba->pitch / 4;
            int32_t x0 = FIXED_WIDTH;
            int32_t y0 = FIXED_HEIGHT;
            int32_t x1 = -1;
            int32_t y1 = -1;
            for (int32_t y = 0; y < FIXED_HEIGHT; y++)
            {
                for (int32_t x = 0; x < FIXED_WIDTH; x++)
                {
                    if ((px[(y * pp) + x] & 0xFF000000U) == 0U)
                    {
                        x0 = MIN(x0, x);
                        y0 = MIN(y0, y);
                        x1 = MAX(x1, x);
                        y1 = MAX(y1, y);
                    }
                }
            }
            bool ok = ((x1 - x0 + 1) >= BEZEL_WINDOW_MIN) && ((y1 - y0 + 1) >= BEZEL_WINDOW_MIN);
            for (int32_t y = y0; ok && (y <= y1); y++)
            {
                for (int32_t x = x0; x <= x1; x++)
                {
                    if ((px[(y * pp) + x] & 0xFF000000U) != 0U)
                    {
                        ok = false;
                        break;
                    }
                }
            }
            if (!ok)
            {
                LOG_error("bezel %s: the see-through area isn't a rectangle of 64x64 or more\n", path);
                SDL_FreeSurface(rgba);
            }
            else
            {
                window->x = x0;
                window->y = y0;
                window->w = x1 - x0 + 1;
                window->h = y1 - y0 + 1;
                LOG_info("bezel %s: window %i,%i %ix%i\n", path, window->x, window->y, window->w, window->h);
                SDL_SetAlpha(rgba, SDL_SRCALPHA, SDL_ALPHA_OPAQUE);
                result = rgba;
            }
        }
    }
    return result;
}

static int32_t Bezel_update(void)
{
    int32_t on = 0;
    if ((screen_bezel <= 0) || (bezel_labels[screen_bezel] == NULL))
    {
        PLAT_setBezel(NULL, NULL);
    }
    else
    {
        static SDL_Surface *bezel_image = NULL;
        static int32_t bezel_loaded = 0;
        if (bezel_loaded != screen_bezel)
        {
            if (bezel_image != NULL)
            {
                SDL_FreeSurface(bezel_image);
            }
            char path[MAX_PATH];
            (void) snprintf(path, sizeof(path), SDCARD_PATH "/Emus/Bezels/%s/%s.png", core.tag, bezel_labels[screen_bezel]);
            bezel_image = Bezel_load(path, &bezel_window);
            bezel_loaded = screen_bezel;
        }
        if (!bezel_image)
        {
            PLAT_setBezel(NULL, NULL);
        }
        else
        {
            PLAT_setBezel(bezel_image, &bezel_window);
            on = 1;
        }
    }
    return on;
}

static const char *copyEnv(const char *name, char *out, size_t size)
{
    const char *value = getenv(name);
    const char *copy = NULL;
    if (value != NULL)
    {
        (void) snprintf(out, size, "%s", value);
        copy = out;
    }
    return copy;
}

static void Config_load(void)
{
    LOG_info("Config_load\n");

    static char device_tag_copy[MAX_PATH];
    config.device_tag = copyEnv("DEVICE", device_tag_copy, sizeof(device_tag_copy));
    LOG_info("config.device_tag %s\n", config.device_tag);

    Option *scaling_option = &config.frontend.options[FE_OPT_SCALING];
    scaling_option->desc = getScreenScalingDesc();
    scaling_option->count = getScreenScalingCount();
    if (GFX_supportsOverscan() == 0)
    {
        scaling_labels[3] = NULL;
    }
    Bezel_scan();
    CoreChoice_scan();

    const char *system_path = SYSTEM_PATH "/system.cfg";

    char device_system_path[MAX_PATH] = {0};
    if (config.device_tag != NULL)
    {
        (void) snprintf(device_system_path, sizeof(device_system_path), SYSTEM_PATH "/system-%s.cfg", config.device_tag);
    }

    if ((config.device_tag != NULL) && (exists(device_system_path) != 0))
    {
        LOG_info("usng device_system_path: %s\n", device_system_path);
        config.system_cfg = allocFile(device_system_path);
    }
    else if (exists(system_path) != 0)
    {
        config.system_cfg = allocFile(system_path);
    }
    else
    {
        config.system_cfg = NULL;
    }

    char default_path[MAX_PATH];
    getEmuPath(core.tag, default_path, sizeof(default_path));
    char *tmp = strrchr(default_path, '/');
    (void) snprintf(tmp, roomFrom(default_path, sizeof(default_path), tmp), "/default.cfg");
    char pak_default_path[MAX_PATH];
    const char *pak_default = copyEnv("MINARCH_DEFAULT_CFG", pak_default_path, sizeof(pak_default_path));
    if ((pak_default != NULL) && (exists(pak_default) != 0))
    {
        (void) snprintf(default_path, sizeof(default_path), "%s", pak_default);
    }

    char device_default_path[MAX_PATH] = {0};
    if (config.device_tag != NULL)
    {
        getEmuPath(core.tag, device_default_path, sizeof(device_default_path));
        tmp = strrchr(device_default_path, '/');
        char filename[64];
        (void) snprintf(filename, sizeof(filename), "/default-%s.cfg", config.device_tag);
        (void) snprintf(tmp, roomFrom(device_default_path, sizeof(device_default_path), tmp), "%s", filename);
    }

    if ((config.device_tag != NULL) && (exists(device_default_path) != 0))
    {
        LOG_info("usng device_default_path: %s\n", device_default_path);
        config.default_cfg = allocFile(device_default_path);
    }
    else if (exists(default_path) != 0)
    {
        config.default_cfg = allocFile(default_path);
    }
    else
    {
        config.default_cfg = NULL;
    }

    char path[MAX_PATH];
    config.loaded = CONFIG_NONE;
    bool override = false;
    Config_getPath(path, sizeof(path), CONFIG_WRITE_GAME);
    if (exists(path) != 0)
    {
        override = true;
    }
    if (!override)
    {
        Config_getPath(path, sizeof(path), CONFIG_WRITE_ALL);
    }

    config.user_cfg = allocFile(path);
    if (config.user_cfg != NULL)
    {
        LOG_info("using user config: %s\n", path);

        config.loaded = override ? CONFIG_GAME : CONFIG_CONSOLE;
    }
}
static void Config_free(void)
{
    if (config.system_cfg != NULL)
    {
        free(config.system_cfg);
    }
    if (config.default_cfg != NULL)
    {
        free(config.default_cfg);
    }
    if (config.user_cfg != NULL)
    {
        free(config.user_cfg);
    }
}
static void Config_readOptions(void)
{
    Config_readOptionsString(config.system_cfg);
    Config_readOptionsString(config.default_cfg);
    Config_readOptionsString(config.user_cfg);
}
static void Config_readControls(void)
{
    Config_readControlsString(config.default_cfg);
    Config_readControlsString(config.user_cfg);
}
static void Config_write(int32_t override)
{
    char path[MAX_PATH];
    Config_getPath(path, sizeof(path), CONFIG_WRITE_GAME);

    if (override == 0)
    {
        if ((config.loaded == CONFIG_GAME) && (unlink(path) != 0) && (errno != ENOENT))
        {
            LOG_warn("config: can't delete %s\n", path);
        }
        Config_getPath(path, sizeof(path), CONFIG_WRITE_ALL);
    }
    config.loaded = (override != 0) ? CONFIG_GAME : CONFIG_CONSOLE;

    char tmp_path[MAX_PATH];
    FILE *file = startFileAtomic(path, tmp_path, sizeof(tmp_path));
    if (file == NULL)
    {
        LOG_error("config: can't write %s\n", path);
    }
    else
    {
        for (int32_t i = 0; config.frontend.options[i].key != NULL; i++)
        {
            const Option *option = &config.frontend.options[i];
            if (fprintf(file, "%s = %s\n", option->key, option->values[option->value]) < 0)
            {
                break;
            }
        }
        for (int32_t i = 0; config.core.options[i].key != NULL; i++)
        {
            const Option *option = &config.core.options[i];
            if (fprintf(file, "%s = %s\n", option->key, option->values[option->value]) < 0)
            {
                break;
            }
        }

        for (int32_t i = 0; config.controls[i].name != NULL; i++)
        {
            const ButtonMapping *mapping = &config.controls[i];
            int32_t j = mapping->local + 1;
            if (mapping->mod != 0)
            {
                j += LOCAL_BUTTON_COUNT;
            }
            if (fprintf(file, "bind %s = %s\n", mapping->name, button_labels[j]) < 0)
            {
                break;
            }
        }
        for (int32_t i = 0; config.shortcuts[i].name != NULL; i++)
        {
            const ButtonMapping *mapping = &config.shortcuts[i];
            int32_t j = mapping->local + 1;
            if (mapping->mod != 0)
            {
                j += LOCAL_BUTTON_COUNT;
            }
            if (fprintf(file, "bind %s = %s\n", mapping->name, button_labels[j]) < 0)
            {
                break;
            }
        }

        if (finishFileAtomic(file, tmp_path, path, 1) == 0)
        {
            LOG_error("config: saving %s failed\n", path);
        }
        sync();
    }
}
static void Config_restore(void)
{
    char path[MAX_PATH];
    if (config.loaded == CONFIG_GAME)
    {
        if (config.device_tag != NULL)
        {
            (void) snprintf(path, sizeof(path), "%s/%s-%s.cfg", core.config_dir, game.name, config.device_tag);
        }
        else
        {
            (void) snprintf(path, sizeof(path), "%s/%s.cfg", core.config_dir, game.name);
        }
        if (unlink(path) == 0)
        {
            LOG_info("deleted game config: %s\n", path);
        }
        else
        {
            LOG_warn("couldn't delete game config: %s\n", path);
        }
    }
    else if (config.loaded == CONFIG_CONSOLE)
    {
        if (config.device_tag != NULL)
        {
            (void) snprintf(path, sizeof(path), "%s/minarch-%s.cfg", core.config_dir, config.device_tag);
        }
        else
        {
            (void) snprintf(path, sizeof(path), "%s/minarch.cfg", core.config_dir);
        }
        if (unlink(path) == 0)
        {
            LOG_info("deleted console config: %s\n", path);
        }
        else
        {
            LOG_warn("couldn't delete console config: %s\n", path);
        }
    }
    else
    {
    }
    config.loaded = CONFIG_NONE;

    for (int32_t i = 0; config.frontend.options[i].key != NULL; i++)
    {
        Option *option = &config.frontend.options[i];
        option->value = option->default_value;
        Config_syncFrontend(option->key, option->value);
    }
    for (int32_t i = 0; config.core.options[i].key != NULL; i++)
    {
        Option *option = &config.core.options[i];
        option->value = option->default_value;
    }
    config.core.changed = 1;

    for (int32_t i = 0; config.controls[i].name != NULL; i++)
    {
        ButtonMapping *mapping = &config.controls[i];
        mapping->local = mapping->default_;
        mapping->mod = 0;
    }
    for (int32_t i = 0; config.shortcuts[i].name != NULL; i++)
    {
        ButtonMapping *mapping = &config.shortcuts[i];
        mapping->local = BTN_ID_NONE;
        mapping->mod = 0;
    }

    Config_load();
    Config_readOptions();
    Config_readControls();
    Config_free();

    renderer.dst_p = 0;
}

static int32_t Option_getValueIndex(const Option *item, const char *value)
{
    int32_t index = 0;
    if (value != NULL)
    {
        bool found = false;
        for (int32_t i = 0; !found && (i < item->count); i++)
        {
            if (strcmp(item->values[i], value) == 0)
            {
                index = i;
                found = true;
            }
        }
    }
    return index;
}
static void Option_setValue(Option *item, const char *value)
{
    item->value = Option_getValueIndex(item, value);
}

static void OptionList_init(const struct retro_core_option_definition *defs)
{
    LOG_info("OptionList_init\n");
    int32_t count;
    for (count = 0; defs[count].key != NULL; count++)
    {
    }

    config.core.count = count;
    if (count != 0)
    {
        config.core.options = callocList(count, sizeof(Option));

        for (int32_t i = 0; i < config.core.count; i++)
        {
            const struct retro_core_option_definition *def = &defs[i];
            Option *item = &config.core.options[i];
            item->key = safeStrdup(def->key);
            item->name = safeStrdup(def->desc);

            if (def->info != NULL)
            {
                char *desc = safeStrdup(def->info);
                char *full = safeStrdup(def->info);
                (void) GFX_wrapText(font.tiny, desc, SCALE1(OPTION_WRAP_WIDTH), OPTION_DESC_LINES);
                (void) GFX_wrapText(font.medium, full, SCALE1(OPTION_WRAP_WIDTH), OPTION_FULL_LINES);
                item->desc = desc;
                item->full = full;
            }

            for (count = 0; def->values[count].value != NULL; count++)
            {
            }

            item->count = count;
            const char **values = callocStrings(count);
            const char **labels = callocStrings(count);
            item->values = values;
            item->labels = labels;

            for (int32_t j = 0; j < count; j++)
            {
                const char *value = def->values[j].value;
                const char *label = def->values[j].label;

                item->values[j] = safeStrdup(value);

                if (label != NULL)
                {
                    item->labels[j] = safeStrdup(label);
                }
                else
                {
                    item->labels[j] = item->values[j];
                }
            }

            item->value = Option_getValueIndex(item, def->default_value);
            item->default_value = item->value;
        }
    }
}
static void OptionList_vars(const struct retro_variable *vars)
{
    LOG_info("OptionList_vars\n");
    int32_t count;
    for (count = 0; vars[count].key != NULL; count++)
    {
    }

    config.core.count = count;
    if (count != 0)
    {
        config.core.options = callocList(count, sizeof(Option));

        for (int32_t i = 0; i < config.core.count; i++)
        {
            const struct retro_variable *var = &vars[i];
            Option *item = &config.core.options[i];

            item->key = safeStrdup(var->key);
            item->var = safeStrdup(var->value);

            char *tmp = strchr(item->var, ';');
            if (tmp != NULL)
            {
                *tmp = '\0';
                item->name = item->var;
                tmp = &tmp[1];
                if (tmp[0] == ' ')
                {
                    tmp = &tmp[1];
                }
            }
            else
            {
                LOG_warn("core option %s has no description\n", item->key);
                item->name = item->key;
                tmp = item->var;
            }

            char *opt = tmp;
            count = 0;
            tmp = strchr(tmp, '|');
            while (tmp != NULL)
            {
                count++;
                tmp = strchr(&tmp[1], '|');
            }
            count += 1;

            item->count = count;
            const char **values = callocStrings(count);
            const char **labels = callocStrings(count);
            item->values = values;
            item->labels = labels;

            int32_t j = 0;
            tmp = strchr(opt, '|');
            while (tmp != NULL)
            {
                item->values[j] = opt;
                item->labels[j] = opt;
                *tmp = '\0';
                tmp = &tmp[1];
                opt = tmp;
                j++;
                tmp = strchr(tmp, '|');
            }
            item->values[j] = opt;
            item->labels[j] = opt;

            item->value = 0;
            item->default_value = item->value;
        }
    }
}
static void OptionList_reset(void)
{
    if (config.core.count != 0)
    {
        for (int32_t i = 0; i < config.core.count; i++)
        {
            Option *item = &config.core.options[i];
            bool from_var = (item->var != NULL);
            if (from_var)
            {
                free(item->var);
                item->var = NULL;
            }
            else
            {
                free((void *) item->desc);
                free((void *) item->full);
                for (int32_t j = 0; j < item->count; j++)
                {
                    const char *value = item->values[j];
                    const char *label = item->labels[j];
                    if (label != value)
                    {
                        free((void *) label);
                    }
                    free((void *) value);
                }
            }
            free((void *) item->values);
            free((void *) item->labels);
            free((void *) item->key);
            if (!from_var)
            {
                free((void *) item->name);
            }
        }
        if (config.core.enabled_options != NULL)
        {
            free(config.core.enabled_options);
        }
        config.core.enabled_count = 0;
        free(config.core.options);
    }
}

static Option *OptionList_getOption(OptionList *list, const char *key)
{
    Option *found = NULL;
    int32_t i = 0;
    while ((found == NULL) && (i < list->count))
    {
        Option *item = &list->options[i];
        if (strcmp(item->key, key) == 0)
        {
            found = item;
        }
        i++;
    }
    return found;
}
static const char *OptionList_getOptionValue(OptionList *list, const char *key)
{
    Option *item = OptionList_getOption(list, key);
    const char *value = NULL;

    if (item != NULL)
    {
        value = item->values[item->value];
    }
    else
    {
        LOG_warn("unknown option %s \n", key);
    }
    return value;
}
static void OptionList_setOptionRawValue(OptionList *list, const char *key, int32_t value)
{
    Option *item = OptionList_getOption(list, key);
    if (item != NULL)
    {
        item->value = value;
        list->changed = 1;
    }
    else
    {
        LOG_info("unknown option %s \n", key);
    }
}
static void OptionList_setOptionValue(OptionList *list, const char *key, const char *value)
{
    Option *item = OptionList_getOption(list, key);
    if (item != NULL)
    {
        Option_setValue(item, value);
        list->changed = 1;
    }
    else
    {
        LOG_info("unknown option %s \n", key);
    }
}

static void Menu_beforeSleep(void);
static void Menu_afterSleep(void);

static void Menu_saveState(void);
static void Menu_loadState(void);

static bool setFastForward(bool enable)
{
    if (!fast_forward && enable && thread_video)
    {
        was_threaded = true;
        toggle_thread = true;
    }
    else if (fast_forward && !enable && !thread_video && was_threaded)
    {
        was_threaded = false;
        toggle_thread = true;
    }
    else
    {
    }
    fast_forward = enable;
    return enable;
}

static uint32_t buttons = 0;
static void input_poll_callback(void)
{
    static bool ignore_menu = false;
    PAD_poll();

    int32_t show_setting = 0;
    PWR_update(NULL, &show_setting, &Menu_beforeSleep, &Menu_afterSleep);

    if (PAD_justPressed(BTN_MENU) != 0)
    {
        ignore_menu = false;
    }
    if ((PAD_isPressed(BTN_MENU) != 0) && ((PAD_isPressed(BTN_PLUS) != 0) || (PAD_isPressed(BTN_MINUS) != 0)))
    {
        ignore_menu = true;
    }

    if (PAD_justPressed(BTN_POWER) != 0)
    {
        if (thread_video)
        {
            was_threaded = true;
            toggle_thread = true;
        }
    }
    else if (PAD_justReleased(BTN_POWER) != 0)
    {
        if (!thread_video && was_threaded)
        {
            was_threaded = false;
            toggle_thread = true;
        }
    }
    else
    {
    }

    static bool toggled_ff_on = false;
    bool toggle_seen = false;
    for (int32_t i = 0; !toggle_seen && (i < SHORTCUT_COUNT); i++)
    {
        const ButtonMapping *mapping = &config.shortcuts[i];
        uint32_t btn = Mapping_button(mapping->local);
        if (btn == BTN_NONE)
        {
            continue;
        }
        if ((mapping->mod == 0) || (PAD_isPressed(BTN_MENU) != 0))
        {
            if (i == SHORTCUT_TOGGLE_FF)
            {
                if (PAD_justPressed(btn) != 0)
                {
                    toggled_ff_on = setFastForward(!fast_forward);
                    if (mapping->mod != 0)
                    {
                        ignore_menu = true;
                    }
                    toggle_seen = true;
                }
                else if (PAD_justReleased(btn) != 0)
                {
                    if (mapping->mod != 0)
                    {
                        ignore_menu = true;
                    }
                    toggle_seen = true;
                }
                else
                {
                }
            }
            else if (i == SHORTCUT_HOLD_FF)
            {
                if ((PAD_justPressed(btn) != 0) || (!toggled_ff_on && (PAD_justReleased(btn) != 0)))
                {
                    fast_forward = setFastForward(PAD_isPressed(btn) != 0);
                    if (mapping->mod != 0)
                    {
                        ignore_menu = true;
                    }
                }
            }
            else if (PAD_justPressed(btn) != 0)
            {
                switch (i)
                {
                    case SHORTCUT_SAVE_STATE:
                        Menu_saveState();
                        break;
                    case SHORTCUT_LOAD_STATE:
                        Menu_loadState();
                        break;
                    case SHORTCUT_RESET_GAME:
                        core.reset();
                        break;
                    case SHORTCUT_SAVE_QUIT:
                        Menu_saveState();
                        quit = 1;
                        break;
                    case SHORTCUT_CYCLE_SCALE:
                    {
                        screen_scaling += 1;
                        int32_t count = config.frontend.options[FE_OPT_SCALING].count;
                        if (screen_scaling >= count)
                        {
                            screen_scaling -= count;
                        }
                        Config_syncFrontend(config.frontend.options[FE_OPT_SCALING].key, screen_scaling);
                        break;
                    }
                    default:
                        break;
                }

                if (mapping->mod != 0)
                {
                    ignore_menu = true;
                }
            }
            else
            {
            }
        }
    }

    if (!ignore_menu && (PAD_justReleased(BTN_MENU) != 0))
    {
        show_menu = 1;

        if (thread_video)
        {
            (void) pthread_mutex_lock(&core_mx);
            should_run_core = 0;
            (void) pthread_mutex_unlock(&core_mx);
        }
    }

    buttons = 0;
    for (int32_t i = 0; config.controls[i].name != NULL; i++)
    {
        const ButtonMapping *mapping = &config.controls[i];
        uint32_t mask = Mapping_mask(mapping->local);
        if (mask == BTN_NONE)
        {
            continue;
        }
        switch (mapping->local)
        {
            case BTN_ID_DPAD_UP:
                mask = BTN_UP;
                break;
            case BTN_ID_DPAD_DOWN:
                mask = BTN_DOWN;
                break;
            case BTN_ID_DPAD_LEFT:
                mask = BTN_LEFT;
                break;
            case BTN_ID_DPAD_RIGHT:
                mask = BTN_RIGHT;
                break;
            default:
                break;
        }
        if ((PAD_isPressed(mask) != 0) && ((mapping->mod == 0) || (PAD_isPressed(BTN_MENU) != 0)))
        {
            buttons |= Mapping_mask(mapping->retro);
            if (mapping->mod != 0)
            {
                ignore_menu = true;
            }
        }
    }
}
static int16_t input_state_callback(uint32_t port, uint32_t device, uint32_t index, uint32_t id)
{
    int16_t state = 0;
    if ((port == 0U) && (device == (uint32_t) RETRO_DEVICE_JOYPAD) && (index == 0U))
    {
        if (id == (uint32_t) RETRO_DEVICE_ID_JOYPAD_MASK)
        {
            uint32_t low = buttons & (uint32_t) UINT16_MAX;
            state = (int16_t) ((int32_t) low - ((low > (uint32_t) INT16_MAX) ? JOYPAD_MASK_WRAP : 0));
        }
        else
        {
            state = ((id < (uint32_t) MASK_BITS) && (((buttons >> id) & 1U) != 0U)) ? 1 : 0;
        }
    }
    else if ((port == 0U) && (device == (uint32_t) RETRO_DEVICE_ANALOG))
    {
        if (index == (uint32_t) RETRO_DEVICE_INDEX_ANALOG_LEFT)
        {
            if (id == (uint32_t) RETRO_DEVICE_ID_ANALOG_X)
            {
                state = pad.laxis.x;
            }
            else if (id == (uint32_t) RETRO_DEVICE_ID_ANALOG_Y)
            {
                state = pad.laxis.y;
            }
            else
            {
            }
        }
        else if (index == (uint32_t) RETRO_DEVICE_INDEX_ANALOG_RIGHT)
        {
            if (id == (uint32_t) RETRO_DEVICE_ID_ANALOG_X)
            {
                state = pad.raxis.x;
            }
            else if (id == (uint32_t) RETRO_DEVICE_ID_ANALOG_Y)
            {
                state = pad.raxis.y;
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
    return state;
}

static void Input_init(const struct retro_input_descriptor *vars)
{
    static int32_t input_initialized = 0;
    if (input_initialized == 0)
    {
        static const char *device_button_names[LOCAL_BUTTON_COUNT] = {
            [BTN_ID_DPAD_UP] = "UP",
            [BTN_ID_DPAD_DOWN] = "DOWN",
            [BTN_ID_DPAD_LEFT] = "LEFT",
            [BTN_ID_DPAD_RIGHT] = "RIGHT",
            [BTN_ID_SELECT] = "SELECT",
            [BTN_ID_START] = "START",
            [BTN_ID_Y] = "Y",
            [BTN_ID_X] = "X",
            [BTN_ID_B] = "B",
            [BTN_ID_A] = "A",
            [BTN_ID_L1] = "L1",
            [BTN_ID_R1] = "R1",
            [BTN_ID_L2] = "L2",
            [BTN_ID_R2] = "R2",
            [BTN_ID_L3] = "L3",
            [BTN_ID_R3] = "R3",
        };

        LOG_info("Input_init\n");

        config.controls = (core_button_mapping[0].name != NULL) ? core_button_mapping : default_button_mapping;

        (void) puts("---------------------------------");

        const char *core_button_names[RETRO_BUTTON_COUNT] = {0};
        int32_t present[RETRO_BUTTON_COUNT];
        bool core_mapped = false;
        if (vars != NULL)
        {
            core_mapped = true;
            for (int32_t i = 0; vars[i].description != NULL; i++)
            {
                const struct retro_input_descriptor *var = &vars[i];
                if ((var->port != 0U) || (var->device != (uint32_t) RETRO_DEVICE_JOYPAD) || (var->index != 0U))
                {
                    continue;
                }

                if (var->id >= (uint32_t) RETRO_BUTTON_COUNT)
                {
                    (void) printf("UNAVAILABLE: %s\n", var->description);
                    (void) fflush(stdout);
                    continue;
                }
                else
                {
                    (void) printf("PRESENT    : %s\n", var->description);
                    (void) fflush(stdout);
                }
                present[var->id] = 1;
                core_button_names[var->id] = var->description;
            }
        }

        (void) puts("---------------------------------");

        for (int32_t i = 0; default_button_mapping[i].name != NULL; i++)
        {
            ButtonMapping *mapping = &default_button_mapping[i];
            LOG_info("DEFAULT %s (%s): <%s>\n", core_button_names[mapping->retro], mapping->name,
                     ((mapping->local == BTN_ID_NONE) ? "NONE" : device_button_names[mapping->local]));
            if (core_button_names[mapping->retro] != NULL)
            {
                mapping->name = core_button_names[mapping->retro];
            }
        }

        (void) puts("---------------------------------");

        for (int32_t i = 0; config.controls[i].name != NULL; i++)
        {
            ButtonMapping *mapping = &config.controls[i];
            mapping->default_ = mapping->local;

            if (core_mapped && (present[mapping->retro] == 0))
            {
                mapping->ignore = 1;
                continue;
            }
            LOG_info("%s: <%s> (%i:%i)\n", mapping->name,
                     ((mapping->local == BTN_ID_NONE) ? "NONE" : device_button_names[mapping->local]), mapping->local,
                     mapping->retro);
        }

        (void) puts("---------------------------------");
        input_initialized = 1;
    }
}

static bool environment_callback(uint32_t cmd, void *data)
{
    bool handled = true;

    switch (cmd)
    {
        case RETRO_ENVIRONMENT_GET_OVERSCAN:
        {
            bool *out = (bool *) data;
            if (out != NULL)
            {
                *out = true;
            }
            break;
        }
        case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        {
            bool *out = (bool *) data;
            if (out != NULL)
            {
                *out = true;
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_MESSAGE:
        {
            const struct retro_message *message = (const struct retro_message *) data;
            if (message != NULL)
            {
                LOG_info("%s\n", message->msg);
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
        {
            break;
        }
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        {
            const char **out = (const char **) data;
            if (out != NULL)
            {
                *out = core.bios_dir;
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        {
            const enum retro_pixel_format *format = (enum retro_pixel_format *) data;

            if (*format != RETRO_PIXEL_FORMAT_RGB565)
            {
                handled = false;
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
        case RETRO_ENVIRONMENT_SET_GEOMETRY:
        {
            const struct retro_game_geometry *g =
                (cmd == (uint32_t) RETRO_ENVIRONMENT_SET_GEOMETRY)
                    ? (const struct retro_game_geometry *) data
                    : ((data != NULL) ? &((const struct retro_system_av_info *) data)->geometry : NULL);
            if ((g != NULL) && (g->base_width != 0U) && (g->base_height != 0U))
            {
                double a = (g->aspect_ratio > 0.0f) ? (double) g->aspect_ratio
                                                    : ((double) g->base_width / (double) g->base_height);
                double a_milli = a * ASPECT_PRECISION;
                double core_milli = core.aspect_ratio * ASPECT_PRECISION;
                if ((int32_t) a_milli != (int32_t) core_milli)
                {
                    LOG_info("aspect_ratio now: %f (%ix%i)\n", a, g->base_width, g->base_height);
                    core.aspect_ratio = a;
                    renderer.dst_p = 0;
                }
            }
            handled = (cmd == (uint32_t) RETRO_ENVIRONMENT_SET_GEOMETRY);
            break;
        }
        case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
        {
            Input_init((const struct retro_input_descriptor *) data);
            handled = false;
            break;
        }
        case RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE:
        {
            const struct retro_disk_control_callback *var = (const struct retro_disk_control_callback *) data;

            if (var != NULL)
            {
                (void) memset(&disk_control_ext, 0, sizeof(struct retro_disk_control_ext_callback));
                disk_control_ext.set_eject_state = var->set_eject_state;
                disk_control_ext.get_eject_state = var->get_eject_state;
                disk_control_ext.get_image_index = var->get_image_index;
                disk_control_ext.set_image_index = var->set_image_index;
                disk_control_ext.get_num_images = var->get_num_images;
                disk_control_ext.replace_image_index = var->replace_image_index;
                disk_control_ext.add_image_index = var->add_image_index;
            }
            break;
        }

        case RETRO_ENVIRONMENT_GET_VARIABLE:
        {
            struct retro_variable *var = (struct retro_variable *) data;
            if ((var != NULL) && (var->key != NULL))
            {
                var->value = OptionList_getOptionValue(&config.core, var->key);
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_VARIABLES:
        {
            const struct retro_variable *vars = (const struct retro_variable *) data;
            if (vars != NULL)
            {
                OptionList_reset();
                OptionList_vars(vars);
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
        {
            break;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        {
            bool *out = (bool *) data;
            if (out != NULL)
            {
                *out = (config.core.changed != 0);
                config.core.changed = 0;
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_FRAME_TIME_CALLBACK:
        {
            break;
        }
        case RETRO_ENVIRONMENT_SET_AUDIO_CALLBACK:
        {
            break;
        }
        case RETRO_ENVIRONMENT_GET_INPUT_DEVICE_CAPABILITIES:
        {
            uint32_t *out = (uint32_t *) data;
            if (out != NULL)
            {
                *out = ((uint32_t) 1U << (uint32_t) RETRO_DEVICE_JOYPAD) | ((uint32_t) 1U << (uint32_t) RETRO_DEVICE_ANALOG);
            }
            break;
        }
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        {
            struct retro_log_callback *log_cb = (struct retro_log_callback *) data;
            if (log_cb != NULL)
            {
                log_cb->log = (void (*)(enum retro_log_level, const char *, ...)) &LOG_note;
            }
            break;
        }
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        {
            const char **out = (const char **) data;
            if (out != NULL)
            {
                *out = core.saves_dir;
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
        {
            handled = false;
            break;
        }
        case RETRO_ENVIRONMENT_GET_CURRENT_SOFTWARE_FRAMEBUFFER:
        {
            break;
        }

        case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
        {
            int32_t *out_p = (int32_t *) data;
            if (out_p != NULL)
            {
                uint32_t out = 0U;
                out |= (uint32_t) RETRO_AV_ENABLE_VIDEO;
                out |= (uint32_t) RETRO_AV_ENABLE_AUDIO;
                *out_p = (int32_t) out;
            }
            break;
        }

        case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
        {
            bool *out = (bool *) data;
            if (out != NULL)
            {
                *out = true;
            }
            break;
        }
        case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
        {
            uint32_t *out = (uint32_t *) data;
            if (out != NULL)
            {
                *out = 1;
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS:
        {
            if (data != NULL)
            {
                OptionList_reset();
                OptionList_init((const struct retro_core_option_definition *) data);
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL:
        {
            const struct retro_core_options_intl *options = (const struct retro_core_options_intl *) data;
            if ((options != NULL) && (options->us != NULL))
            {
                OptionList_reset();
                OptionList_init(options->us);
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
        {
            break;
        }
        case RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION:
        {
            uint32_t *out = (uint32_t *) data;
            if (out != NULL)
            {
                *out = 1;
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE:
        {
            const struct retro_disk_control_ext_callback *var = (const struct retro_disk_control_ext_callback *) data;

            if (var != NULL)
            {
                (void) memcpy(&disk_control_ext, var, sizeof(struct retro_disk_control_ext_callback));
            }
            break;
        }
        case RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK:
        {
            const struct retro_audio_buffer_status_callback *cb =
                (const struct retro_audio_buffer_status_callback *) data;
            core.audio_buffer_status = (cb != NULL) ? cb->callback : NULL;
            LOG_info("audio buffer status callback: %s\n", (core.audio_buffer_status != NULL) ? "yes" : "no");
            break;
        }
        case RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE:
        {
            break;
        }
        case RETRO_ENVIRONMENT_SET_VARIABLE:
        {
            const struct retro_variable *var = (const struct retro_variable *) data;
            if ((var != NULL) && (var->key != NULL))
            {
                OptionList_setOptionValue(&config.core, var->key, var->value);
                break;
            }

            int32_t *out = (int32_t *) data;
            if (out != NULL)
            {
                *out = 1;
            }

            break;
        }

        default:
            handled = false;
            break;
    }
    return handled;
}

static void hdmimon(void)
{
    static int32_t had_hdmi = -1;
    int32_t has_hdmi = GetHDMI();
    if (had_hdmi == -1)
    {
        had_hdmi = has_hdmi;
    }
    if (has_hdmi != had_hdmi)
    {
        had_hdmi = has_hdmi;

        LOG_info("restarting after HDMI change...\n");
        Menu_beforeSleep();
        (void) sleep(4);
        show_menu = 0;
        quit = 1;
    }
}

static void blitBitmapText(const char *text, int32_t ox_arg, int32_t oy_arg, uint16_t *data_arg, int32_t stride, int32_t width, int32_t height)
{
    int32_t ox = ox_arg;
    int32_t oy = oy_arg;
    uint16_t *data = data_arg;
    static const char *bitmap_font[] = {
        [(uint8_t) '0'] = " 111 "
                "1   1"
                "1   1"
                "1  11"
                "1 1 1"
                "11  1"
                "1   1"
                "1   1"
                " 111 ",
        [(uint8_t) '1'] = "   1 "
                " 111 "
                "   1 "
                "   1 "
                "   1 "
                "   1 "
                "   1 "
                "   1 "
                "   1 ",
        [(uint8_t) '2'] = " 111 "
                "1   1"
                "    1"
                "   1 "
                "  1  "
                " 1   "
                "1    "
                "1    "
                "11111",
        [(uint8_t) '3'] = " 111 "
                "1   1"
                "    1"
                "    1"
                " 111 "
                "    1"
                "    1"
                "1   1"
                " 111 ",
        [(uint8_t) '4'] = "1   1"
                "1   1"
                "1   1"
                "1   1"
                "1   1"
                "1   1"
                "11111"
                "    1"
                "    1",
        [(uint8_t) '5'] = "11111"
                "1    "
                "1    "
                "1111 "
                "    1"
                "    1"
                "    1"
                "1   1"
                " 111 ",
        [(uint8_t) '6'] = " 111 "
                "1    "
                "1    "
                "1111 "
                "1   1"
                "1   1"
                "1   1"
                "1   1"
                " 111 ",
        [(uint8_t) '7'] = "11111"
                "    1"
                "    1"
                "   1 "
                "  1  "
                "  1  "
                "  1  "
                "  1  "
                "  1  ",
        [(uint8_t) '8'] = " 111 "
                "1   1"
                "1   1"
                "1   1"
                " 111 "
                "1   1"
                "1   1"
                "1   1"
                " 111 ",
        [(uint8_t) '9'] = " 111 "
                "1   1"
                "1   1"
                "1   1"
                "1   1"
                " 1111"
                "    1"
                "    1"
                " 111 ",
        [(uint8_t) '.'] = "     "
                "     "
                "     "
                "     "
                "     "
                "     "
                "     "
                " 11  "
                " 11  ",
        [(uint8_t) ','] = "     "
                "     "
                "     "
                "     "
                "     "
                "     "
                "  1  "
                "  1  "
                " 1   ",
        [(uint8_t) ' '] = "     "
                "     "
                "     "
                "     "
                "     "
                "     "
                "     "
                "     "
                "     ",
        [(uint8_t) '('] = "   1 "
                "  1  "
                " 1   "
                " 1   "
                " 1   "
                " 1   "
                " 1   "
                "  1  "
                "   1 ",
        [(uint8_t) ')'] = " 1   "
                "  1  "
                "   1 "
                "   1 "
                "   1 "
                "   1 "
                "   1 "
                "  1  "
                " 1   ",
        [(uint8_t) '/'] = "   1 "
                "   1 "
                "   1 "
                "  1  "
                "  1  "
                "  1  "
                " 1   "
                " 1   "
                " 1   ",
        [(uint8_t) 'x'] = "     "
                "     "
                "1   1"
                "1   1"
                " 1 1 "
                "  1  "
                " 1 1 "
                "1   1"
                "1   1",
        [(uint8_t) '%'] = " 1   "
                "1 1  "
                "1 1 1"
                " 1 1 "
                "  1  "
                " 1 1 "
                "1 1 1"
                "  1 1"
                "   1 ",
        [(uint8_t) '-'] = "     "
                "     "
                "     "
                "     "
                " 111 "
                "     "
                "     "
                "     "
                "     ",
    };
#define CHAR_WIDTH    5
#define CHAR_HEIGHT   9
#define LETTERSPACING 1

    size_t text_len = strlen(text);
    int32_t len = (int32_t) BITMAP_TEXT_MAX;
    if (text_len < BITMAP_TEXT_MAX)
    {
        len = (int32_t) text_len;
    }
    int32_t w = ((CHAR_WIDTH + LETTERSPACING) * len) - 1;

    if (ox < 0)
    {
        ox = width - w + ox;
    }
    if (oy < 0)
    {
        int32_t h = CHAR_HEIGHT;
        oy = height - h + oy;
    }

    data = &data[(oy * stride) + ox];
    uint16_t *row =
        &data[-stride];
    (void) memset(&row[-1], 0, (w + 2) * 2);
    for (int32_t y = 0; y < CHAR_HEIGHT; y++)
    {
        row = &data[y * stride];
        (void) memset(&row[-1], 0, (w + 2) * 2);
        for (int32_t i = 0; i < len; i++)
        {
            uint8_t ch = (uint8_t) text[i];
            const char *c = (ch < (sizeof(bitmap_font) / sizeof(bitmap_font[0]))) ? bitmap_font[ch] : NULL;
            if (c == NULL)
            {
                c = bitmap_font[(uint8_t) ' '];
            }
            for (int32_t x = 0; x < CHAR_WIDTH; x++)
            {
                int32_t j = (y * CHAR_WIDTH) + x;
                if (c[j] == '1')
                {
                    *row = RGB565_WHITE;
                }
                row++;
            }
            row = &row[LETTERSPACING];
        }
    }
    row = &data[CHAR_HEIGHT * stride];
    (void) memset(&row[-1], 0, (w + 2) * 2);
}

static int32_t fps_ticks = 0;
static double fps_double = 0.0;
static double cpu_double = 0.0;
static double use_double = 0.0;
static uint32_t sec_start = 0;

static void *buffer = NULL;
static void buffer_dealloc(void)
{
    if (buffer != NULL)
    {
        free(buffer);
        buffer = NULL;
    }
}
static void buffer_realloc(int32_t w, int32_t h)
{
    buffer_dealloc();
    if ((w > 0) && (h > 0) && (w <= INT16_MAX) && (h <= INT16_MAX))
    {
        buffer = safeMalloc(((size_t) w * (size_t) FIXED_BPP) * (size_t) h);
    }
}
static void buffer_downsample(const void *data, uint32_t width, uint32_t height, size_t pitch)
{
    const uint32_t *input = data;
    uint16_t *output = buffer;
    size_t extra = pitch / sizeof(uint32_t) - width;

    for (uint32_t y = 0; y < height; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            uint32_t rgb565 = ((*input & 0xF80000U) >> 8U) | ((*input & 0xFC00U) >> 5U) | ((*input & 0xF8U) >> 3U);
            *output = (uint16_t) (rgb565 & (uint32_t) UINT16_MAX);
            input++;
            output++;
        }

        input = &input[extra];
    }
}

static inline int32_t ceilDiv(int32_t a, int32_t b)
{
    return (a + b - 1) / b;
}
static void selectScaler(int32_t src_w_arg, int32_t src_h_arg, int32_t src_p)
{
    int32_t src_w = src_w_arg;
    int32_t src_h = src_h_arg;
    LOG_info("selectScaler\n");

    if (downsample != 0)
    {
        buffer_realloc(src_w, src_h);
    }

    int32_t src_x;
    int32_t src_y;
    int32_t dst_x;
    int32_t dst_y;
    int32_t dst_w;
    int32_t dst_h;
    int32_t dst_p;
    int32_t scale;

    char scaler_name[16];

    src_x = 0;
    src_y = 0;
    dst_x = 0;
    dst_y = 0;

    renderer.true_w = src_w;
    renderer.true_h = src_h;

    int32_t scaling = screen_scaling;
    if ((scaling == SCALE_CROPPED) && (DEVICE_WIDTH == HDMI_WIDTH))
    {
        scaling = SCALE_NATIVE;
    }

    int32_t bezel = Bezel_update();
    if (bezel != 0)
    {
        int32_t scale_w = ceilDiv((int32_t) bezel_window.w, src_w);
        int32_t scale_h = ceilDiv((int32_t) bezel_window.h, src_h);
        scale = MAX(scale_w, scale_h);
        scale = MAX(1, MIN(scale, 6));
        while ((scale > 1) && (((src_w * scale) * (src_h * scale) * FIXED_BPP) > PAGE_SIZE))
        {
            scale -= 1;
        }
        (void) snprintf(scaler_name, sizeof(scaler_name), "bezel%i", scale);
        dst_w = src_w * scale;
        dst_h = src_h * scale;
        dst_p = dst_w * FIXED_BPP;
    }
    else if ((scaling == SCALE_NATIVE) || (scaling == SCALE_CROPPED))
    {
        scale = MIN(DEVICE_WIDTH / src_w, DEVICE_HEIGHT / src_h);
        if (scale == 0)
        {
            (void) snprintf(scaler_name, sizeof(scaler_name), "forced crop");
            dst_w = DEVICE_WIDTH;
            dst_h = DEVICE_HEIGHT;
            dst_p = DEVICE_PITCH;

            int32_t ox = (DEVICE_WIDTH - src_w) / 2;
            int32_t oy = (DEVICE_HEIGHT - src_h) / 2;

            if (ox < 0)
            {
                src_x = -ox;
            }
            else
            {
                dst_x = ox;
            }

            if (oy < 0)
            {
                src_y = -oy;
            }
            else
            {
                dst_y = oy;
            }
        }
        else if (scaling == SCALE_CROPPED)
        {
            int32_t scale_x = ceilDiv(DEVICE_WIDTH, src_w);
            int32_t scale_y = ceilDiv(DEVICE_HEIGHT, src_h);
            scale = MIN(scale_x, scale_y);

            (void) snprintf(scaler_name, sizeof(scaler_name), "cropped");
            dst_w = DEVICE_WIDTH;
            dst_h = DEVICE_HEIGHT;
            dst_p = DEVICE_PITCH;

            int32_t scaled_w = src_w * scale;
            int32_t scaled_h = src_h * scale;

            int32_t ox = (DEVICE_WIDTH - scaled_w) / 2;
            int32_t oy = (DEVICE_HEIGHT - scaled_h) / 2;

            if (ox < 0)
            {
                src_x = -ox / scale;
                src_w -= src_x * 2;
            }
            else
            {
                dst_x = ox;
            }

            if (oy < 0)
            {
                src_y = -oy / scale;
                src_h -= src_y * 2;
            }
            else
            {
                dst_y = oy;
            }
        }
        else
        {
            (void) snprintf(scaler_name, sizeof(scaler_name), "integer");
            int32_t scaled_w = src_w * scale;
            int32_t scaled_h = src_h * scale;
            dst_w = DEVICE_WIDTH;
            dst_h = DEVICE_HEIGHT;
            dst_p = DEVICE_PITCH;
            dst_x = (DEVICE_WIDTH - scaled_w) / 2;
            dst_y = (DEVICE_HEIGHT - scaled_h) / 2;
        }
    }
    else
    {
        int32_t scale_x = ceilDiv(DEVICE_WIDTH, src_w);
        int32_t scale_y = ceilDiv(DEVICE_HEIGHT, src_h);

        int32_t r = (DEVICE_HEIGHT - src_h) % 8;
        if (r != 0)
        {
            scale_y -= 1;
        }

        scale = MAX(scale_x, scale_y);

        int32_t scaled_w = src_w * scale;
        int32_t scaled_h = src_h * scale;

        if (scaling == SCALE_FULLSCREEN)
        {
            (void) snprintf(scaler_name, sizeof(scaler_name), "full%i", scale);
            dst_w = scaled_w;
            dst_h = scaled_h;
            dst_p = dst_w * FIXED_BPP;
        }
        else
        {
            double fixed_aspect_ratio = ((double) DEVICE_WIDTH) / (double) DEVICE_HEIGHT;
            double core_milli = core.aspect_ratio * ASPECT_PRECISION;
            double fixed_milli = fixed_aspect_ratio * ASPECT_PRECISION;
            int32_t core_aspect = (int32_t) core_milli;
            int32_t fixed_aspect = (int32_t) fixed_milli;

            if (core_aspect > fixed_aspect)
            {
                (void) snprintf(scaler_name, sizeof(scaler_name), "aspect%iL", scale);
                double letterbox = (double) DEVICE_WIDTH / core.aspect_ratio;
                int32_t letterbox_h = (int32_t) letterbox;
                double aspect_hr = ((double) letterbox_h) / (double) DEVICE_HEIGHT;
                double letterboxed_h = (double) scaled_h / aspect_hr;
                dst_w = scaled_w;
                dst_h = (int32_t) letterboxed_h;

                dst_y = (dst_h - scaled_h) / 2;
            }
            else if (core_aspect < fixed_aspect)
            {
                (void) snprintf(scaler_name, sizeof(scaler_name), "aspect%iP", scale);
                double pillarbox = (double) DEVICE_HEIGHT * core.aspect_ratio;
                int32_t pillarbox_w = (int32_t) pillarbox;
                double aspect_wr = ((double) pillarbox_w) / (double) DEVICE_WIDTH;
                double pillarboxed_w = (double) scaled_w / aspect_wr;
                dst_w = (int32_t) pillarboxed_w;
                dst_h = scaled_h;

                dst_w = (dst_w / 8) * 8;
                dst_x = (dst_w - scaled_w) / 2;
            }
            else
            {
                (void) snprintf(scaler_name, sizeof(scaler_name), "aspect%iM", scale);
                dst_w = scaled_w;
                dst_h = scaled_h;
            }
            dst_p = dst_w * FIXED_BPP;
        }
    }

    renderer.src_x = src_x;
    renderer.src_y = src_y;
    renderer.src_w = src_w;
    renderer.src_h = src_h;
    renderer.src_p = src_p;
    renderer.dst_x = dst_x;
    renderer.dst_y = dst_y;
    renderer.dst_w = dst_w;
    renderer.dst_h = dst_h;
    renderer.dst_p = dst_p;
    renderer.scale = scale;
    renderer.aspect = (bezel != 0) ? -1.0
                      : ((scaling == SCALE_NATIVE) || (scaling == SCALE_CROPPED))
                          ? 0.0
                          : ((scaling == SCALE_FULLSCREEN) ? -1.0 : core.aspect_ratio);
    LOG_info("aspect: %f\n", renderer.aspect);
    renderer.blit = GFX_getScaler(&renderer);

    screen = GFX_resize(dst_w, dst_h, dst_p);
}
static void video_refresh_callback_main(const void *data, uint32_t width, uint32_t height, size_t pitch_arg)
{
    static uint32_t last_flip_time = 0;

    bool too_soon = fast_forward && ((SDL_GetTicks() - last_flip_time) < 10U);

    if (!too_soon && (data != NULL) && (width <= FRAME_DIM_MAX) && (height <= FRAME_DIM_MAX) &&
        (pitch_arg <= FRAME_PITCH_MAX))
    {
        size_t pitch = pitch_arg;

        fps_ticks += 1;

        if (downsample != 0)
        {
            pitch /= 2;
        }

        int32_t frame_w = (int32_t) width;
        int32_t frame_h = (int32_t) height;
        if ((renderer.dst_p == 0) || (frame_w != renderer.true_w) || (frame_h != renderer.true_h))
        {
            selectScaler(frame_w, frame_h, (int32_t) pitch);
            GFX_clearAll();
        }

        if (show_debug != 0)
        {
            int32_t x = 2 + renderer.src_x;
            int32_t y = 2 + renderer.src_y;
            char debug_text[128];
            int32_t scale = renderer.scale;
            if (scale == -1)
            {
                scale = 1;
            }
            size_t half_pitch = pitch / 2U;
            int32_t stride = (int32_t) half_pitch;
            uint16_t *frame = (uint16_t *) data;

            (void) snprintf(debug_text, sizeof(debug_text), "%ix%i %ix", renderer.src_w, renderer.src_h, scale);
            blitBitmapText(debug_text, x, y, frame, stride, frame_w, frame_h);

            (void) snprintf(debug_text, sizeof(debug_text), "%i,%i %ix%i", renderer.dst_x, renderer.dst_y,
                     renderer.src_w * scale, renderer.src_h * scale);
            blitBitmapText(debug_text, -x, y, frame, stride, frame_w, frame_h);

            (void) snprintf(debug_text, sizeof(debug_text), "%.01f/%.01f %i%%", fps_double, cpu_double, (int32_t) use_double);
            blitBitmapText(debug_text, x, -y, frame, stride, frame_w, frame_h);

            (void) snprintf(debug_text, sizeof(debug_text), "%ix%i", renderer.dst_w, renderer.dst_h);
            blitBitmapText(debug_text, -x, -y, frame, stride, frame_w, frame_h);
        }

        if (downsample != 0)
        {
            buffer_downsample(data, width, height, pitch * 2U);
            renderer.src = buffer;
        }
        else
        {
            renderer.src = (void *) data;
        }
        renderer.dst = screen->pixels;

        GFX_blitRenderer(&renderer);

        if (!thread_video)
        {
            GFX_flip(screen);
        }
        last_flip_time = SDL_GetTicks();
    }
}
static void video_refresh_callback(const void *data, uint32_t width, uint32_t height, size_t pitch)
{
    if ((data != NULL) && (width <= FRAME_DIM_MAX) && (height <= FRAME_DIM_MAX) && (pitch <= FRAME_PITCH_MAX))
    {
        if (thread_video)
        {
            (void) pthread_mutex_lock(&core_mx);

            if ((backbuffer != NULL) &&
                ((backbuffer->w != (int32_t) width) || (backbuffer->h != (int32_t) height) || (backbuffer->pitch != pitch)))
            {
                free(backbuffer->pixels);
                SDL_FreeSurface(backbuffer);
                backbuffer = NULL;
            }
            if (!backbuffer)
            {
                uint16_t *pixels = safeMalloc(height * pitch);
                backbuffer = SDL_CreateRGBSurfaceFrom(pixels, width, height, FIXED_DEPTH, pitch, RGBA_MASK_565);
            }

            (void) memcpy(backbuffer->pixels, data, backbuffer->h * backbuffer->pitch);

            (void) pthread_cond_signal(&core_rq);
            (void) pthread_mutex_unlock(&core_mx);
        }
        else
        {
            video_refresh_callback_main(data, width, height, pitch);
        }
    }
}

static void audio_sample_callback(int16_t left, int16_t right)
{
    if (!fast_forward)
    {
        (void) SND_batchSamples(&(const SND_Frame) {left, right}, 1);
    }
}
static size_t audio_sample_batch_callback(const int16_t *data, size_t frames)
{
    size_t taken = frames;
    if (!fast_forward)
    {
        taken = SND_batchSamples((const SND_Frame *) data, frames);
    }
    return taken;
};

static void Core_getName(const char *in_name, char *out_name, size_t out_size)
{
    const char *slash = strrchr(in_name, '/');
    const char *file_name = (slash != NULL) ? &slash[1] : in_name;
    (void) snprintf(out_name, out_size, "%s", file_name);
    char *tmp = strrchr(out_name, '_');
    if (tmp != NULL)
    {
        tmp[0] = '\0';
    }
}
static void Core_open(const char *core_path, const char *tag_name)
{
    LOG_info("Core_open\n");
    core.handle = dlopen(core_path, RTLD_LAZY);

    if (core.handle == NULL)
    {
        LOG_error("%s\n", dlerror());
    }

    core.init = dlsym(core.handle, "retro_init");
    core.deinit = dlsym(core.handle, "retro_deinit");
    core.get_system_info = dlsym(core.handle, "retro_get_system_info");
    core.get_system_av_info = dlsym(core.handle, "retro_get_system_av_info");
    core.set_controller_port_device = dlsym(core.handle, "retro_set_controller_port_device");
    core.reset = dlsym(core.handle, "retro_reset");
    core.run = dlsym(core.handle, "retro_run");
    core.serialize_size = dlsym(core.handle, "retro_serialize_size");
    core.serialize = dlsym(core.handle, "retro_serialize");
    core.unserialize = dlsym(core.handle, "retro_unserialize");
    core.load_game = dlsym(core.handle, "retro_load_game");
    core.load_game_special = dlsym(core.handle, "retro_load_game_special");
    core.unload_game = dlsym(core.handle, "retro_unload_game");
    core.cheat_reset = dlsym(core.handle, "retro_cheat_reset");
    core.cheat_set = dlsym(core.handle, "retro_cheat_set");
    core.get_region = dlsym(core.handle, "retro_get_region");
    core.get_memory_data = dlsym(core.handle, "retro_get_memory_data");
    core.get_memory_size = dlsym(core.handle, "retro_get_memory_size");

    void (*set_environment_callback)(retro_environment_t);
    void (*set_video_refresh_callback)(retro_video_refresh_t);
    void (*set_audio_sample_callback)(retro_audio_sample_t);
    void (*set_audio_sample_batch_callback)(retro_audio_sample_batch_t);
    void (*set_input_poll_callback)(retro_input_poll_t);
    void (*set_input_state_callback)(retro_input_state_t);

    set_environment_callback = dlsym(core.handle, "retro_set_environment");
    set_video_refresh_callback = dlsym(core.handle, "retro_set_video_refresh");
    set_audio_sample_callback = dlsym(core.handle, "retro_set_audio_sample");
    set_audio_sample_batch_callback = dlsym(core.handle, "retro_set_audio_sample_batch");
    set_input_poll_callback = dlsym(core.handle, "retro_set_input_poll");
    set_input_state_callback = dlsym(core.handle, "retro_set_input_state");

    struct retro_system_info info = {};
    core.get_system_info(&info);

    Core_getName(core_path, core.name, sizeof(core.name));
    (void) snprintf(core.version, sizeof(core.version), "%s (%s)", (info.library_name != NULL) ? info.library_name : "",
             (info.library_version != NULL) ? info.library_version : "");
    (void) snprintf(core.tag, sizeof(core.tag), "%s", tag_name);
    (void) snprintf(core.extensions, sizeof(core.extensions), "%s",
             (info.valid_extensions != NULL) ? info.valid_extensions : "");

    core.need_fullpath = info.need_fullpath;

    LOG_info("core: %s version: %s tag: %s (valid_extensions: %s need_fullpath: %i)\n", core.name, core.version,
             core.tag, info.valid_extensions, info.need_fullpath);

    (void) snprintf(core.config_dir, sizeof(core.config_dir), USERDATA_PATH "/%s-%s", core.tag, core.name);
    (void) snprintf(core.states_dir, sizeof(core.states_dir), SHARED_USERDATA_PATH "/%s-%s", core.tag,
             core.name);
    (void) snprintf(core.saves_dir, sizeof(core.saves_dir), SDCARD_PATH "/Saves/%s", core.tag);
    (void) snprintf(core.bios_dir, sizeof(core.bios_dir), SDCARD_PATH "/Bios/%s", core.tag);
    (void) snprintf(core.cheats_dir, sizeof(core.cheats_dir), SDCARD_PATH "/Cheats/%s", core.tag);

    int32_t config_made = mkdirs(core.config_dir);
    int32_t states_made = mkdirs(core.states_dir);
    if ((config_made != 0) || (states_made != 0))
    {
        LOG_warn("couldn't create %s or %s\n", core.config_dir, core.states_dir);
    }

    set_environment_callback(&environment_callback);
    set_video_refresh_callback(&video_refresh_callback);
    set_audio_sample_callback(&audio_sample_callback);
    set_audio_sample_batch_callback(&audio_sample_batch_callback);
    set_input_poll_callback(&input_poll_callback);
    set_input_state_callback(&input_state_callback);
}
static void Core_init(void)
{
    LOG_info("Core_init\n");
    core.init();
    core.initialized = 1;
}
static void Core_load(void)
{
    LOG_info("Core_load\n");
    struct retro_game_info game_info;
    game_info.path = game.tmp_path[0] ? game.tmp_path : game.path;
    game_info.data = game.data;
    game_info.size = game.size;
    LOG_info("game path: %s (%i)\n", game_info.path, game.size);

    if (!core.load_game(&game_info))
    {
        LOG_error("the core couldn't load %s\n", game_info.path);
    }

    char alias[MAX_PATH];
    bool has_alias = (getAlias(game.path, alias, sizeof(alias)) != 0);
    struct CheatContext cheat_context = {
        .cheats_dir = core.cheats_dir,
        .extensions = core.extensions,
        .name = game.name,
        .alt_name = game.alt_name,
        .alias = has_alias ? alias : NULL,
    };
    if (Cheats_load(&cheat_context))
    {
        Cheats_loadEnabled();
        Cheats_apply();
    }

    SRAM_read();
    RTC_read();

    struct retro_system_av_info av_info = {};
    core.get_system_av_info(&av_info);
    core.set_controller_port_device(0, RETRO_DEVICE_JOYPAD);

    core.fps = av_info.timing.fps;
    core.sample_rate = av_info.timing.sample_rate;
    double a = av_info.geometry.aspect_ratio;
    if (a <= 0.0)
    {
        a = (double) av_info.geometry.base_width / (double) av_info.geometry.base_height;
    }
    core.aspect_ratio = a;

    LOG_info("aspect_ratio: %f (%ix%i) fps: %f\n", a, av_info.geometry.base_width, av_info.geometry.base_height,
             core.fps);
}
static void Core_unload(void)
{
    SND_quit();
}
static void Core_quit(void)
{
    if (core.initialized != 0)
    {
        SRAM_write();
        RTC_write();
        core.unload_game();
        Cheats_free();
        core.deinit();
        core.initialized = 0;
    }
}
static void Core_close(void)
{
    if (core.handle != NULL)
    {
        (void) dlclose(core.handle);
    }
}

#define MENU_ITEM_COUNT 5
#define MENU_SLOT_COUNT 8

enum
{
    ITEM_CONT,
    ITEM_SAVE,
    ITEM_LOAD,
    ITEM_OPTS,
    ITEM_QUIT,
};

static struct
{
    SDL_Surface *bitmap;
    SDL_Surface *overlay;
    const char *items[MENU_ITEM_COUNT];
    char *disc_paths[9];
    char minui_dir[256];
    char slot_path[256];
    char base_path[256];
    char bmp_path[256];
    char txt_path[256];
    int32_t disc;
    int32_t total_discs;
    int32_t slot;
    int32_t save_exists;
    int32_t preview_exists;
} menu = {.bitmap = NULL,
          .disc = -1,
          .total_discs = 0,
          .save_exists = 0,
          .preview_exists = 0,

          .items = {
              [ITEM_CONT] = "Continue",
              [ITEM_SAVE] = "Save",
              [ITEM_LOAD] = "Load",
              [ITEM_OPTS] = "Options",
              [ITEM_QUIT] = "Quit",
          }};

static void Menu_init(void)
{
    menu.overlay = SDL_CreateRGBSurface(SDL_SWSURFACE, DEVICE_WIDTH, DEVICE_HEIGHT, FIXED_DEPTH, RGBA_MASK_AUTO);
    SDLX_SetAlpha(menu.overlay, SDL_SRCALPHA, MENU_OVERLAY_ALPHA);
    (void) SDL_FillRect(menu.overlay, NULL, 0);

    char emu_name[256];
    getEmuName(game.path, emu_name, sizeof(emu_name));
    (void) snprintf(menu.minui_dir, sizeof(menu.minui_dir), SHARED_USERDATA_PATH "/.minui/%s", emu_name);
    if ((mkdir(menu.minui_dir, DIR_MODE) != 0) && (exists(menu.minui_dir) == 0))
    {
        LOG_warn("can't create %s: the save slot won't be remembered\n", menu.minui_dir);
    }

    (void) snprintf(menu.slot_path, sizeof(menu.slot_path), "%s/%s.txt", menu.minui_dir, game.name);

    if (simple_mode != 0)
    {
        menu.items[ITEM_OPTS] = "Reset";
    }

    if (game.m3u_path[0] != '\0')
    {
        char *tmp;
        (void) snprintf(menu.base_path, sizeof(menu.base_path), "%s", game.m3u_path);
        tmp = strrchr(menu.base_path, '/');
        if (tmp != NULL)
        {
            tmp[1] = '\0';
        }

        FILE *file = fopen(game.m3u_path, "r");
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

                char disc_path[256];
                (void) snprintf(disc_path, sizeof(disc_path), "%s", menu.base_path);
                tmp = &disc_path[strlen(disc_path)];
                (void) snprintf(tmp, roomFrom(disc_path, sizeof(disc_path), tmp), "%s", line);

                if (exists(disc_path) != 0)
                {
                    menu.disc_paths[menu.total_discs] = safeStrdup(disc_path);
                    if (exactMatch(disc_path, game.path) != 0)
                    {
                        menu.disc = menu.total_discs;
                    }
                    menu.total_discs += 1;
                }
            }
            (void) fclose(file);
        }
    }
}
static void Menu_quit(void)
{
    SDL_FreeSurface(menu.overlay);
}
static void Menu_beforeSleep(void)
{
    SRAM_write();
    RTC_write();
    State_autosave();
    if (putFile(AUTO_RESUME_PATH, &game.path[strlen(SDCARD_PATH)]) == 0)
    {
        LOG_warn("can't save %s: no auto-resume\n", AUTO_RESUME_PATH);
    }
    PWR_setCPUSpeed(CPU_SPEED_MENU);
}
static void Menu_afterSleep(void)
{
    if ((unlink(AUTO_RESUME_PATH) != 0) && (errno != ENOENT))
    {
        LOG_warn("can't delete %s: the next boot resumes this game\n", AUTO_RESUME_PATH);
    }
    setOverclock(overclock);
}

enum
{
    MENU_CALLBACK_NOP,
    MENU_CALLBACK_EXIT,
    MENU_CALLBACK_NEXT_ITEM,
};
struct MenuList;
typedef int32_t MenuList_callback_t(struct MenuList *list, int32_t i);
typedef bool MenuList_open_t(struct MenuList **opened);
typedef int32_t MenuList_close_t(struct MenuList *list);
typedef struct MenuItem
{
    const char *name;
    const char *desc;
    const char **values;
    const char *key;
    int32_t id;
    int32_t value;
    MenuList_open_t *open;
    MenuList_callback_t *on_confirm;
    MenuList_callback_t *on_change;
} MenuItem;

enum
{
    MENU_LIST,
    MENU_VAR,
    MENU_FIXED,
    MENU_INPUT,
};
typedef struct MenuList
{
    int32_t type;
    int32_t max_width;
    const char *desc;
    MenuItem *items;
    MenuList_callback_t *on_confirm;
    MenuList_callback_t *on_change;
    MenuList_close_t *on_close;
} MenuList;

typedef struct
{
    MenuList *list;
    int32_t selected;
    int32_t start;
    int32_t end;
} MenuFrame;

static int32_t Menu_message(const char *message, const char **pairs)
{
    GFX_setMode(MODE_MAIN);
    int32_t dirty = 1;
    while (true)
    {
        GFX_startFrame();
        PAD_poll();

        if ((PAD_justPressed(BTN_A) != 0) || (PAD_justPressed(BTN_B) != 0))
        {
            break;
        }

        PWR_update(&dirty, NULL, &Menu_beforeSleep, &Menu_afterSleep);

        if (dirty != 0)
        {
            GFX_clear(screen);
            GFX_blitMessage(font.medium, message, screen,
                            &(SDL_Rect) {0, SCALE1(PADDING), screen->w, screen->h - SCALE1(PILL_SIZE + PADDING)});
            (void) GFX_blitButtonGroup(pairs, 0, screen, 1);
            GFX_flip(screen);
            dirty = 0;
        }
        else
        {
            GFX_sync();
        }

        hdmimon();
    }
    GFX_setMode(MODE_MENU);
    return MENU_CALLBACK_NOP;
}

static int32_t Menu_confirm(const char *message, const char *no, const char *yes)
{
    GFX_setMode(MODE_MAIN);
    int32_t dirty = 1;
    int32_t answer = 0;
    bool answered = false;
    while (!answered)
    {
        GFX_startFrame();
        PAD_poll();

        if (PAD_justPressed(BTN_A) != 0)
        {
            answer = 1;
            answered = true;
        }
        else if (PAD_justPressed(BTN_B) != 0)
        {
            answered = true;
        }
        else
        {
            PWR_update(&dirty, NULL, &Menu_beforeSleep, &Menu_afterSleep);

            if (dirty != 0)
            {
                GFX_clear(screen);
                GFX_blitMessage(font.medium, message, screen,
                                &(SDL_Rect) {0, SCALE1(PADDING), screen->w, screen->h - SCALE1(PILL_SIZE + PADDING)});
                (void) GFX_blitButtonGroup((const char *[]) {"B", no, "A", yes, NULL}, 1, screen, 1);
                GFX_flip(screen);
                dirty = 0;
            }
            else
            {
                GFX_sync();
            }

            hdmimon();
        }
    }
    GFX_setMode(MODE_MENU);
    return answer;
}

static int32_t OptionFrontend_optionChanged(MenuList *list, int32_t i)
{
    const MenuItem *item = &list->items[i];
    if (exactMatch(item->key, config.frontend.options[FE_OPT_CORE].key) != 0)
    {
        CoreChoice_set(item->value);
    }
    Config_syncFrontend(item->key, item->value);
    return MENU_CALLBACK_NOP;
}
static int32_t OptionFrontend_closed(MenuList *list)
{
    (void) list;
    int32_t result = MENU_CALLBACK_NOP;
    if (core_choice != core_running)
    {
        if (Menu_confirm("Emulator changed.\nRestart the game now?", "CANCEL", "OK") != 0)
        {
            if ((putFile(AUTO_RESUME_PATH, &game.path[strlen(SDCARD_PATH)]) == 0) ||
                (putFile(CORE_RESTART_PATH, "1") == 0))
            {
                LOG_warn("emulator restart: the game won't resume where it was\n");
            }
            sync();
            core_restart = 1;
            result = MENU_CALLBACK_EXIT;
        }
        else
        {
            CoreChoice_set(core_running);
            Config_syncFrontend(config.frontend.options[FE_OPT_CORE].key, core_running);
        }
    }
    return result;
}
static bool OptionFrontend_open(MenuList **opened)
{
    static MenuList OptionFrontend_menu = {
        .type = MENU_VAR,
        .on_change = &OptionFrontend_optionChanged,
        .on_close = &OptionFrontend_closed,
        .items = NULL,
    };
    if (OptionFrontend_menu.items == NULL)
    {
        if (config.frontend.enabled_count == 0)
        {
            int32_t enabled_count = 0;
            for (int32_t k = 0; k < config.frontend.count; k++)
            {
                if (config.frontend.options[k].lock == 0)
                {
                    enabled_count += 1;
                }
            }
            config.frontend.enabled_count = enabled_count;
            config.frontend.enabled_options = callocList(enabled_count, sizeof(Option *));
            int32_t j = 0;
            for (int32_t k = 0; k < config.frontend.count; k++)
            {
                Option *item = &config.frontend.options[k];
                if (item->lock != 0)
                {
                    continue;
                }
                config.frontend.enabled_options[j] = item;
                j += 1;
            }
        }

        OptionFrontend_menu.items = callocList(config.frontend.enabled_count, sizeof(MenuItem));
        for (int32_t j = 0; j < config.frontend.enabled_count; j++)
        {
            const Option *option = config.frontend.enabled_options[j];
            MenuItem *item = &OptionFrontend_menu.items[j];
            item->key = option->key;
            item->name = option->name;
            item->desc = option->desc;
            item->value = option->value;
            item->values = option->labels;
        }
    }
    else
    {
        for (int32_t j = 0; j < config.frontend.enabled_count; j++)
        {
            const Option *option = config.frontend.enabled_options[j];
            MenuItem *item = &OptionFrontend_menu.items[j];
            item->value = option->value;
        }
    }

    *opened = &OptionFrontend_menu;
    return true;
}

static int32_t OptionEmulator_optionChanged(MenuList *list, int32_t i)
{
    MenuItem *item = &list->items[i];
    Option *option = OptionList_getOption(&config.core, item->key);
    LOG_info("%s (%s) changed from `%s` (%s) to `%s` (%s)\n", item->name, item->key, item->values[option->value],
             option->values[option->value], item->values[item->value], option->values[item->value]);
    OptionList_setOptionRawValue(&config.core, item->key, item->value);
    return MENU_CALLBACK_NOP;
}
static int32_t OptionEmulator_optionDetail(MenuList *list, int32_t i)
{
    const MenuItem *item = &list->items[i];
    const Option *option = OptionList_getOption(&config.core, item->key);
    int32_t result = MENU_CALLBACK_NOP;
    if (option->full != NULL)
    {
        result = Menu_message(option->full, (const char *[]) {"B", "BACK", NULL});
    }
    return result;
}
static bool OptionEmulator_open(MenuList **opened)
{
    static MenuList OptionEmulator_menu = {
        .type = MENU_FIXED,
        .on_confirm = &OptionEmulator_optionDetail,
        .on_change = &OptionEmulator_optionChanged,
        .items = NULL,
    };
    if (OptionEmulator_menu.items == NULL)
    {
        if (config.core.enabled_count == 0)
        {
            int32_t enabled_count = 0;
            for (int32_t k = 0; k < config.core.count; k++)
            {
                if (config.core.options[k].lock == 0)
                {
                    enabled_count += 1;
                }
            }
            config.core.enabled_count = enabled_count;
            config.core.enabled_options = callocList(enabled_count, sizeof(Option *));
            int32_t j = 0;
            for (int32_t k = 0; k < config.core.count; k++)
            {
                Option *item = &config.core.options[k];
                if (item->lock != 0)
                {
                    continue;
                }
                config.core.enabled_options[j] = item;
                j += 1;
            }
        }

        OptionEmulator_menu.items = callocList(config.core.enabled_count, sizeof(MenuItem));
        for (int32_t j = 0; j < config.core.enabled_count; j++)
        {
            const Option *option = config.core.enabled_options[j];
            MenuItem *item = &OptionEmulator_menu.items[j];
            item->key = option->key;
            item->name = option->name;
            item->desc = option->desc;
            item->value = option->value;
            item->values = option->labels;
        }
    }
    else
    {
        for (int32_t j = 0; j < config.core.enabled_count; j++)
        {
            const Option *option = config.core.enabled_options[j];
            MenuItem *item = &OptionEmulator_menu.items[j];
            item->value = option->value;
        }
    }

    bool has_options = (OptionEmulator_menu.items[0].name != NULL);
    if (has_options)
    {
        *opened = &OptionEmulator_menu;
    }
    else
    {
        (void) Menu_message("This core has no options.", (const char *[]) {"B", "BACK", NULL});
    }
    return has_options;
}

static int32_t OptionControls_bind(MenuList *list, int32_t i)
{
    MenuItem *item = &list->items[i];
    int32_t result = MENU_CALLBACK_NOP;
    if (item->values == button_labels)
    {
        ButtonMapping *button = &config.controls[item->id];

        bool bound = false;
        while (!bound)
        {
            GFX_startFrame();
            PAD_poll();

            for (int32_t id = 1; id <= LOCAL_BUTTON_COUNT; id++)
            {
                if (PAD_justPressed(Mapping_button(id - 1)) != 0)
                {
                    item->value = id;
                    button->local = id - 1;
                    if (PAD_isPressed(BTN_MENU) != 0)
                    {
                        item->value += LOCAL_BUTTON_COUNT;
                        button->mod = 1;
                    }
                    else
                    {
                        button->mod = 0;
                    }
                    bound = true;
                    break;
                }
            }
            GFX_sync();
            hdmimon();
        }
        result = MENU_CALLBACK_NEXT_ITEM;
    }
    return result;
}
static int32_t OptionControls_unbind(MenuList *list, int32_t i)
{
    MenuItem *item = &list->items[i];
    if (item->values == button_labels)
    {
        ButtonMapping *button = &config.controls[item->id];
        button->local = -1;
        button->mod = 0;
    }
    return MENU_CALLBACK_NOP;
}
static bool OptionControls_open(MenuList **opened)
{
    static MenuList OptionControls_menu = {
        .type = MENU_INPUT,
        .desc = "Press A to set and X to clear."
                "\nSupports single button and MENU+button."
        ,
        .on_confirm = &OptionControls_bind,
        .on_change = &OptionControls_unbind,
        .items = NULL};
    LOG_info("OptionControls_open\n");

    if (OptionControls_menu.items == NULL)
    {
        OptionControls_menu.items = safeCalloc(RETRO_BUTTON_COUNT + 1, sizeof(MenuItem));
        int32_t k = 0;

        for (int32_t j = 0; config.controls[j].name != NULL; j++)
        {
            ButtonMapping *button = &config.controls[j];
            if ((button->ignore != 0) || (k >= RETRO_BUTTON_COUNT))
            {
                continue;
            }

            LOG_info("\t%s (%i:%i)\n", button->name, button->local, button->retro);

            MenuItem *item = &OptionControls_menu.items[k];
            k++;
            item->id = j;
            item->name = button->name;
            item->desc = NULL;
            item->value = button->local + 1;
            if (button->mod != 0)
            {
                item->value += LOCAL_BUTTON_COUNT;
            }
            item->values = button_labels;
        }
    }
    else
    {
        int32_t k = 0;

        for (int32_t j = 0; config.controls[j].name != NULL; j++)
        {
            const ButtonMapping *button = &config.controls[j];
            if ((button->ignore != 0) || (k >= RETRO_BUTTON_COUNT))
            {
                continue;
            }

            MenuItem *item = &OptionControls_menu.items[k];
            k++;
            item->value = button->local + 1;
            if (button->mod != 0)
            {
                item->value += LOCAL_BUTTON_COUNT;
            }
        }
    }
    *opened = &OptionControls_menu;
    return true;
}

static int32_t OptionShortcuts_bind(MenuList *list, int32_t i)
{
    MenuItem *item = &list->items[i];
    ButtonMapping *button = &config.shortcuts[item->id];
    bool bound = false;
    while (!bound)
    {
        GFX_startFrame();
        PAD_poll();

        for (int32_t id = 1; id <= LOCAL_BUTTON_COUNT; id++)
        {
            if (PAD_justPressed(Mapping_button(id - 1)) != 0)
            {
                item->value = id;
                button->local = id - 1;
                if (PAD_isPressed(BTN_MENU) != 0)
                {
                    item->value += LOCAL_BUTTON_COUNT;
                    button->mod = 1;
                }
                else
                {
                    button->mod = 0;
                }
                bound = true;
                break;
            }
        }
        GFX_sync();
        hdmimon();
    }
    return MENU_CALLBACK_NEXT_ITEM;
}
static int32_t OptionShortcuts_unbind(MenuList *list, int32_t i)
{
    MenuItem *item = &list->items[i];
    ButtonMapping *button = &config.shortcuts[item->id];
    button->local = -1;
    button->mod = 0;
    return MENU_CALLBACK_NOP;
}
static const char *getSaveDesc(void)
{
    const char *desc = NULL;
    switch (config.loaded)
    {
        case CONFIG_NONE:
            desc = "Using defaults.";
            break;
        case CONFIG_CONSOLE:
            desc = "Using console config.";
            break;
        case CONFIG_GAME:
            desc = "Using game config.";
            break;
        default:
            break;
    }
    return desc;
}
static bool OptionShortcuts_open(MenuList **opened)
{
    static MenuList OptionShortcuts_menu = {
        .type = MENU_INPUT,
        .desc = "Press A to set and X to clear."
                "\nSupports single button and MENU+button."
        ,
        .on_confirm = &OptionShortcuts_bind,
        .on_change = &OptionShortcuts_unbind,
        .items = NULL};
    if (OptionShortcuts_menu.items == NULL)
    {
        OptionShortcuts_menu.items = safeCalloc(SHORTCUT_COUNT + 1, sizeof(MenuItem));
        for (int32_t j = 0; config.shortcuts[j].name != NULL; j++)
        {
            const ButtonMapping *button = &config.shortcuts[j];
            MenuItem *item = &OptionShortcuts_menu.items[j];
            item->id = j;
            item->name = button->name;
            item->desc = NULL;
            item->value = button->local + 1;
            if (button->mod != 0)
            {
                item->value += LOCAL_BUTTON_COUNT;
            }
            item->values = button_labels;
        }
    }
    else
    {
        for (int32_t j = 0; config.shortcuts[j].name != NULL; j++)
        {
            const ButtonMapping *button = &config.shortcuts[j];
            MenuItem *item = &OptionShortcuts_menu.items[j];
            item->value = button->local + 1;
            if (button->mod != 0)
            {
                item->value += LOCAL_BUTTON_COUNT;
            }
        }
    }
    *opened = &OptionShortcuts_menu;
    return true;
}

static void OptionSaveChanges_updateDesc(void);
static int32_t OptionSaveChanges_onConfirm(MenuList *list, int32_t i)
{
    (void) list;
    const char *message;
    switch (i)
    {
        case 0:
        {
            Config_write(CONFIG_WRITE_ALL);
            message = "Saved for console.";
            break;
        }
        case 1:
        {
            Config_write(CONFIG_WRITE_GAME);
            message = "Saved for game.";
            break;
        }
        default:
        {
            Config_restore();
            if (config.loaded != 0)
            {
                message = "Restored console defaults.";
            }
            else
            {
                message = "Restored defaults.";
            }
            break;
        }
    }
    (void) Menu_message(message, (const char *[]) {"A", "OKAY", NULL});
    OptionSaveChanges_updateDesc();
    return MENU_CALLBACK_EXIT;
}
static bool OptionSaveChanges_open(MenuList **opened)
{
    static MenuItem items[] = {
        {.name = "Save for console"},
        {.name = "Save for game"},
        {.name = "Restore defaults"},
        {0},
    };
    static MenuList OptionSaveChanges_menu = {
        .type = MENU_LIST,
        .on_confirm = &OptionSaveChanges_onConfirm,
        .items = items,
    };
    OptionSaveChanges_updateDesc();
    OptionSaveChanges_menu.desc = getSaveDesc();
    *opened = &OptionSaveChanges_menu;
    return true;
}

static void Cheats_apply(void)
{
    if (core.cheat_reset != NULL)
    {
        core.cheat_reset();
    }
    if (core.cheat_set != NULL)
    {
        for (size_t i = 0; i < cheatcodes.count; i++)
        {
            if ((cheatcodes.cheats[i].enabled != 0) && (cheatcodes.cheats[i].code != NULL))
            {
                core.cheat_set((uint32_t) i, true, cheatcodes.cheats[i].code);
            }
        }
    }
}
static void Cheats_savePath(char *out)
{
    (void) snprintf(out, MAX_PATH, "%s/%s.cheats", core.config_dir, game.name);
}
static void Cheats_saveEnabled(void)
{
    char path[MAX_PATH];
    Cheats_savePath(path);
    char tmp_path[MAX_PATH];
    FILE *f = startFileAtomic(path, tmp_path, sizeof(tmp_path));
    if (f != NULL)
    {
        for (size_t i = 0; i < cheatcodes.count; i++)
        {
            if ((cheatcodes.cheats[i].enabled != 0) && (cheatcodes.cheats[i].code != NULL))
            {
                if (fprintf(f, "%s\n", cheatcodes.cheats[i].code) < 0)
                {
                    break;
                }
            }
        }
        if (finishFileAtomic(f, tmp_path, path, 1) == 0)
        {
            LOG_error("cheats: saving %s failed\n", path);
        }
    }
}
static void Cheats_loadEnabled(void)
{
    char path[MAX_PATH];
    Cheats_savePath(path);
    FILE *f = fopen(path, "r");
    if (f != NULL)
    {
        for (size_t i = 0; i < cheatcodes.count; i++)
        {
            cheatcodes.cheats[i].enabled = 0;
        }
        char line[MAX_PATH];
        while (fgets(line, sizeof(line), f) != NULL)
        {
            line[strcspn(line, "\r\n")] = '\0';
            if (line[0] == '\0')
            {
                continue;
            }
            for (size_t i = 0; i < cheatcodes.count; i++)
            {
                if ((cheatcodes.cheats[i].code != NULL) && strcmp(cheatcodes.cheats[i].code, line) == 0)
                {
                    cheatcodes.cheats[i].enabled = 1;
                }
            }
        }
        (void) fclose(f);
    }
}
static int32_t OptionCheats_optionChanged(MenuList *list, int32_t i)
{
    const MenuItem *item = &list->items[i];
    if ((i >= 0) && ((size_t) i < cheatcodes.count))
    {
        cheatcodes.cheats[i].enabled = item->value;
        Cheats_apply();
        Cheats_saveEnabled();
    }
    return MENU_CALLBACK_NOP;
}
static bool OptionCheats_open(MenuList **opened)
{
    static MenuList OptionCheats_menu = {
        .type = MENU_VAR,
        .on_change = &OptionCheats_optionChanged,
        .items = NULL,
    };
    static const char *cheat_labels[] = {"OFF", "ON", NULL};
    bool has_cheats = (cheatcodes.count != 0U);
    if (!has_cheats)
    {
        (void) Menu_message("No cheats found for this game", (const char *[]) {"B", "BACK", NULL});
    }
    else
    {
        if (OptionCheats_menu.items == NULL)
        {
            OptionCheats_menu.items = safeCalloc(cheatcodes.count + 1U, sizeof(MenuItem));
            for (size_t j = 0; j < cheatcodes.count; j++)
            {
                MenuItem *item = &OptionCheats_menu.items[j];
                item->name = cheatcodes.cheats[j].name;
                item->desc = cheatcodes.cheats[j].info;
                item->value = cheatcodes.cheats[j].enabled;
                item->values = cheat_labels;
            }
        }
        else
        {
            for (size_t j = 0; j < cheatcodes.count; j++)
            {
                OptionCheats_menu.items[j].value = cheatcodes.cheats[j].enabled;
            }
        }
        *opened = &OptionCheats_menu;
    }
    return has_cheats;
}
static MenuList options_menu = {
    .type = MENU_LIST,
    .items =
        (MenuItem[]) {
            {"Frontend", "MinUI (" BUILD_DATE " " BUILD_HASH ")", .open = &OptionFrontend_open},
            {"Emulator", .open = &OptionEmulator_open},
            {"Controls", .open = &OptionControls_open},
            {"Shortcuts", .open = &OptionShortcuts_open},
            {"Cheats", .open = &OptionCheats_open},
            {"Save Changes", .open = &OptionSaveChanges_open},
            {0},
            {0},
            {0},
        },
    .max_width = 0,
    .desc = NULL,
    .on_confirm = NULL,
    .on_change = NULL,
    .on_close = NULL,
};

static void OptionSaveChanges_updateDesc(void)
{
    options_menu.items[4].desc = getSaveDesc();
}

#define OPTION_PADDING 8

static MenuList *Menu_run(MenuFrame *frame)
{
    MenuList *list = frame->list;
    MenuList *next = NULL;
    MenuItem *items = list->items;
    int32_t type = list->type;

    int32_t dirty = 1;
    int32_t show_options = 1;
    int32_t show_settings = 0;
    bool await_input = false;

    int32_t max_visible_options = (screen->h - ((SCALE1(PADDING + PILL_SIZE) * 2) + SCALE1(BUTTON_SIZE))) /
                              SCALE1(BUTTON_SIZE);

    int32_t count;
    for (count = 0; items[count].name != NULL; count++)
    {
    }
    int32_t visible_rows = MIN(count, max_visible_options);
    int32_t selected = frame->selected;
    int32_t start = frame->start;
    int32_t end = frame->end;
    if (end < 0)
    {
        end = visible_rows;
    }

    OptionSaveChanges_updateDesc();

    bool defer_menu = false;
    while (show_options != 0)
    {
        if (await_input)
        {
            defer_menu = true;
            (void) list->on_confirm(list, selected);

            selected += 1;
            if (selected >= count)
            {
                selected = 0;
                start = 0;
                end = visible_rows;
            }
            else if (selected >= end)
            {
                start += 1;
                end += 1;
            }
            else
            {
            }
            dirty = 1;
            await_input = false;
        }

        GFX_startFrame();
        PAD_poll();

        if (PAD_justRepeated(BTN_UP) != 0)
        {
            selected -= 1;
            if (selected < 0)
            {
                selected = count - 1;
                start = MAX(0, count - max_visible_options);
                end = count;
            }
            else if (selected < start)
            {
                start -= 1;
                end -= 1;
            }
            else
            {
            }
            dirty = 1;
        }
        else if (PAD_justRepeated(BTN_DOWN) != 0)
        {
            selected += 1;
            if (selected >= count)
            {
                selected = 0;
                start = 0;
                end = visible_rows;
            }
            else if (selected >= end)
            {
                start += 1;
                end += 1;
            }
            else
            {
            }
            dirty = 1;
        }
        else
        {
            MenuItem *item = &items[selected];
            if ((item->values != NULL) && (item->values != button_labels))
            {
                if (PAD_justRepeated(BTN_LEFT) != 0)
                {
                    if (item->value > 0)
                    {
                        item->value -= 1;
                    }
                    else
                    {
                        int32_t j;
                        for (j = 0; item->values[j] != NULL; j++)
                        {
                        }
                        item->value = j - 1;
                    }

                    if (item->on_change != NULL)
                    {
                        (void) item->on_change(list, selected);
                    }
                    else if (list->on_change != NULL)
                    {
                        (void) list->on_change(list, selected);
                    }
                    else
                    {
                    }

                    dirty = 1;
                }
                else if (PAD_justRepeated(BTN_RIGHT) != 0)
                {
                    if (item->values[item->value + 1] != NULL)
                    {
                        item->value += 1;
                    }
                    else
                    {
                        item->value = 0;
                    }

                    if (item->on_change != NULL)
                    {
                        (void) item->on_change(list, selected);
                    }
                    else if (list->on_change != NULL)
                    {
                        (void) list->on_change(list, selected);
                    }
                    else
                    {
                    }

                    dirty = 1;
                }
                else
                {
                }
            }
        }

        if (PAD_justPressed(BTN_B) != 0)
        {
            show_options = 0;
        }
        else if (PAD_justPressed(BTN_A) != 0)
        {
            MenuItem *item = &items[selected];
            int32_t result = MENU_CALLBACK_NOP;
            if (item->on_confirm != NULL)
            {
                result = item->on_confirm(list, selected);
            }
            else if (item->open != NULL)
            {
                if (item->open(&next))
                {
                    show_options = 0;
                }
            }
            else if (list->on_confirm != NULL)
            {
                if (item->values == button_labels)
                {
                    await_input = true;
                }
                else
                {
                    result = list->on_confirm(
                        list, selected);
                }
            }
            else
            {
            }
            if (result == MENU_CALLBACK_EXIT)
            {
                show_options = 0;
            }
            else
            {
                if (result == MENU_CALLBACK_NEXT_ITEM)
                {
                    selected += 1;
                    if (selected >= count)
                    {
                        selected = 0;
                        start = 0;
                        end = visible_rows;
                    }
                    else if (selected >= end)
                    {
                        start += 1;
                        end += 1;
                    }
                    else
                    {
                    }
                }
                dirty = 1;
            }
        }
        else if (type == MENU_INPUT)
        {
            if (PAD_justPressed(BTN_X) != 0)
            {
                MenuItem *item = &items[selected];
                item->value = 0;

                if (item->on_change != NULL)
                {
                    (void) item->on_change(list, selected);
                }
                else if (list->on_change != NULL)
                {
                    (void) list->on_change(list, selected);
                }
                else
                {
                }

                selected += 1;
                if (selected >= count)
                {
                    selected = 0;
                    start = 0;
                    end = visible_rows;
                }
                else if (selected >= end)
                {
                    start += 1;
                    end += 1;
                }
                else
                {
                }
                dirty = 1;
            }
        }
        else
        {
        }

        if (!defer_menu)
        {
            PWR_update(&dirty, &show_settings, &Menu_beforeSleep, &Menu_afterSleep);
        }

        if (defer_menu && (PAD_justReleased(BTN_MENU) != 0))
        {
            defer_menu = false;
        }

        if (dirty != 0)
        {
            GFX_clear(screen);
            (void) GFX_blitHardwareGroup(screen, show_settings);

            const char *desc = NULL;
            SDL_Surface *text;

            if (type == MENU_LIST)
            {
                int32_t mw = list->max_width;
                if (mw == 0)
                {
                    for (int32_t i = 0; i < count; i++)
                    {
                        MenuItem *item = &items[i];
                        int32_t w = 0;
                        TTF_SizeUTF8(font.small, item->name, &w, NULL);
                        w += SCALE1(OPTION_PADDING * 2);
                        if (w > mw)
                        {
                            mw = w;
                        }
                    }
                    mw = MIN(mw, screen->w - SCALE1(PADDING * 2));
                    list->max_width = mw;
                }

                int32_t ox = (screen->w - mw) / 2;
                int32_t oy = SCALE1(PADDING + PILL_SIZE);
                int32_t selected_row = selected - start;
                for (int32_t i = start; i < end; i++)
                {
                    int32_t j = i - start;
                    MenuItem *item = &items[i];
                    SDL_Color text_color = COLOR_WHITE;

                    if (j == selected_row)
                    {
                        int32_t w = 0;
                        TTF_SizeUTF8(font.small, item->name, &w, NULL);
                        w += SCALE1(OPTION_PADDING * 2);

                        GFX_blitPill(ASSET_BUTTON, screen,
                                     &(SDL_Rect) {ox, oy + SCALE1(j * BUTTON_SIZE), w, SCALE1(BUTTON_SIZE)});
                        text_color = COLOR_BLACK;

                        if (item->desc != NULL)
                        {
                            desc = item->desc;
                        }
                    }
                    text = TTF_RenderUTF8_Blended(font.small, item->name, text_color);
                    if (text != NULL)
                    {
                        int32_t text_y = GFX_textY(font.small, SCALE1(BUTTON_SIZE));
                        (void) SDL_BlitSurface(
                            text, NULL, screen,
                            &(SDL_Rect) {ox + SCALE1(OPTION_PADDING),
                                         oy + SCALE1(j * BUTTON_SIZE) + text_y, 0, 0});
                        SDL_FreeSurface(text);
                    }
                }
            }
            else if (type == MENU_FIXED)
            {
                int32_t mw = screen->w - SCALE1(PADDING * 2);
                int32_t ox;
                int32_t oy;
                ox = SCALE1(PADDING);
                oy = ox;
                oy += SCALE1(PILL_SIZE);

                int32_t selected_row = selected - start;
                for (int32_t i = start; i < end; i++)
                {
                    int32_t j = i - start;
                    MenuItem *item = &items[i];
                    SDL_Color text_color = COLOR_WHITE;

                    if (j == selected_row)
                    {
                        GFX_blitPill(ASSET_OPTION, screen,
                                     &(SDL_Rect) {ox, oy + SCALE1(j * BUTTON_SIZE), mw, SCALE1(BUTTON_SIZE)});
                    }

                    if (item->value >= 0)
                    {
                        text =
                            TTF_RenderUTF8_Blended(font.tiny, item->values[item->value], COLOR_WHITE);
                        if (text != NULL)
                        {
                            int32_t text_y = GFX_textY(font.tiny, SCALE1(BUTTON_SIZE));
                            (void) SDL_BlitSurface(text, NULL, screen,
                                            &(SDL_Rect) {ox + mw - text->w - SCALE1(OPTION_PADDING),
                                                         oy + SCALE1(j * BUTTON_SIZE)
                                                             + text_y, 0, 0});
                            SDL_FreeSurface(text);
                        }
                    }

                    if (j == selected_row)
                    {
                        int32_t w = 0;
                        TTF_SizeUTF8(font.small, item->name, &w, NULL);
                        w += SCALE1(OPTION_PADDING * 2);
                        GFX_blitPill(ASSET_BUTTON, screen,
                                     &(SDL_Rect) {ox, oy + SCALE1(j * BUTTON_SIZE), w, SCALE1(BUTTON_SIZE)});
                        text_color = COLOR_BLACK;

                        if (item->desc != NULL)
                        {
                            desc = item->desc;
                        }
                    }
                    text = TTF_RenderUTF8_Blended(font.small, item->name, text_color);
                    if (text != NULL)
                    {
                        int32_t text_y = GFX_textY(font.small, SCALE1(BUTTON_SIZE));
                        (void) SDL_BlitSurface(
                            text, NULL, screen,
                            &(SDL_Rect) {ox + SCALE1(OPTION_PADDING),
                                         oy + SCALE1(j * BUTTON_SIZE) + text_y, 0, 0});
                        SDL_FreeSurface(text);
                    }
                }
            }
            else if ((type == MENU_VAR) || (type == MENU_INPUT))
            {
                int32_t mw = list->max_width;
                if (mw == 0)
                {
                    int32_t mrw = 0;
                    for (int32_t i = 0; i < count; i++)
                    {
                        MenuItem *item = &items[i];
                        int32_t w = 0;
                        int32_t lw = 0;
                        int32_t rw = 0;
                        TTF_SizeUTF8(font.small, item->name, &lw, NULL);

                        if ((mrw == 0) || (type != MENU_INPUT))
                        {
                            for (int32_t j = 0; item->values[j] != NULL; j++)
                            {
                                TTF_SizeUTF8(font.tiny, item->values[j], &rw, NULL);
                                if ((lw + rw) > w)
                                {
                                    w = lw + rw;
                                }
                                if (rw > mrw)
                                {
                                    mrw = rw;
                                }
                            }
                        }
                        else
                        {
                            w = lw + mrw;
                        }
                        w += SCALE1(OPTION_PADDING * 4);
                        if (w > mw)
                        {
                            mw = w;
                        }
                    }
                    (void) fflush(stdout);
                    mw = MIN(mw, screen->w - SCALE1(PADDING * 2));
                    list->max_width = mw;
                }

                int32_t ox = (screen->w - mw) / 2;
                int32_t oy = SCALE1(PADDING + PILL_SIZE);
                int32_t selected_row = selected - start;
                for (int32_t i = start; i < end; i++)
                {
                    int32_t j = i - start;
                    MenuItem *item = &items[i];
                    SDL_Color text_color = COLOR_WHITE;

                    if (j == selected_row)
                    {
                        GFX_blitPill(ASSET_OPTION, screen,
                                     &(SDL_Rect) {ox, oy + SCALE1(j * BUTTON_SIZE), mw, SCALE1(BUTTON_SIZE)});

                        int32_t w = 0;
                        TTF_SizeUTF8(font.small, item->name, &w, NULL);
                        w += SCALE1(OPTION_PADDING * 2);
                        GFX_blitPill(ASSET_BUTTON, screen,
                                     &(SDL_Rect) {ox, oy + SCALE1(j * BUTTON_SIZE), w, SCALE1(BUTTON_SIZE)});
                        text_color = COLOR_BLACK;

                        if (item->desc != NULL)
                        {
                            desc = item->desc;
                        }
                    }
                    text = TTF_RenderUTF8_Blended(font.small, item->name, text_color);
                    if (text != NULL)
                    {
                        int32_t text_y = GFX_textY(font.small, SCALE1(BUTTON_SIZE));
                        (void) SDL_BlitSurface(
                            text, NULL, screen,
                            &(SDL_Rect) {ox + SCALE1(OPTION_PADDING),
                                         oy + SCALE1(j * BUTTON_SIZE) + text_y, 0, 0});
                        SDL_FreeSurface(text);
                    }

                    if (await_input && (j == selected_row))
                    {
                    }
                    else if (item->value >= 0)
                    {
                        text =
                            TTF_RenderUTF8_Blended(font.tiny, item->values[item->value], COLOR_WHITE);
                        if (text != NULL)
                        {
                            int32_t text_y = GFX_textY(font.tiny, SCALE1(BUTTON_SIZE));
                            (void) SDL_BlitSurface(text, NULL, screen,
                                            &(SDL_Rect) {ox + mw - text->w - SCALE1(OPTION_PADDING),
                                                         oy + SCALE1(j * BUTTON_SIZE)
                                                             + text_y, 0, 0});
                            SDL_FreeSurface(text);
                        }
                    }
                    else
                    {
                    }
                }
            }
            else
            {
            }

            if (count > max_visible_options)
            {
#define SCROLL_WIDTH  24
#define SCROLL_HEIGHT 4
                int32_t ox = (screen->w - SCALE1(SCROLL_WIDTH)) / 2;
                int32_t oy = SCALE1((PILL_SIZE - SCROLL_HEIGHT) / 2);
                if (start > 0)
                {
                    GFX_blitAsset(ASSET_SCROLL_UP, NULL, screen, &(SDL_Rect) {ox, SCALE1(PADDING) + oy, 0, 0});
                }
                if (end < count)
                {
                    GFX_blitAsset(ASSET_SCROLL_DOWN, NULL, screen,
                                  &(SDL_Rect) {ox, screen->h - SCALE1(PADDING + PILL_SIZE + BUTTON_SIZE) + oy, 0, 0});
                }
            }

            if ((desc == NULL) && (list->desc != NULL))
            {
                desc = list->desc;
            }

            if (desc != NULL)
            {
                int32_t w;
                int32_t h;
                GFX_sizeText(font.tiny, desc, SCALE1(OPTION_DESC_LEADING), &w, &h);
                GFX_blitText(font.tiny, desc, SCALE1(OPTION_DESC_LEADING), COLOR_WHITE, screen,
                             &(SDL_Rect) {(screen->w - w) / 2, screen->h - SCALE1(PADDING) - h, w, h});
            }

            GFX_flip(screen);
            dirty = 0;
        }
        else
        {
            GFX_sync();
        }
        hdmimon();
    }

    frame->selected = selected;
    frame->start = start;
    frame->end = end;
    return next;
}

#define MENU_DEPTH 4

static void Menu_options(MenuList *root)
{
    MenuFrame stack[MENU_DEPTH];
    int32_t depth = 0;
    stack[0] = (MenuFrame) {.list = root, .selected = 0, .start = 0, .end = -1};
    while (depth >= 0)
    {
        MenuList *next = Menu_run(&stack[depth]);
        if (next != NULL)
        {
            if ((depth + 1) < MENU_DEPTH)
            {
                depth += 1;
                stack[depth] = (MenuFrame) {.list = next, .selected = 0, .start = 0, .end = -1};
            }
            else
            {
                LOG_warn("menu: submenus nested too deep\n");
            }
        }
        else
        {
            bool closing = true;
            while (closing && (depth >= 0))
            {
                MenuList *closed = stack[depth].list;
                depth -= 1;
                int32_t result = MENU_CALLBACK_NOP;
                if (closed->on_close != NULL)
                {
                    result = closed->on_close(closed);
                }
                closing = (result == MENU_CALLBACK_EXIT);
            }
        }
    }
}

#define MENU_FIXED_ONE 65536
static int32_t Menu_fixedInt(int32_t v)
{
    int32_t whole = v / MENU_FIXED_ONE;
    if ((v % MENU_FIXED_ONE) < 0)
    {
        whole -= 1;
    }
    return whole;
}
static void Menu_scale(const SDL_Surface *src, const SDL_Surface *dst)
{
    const uint16_t *s = src->pixels;
    uint16_t *d = dst->pixels;

    int32_t sw = src->w;
    int32_t sh = src->h;
    int32_t sp = src->pitch / FIXED_BPP;

    int32_t dw = dst->w;
    int32_t dh = dst->h;
    int32_t dp = dst->pitch / FIXED_BPP;

    int32_t rx = 0;
    int32_t ry = 0;
    int32_t rw = dw;
    int32_t rh = dh;

    int32_t scaling = screen_scaling;
    if ((scaling == SCALE_CROPPED) && (DEVICE_WIDTH == HDMI_WIDTH))
    {
        scaling = SCALE_NATIVE;
    }
    if (scaling == SCALE_NATIVE)
    {
        rx = renderer.dst_x;
        ry = renderer.dst_y;
        rw = renderer.src_w;
        rh = renderer.src_h;
        if (renderer.scale != 0)
        {
            rw *= renderer.scale;
            rh *= renderer.scale;
        }
        else
        {
            rw -= renderer.src_x * 2;
            rh -= renderer.src_y * 2;
            sw = rw;
            sh = rh;
        }

        if (dw == (DEVICE_WIDTH / 2))
        {
            rx /= 2;
            ry /= 2;
            rw /= 2;
            rh /= 2;
        }
    }
    else if (scaling == SCALE_CROPPED)
    {
        sw -= renderer.src_x * 2;
        sh -= renderer.src_y * 2;

        rx = renderer.dst_x;
        ry = renderer.dst_y;
        rw = sw * renderer.scale;
        rh = sh * renderer.scale;

        if (dw == (DEVICE_WIDTH / 2))
        {
            rx /= 2;
            ry /= 2;
            rw /= 2;
            rh /= 2;
        }
    }
    else
    {
    }

    if ((scaling == SCALE_ASPECT) || (rw > dw) || (rh > dh))
    {
        double fixed_aspect_ratio = ((double) DEVICE_WIDTH) / (double) DEVICE_HEIGHT;
        double core_milli = core.aspect_ratio * ASPECT_PRECISION;
        double fixed_milli = fixed_aspect_ratio * ASPECT_PRECISION;
        int32_t core_aspect = (int32_t) core_milli;
        int32_t fixed_aspect = (int32_t) fixed_milli;

        if (core_aspect > fixed_aspect)
        {
            rw = dw;
            double fit_h = (double) rw / core.aspect_ratio;
            rh = (int32_t) fit_h;
            rh += rh % 2;
        }
        else if (core_aspect < fixed_aspect)
        {
            rh = dh;
            double fit_w = (double) rh * core.aspect_ratio;
            rw = (int32_t) fit_w;
            rw += rw % 2;
            rw = (rw / 8) * 8;
        }
        else
        {
            rw = dw;
            rh = dh;
        }

        rx = (dw - rw) / 2;
        ry = (dh - rh) / 2;
    }

    int32_t mx = (sw * MENU_FIXED_ONE) / rw;
    int32_t my = (sh * MENU_FIXED_ONE) / rh;
    int32_t ox = (renderer.src_x * MENU_FIXED_ONE);
    int32_t sy = (renderer.src_y * MENU_FIXED_ONE);
    int32_t lr = -1;
    int32_t dr = ry * dp;

    for (int32_t dy = 0; dy < rh; dy++)
    {
        int32_t sr = Menu_fixedInt(sy) * sp;
        if (sr == lr)
        {
            for (int32_t x = 0; x < dp; x++)
            {
                d[dr + x] = d[(dr - dp) + x];
            }
        }
        else
        {
            int32_t sx = ox;
            for (int32_t dx = 0; dx < rw; dx++)
            {
                d[dr + rx + dx] = s[sr + Menu_fixedInt(sx)];
                sx += mx;
            }
        }
        lr = sr;
        sy += my;
        dr += dp;
    }
}

static void Menu_initState(void)
{
    if (exists(menu.slot_path) != 0)
    {
        menu.slot = getInt(menu.slot_path);
    }
    if (menu.slot == 8)
    {
        menu.slot = 0;
    }

    menu.save_exists = 0;
    menu.preview_exists = 0;
}
static void Menu_updateState(void)
{
    int32_t last_slot = state_slot;
    state_slot = menu.slot;

    char save_path[256];
    State_getPath(save_path, sizeof(save_path));

    state_slot = last_slot;

    (void) snprintf(menu.bmp_path, sizeof(menu.bmp_path), "%s/%s.%d.bmp", menu.minui_dir, game.name, menu.slot);
    (void) snprintf(menu.txt_path, sizeof(menu.txt_path), "%s/%s.%d.txt", menu.minui_dir, game.name, menu.slot);

    menu.save_exists = exists(save_path);
    menu.preview_exists = ((menu.save_exists != 0) && (exists(menu.bmp_path) != 0)) ? 1 : 0;
}
static void Menu_saveState(void)
{
    Menu_updateState();

    if (menu.total_discs != 0)
    {
        char *disc_path = menu.disc_paths[menu.disc];
        if (putFile(menu.txt_path, &disc_path[strlen(menu.base_path)]) == 0)
        {
            LOG_warn("can't save the disc for this slot: %s\n", menu.txt_path);
        }
    }

    SDL_Surface *bitmap = menu.bitmap;
    if (!bitmap)
    {
        bitmap = SDL_CreateRGBSurfaceFrom(renderer.src, renderer.true_w, renderer.true_h, FIXED_DEPTH, renderer.src_p,
                                          RGBA_MASK_565);
    }
    SDL_RWops *out = SDL_RWFromFile(menu.bmp_path, "wb");
    SDL_SaveBMP_RW(bitmap, out, 1);

    if (bitmap != menu.bitmap)
    {
        SDL_FreeSurface(bitmap);
    }

    state_slot = menu.slot;
    if (putInt(menu.slot_path, menu.slot) == 0)
    {
        LOG_warn("can't remember the save slot: %s\n", menu.slot_path);
    }
    State_write();
}
static void Menu_loadState(void)
{
    Menu_updateState();

    if (menu.save_exists != 0)
    {
        if (menu.total_discs != 0)
        {
            char slot_disc_name[256];
            getFile(menu.txt_path, slot_disc_name, sizeof(slot_disc_name));

            char slot_disc_path[256];
            if (slot_disc_name[0] == '/')
            {
                (void) snprintf(slot_disc_path, sizeof(slot_disc_path), "%s", slot_disc_name);
            }
            else
            {
                (void) snprintf(slot_disc_path, sizeof(slot_disc_path), "%s%s", menu.base_path, slot_disc_name);
            }

            const char *disc_path = menu.disc_paths[menu.disc];
            if (exactMatch(slot_disc_path, disc_path) == 0)
            {
                Game_changeDisc(slot_disc_path);
            }
        }

        state_slot = menu.slot;
        if (putInt(menu.slot_path, menu.slot) == 0)
        {
            LOG_warn("can't remember the save slot: %s\n", menu.slot_path);
        }
        State_read();
    }
}

static int32_t getAlias(char *path, char *alias, size_t alias_size)
{
    int32_t found = 0;
    char *tmp;
    char map_path[256];
    (void) snprintf(map_path, sizeof(map_path), "%s", path);
    tmp = strrchr(map_path, '/');
    if (tmp != NULL)
    {
        tmp = &tmp[1];
    (void) snprintf(tmp, roomFrom(map_path, sizeof(map_path), tmp), "map.txt");
    }
    char *file_name = strrchr(path, '/');
    if (file_name != NULL)
    {
        file_name = &file_name[1];
    }

    if (exists(map_path) != 0)
    {
        FILE *file = fopen(map_path, "r");
        if (file != NULL)
        {
            char line[256];
            while ((found == 0) && (fgets(line, sizeof(line), file) != NULL))
            {
                normalizeNewline(line);
                trimTrailingNewlines(line);
                if (strlen(line) == 0U)
                {
                    continue;
                }

                tmp = strchr(line, '\t');
                if (tmp != NULL)
                {
                    tmp[0] = '\0';
                    const char *key = line;
                    const char *value = &tmp[1];
                    if (exactMatch(file_name, key) != 0)
                    {
                        (void) snprintf(alias, alias_size, "%s", value);
                        found = 1;
                    }
                }
            }
            (void) fclose(file);
        }
    }
    return found;
}

#define PLAYTIME_SAVE_MS (5U * 60U * 1000U)
static struct
{
    char path[MAX_PATH];
    uint64_t ms;
    uint32_t last;
    uint32_t saved_at;
} playtime;

static void Playtime_save(void)
{
    if (playtime.path[0] != '\0')
    {
        char text[32];
        (void) snprintf(text, sizeof(text), "%" PRIu64 "\n", (uint64_t) (playtime.ms / MS_PER_SECOND));
        if (putFile(playtime.path, text) == 0)
        {
            LOG_error("play time: saving %s failed\n", playtime.path);
        }
        playtime.saved_at = SDL_GetTicks();
    }
}

static void Playtime_init(void)
{
    char dir[MAX_PATH];
    (void) snprintf(dir, sizeof(dir), SHARED_USERDATA_PATH "/.minui/playtime");
    (void) mkdir(dir, DIR_MODE);
    (void) snprintf(dir, sizeof(dir), SHARED_USERDATA_PATH "/.minui/playtime/%s", core.tag);
    if ((mkdir(dir, DIR_MODE) != 0) && (exists(dir) == 0))
    {
        LOG_warn("can't create %s: play time won't be saved\n", dir);
    }
    (void) snprintf(playtime.path, sizeof(playtime.path), "%s/%s.txt", dir, game.name);
    playtime.ms = 0;
    FILE *f = fopen(playtime.path, "r");
    if (f != NULL)
    {
        uint64_t seconds = 0;
        if (fscanf(f, "%" SCNu64, &seconds) == 1)
        {
            playtime.ms = (uint64_t) seconds * MS_PER_SECOND;
        }
        (void) fclose(f);
    }
    playtime.saved_at = SDL_GetTicks();
    playtime.last = playtime.saved_at;
}

static void Playtime_tick(void)
{
    uint32_t now = SDL_GetTicks();
    uint32_t elapsed = now - playtime.last;
    playtime.last = now;
    if (elapsed < MS_PER_SECOND)
    {
        playtime.ms += elapsed;
    }
    if ((now - playtime.saved_at) >= PLAYTIME_SAVE_MS)
    {
        Playtime_save();
    }
}

static void Playtime_resume(void)
{
    playtime.last = SDL_GetTicks();
}

static void Playtime_text(char *out, size_t size)
{
    uint64_t minutes = playtime.ms / MS_PER_MINUTE;
    if (minutes >= MINUTES_PER_HOUR)
    {
        (void) snprintf(out, size, "Played %" PRIu64 "h %02" PRIu64 "m", (uint64_t) (minutes / MINUTES_PER_HOUR),
                 (uint64_t) (minutes % MINUTES_PER_HOUR));
    }
    else if (minutes > 0U)
    {
        (void) snprintf(out, size, "Played %" PRIu64 "m", (uint64_t) minutes);
    }
    else
    {
        (void) snprintf(out, size, "Played <1m");
    }
}

static void Menu_loop(void)
{
    menu.bitmap = SDL_CreateRGBSurfaceFrom(renderer.src, renderer.true_w, renderer.true_h, FIXED_DEPTH, renderer.src_p,
                                           RGBA_MASK_565);

    SDL_Surface *backing = SDL_CreateRGBSurface(SDL_SWSURFACE, DEVICE_WIDTH, DEVICE_HEIGHT, FIXED_DEPTH, RGBA_MASK_565);
    if (!menu.bitmap || !backing)
    {
        LOG_error("menu: no memory for its surfaces\n");
        SDL_FreeSurface(menu.bitmap);
        menu.bitmap = NULL;
        SDL_FreeSurface(backing);
        show_menu = 0;
    }
    else
    {
        Menu_scale(menu.bitmap, backing);

        int32_t restore_w = screen->w;
        int32_t restore_h = screen->h;
        int32_t restore_p = screen->pitch;
        if ((restore_w != DEVICE_WIDTH) || (restore_h != DEVICE_HEIGHT))
        {
            screen = GFX_resize(DEVICE_WIDTH, DEVICE_HEIGHT, DEVICE_PITCH);
        }

        SRAM_write();
        RTC_write();
        Playtime_save();
        char playtime_text[32];
        Playtime_text(playtime_text, sizeof(playtime_text));
        if (!HAS_POWER_BUTTON)
        {
            PWR_enableSleep();
        }
        PWR_setCPUSpeed(CPU_SPEED_MENU);
        GFX_setVsync(VSYNC_STRICT);

        PWR_enableAutosleep();
        PAD_reset();

        char rom_name[256];
        getDisplayName(game.name, rom_name, sizeof(rom_name));
        (void) getAlias(game.path, rom_name, sizeof(rom_name));

        int32_t rom_disc = -1;
        char disc_name[16];
        if (menu.total_discs != 0)
        {
            rom_disc = menu.disc;
            (void) snprintf(disc_name, sizeof(disc_name), "Disc %i", menu.disc + 1);
        }

        int32_t selected = 0;
        Menu_initState();

        int32_t show_setting = 0;
        int32_t dirty = 1;

        SDL_Surface *preview = SDL_CreateRGBSurface(SDL_SWSURFACE, DEVICE_WIDTH / 2, DEVICE_HEIGHT / 2, FIXED_DEPTH,
                                                    RGBA_MASK_565);

        while (show_menu != 0)
        {
            GFX_startFrame();
            uint32_t now = SDL_GetTicks();

            PAD_poll();

            if (PAD_justPressed(BTN_UP) != 0)
            {
                selected -= 1;
                if (selected < 0)
                {
                    selected += MENU_ITEM_COUNT;
                }
                dirty = 1;
            }
            else if (PAD_justPressed(BTN_DOWN) != 0)
            {
                selected += 1;
                if (selected >= MENU_ITEM_COUNT)
                {
                    selected -= MENU_ITEM_COUNT;
                }
                dirty = 1;
            }
            else if (PAD_justPressed(BTN_LEFT) != 0)
            {
                if ((menu.total_discs > 1) && (selected == ITEM_CONT))
                {
                    menu.disc -= 1;
                    if (menu.disc < 0)
                    {
                        menu.disc += menu.total_discs;
                    }
                    dirty = 1;
                    (void) snprintf(disc_name, sizeof(disc_name), "Disc %i", menu.disc + 1);
                }
                else if ((selected == ITEM_SAVE) || (selected == ITEM_LOAD))
                {
                    menu.slot -= 1;
                    if (menu.slot < 0)
                    {
                        menu.slot += MENU_SLOT_COUNT;
                    }
                    dirty = 1;
                }
                else
                {
                }
            }
            else if (PAD_justPressed(BTN_RIGHT) != 0)
            {
                if ((menu.total_discs > 1) && (selected == ITEM_CONT))
                {
                    menu.disc += 1;
                    if (menu.disc == menu.total_discs)
                    {
                        menu.disc -= menu.total_discs;
                    }
                    dirty = 1;
                    (void) snprintf(disc_name, sizeof(disc_name), "Disc %i", menu.disc + 1);
                }
                else if ((selected == ITEM_SAVE) || (selected == ITEM_LOAD))
                {
                    menu.slot += 1;
                    if (menu.slot >= MENU_SLOT_COUNT)
                    {
                        menu.slot -= MENU_SLOT_COUNT;
                    }
                    dirty = 1;
                }
                else
                {
                }
            }
            else
            {
            }

            if ((dirty != 0) && ((selected == ITEM_SAVE) || (selected == ITEM_LOAD)))
            {
                Menu_updateState();
            }

            bool tapped_menu = (PAD_tappedMenu(now) != 0);
            if ((PAD_justPressed(BTN_B) != 0) || ((BTN_WAKE != BTN_MENU) && tapped_menu))
            {
                show_menu = 0;
            }
            else if (PAD_justPressed(BTN_A) != 0)
            {
                switch (selected)
                {
                    case ITEM_CONT:
                        if ((menu.total_discs != 0) && (rom_disc != menu.disc))
                        {
                            char *disc_path = menu.disc_paths[menu.disc];
                            Game_changeDisc(disc_path);
                        }
                        show_menu = 0;
                        break;

                    case ITEM_SAVE:
                    {
                        Menu_saveState();
                        show_menu = 0;
                    }
                    break;
                    case ITEM_LOAD:
                    {
                        Menu_loadState();
                        show_menu = 0;
                    }
                    break;
                    case ITEM_OPTS:
                    {
                        if (simple_mode != 0)
                        {
                            core.reset();
                            show_menu = 0;
                        }
                        else
                        {
                            int32_t old_scaling = screen_scaling;
                            int32_t old_bezel = screen_bezel;
                            Menu_options(&options_menu);
                            if (core_restart != 0)
                            {
                                show_menu = 0;
                                quit = 1;
                                break;
                            }
                            if ((screen_scaling != old_scaling) || (screen_bezel != old_bezel))
                            {
                                selectScaler(renderer.true_w, renderer.true_h, renderer.src_p);

                                restore_w = screen->w;
                                restore_h = screen->h;
                                restore_p = screen->pitch;
                                screen = GFX_resize(DEVICE_WIDTH, DEVICE_HEIGHT, DEVICE_PITCH);

                                (void) SDL_FillRect(backing, NULL, 0);
                                Menu_scale(menu.bitmap, backing);
                            }
                            dirty = 1;
                        }
                    }
                    break;
                    case ITEM_QUIT:
                        show_menu = 0;
                        quit = 1;
                        break;
                    default:
                        break;
                }
                if (!show_menu)
                {
                    break;
                }
            }
            else
            {
            }

            PWR_update(&dirty, &show_setting, &Menu_beforeSleep, &Menu_afterSleep);

            if (dirty != 0)
            {
                GFX_clear(screen);

                (void) SDL_BlitSurface(backing, NULL, screen, NULL);
                (void) SDL_BlitSurface(menu.overlay, NULL, screen, NULL);

                int32_t oy;
                int32_t ow = GFX_blitHardwareGroup(screen, show_setting);
                int32_t max_width = screen->w - SCALE1(PADDING * 2) - ow;

                char display_name[256];
                int32_t text_width =
                    GFX_truncateText(font.large, rom_name, display_name, sizeof(display_name), max_width,
                                     SCALE1(BUTTON_PADDING * 2));
                max_width = MIN(max_width, text_width);

                SDL_Surface *text;
                text = TTF_RenderUTF8_Blended(font.large, display_name, COLOR_WHITE);
                GFX_blitPill(ASSET_BLACK_PILL, screen,
                             &(SDL_Rect) {SCALE1(PADDING), SCALE1(PADDING), max_width, SCALE1(PILL_SIZE)});
                if (text != NULL)
                {
                    int32_t text_y = SCALE1(PADDING) + GFX_textY(font.large, SCALE1(PILL_SIZE));
                    (void) SDL_BlitSurface(text, &(SDL_Rect) {0, 0, max_width - SCALE1(BUTTON_PADDING * 2), text->h}, screen,
                                    &(SDL_Rect) {SCALE1(PADDING + BUTTON_PADDING), text_y, 0, 0});
                    SDL_FreeSurface(text);
                }

                if ((show_setting != 0) && (GetHDMI() == 0))
                {
                    GFX_blitHardwareHints(screen, show_setting);
                }
                else
                {
                    (void) GFX_blitButtonGroup((const char *[]) {(BTN_SLEEP == BTN_POWER) ? "POWER" : "MENU", "SLEEP", NULL}, 0,
                                        screen, 0);
                }
                (void) GFX_blitButtonGroup((const char *[]) {"B", "BACK", "A", "OKAY", NULL}, 1, screen, 1);

                oy = (((DEVICE_HEIGHT / FIXED_SCALE) - (PADDING * 2)) - (MENU_ITEM_COUNT * PILL_SIZE)) / 2;
                for (int32_t i = 0; i < MENU_ITEM_COUNT; i++)
                {
                    const char *item = menu.items[i];
                    SDL_Color text_color = COLOR_WHITE;

                    if (i == selected)
                    {
                        if ((menu.total_discs > 1) && (i == ITEM_CONT))
                        {
                            GFX_blitPill(ASSET_DARK_GRAY_PILL, screen,
                                         &(SDL_Rect) {SCALE1(PADDING), SCALE1(oy + PADDING),
                                                      screen->w - SCALE1(PADDING * 2), SCALE1(PILL_SIZE)});
                            text = TTF_RenderUTF8_Blended(font.large, disc_name, COLOR_WHITE);
                            if (text != NULL)
                            {
                                int32_t text_y = GFX_textY(font.large, SCALE1(PILL_SIZE));
                                (void) SDL_BlitSurface(text, NULL, screen,
                                                &(SDL_Rect) {screen->w - SCALE1(PADDING + BUTTON_PADDING) - text->w,
                                                             SCALE1(oy + PADDING)
                                                                 + text_y, 0, 0});
                                SDL_FreeSurface(text);
                            }
                        }

                        TTF_SizeUTF8(font.large, item, &ow, NULL);
                        ow += SCALE1(BUTTON_PADDING * 2);

                        GFX_blitPill(
                            ASSET_WHITE_PILL, screen,
                            &(SDL_Rect) {SCALE1(PADDING), SCALE1(oy + PADDING + (i * PILL_SIZE)), ow, SCALE1(PILL_SIZE)});
                        text_color = COLOR_BLACK;
                    }
                    else
                    {
                        text = TTF_RenderUTF8_Blended(font.large, item, COLOR_BLACK);
                        if (text != NULL)
                        {
                            int32_t text_y = GFX_textY(font.large, SCALE1(PILL_SIZE));
                            (void) SDL_BlitSurface(text, NULL, screen,
                                            &(SDL_Rect) {SCALE1(2 + PADDING + BUTTON_PADDING),
                                                         SCALE1(1 + PADDING + oy + (i * PILL_SIZE))
                                                             + text_y, 0, 0});
                            SDL_FreeSurface(text);
                        }
                    }

                    text = TTF_RenderUTF8_Blended(font.large, item, text_color);
                    if (text != NULL)
                    {
                        int32_t text_y = GFX_textY(font.large, SCALE1(PILL_SIZE));
                        (void) SDL_BlitSurface(
                            text, NULL, screen,
                            &(SDL_Rect) {SCALE1(PADDING + BUTTON_PADDING),
                                         SCALE1(oy + PADDING + (i * PILL_SIZE))
                                             + text_y, 0, 0});
                        SDL_FreeSurface(text);
                    }
                }

                if ((selected != ITEM_SAVE) && (selected != ITEM_LOAD))
                {
                    text = TTF_RenderUTF8_Blended(font.medium, playtime_text, COLOR_LIGHT_TEXT);
                    if (text != NULL)
                    {
                        int32_t text_y = GFX_textY(font.medium, SCALE1(PILL_SIZE));
                        (void) SDL_BlitSurface(text, NULL, screen,
                                        &(SDL_Rect) {screen->w - SCALE1(PADDING + BUTTON_PADDING) - text->w,
                                                     SCALE1(oy + PADDING + ((MENU_ITEM_COUNT - 1) * PILL_SIZE))
                                                         + text_y, 0, 0});
                        SDL_FreeSurface(text);
                    }
                }

                if ((selected == ITEM_SAVE) || (selected == ITEM_LOAD))
                {
    #define WINDOW_RADIUS     4
    #define PAGINATION_HEIGHT 6
                    int32_t hw = DEVICE_WIDTH / 2;
                    int32_t hh = DEVICE_HEIGHT / 2;
                    int32_t pw = hw + SCALE1(WINDOW_RADIUS * 2);
                    int32_t ph = hh + SCALE1((WINDOW_RADIUS * 2) + PAGINATION_HEIGHT + WINDOW_RADIUS);
                    int32_t ox = DEVICE_WIDTH - pw - SCALE1(PADDING);
                    oy = (DEVICE_HEIGHT - ph) / 2;

                    GFX_blitRect(ASSET_STATE_BG, screen, &(SDL_Rect) {ox, oy, pw, ph});
                    ox += SCALE1(WINDOW_RADIUS);
                    oy += SCALE1(WINDOW_RADIUS);

                    if (menu.preview_exists != 0)
                    {
                        SDL_Surface *bmp = IMG_Load(menu.bmp_path);
                        SDL_Surface *raw_preview = bmp ? SDL_ConvertSurface(bmp, screen->format, SDL_SWSURFACE) : NULL;

                        if (raw_preview && preview)
                        {
                            (void) SDL_FillRect(preview, NULL, 0);
                            Menu_scale(raw_preview, preview);
                            (void) SDL_BlitSurface(preview, NULL, screen, &(SDL_Rect) {ox, oy, 0, 0});
                        }
                        SDL_FreeSurface(raw_preview);
                        SDL_FreeSurface(bmp);
                    }
                    else
                    {
                        SDL_Rect preview_rect = {ox, oy, hw, hh};
                        (void) SDL_FillRect(screen, &preview_rect, 0);
                        if (menu.save_exists != 0)
                        {
                            GFX_blitMessage(font.large, "No Preview", screen, &preview_rect);
                        }
                        else
                        {
                            GFX_blitMessage(font.large, "Empty Slot", screen, &preview_rect);
                        }
                    }

                    ox += (pw - SCALE1(MENU_SLOT_DOT_PITCH * MENU_SLOT_COUNT)) / 2;
                    oy += hh + SCALE1(WINDOW_RADIUS);
                    for (int32_t i = 0; i < MENU_SLOT_COUNT; i++)
                    {
                        if (i == menu.slot)
                        {
                            GFX_blitAsset(ASSET_PAGE, NULL, screen, &(SDL_Rect) {ox + SCALE1(i * 15), oy, 0, 0});
                        }
                        else
                        {
                            GFX_blitAsset(ASSET_DOT, NULL, screen,
                                          &(SDL_Rect) {ox + SCALE1(i * 15) + 4, oy + SCALE1(2), 0, 0});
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
            hdmimon();
        }

        SDL_FreeSurface(preview);

        PAD_reset();

        GFX_clearAll();

        if (!quit)
        {
            if ((restore_w != DEVICE_WIDTH) || (restore_h != DEVICE_HEIGHT))
            {
                screen = GFX_resize(restore_w, restore_h, restore_p);
            }
            GFX_clear(screen);
            int32_t true_w = renderer.true_w;
            int32_t true_h = renderer.true_h;
            int32_t src_p = renderer.src_p;
            if ((true_w >= 0) && (true_h >= 0) && (src_p >= 0))
            {
                video_refresh_callback(renderer.src, (uint32_t) true_w, (uint32_t) true_h, (size_t) src_p);
            }

            setOverclock(overclock);

            GFX_setVsync(prevent_tearing);
            if (!HAS_POWER_BUTTON)
            {
                PWR_disableSleep();
            }

            if (thread_video)
            {
                (void) pthread_mutex_lock(&core_mx);
                should_run_core = 1;
                (void) pthread_mutex_unlock(&core_mx);
            }
        }
        else if (exists(NOUI_PATH) != 0)
        {
            PWR_powerOff();
        }
        else
        {
        }

        SDL_FreeSurface(menu.bitmap);
        menu.bitmap = NULL;
        SDL_FreeSurface(backing);
        PWR_disableAutosleep();
    }
}

static int32_t getUsage(void)
{
    uint32_t ticks = 0;
    FILE *file = fopen("/proc/self/stat", "r");
    if ((file != NULL) &&
        (fscanf(file, "%*d %*s %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %u", &ticks) != 0))
    {
        int32_t ticksps = sysconf(_SC_CLK_TCK);

        if (ticksps > 0)
        {
            ticks = (ticks * PERCENT) / (uint32_t) ticksps;
        }
        else if (ticksps < 0)
        {
            ticks = 0U;
        }
        else
        {
        }
    }

    if (file != NULL)
    {
        (void) fclose(file);
    }

    int32_t usage = INT32_MAX;
    if (ticks <= (uint32_t) INT32_MAX)
    {
        usage = (int32_t) ticks;
    }
    return usage;
}

static void trackFPS(void)
{
    static int32_t cpu_ticks = 0;
    cpu_ticks += 1;
    uint32_t now = SDL_GetTicks();
    uint32_t elapsed_ms = now - sec_start;
    if (elapsed_ms >= MS_PER_SECOND)
    {
        static int32_t use_ticks = 0;
        static int32_t last_use_ticks = 0;
        double last_time = (double) elapsed_ms / (double) MS_PER_SECOND;
        fps_double = (double) fps_ticks / last_time;
        cpu_double = (double) cpu_ticks / last_time;
        use_ticks = getUsage();
        if ((use_ticks != 0) && (last_use_ticks != 0))
        {
            int32_t used_ticks = use_ticks - last_use_ticks;
            use_double = (double) used_ticks / last_time;
        }
        last_use_ticks = use_ticks;
        sec_start = now;
        cpu_ticks = 0;
        fps_ticks = 0;
    }
}

static void limitFF(void)
{
    static uint64_t ff_frame_time = 0;
    static uint64_t last_time = 0;
    static int32_t last_max_speed = -1;
    if (last_max_speed != max_ff_speed)
    {
        last_max_speed = max_ff_speed;
        int32_t speed = max_ff_speed + 1;
        double frame_us = (double) MICROSECONDS_PER_SECOND / (core.fps * (double) speed);
        ff_frame_time = (uint64_t) frame_us;
    }

    uint64_t now = getMicroseconds();
    bool paced = false;
    if (fast_forward && (max_ff_speed != 0))
    {
        if (last_time == 0U)
        {
            last_time = now;
        }
        uint64_t elapsed_us = now - last_time;
        if ((elapsed_us > 0U) && (elapsed_us < FF_ELAPSED_MAX_US))
        {
            if (elapsed_us < ff_frame_time)
            {
                uint64_t delay_ms = (ff_frame_time - elapsed_us) / MICROSECONDS_PER_MS;
                if ((delay_ms > 0U) && (delay_ms < FF_DELAY_MAX_MS))
                {
                    SDL_Delay((uint32_t) delay_ms);
                }
            }
            last_time += ff_frame_time;
            paced = true;
        }
    }
    if (!paced)
    {
        last_time = now;
    }
}

static void *coreThread(void *arg)
{
    (void) arg;
    GFX_clearAll();
    GFX_flip(screen);

    while (!quit)
    {
        int32_t run = 0;
        (void) pthread_mutex_lock(&core_mx);
        run = should_run_core;
        (void) pthread_mutex_unlock(&core_mx);

        if (run != 0)
        {
            runCoreFrame(1);
            limitFF();
            trackFPS();
        }
    }
    pthread_exit(NULL);
}

static int32_t screen_unthrottled = 0;

static int64_t monotonicMicros(void)
{
    struct timespec ts;
    (void) clock_gettime(CLOCK_MONOTONIC, &ts);
    int64_t nsec_us = (int64_t) ts.tv_nsec / NANOSECONDS_PER_MICROSECOND;
    return ((int64_t) ts.tv_sec * (int64_t) MICROSECONDS_PER_SECOND) + nsec_us;
}

static void paceFrame(int32_t force_timer)
{
    static int64_t start = 0;
    static int64_t last_frame_at = 0;

    int64_t now = monotonicMicros();
    if (fast_forward || (core.fps <= 0.0))
    {
        start = 0;
        last_frame_at = 0;
    }
    else
    {
        bool use_timer = (force_timer != 0) || (core_sync == 0) || (screen_unthrottled != 0);
        if (!use_timer)
        {
            if (last_frame_at != 0)
            {
                int64_t dt = now - last_frame_at;
                if ((dt > 0) && (dt < SCREEN_DT_MAX_US))
                {
                    static double screen_fps = SCREEN_FPS;
                    static int32_t fast_frames = 0;
                    double fps = (double) MICROSECONDS_PER_SECOND / (double) dt;
                    screen_fps += (fps - screen_fps) * SCREEN_FPS_SMOOTHING;
                    SND_setRateCorrection(screen_fps / core.fps);
                    if (screen_fps > (core.fps * SCREEN_UNTHROTTLED_RATIO))
                    {
                        if (++fast_frames > SCREEN_UNTHROTTLED_FRAMES)
                        {
                            screen_unthrottled = 1;
                            LOG_info("Screen sync: running at %.1f fps for a core at %.1f, vsync isn't throttling; pacing "
                                     "by timer\n",
                                     screen_fps, core.fps);
                        }
                    }
                    else
                    {
                        fast_frames = 0;
                    }
                }
            }
            last_frame_at = now;
        }
        else
        {
            static int64_t index = 0;
            static double last_fps = 0.0;
            SND_setRateCorrection(1.0);

            double period_us = (double) MICROSECONDS_PER_SECOND / core.fps;
            int64_t period = (int64_t) period_us;
            if ((start == 0) || !((core.fps >= last_fps) && (core.fps <= last_fps)))
            {
                start = now;
                index = 0;
                last_fps = core.fps;
            }
            else
            {
                index += 1;
                int64_t due = start + (index * period);
                int64_t offset = now - due;
                if ((offset > (PACE_RESYNC_PERIODS * period)) || (offset < (-PACE_RESYNC_PERIODS * period)))
                {
                    start = now;
                    index = 0;
                }
                else if (offset < 0)
                {
                    int64_t due_s = due / (int64_t) MICROSECONDS_PER_SECOND;
                    int32_t due_us = (int32_t) (due % (int64_t) MICROSECONDS_PER_SECOND);
                    struct timespec ts = {(time_t) due_s, due_us * NANOSECONDS_PER_MICROSECOND};
                    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR)
                    {
                    }
                }
                else
                {
                }
            }
        }
    }
}

static void runCoreFrame(int32_t force_timer)
{
    if ((core.audio_buffer_status != NULL) && !fast_forward)
    {
        int32_t occupancy = SND_getBufferOccupancy();
        core.audio_buffer_status(true, occupancy, occupancy < AUDIO_UNDERRUN_PCT);
    }
    bool timer = !fast_forward && ((force_timer != 0) || (core_sync == 0) || (screen_unthrottled != 0));
    GFX_setTimerPaced(timer ? 1 : 0);
    core.run();
    GFX_setTimerPaced(0);
    paceFrame(force_timer);
}

static void onTerm(int32_t sig)
{
    (void) sig;
    quit = 1;
    show_menu = 0;
}

int main(int32_t argc, char *argv[])
{
    int32_t status = EXIT_SUCCESS;
    if (argc < 3)
    {
        status = EXIT_FAILURE;
    }
    else
    {
        static pthread_t core_pt;
        LOG_info("MinArch\n");

        setOverclock(overclock);

        char core_path[MAX_PATH];
        char rom_path[MAX_PATH];
        char tag_name[MAX_PATH];

        (void) snprintf(core_path, sizeof(core_path), "%s", argv[1]);
        (void) snprintf(rom_path, sizeof(rom_path), "%s", argv[2]);
        getEmuName(rom_path, tag_name, sizeof(tag_name));

        LOG_info("rom_path: %s\n", rom_path);

        errno = 0;
        if (signal(SIGTERM, &onTerm) == SIG_ERR)
        {
            LOG_warn("no SIGTERM handler: a force quit won't save\n");
        }

        screen = GFX_init(MODE_MENU);
        PAD_init();
        DEVICE_WIDTH = screen->w;
        DEVICE_HEIGHT = screen->h;
        DEVICE_PITCH = screen->pitch;

        PWR_init();
        if (!HAS_POWER_BUTTON)
        {
            PWR_disableSleep();
        }

        Core_open(core_path, tag_name);
        Game_open(rom_path);
        if (game.is_open)
        {
            simple_mode = exists(SIMPLE_MODE_PATH);

            Config_load();
            Config_init();
            Config_readOptions();
            setOverclock(overclock);
            GFX_setVsync(prevent_tearing);

            Core_init();

            options_menu.items[1].desc = core.version;

            Core_load();
            Input_init(NULL);
            Config_readOptions();
            Config_readControls();
            Config_free();

            SND_init(core.sample_rate, core.fps);
            InitSettings();
            Menu_init();
            State_resume();
            Menu_initState();
            Playtime_init();

            if (thread_video)
            {
                core_mx = (pthread_mutex_t) PTHREAD_MUTEX_INITIALIZER;
                core_rq = (pthread_cond_t) PTHREAD_COND_INITIALIZER;
                if (pthread_create(&core_pt, NULL, &coreThread, NULL) != 0)
                {
                    LOG_error("can't start the core thread: running it on the main thread\n");
                    thread_video = false;
                }
            }

            PWR_disableAutosleep();

            GFX_clearAll();
            GFX_flip(screen);

            sec_start = SDL_GetTicks();
            while (!quit)
            {
                GFX_startFrame();
                Playtime_tick();

                if (!thread_video)
                {
                    runCoreFrame(0);
                    limitFF();
                    trackFPS();
                }

                bool quitting = (quit != 0);
                if (thread_video && !quitting)
                {
                    (void) pthread_mutex_lock(&core_mx);
                    (void) pthread_cond_wait(&core_rq, &core_mx);

                    if (backbuffer != NULL)
                    {
                        video_refresh_callback_main(backbuffer->pixels, backbuffer->w, backbuffer->h, backbuffer->pitch);
                        GFX_flip(screen);
                    }
                    core_rq = (pthread_cond_t) PTHREAD_COND_INITIALIZER;
                    (void) pthread_mutex_unlock(&core_mx);
                }

                if (show_menu != 0)
                {
                    Menu_loop();
                    Playtime_resume();
                }

                if (toggle_thread)
                {
                    toggle_thread = false;
                    if (was_threaded && !thread_video)
                    {
                        was_threaded = false;
                        thread_video = !thread_video;
                    }
                    thread_video = !thread_video;
                    if (thread_video)
                    {
                        core_mx = (pthread_mutex_t) PTHREAD_MUTEX_INITIALIZER;
                        core_rq = (pthread_cond_t) PTHREAD_COND_INITIALIZER;
                        if (pthread_create(&core_pt, NULL, &coreThread, NULL) != 0)
                        {
                            LOG_error("can't start the core thread: running it on the main thread\n");
                            thread_video = false;
                        }
                    }
                    else
                    {
                        (void) pthread_cancel(core_pt);
                        (void) pthread_join(core_pt, NULL);

                        GFX_clearAll();
                        GFX_flip(screen);
                    }
                }

                hdmimon();
            }

            Playtime_save();
            Menu_quit();
            QuitSettings();
        }

        Game_close();
        Core_unload();

        Core_quit();
        Core_close();

        Config_quit();

        PWR_quit();
        SND_quit();
        PAD_quit();
        GFX_quit();

        buffer_dealloc();
    }
    return status;
}
