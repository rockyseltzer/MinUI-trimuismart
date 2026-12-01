// api: graphics, input, power, sound and logging shared by every program
// (implemented in api.c, on top of the platform layer).

#ifndef API_H
#define API_H
#include <stdbool.h>
#include <stdint.h>

#include "defines.h"
#include "platform.h"
#include "scaler.h"
#include "sdl.h"

enum
{
    LOG_DEBUG = 0,
    LOG_INFO,
    LOG_WARN,
    LOG_ERROR,
};

#define LOG_info(fmt, ...)  LOG_note(LOG_INFO, fmt, ##__VA_ARGS__)
#define LOG_warn(fmt, ...)  LOG_note(LOG_WARN, fmt, ##__VA_ARGS__)
#define LOG_error(fmt, ...) LOG_note(LOG_ERROR, fmt, ##__VA_ARGS__)
void LOG_note(int32_t level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#define PAGE_COUNT 2
#ifndef PAGE_SCALE
#define PAGE_SCALE 3
#endif
#define PAGE_WIDTH  (FIXED_WIDTH * PAGE_SCALE)
#define PAGE_HEIGHT (FIXED_HEIGHT * PAGE_SCALE)
#define PAGE_PITCH  (PAGE_WIDTH * FIXED_BPP)
#define PAGE_SIZE   (PAGE_PITCH * PAGE_HEIGHT)

#ifndef PLAT_PAGE_BPP
#define PLAT_PAGE_BPP FIXED_BPP
#endif

#define RGBA_MASK_AUTO 0x0, 0x0, 0x0, 0x0
#define RGBA_MASK_565  0xF800, 0x07E0, 0x001F, 0x0000

#define FALLBACK_IMPLEMENTATION __attribute__((weak))

extern uint32_t RGB_BLACK;
extern uint32_t RGB_DARK_GRAY;

enum
{
    ASSET_WHITE_PILL,
    ASSET_BLACK_PILL,
    ASSET_DARK_GRAY_PILL,
    ASSET_OPTION,
    ASSET_BUTTON,
    ASSET_PAGE_BG,
    ASSET_STATE_BG,
    ASSET_PAGE,
    ASSET_BAR,
    ASSET_BAR_BG,
    ASSET_BAR_BG_MENU,
    ASSET_UNDERLINE,
    ASSET_DOT,
    ASSET_HOLE,

    ASSET_COLORS,

    ASSET_BRIGHTNESS,
    ASSET_VOLUME_MUTE,
    ASSET_VOLUME,
    ASSET_BATTERY,
    ASSET_BATTERY_LOW,
    ASSET_BATTERY_FILL,
    ASSET_BATTERY_FILL_LOW,
    ASSET_BATTERY_BOLT,

    ASSET_SCROLL_UP,
    ASSET_SCROLL_DOWN,

    ASSET_WIFI,
    ASSET_BLUETOOTH,

    ASSET_COUNT,
};

typedef struct
{
    TTF_Font *large;
    TTF_Font *medium;
    TTF_Font *small;
    TTF_Font *tiny;
} GFX_Fonts;
extern GFX_Fonts font;

enum
{
    SHARPNESS_SHARP,
    SHARPNESS_CRISP,
    SHARPNESS_SOFT,
};

enum
{
    EFFECT_NONE,
    EFFECT_LINE,
    EFFECT_GRID,
    EFFECT_COUNT,
};

typedef struct
{
    void *src;
    void *dst;
    void *blit;
    double aspect;
    int32_t scale;

    int32_t true_w;
    int32_t true_h;

    int32_t src_x;
    int32_t src_y;
    int32_t src_w;
    int32_t src_h;
    int32_t src_p;

    int32_t dst_x;
    int32_t dst_y;
    int32_t dst_w;
    int32_t dst_h;
    int32_t dst_p;
} GFX_Renderer;

enum
{
    MODE_MAIN,
    MODE_MENU,
};

SDL_Surface *GFX_init(int32_t mode);
#define GFX_resize PLAT_resizeVideo
void GFX_setMode(int32_t mode);

#define GFX_clear    PLAT_clearVideo
#define GFX_clearAll PLAT_clearAll

void GFX_startFrame(void);
void GFX_flip(SDL_Surface *screen);
void GFX_setTimerPaced(int32_t enabled);
#define GFX_supportsOverscan PLAT_supportsOverscan
void GFX_sync(void);
void GFX_quit(void);

enum
{
    VSYNC_OFF = 0,
    VSYNC_LENIENT,
    VSYNC_STRICT,
};

void GFX_setVsync(int32_t vsync);

int32_t GFX_truncateText(TTF_Font *ttf, const char *in_name, char *out_name, size_t out_size, int32_t max_width,
                     int32_t padding);
int32_t GFX_wrapText(TTF_Font *ttf, char *str, int32_t max_width, int32_t max_lines);

#define GFX_getScaler    PLAT_getScaler
#define GFX_blitRenderer PLAT_blitRenderer

void GFX_blitAsset(int32_t asset, const SDL_Rect *src_rect, SDL_Surface *dst, SDL_Rect *dst_rect);
void GFX_blitPill(int32_t asset, SDL_Surface *dst, const SDL_Rect *dst_rect);
void GFX_blitRect(int32_t asset, SDL_Surface *dst, const SDL_Rect *dst_rect);
int32_t GFX_textY(TTF_Font *ttf, int32_t box_h);
void GFX_blitCentered(SDL_Surface *text, SDL_Surface *dst, int32_t bx, int32_t by, int32_t bw, int32_t bh, int32_t single);
void GFX_blitMessage(TTF_Font *ttf, const char *msg, SDL_Surface *dst, const SDL_Rect *dst_rect);

int32_t GFX_blitHardwareGroup(SDL_Surface *dst, int32_t show_setting);
void GFX_blitHardwareHints(SDL_Surface *dst, int32_t show_setting);
int32_t GFX_blitButtonGroup(const char **pairs, int32_t primary, SDL_Surface *dst, int32_t align_right);

void GFX_sizeText(TTF_Font *ttf, const char *str, int32_t leading, int32_t *w, int32_t *h);
void GFX_blitText(TTF_Font *ttf, const char *str, int32_t leading, SDL_Color color, SDL_Surface *dst, const SDL_Rect *dst_rect);

typedef struct
{
    int16_t left;
    int16_t right;
} SND_Frame;

void SND_init(double sample_rate, double frame_rate);
size_t SND_batchSamples(const SND_Frame *frames, size_t frame_count);
void SND_setRateCorrection(double ratio);
int32_t SND_getBufferOccupancy(void);
void SND_quit(void);

typedef struct
{
    int16_t x;
    int16_t y;
} PAD_Axis;
typedef struct
{
    uint32_t is_pressed;
    uint32_t just_pressed;
    uint32_t just_released;
    uint32_t just_repeated;
    uint32_t repeat_at[BTN_ID_COUNT];
    PAD_Axis laxis;
    PAD_Axis raxis;
} PAD_Context;
extern PAD_Context pad;

#define PAD_REPEAT_DELAY    300U
#define PAD_REPEAT_INTERVAL 100U

#define PAD_init PLAT_initInput
#define PAD_quit PLAT_quitInput
#define PAD_poll PLAT_pollInput
#define PAD_wake PLAT_shouldWake

void PAD_reset(void);
int32_t PAD_anyPressed(void);
int32_t PAD_anyJustReleased(void);

int32_t PAD_justPressed(uint32_t btn);
int32_t PAD_isPressed(uint32_t btn);
int32_t PAD_justReleased(uint32_t btn);
int32_t PAD_justRepeated(uint32_t btn);

int32_t PAD_tappedMenu(uint32_t now);

#define BRIGHTNESS_BUTTON_LABEL "+ -"

typedef void PWR_callback_t(void);
void PWR_init(void);
void PWR_quit(void);

int32_t PWR_ignoreSettingInput(uint32_t btn, int32_t show_setting);
void PWR_update(int32_t *dirty_ptr, int32_t *show_setting_ptr, PWR_callback_t *before_sleep, PWR_callback_t *after_sleep);

void PWR_powerOff(void);
int32_t PWR_isPoweringOff(void);

void PWR_disableSleep(void);
void PWR_enableSleep(void);

void PWR_disableAutosleep(void);
void PWR_enableAutosleep(void);

enum
{
    CPU_SPEED_MENU,
    CPU_SPEED_OFF,
    CPU_SPEED_AUTO,
    CPU_SPEED_ENHANCED,
    CPU_SPEED_UNLEASHED,
};
#define PWR_setCPUSpeed PLAT_setCPUSpeed

void PLAT_initInput(void);
void PLAT_quitInput(void);
void PLAT_pollInput(void);
int32_t PLAT_shouldWake(void);

SDL_Surface *PLAT_initVideo(void);
void PLAT_quitVideo(void);
void PLAT_clearVideo(SDL_Surface *screen);
void PLAT_clearAll(void);
void PLAT_setVsync(int32_t vsync);
SDL_Surface *PLAT_resizeVideo(int32_t w, int32_t h, int32_t pitch);
void PLAT_vsync(uint32_t remaining);
scaler_t *PLAT_getScaler(const GFX_Renderer *renderer);
void PLAT_blitRenderer(GFX_Renderer *renderer);
void PLAT_flip(SDL_Surface *screen, int32_t sync);
void PLAT_setBezel(SDL_Surface *bezel, const SDL_Rect *window);
int32_t PLAT_supportsOverscan(void);

void PLAT_setLowBatteryLED(int32_t enable);

#define PWR_LOW_CHARGE 10
void PLAT_getBatteryStatus(int32_t *is_charging, int32_t *charge);
void PLAT_enableBacklight(int32_t enable);
_Noreturn void PLAT_powerOff(void);

void PLAT_setCPUSpeed(int32_t speed);
int32_t PLAT_pickSampleRate(int32_t requested, int32_t max);

const char *PLAT_getModel(void);
int32_t PLAT_isOnline(void);
int32_t PLAT_isBluetoothOn(void);
int32_t PLAT_setDateTime(int32_t y, int32_t m, int32_t d, int32_t h, int32_t i, int32_t s);

#endif
