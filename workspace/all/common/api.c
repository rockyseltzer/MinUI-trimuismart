// api: the layer every program shares: graphics (fonts, text, the status pill,
// button hints), input (PAD_*), power (sleep, battery, brightness, volume),
// sound output and logging.

#include "api.h"

#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <fcntl.h>
#include <msettings.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include "defines.h"
#include "utils.h"

#define GFX_COORD_MAX INT16_MAX

#define PERCENT_MAX          (100)
#define BATTERY_LOW_PCT      (10)
#define BATTERY_FILL_LOW_PCT (20)
#define BATTERY_FILL_X       (3)
#define BATTERY_FILL_Y       (2)
#define STATUS_ICON_MARGIN   (8)
#define STATUS_ICON_GAP      (11)

#define BATTERY_LOG_MS    (60000U)
#define POWEROFF_HOLD_MS  (1000U)
#define WAKE_POLL_MS      (200U)
#define SLEEP_POWEROFF_MS (120000U)
#define SLEEP_RECHECK_MS  (60000U)

void LOG_note(int32_t level, const char *fmt, ...)
{
    char buf[1024] = {0};
    va_list args;
    va_start(args, fmt);
    (void) vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    switch (level)
    {
#ifdef DEBUG
        case LOG_DEBUG:
            (void) printf("[DEBUG] %s", buf);
            break;
#endif
        case LOG_INFO:
            (void) printf("[INFO] %s", buf);
            break;
        case LOG_WARN:
            (void) fprintf(stderr, "[WARN] %s", buf);
            break;
        case LOG_ERROR:
            (void) fprintf(stderr, "[ERROR] %s", buf);
            break;
        default:
            break;
    }
    (void) fflush(stdout);
}

uint32_t RGB_BLACK;
uint32_t RGB_DARK_GRAY;

static struct GFX_Context
{
    SDL_Surface *screen;
    SDL_Surface *assets;

    int32_t mode;
    int32_t vsync;
    int32_t timer_paced;
} gfx;

static SDL_Rect asset_rects[ASSET_COUNT];
static uint32_t asset_rgbs[ASSET_COLORS];
GFX_Fonts font;

static struct PWR_Context
{
    bool initialized;

    bool can_sleep;
    bool can_poweroff;
    bool can_autosleep;
    bool requested_sleep;
    bool requested_wake;

    pthread_t battery_pt;
    int32_t is_charging;
    int32_t charge;
} pwr = {0};

SDL_Surface *GFX_init(int32_t mode)
{
    gfx.screen = PLAT_initVideo();
    gfx.vsync = VSYNC_STRICT;
    gfx.mode = mode;

    const uint32_t rgb_white = SDL_MapRGB(gfx.screen->format, TRIAD_WHITE);
    RGB_BLACK = SDL_MapRGB(gfx.screen->format, TRIAD_BLACK);
    const uint32_t rgb_light_gray = SDL_MapRGB(gfx.screen->format, TRIAD_LIGHT_GRAY);
    const uint32_t rgb_gray = SDL_MapRGB(gfx.screen->format, TRIAD_GRAY);
    RGB_DARK_GRAY = SDL_MapRGB(gfx.screen->format, TRIAD_DARK_GRAY);

    asset_rgbs[ASSET_WHITE_PILL] = rgb_white;
    asset_rgbs[ASSET_BLACK_PILL] = RGB_BLACK;
    asset_rgbs[ASSET_DARK_GRAY_PILL] = RGB_DARK_GRAY;
    asset_rgbs[ASSET_OPTION] = RGB_DARK_GRAY;
    asset_rgbs[ASSET_BUTTON] = rgb_white;
    asset_rgbs[ASSET_PAGE_BG] = rgb_white;
    asset_rgbs[ASSET_STATE_BG] = rgb_white;
    asset_rgbs[ASSET_PAGE] = RGB_BLACK;
    asset_rgbs[ASSET_BAR] = rgb_white;
    asset_rgbs[ASSET_BAR_BG] = RGB_BLACK;
    asset_rgbs[ASSET_BAR_BG_MENU] = RGB_DARK_GRAY;
    asset_rgbs[ASSET_UNDERLINE] = rgb_gray;
    asset_rgbs[ASSET_DOT] = rgb_light_gray;
    asset_rgbs[ASSET_HOLE] = RGB_BLACK;

    asset_rects[ASSET_WHITE_PILL] = (SDL_Rect) {SCALE4(1, 1, 30, 30)};
    asset_rects[ASSET_BLACK_PILL] = (SDL_Rect) {SCALE4(33, 1, 30, 30)};
    asset_rects[ASSET_DARK_GRAY_PILL] = (SDL_Rect) {SCALE4(65, 1, 30, 30)};
    asset_rects[ASSET_OPTION] = (SDL_Rect) {SCALE4(97, 1, 20, 20)};
    asset_rects[ASSET_BUTTON] = (SDL_Rect) {SCALE4(1, 33, 20, 20)};
    asset_rects[ASSET_PAGE_BG] = (SDL_Rect) {SCALE4(64, 33, 15, 15)};
    asset_rects[ASSET_STATE_BG] = (SDL_Rect) {SCALE4(23, 54, 8, 8)};
    asset_rects[ASSET_PAGE] = (SDL_Rect) {SCALE4(39, 54, 6, 6)};
    asset_rects[ASSET_BAR] = (SDL_Rect) {SCALE4(33, 58, 4, 4)};
    asset_rects[ASSET_BAR_BG] = (SDL_Rect) {SCALE4(15, 55, 4, 4)};
    asset_rects[ASSET_BAR_BG_MENU] = (SDL_Rect) {SCALE4(85, 56, 4, 4)};
    asset_rects[ASSET_UNDERLINE] = (SDL_Rect) {SCALE4(85, 51, 3, 3)};
    asset_rects[ASSET_DOT] = (SDL_Rect) {SCALE4(33, 54, 2, 2)};
    asset_rects[ASSET_BRIGHTNESS] = (SDL_Rect) {SCALE4(23, 33, 19, 19)};
    asset_rects[ASSET_VOLUME_MUTE] = (SDL_Rect) {SCALE4(44, 33, 10, 16)};
    asset_rects[ASSET_VOLUME] = (SDL_Rect) {SCALE4(44, 33, 18, 16)};
    asset_rects[ASSET_BATTERY] = (SDL_Rect) {SCALE4(47, 51, 17, 10)};
    asset_rects[ASSET_BATTERY_LOW] = (SDL_Rect) {SCALE4(66, 51, 17, 10)};
    asset_rects[ASSET_BATTERY_FILL] = (SDL_Rect) {SCALE4(81, 33, 12, 6)};
    asset_rects[ASSET_BATTERY_FILL_LOW] = (SDL_Rect) {SCALE4(1, 55, 12, 6)};
    asset_rects[ASSET_BATTERY_BOLT] = (SDL_Rect) {SCALE4(81, 41, 12, 6)};
    asset_rects[ASSET_SCROLL_UP] = (SDL_Rect) {SCALE4(97, 23, 24, 6)};
    asset_rects[ASSET_SCROLL_DOWN] = (SDL_Rect) {SCALE4(97, 31, 24, 6)};
    asset_rects[ASSET_WIFI] = (SDL_Rect) {SCALE4(95, 39, 14, 10)};
    asset_rects[ASSET_BLUETOOTH] = (SDL_Rect) {SCALE4(23, 64, 7, 9)};
    asset_rects[ASSET_HOLE] = (SDL_Rect) {SCALE4(1, 63, 20, 20)};

    char asset_path[MAX_PATH];
    (void) snprintf(asset_path, sizeof(asset_path), RES_PATH "/assets@%ix.png", FIXED_SCALE);
    gfx.assets = IMG_Load(asset_path);
    if (!gfx.assets)
    {
        LOG_error("missing UI assets: %s\n", asset_path);
        exit(EXIT_FAILURE);
    }

    TTF_Init();
    font.large = TTF_OpenFont(FONT_PATH, SCALE1(FONT_LARGE));
    font.medium = TTF_OpenFont(FONT_PATH, SCALE1(FONT_MEDIUM));
    font.small = TTF_OpenFont(FONT_PATH, SCALE1(FONT_SMALL));
    font.tiny = TTF_OpenFont(FONT_PATH, SCALE1(FONT_TINY));
    if (!font.large || !font.medium || !font.small || !font.tiny)
    {
        LOG_error("missing UI font: %s\n", FONT_PATH);
        exit(EXIT_FAILURE);
    }

    TTF_SetFontStyle(font.large, TTF_STYLE_BOLD);
    TTF_SetFontStyle(font.medium, TTF_STYLE_BOLD);
    TTF_SetFontStyle(font.small, TTF_STYLE_BOLD);
    TTF_SetFontStyle(font.tiny, TTF_STYLE_BOLD);

    return gfx.screen;
}
#define CAP_CACHE 8
static TTF_Font *cap_fonts[CAP_CACHE];

void GFX_quit(void)
{
    (void) memset(cap_fonts, 0, sizeof(cap_fonts));
    TTF_CloseFont(font.large);
    TTF_CloseFont(font.medium);
    TTF_CloseFont(font.small);
    TTF_CloseFont(font.tiny);

    SDL_FreeSurface(gfx.assets);

    GFX_clearAll();

    PLAT_quitVideo();
}

void GFX_setMode(int32_t mode)
{
    gfx.mode = mode;
}
void GFX_setVsync(int32_t vsync)
{
    PLAT_setVsync(vsync);
    gfx.vsync = vsync;
}

#define FRAME_BUDGET ((uint32_t) ((1000.0 / SCREEN_FPS) + 0.5))
static uint32_t frame_start = 0;
void GFX_startFrame(void)
{
    frame_start = SDL_GetTicks();
}

void GFX_setTimerPaced(int32_t enabled)
{
    gfx.timer_paced = enabled;
}
void GFX_flip(SDL_Surface *screen)
{
    bool should_vsync = (gfx.timer_paced == 0) &&
                        ((gfx.vsync != VSYNC_OFF) && ((gfx.vsync == VSYNC_STRICT) || (frame_start == 0U) ||
                                                      ((SDL_GetTicks() - frame_start) < FRAME_BUDGET)));
    PLAT_flip(screen, should_vsync ? 1 : 0);
}
void GFX_sync(void)
{
    uint32_t frame_duration = SDL_GetTicks() - frame_start;
    if (gfx.vsync != VSYNC_OFF)
    {
        if ((gfx.vsync == VSYNC_STRICT) || (frame_start == 0U) || (frame_duration < FRAME_BUDGET))
        {
            PLAT_vsync(FRAME_BUDGET - frame_duration);
        }
    }
    else
    {
        if (frame_duration < FRAME_BUDGET)
        {
            SDL_Delay(FRAME_BUDGET - frame_duration);
        }
    }
}

FALLBACK_IMPLEMENTATION int32_t PLAT_supportsOverscan(void)
{
    return 0;
}

int32_t GFX_truncateText(TTF_Font *ttf, const char *in_name, char *out_name, size_t out_size, int32_t max_width, int32_t padding)
{
    int32_t text_width = 0;
    if ((in_name != NULL) && (out_name != NULL) && (out_size > 0U))
    {
        (void) snprintf(out_name, out_size, "%s", in_name);
        TTF_SizeUTF8(ttf, out_name, &text_width, NULL);
        text_width += padding;

        size_t original = strlen(out_name);
        size_t keep = original;
        while ((text_width > max_width) && (keep > 0U))
        {
            keep--;
            while ((keep > 0U) && (((uint8_t) in_name[keep] & UTF8_CONTINUATION_MASK) == UTF8_CONTINUATION))
            {
                keep--;
            }
            if (((keep + 3U) > original) && (keep > 0U))
            {
                continue;
            }
            (void) snprintf(&out_name[keep], out_size - keep, "...");
            TTF_SizeUTF8(ttf, out_name, &text_width, NULL);
            text_width += padding;
        }
    }
    return text_width;
}
int32_t GFX_wrapText(TTF_Font *ttf, char *str, int32_t max_width, int32_t max_lines)
{
    int32_t result = 0;
    if (str != NULL)
    {
        int32_t line_width;
        char *line = str;
        char buffer[MAX_PATH];

        TTF_SizeUTF8(ttf, line, &line_width, NULL);
        if (line_width <= max_width)
        {
            line_width = GFX_truncateText(ttf, line, buffer, sizeof(buffer), max_width, 0);
            (void) snprintf(line, strlen(line) + 1U, "%s", buffer);
            result = line_width;
        }
        else
        {
            int32_t max_line_width = 0;
            char *prev = NULL;
            char *tmp = line;
            int32_t lines = 1;
            while ((max_lines == 0) || (lines < max_lines))
            {
                tmp = strchr(tmp, ' ');
                if (tmp == NULL)
                {
                    if (prev != NULL)
                    {
                        TTF_SizeUTF8(ttf, line, &line_width, NULL);
                        if (line_width >= max_width)
                        {
                            if (line_width > max_line_width)
                            {
                                max_line_width = line_width;
                            }
                            prev[0] = '\n';
                            line = &prev[1];
                        }
                    }
                    break;
                }
                tmp[0] = '\0';

                TTF_SizeUTF8(ttf, line, &line_width, NULL);

                if (line_width >= max_width)
                {
                    if (line_width > max_line_width)
                    {
                        max_line_width = line_width;
                    }
                    tmp[0] = ' ';
                    tmp = &tmp[1];
                    prev[0] = '\n';
                    prev = &prev[1];
                    line = prev;
                    lines += 1;
                }
                else
                {
                    tmp[0] = ' ';
                    prev = tmp;
                    tmp = &tmp[1];
                }
            }

            line_width = GFX_truncateText(ttf, line, buffer, sizeof(buffer), max_width, 0);
            (void) snprintf(line, strlen(line) + 1U, "%s", buffer);

            if (line_width > max_line_width)
            {
                max_line_width = line_width;
            }
            result = max_line_width;
        }
    }
    return result;
}

void GFX_blitAsset(int32_t asset, const SDL_Rect *src_rect, SDL_Surface *dst, SDL_Rect *dst_rect)
{
    if ((asset >= 0) && (asset < ASSET_COUNT))
    {
        const SDL_Rect *rect = &asset_rects[asset];
        SDL_Rect adj_rect = {
            .x = rect->x,
            .y = rect->y,
            .w = rect->w,
            .h = rect->h,
        };
        if (src_rect != NULL)
        {
            adj_rect.x += src_rect->x;
            adj_rect.y += src_rect->y;
            adj_rect.w = src_rect->w;
            adj_rect.h = src_rect->h;
        }
        (void) SDL_BlitSurface(gfx.assets, &adj_rect, dst, dst_rect);
    }
}
void GFX_blitPill(int32_t asset, SDL_Surface *dst, const SDL_Rect *dst_rect)
{
    if ((asset >= 0) && (asset < ASSET_COLORS))
    {
        int32_t x = dst_rect->x;
        int32_t y = dst_rect->y;
        int32_t w = dst_rect->w;
        int32_t h = dst_rect->h;

        if (h == 0)
        {
            h = asset_rects[asset].h;
        }

        int32_t r = h / 2;
        if (w < h)
        {
            w = h;
        }
        w -= h;

        GFX_blitAsset(asset, &(SDL_Rect) {0, 0, r, h}, dst, &(SDL_Rect) {x, y, 0, 0});
        x += r;
        if (w > 0)
        {
            (void) SDL_FillRect(dst, &(SDL_Rect) {x, y, w, h}, asset_rgbs[asset]);
            x += w;
        }
        GFX_blitAsset(asset, &(SDL_Rect) {r, 0, r, h}, dst, &(SDL_Rect) {x, y, 0, 0});
    }
}
void GFX_blitRect(int32_t asset, SDL_Surface *dst, const SDL_Rect *dst_rect)
{
    if ((asset >= 0) && (asset < ASSET_COLORS))
    {
        int32_t x = dst_rect->x;
        int32_t y = dst_rect->y;
        int32_t w = dst_rect->w;
        int32_t h = dst_rect->h;
        uint32_t c = asset_rgbs[asset];

        const SDL_Rect *rect = &asset_rects[asset];
        int32_t d = rect->w;
        int32_t r = d / 2;

        GFX_blitAsset(asset, &(SDL_Rect) {0, 0, r, r}, dst, &(SDL_Rect) {x, y, 0, 0});
        (void) SDL_FillRect(dst, &(SDL_Rect) {x + r, y, w - d, r}, c);
        GFX_blitAsset(asset, &(SDL_Rect) {r, 0, r, r}, dst, &(SDL_Rect) {x + w - r, y, 0, 0});
        (void) SDL_FillRect(dst, &(SDL_Rect) {x, y + r, w, h - d}, c);
        GFX_blitAsset(asset, &(SDL_Rect) {0, r, r, r}, dst, &(SDL_Rect) {x, y + h - r, 0, 0});
        (void) SDL_FillRect(dst, &(SDL_Rect) {x + r, y + h - r, w - d, r}, c);
        GFX_blitAsset(asset, &(SDL_Rect) {r, r, r, r}, dst, &(SDL_Rect) {x + w - r, y + h - r, 0, 0});
    }
}
static void GFX_blitBattery(SDL_Surface *dst, const SDL_Rect *dst_rect)
{
    int32_t x = 0;
    int32_t y = 0;
    if (dst_rect != NULL)
    {
        x = dst_rect->x;
        y = dst_rect->y;
    }
    SDL_Rect rect = asset_rects[ASSET_BATTERY];
    x += (SCALE1(PILL_SIZE) - (rect.w + FIXED_SCALE)) / 2;
    y += (SCALE1(PILL_SIZE) - rect.h) / 2;

    if (pwr.is_charging != 0)
    {
        GFX_blitAsset(ASSET_BATTERY, NULL, dst, &(SDL_Rect) {x, y, 0, 0});
        GFX_blitAsset(ASSET_BATTERY_BOLT, NULL, dst, &(SDL_Rect) {x + SCALE1(BATTERY_FILL_X), y + SCALE1(BATTERY_FILL_Y), 0, 0});
    }
    else
    {
        int32_t percent = pwr.charge;
        if (percent < 0)
        {
            percent = 0;
        }
        else if (percent > PERCENT_MAX)
        {
            percent = PERCENT_MAX;
        }
        else
        {
        }
        GFX_blitAsset((percent <= BATTERY_LOW_PCT) ? ASSET_BATTERY_LOW : ASSET_BATTERY, NULL, dst, &(SDL_Rect) {x, y, 0, 0});

        rect = asset_rects[ASSET_BATTERY_FILL];
        SDL_Rect clip = rect;
        clip.w *= percent;
        clip.w /= PERCENT_MAX;
        if (clip.w > 0)
        {
            clip.x = rect.w - clip.w;
            clip.y = 0;

            GFX_blitAsset((percent <= BATTERY_FILL_LOW_PCT) ? ASSET_BATTERY_FILL_LOW : ASSET_BATTERY_FILL, &clip, dst,
                          &(SDL_Rect) {x + SCALE1(BATTERY_FILL_X) + clip.x, y + SCALE1(BATTERY_FILL_Y), 0, 0});
        }
    }
}
static int32_t GFX_getButtonWidth(const char *hint, const char *button)
{
    int32_t button_width = 0;
    int32_t width;

    bool special_case = (strcmp(button, BRIGHTNESS_BUTTON_LABEL) == 0);

    if (strlen(button) == 1U)
    {
        button_width += SCALE1(BUTTON_SIZE);
    }
    else
    {
        button_width += SCALE1(BUTTON_SIZE) / 2;
        TTF_SizeUTF8(special_case ? font.large : font.tiny, button, &width, NULL);
        if (width > GFX_COORD_MAX)
        {
            width = GFX_COORD_MAX;
        }
        button_width += width;
    }
    button_width += SCALE1(BUTTON_MARGIN);

    TTF_SizeUTF8(font.small, hint, &width, NULL);
    if (width > GFX_COORD_MAX)
    {
        width = GFX_COORD_MAX;
    }
    button_width += width + SCALE1(BUTTON_MARGIN);
    return button_width;
}

static bool GFX_inkSpan(SDL_Surface *text, bool vertical, int32_t *first, int32_t *last)
{
    bool found = false;
    *first = 0;
    *last = -1;
    if ((text != NULL) && (text->format->BytesPerPixel == 4U))
    {
        (void) SDL_LockSurface(text);
        Uint32 amask = text->format->Amask;
        int32_t outer = vertical ? text->h : text->w;
        int32_t inner = vertical ? text->w : text->h;
        for (int32_t i = 0; i < outer; i++)
        {
            for (int32_t j = 0; j < inner; j++)
            {
                int32_t x = vertical ? j : i;
                int32_t y = vertical ? i : j;
                Uint32 px = *(Uint32 *) ((Uint8 *) text->pixels + (y * text->pitch) + (x * 4));
                if (((px & amask) >> text->format->Ashift) >= (vertical ? 1u : 64u))
                {
                    if (!found)
                    {
                        *first = i;
                        found = true;
                    }
                    *last = i;
                    break;
                }
            }
        }
        SDL_UnlockSurface(text);
    }
    return found;
}

static void GFX_capSpan(TTF_Font *ttf, int32_t *top, int32_t *height)
{
    static int32_t cap_tops[CAP_CACHE];
    static int32_t cap_heights[CAP_CACHE];
    bool cached = false;
    for (int32_t i = 0; (i < CAP_CACHE) && !cached; i++)
    {
        if (cap_fonts[i] == ttf)
        {
            *top = cap_tops[i];
            *height = cap_heights[i];
            cached = true;
        }
    }
    if (!cached)
    {
        SDL_Surface *h = TTF_RenderUTF8_Blended(ttf, "H", COLOR_WHITE);
        int32_t first, last;
        if (!GFX_inkSpan(h, true, &first, &last))
        {
            first = 0;
            last = (h != NULL) ? (h->h - 1) : 0;
        }
        if (h != NULL)
        {
            SDL_FreeSurface(h);
        }
        *top = first;
        *height = last - first + 1;
        for (int32_t i = 0; i < CAP_CACHE; i++)
        {
            if (cap_fonts[i] == NULL)
            {
                cap_fonts[i] = ttf;
                cap_tops[i] = *top;
                cap_heights[i] = *height;
                break;
            }
        }
    }
}

int32_t GFX_textY(TTF_Font *ttf, int32_t box_h)
{
    int32_t cap_top, cap_h;
    GFX_capSpan(ttf, &cap_top, &cap_h);
    return ((box_h - cap_h) / 2) - cap_top;
}

void GFX_blitCentered(SDL_Surface *text, SDL_Surface *dst, int32_t bx, int32_t by, int32_t bw, int32_t bh, int32_t single)
{
    int32_t x0, x1, y0, y1;
    if (GFX_inkSpan(text, false, &x0, &x1) && GFX_inkSpan(text, true, &y0, &y1))
    {
        int32_t x = (single != 0) ? (bx + ((bw - (x1 - x0 + 1) + 1) / 2) - x0) : (bx + ((bw - text->w) / 2));
        (void) SDL_BlitSurface(text, NULL, dst, &(SDL_Rect) {x, by + ((bh - (y1 - y0 + 1)) / 2) - y0, 0, 0});
    }
}

static void GFX_blitButton(const char *hint, const char *button, SDL_Surface *dst, SDL_Rect *dst_rect)
{
    SDL_Surface *text;
    int32_t ox = 0;

    bool special_case = (strcmp(button, BRIGHTNESS_BUTTON_LABEL) == 0);

    if (strlen(button) == 1U)
    {
        GFX_blitAsset(ASSET_BUTTON, NULL, dst, dst_rect);

        text = TTF_RenderUTF8_Blended(font.medium, button, COLOR_BUTTON_TEXT);
        GFX_blitCentered(text, dst, dst_rect->x, dst_rect->y, SCALE1(BUTTON_SIZE), SCALE1(BUTTON_SIZE), 1);
        ox += SCALE1(BUTTON_SIZE);
        SDL_FreeSurface(text);
    }
    else
    {
        text = TTF_RenderUTF8_Blended(special_case ? font.large : font.tiny, button, COLOR_BUTTON_TEXT);
        int32_t pw = (SCALE1(BUTTON_SIZE) / 2) + text->w;
        GFX_blitPill(ASSET_BUTTON, dst, &(SDL_Rect) {dst_rect->x, dst_rect->y, pw, SCALE1(BUTTON_SIZE)});
        GFX_blitCentered(text, dst, dst_rect->x, dst_rect->y, pw, SCALE1(BUTTON_SIZE), 0);
        ox += pw;
        SDL_FreeSurface(text);
    }

    ox += SCALE1(BUTTON_MARGIN);

    int32_t hint_y = GFX_textY(font.small, SCALE1(BUTTON_SIZE));
    text = TTF_RenderUTF8_Blended(font.small, hint, COLOR_WHITE);
    (void) SDL_BlitSurface(text, NULL, dst, &(SDL_Rect) {ox + dst_rect->x, dst_rect->y + hint_y, text->w, text->h});
    SDL_FreeSurface(text);
}
void GFX_blitMessage(TTF_Font *ttf, const char *msg, SDL_Surface *dst, const SDL_Rect *dst_rect)
{
    SDL_Rect whole = {0, 0, dst->w, dst->h};
    const SDL_Rect *box = dst_rect;
    if (!box)
    {
        box = &whole;
    }

#define TEXT_BOX_MAX_ROWS 16
#define LINE_HEIGHT       24
    const char *rows[TEXT_BOX_MAX_ROWS];
    int32_t row_count = 0;

    const char *tmp;
    rows[row_count] = msg;
    row_count++;
    bool too_many = false;
    tmp = strchr(msg, '\n');
    while ((tmp != NULL) && !too_many)
    {
        if (row_count >= (TEXT_BOX_MAX_ROWS - 1))
        {
            too_many = true;
        }
        else
        {
            rows[row_count] = &tmp[1];
            row_count++;
            tmp = strchr(&tmp[1], '\n');
        }
    }

    if (!too_many)
    {
        int32_t rendered_height = SCALE1(LINE_HEIGHT) * row_count;
        int32_t y = box->y;
        y += (box->h - rendered_height) / 2;

        char line[256];
        for (int32_t i = 0; i < row_count; i++)
        {
            size_t len = strcspn(rows[i], "\n");
            if (len > (sizeof(line) - 1U))
            {
                len = sizeof(line) - 1U;
            }
            (void) memcpy(line, rows[i], len);
            line[len] = '\0';

            if (len != 0U)
            {
                SDL_Surface *text = TTF_RenderUTF8_Blended(ttf, line, COLOR_WHITE);
                if (!text)
                {
                    y += SCALE1(LINE_HEIGHT);
                    continue;
                }
                int32_t x = box->x;
                x += (box->w - text->w) / 2;
                (void) SDL_BlitSurface(text, NULL, dst, &(SDL_Rect) {x, y, 0, 0});
                SDL_FreeSurface(text);
            }
            y += SCALE1(LINE_HEIGHT);
        }
    }
}

int32_t GFX_blitHardwareGroup(SDL_Surface *dst, int32_t show_setting)
{
    int32_t ox;
    int32_t oy;
    int32_t ow = 0;

    int32_t dst_w = dst->w;
    if (dst_w > GFX_COORD_MAX)
    {
        dst_w = GFX_COORD_MAX;
    }
    else if (dst_w < 0)
    {
        dst_w = 0;
    }
    else
    {
    }

    if ((show_setting != 0) && (GetHDMI() == 0))
    {
        ow = SCALE1(PILL_SIZE + SETTINGS_WIDTH + 10 + 4);
        ox = dst_w - SCALE1(PADDING) - ow;
        oy = SCALE1(PADDING);
        GFX_blitPill((gfx.mode == MODE_MAIN) ? ASSET_DARK_GRAY_PILL : ASSET_BLACK_PILL, dst,
                     &(SDL_Rect) {ox, oy, ow, SCALE1(PILL_SIZE)});

        int32_t setting_value;
        int32_t setting_min;
        int32_t setting_max;
        if (show_setting == 1)
        {
            setting_value = GetBrightness();
            setting_min = BRIGHTNESS_MIN;
            setting_max = BRIGHTNESS_MAX;
        }
        else
        {
            setting_value = GetVolume();
            setting_min = VOLUME_MIN;
            setting_max = VOLUME_MAX;
        }

        int32_t asset = (show_setting == 1) ? ASSET_BRIGHTNESS : ((setting_value > 0) ? ASSET_VOLUME : ASSET_VOLUME_MUTE);
        int32_t ax = ox + ((show_setting == 1) ? SCALE1(6) : SCALE1(8));
        int32_t ay = oy + ((show_setting == 1) ? SCALE1(5) : SCALE1(7));
        GFX_blitAsset(asset, NULL, dst, &(SDL_Rect) {ax, ay, 0, 0});

        ox += SCALE1(PILL_SIZE);
        oy += SCALE1((PILL_SIZE - SETTINGS_SIZE) / 2);
        GFX_blitPill((gfx.mode == MODE_MAIN) ? ASSET_BAR_BG : ASSET_BAR_BG_MENU, dst,
                     &(SDL_Rect) {ox, oy, SCALE1(SETTINGS_WIDTH), SCALE1(SETTINGS_SIZE)});

        int32_t setting_offset = setting_value - setting_min;
        int32_t setting_range = setting_max - setting_min;
        float percent = (float) setting_offset / (float) setting_range;
        if ((show_setting == 1) || (setting_value > 0))
        {
            GFX_blitPill(ASSET_BAR, dst,
                         &(SDL_Rect) {ox, oy, (float) SCALE1(SETTINGS_WIDTH) * percent, SCALE1(SETTINGS_SIZE)});
        }
    }
    else
    {
        int32_t icons[2];
        int32_t count = 0;
        if (PLAT_isBluetoothOn() != 0)
        {
            icons[count] = ASSET_BLUETOOTH;
            count++;
        }
        if (PLAT_isOnline() != 0)
        {
            icons[count] = ASSET_WIFI;
            count++;
        }

        int32_t margin = SCALE1(STATUS_ICON_MARGIN);
        int32_t gap = SCALE1(STATUS_ICON_GAP);
        int32_t battery_inset = (SCALE1(PILL_SIZE) - (asset_rects[ASSET_BATTERY].w + FIXED_SCALE)) / 2;
        int32_t icons_w = 0;
        for (int32_t i = 0; i < count; i++)
        {
            icons_w += asset_rects[icons[i]].w + gap;
        }
        ow = SCALE1(PILL_SIZE);
        if (count != 0)
        {
            ow += margin + icons_w - battery_inset;
        }

        ox = dst_w - SCALE1(PADDING) - ow;
        oy = SCALE1(PADDING);
        GFX_blitPill((gfx.mode == MODE_MAIN) ? ASSET_DARK_GRAY_PILL : ASSET_BLACK_PILL, dst,
                     &(SDL_Rect) {ox, oy, ow, SCALE1(PILL_SIZE)});
        int32_t x = ox + margin;
        for (int32_t i = 0; i < count; i++)
        {
            SDL_Rect rect = asset_rects[icons[i]];
            int32_t y = oy + ((SCALE1(PILL_SIZE) - rect.h) / 2);
            GFX_blitAsset(icons[i], NULL, dst, &(SDL_Rect) {x, y, 0, 0});
            x += rect.w + gap;
        }
        GFX_blitBattery(dst, &(SDL_Rect) {(count != 0) ? (x - battery_inset) : ox, oy, 0, 0});
    }

    return ow;
}
void GFX_blitHardwareHints(SDL_Surface *dst, int32_t show_setting)
{
    if ((BTN_MOD_VOLUME == BTN_SELECT) && (BTN_MOD_BRIGHTNESS == BTN_START))
    {
        if (show_setting == 1)
        {
            (void) GFX_blitButtonGroup((const char *[]) {"SELECT", "VOLUME", NULL}, 0, dst, 0);
        }
        else
        {
            (void) GFX_blitButtonGroup((const char *[]) {"START", "BRIGHTNESS", NULL}, 0, dst, 0);
        }
    }
    else
    {
        if (show_setting == 1)
        {
            (void) GFX_blitButtonGroup((const char *[]) {BRIGHTNESS_BUTTON_LABEL, "BRIGHTNESS", NULL}, 0, dst, 0);
        }
        else
        {
            (void) GFX_blitButtonGroup((const char *[]) {"MENU", "BRIGHTNESS", NULL}, 0, dst, 0);
        }
    }
}

int32_t GFX_blitButtonGroup(const char **pairs, int32_t primary, SDL_Surface *dst, int32_t align_right)
{
    int32_t ox;
    int32_t oy;
    int32_t ow;
    const char *hint;
    const char *button;

    struct Hint
    {
        const char *hint;
        const char *button;
        int32_t ow;
    } hints[2];
    int32_t w = 0;
    int32_t h = 0;
    ow = 0;
    ox = (align_right != 0) ? (dst->w - SCALE1(PADDING)) : SCALE1(PADDING);
    oy = dst->h - SCALE1(PADDING + PILL_SIZE);

    for (int32_t i = 0; i < 2; i++)
    {
        if ((pairs == NULL) || (pairs[i * 2] == NULL))
        {
            break;
        }
        if (HAS_SKINNY_SCREEN && (i != primary))
        {
            continue;
        }

        button = pairs[i * 2];
        hint = pairs[(i * 2) + 1];
        w = GFX_getButtonWidth(hint, button);
        if (w > GFX_COORD_MAX)
        {
            w = GFX_COORD_MAX;
        }
        hints[h].hint = hint;
        hints[h].button = button;
        hints[h].ow = w;
        h += 1;
        ow += SCALE1(BUTTON_MARGIN) + w;
    }

    ow += SCALE1(BUTTON_MARGIN);
    if (align_right != 0)
    {
        ox -= ow;
    }
    GFX_blitPill((gfx.mode == MODE_MAIN) ? ASSET_DARK_GRAY_PILL : ASSET_BLACK_PILL, dst,
                 &(SDL_Rect) {ox, oy, ow, SCALE1(PILL_SIZE)});

    ox += SCALE1(BUTTON_MARGIN);
    oy += SCALE1(BUTTON_MARGIN);
    for (int32_t i = 0; i < h; i++)
    {
        GFX_blitButton(hints[i].hint, hints[i].button, dst, &(SDL_Rect) {ox, oy, 0, 0});
        ox += hints[i].ow + SCALE1(BUTTON_MARGIN);
    }
    return ow;
}

#define MAX_TEXT_LINES 16
static size_t copyLine(char *line, size_t size, const char *src)
{
    size_t len = strcspn(src, "\n");
    if (len > (size - 1U))
    {
        len = size - 1U;
        while ((len > 0U) && (((uint8_t) src[len] & UTF8_CONTINUATION_MASK) == UTF8_CONTINUATION))
        {
            len--;
        }
    }
    (void) memcpy(line, src, len);
    line[len] = '\0';
    return len;
}
void GFX_sizeText(TTF_Font *ttf, const char *str, int32_t leading, int32_t *w, int32_t *h)
{
    if ((str != NULL) && (w != NULL) && (h != NULL))
    {
        const char *lines[MAX_TEXT_LINES];
        int32_t count = 0;

        const char *tmp;
        lines[count] = str;
        count++;
        for (tmp = strchr(str, '\n'); tmp != NULL; tmp = strchr(&tmp[1], '\n'))
        {
            if (count >= MAX_TEXT_LINES)
            {
                break;
            }
            lines[count] = &tmp[1];
            count++;
        }
        *h = count * leading;

        int32_t mw = 0;
        char line[256];
        for (int32_t i = 0; i < count; i++)
        {
            size_t len = copyLine(line, sizeof(line), lines[i]);

            if (len != 0U)
            {
                int32_t lw;
                TTF_SizeUTF8(ttf, line, &lw, NULL);
                if (lw > mw)
                {
                    mw = lw;
                }
            }
        }
        *w = mw;
    }
}
void GFX_blitText(TTF_Font *ttf, const char *str, int32_t leading, SDL_Color color, SDL_Surface *dst,
                  const SDL_Rect *dst_rect)
{
    SDL_Rect whole = {0, 0, dst->w, dst->h};
    const SDL_Rect *box = dst_rect;
    if (box == NULL)
    {
        box = &whole;
    }

    const char *lines[MAX_TEXT_LINES];
    int32_t count = 0;

    const char *tmp;
    lines[count] = str;
    count++;
    for (tmp = strchr(str, '\n'); tmp != NULL; tmp = strchr(&tmp[1], '\n'))
    {
        if (count >= MAX_TEXT_LINES)
        {
            break;
        }
        lines[count] = &tmp[1];
        count++;
    }
    int32_t x = box->x;
    int32_t y = box->y;

    char line[256];
    for (int32_t i = 0; i < count; i++)
    {
        size_t len = copyLine(line, sizeof(line), lines[i]);

        if (len != 0U)
        {
            SDL_Surface *text = TTF_RenderUTF8_Blended(ttf, line, color);
            if (!text)
            {
                continue;
            }
            (void) SDL_BlitSurface(text, NULL, dst, &(SDL_Rect) {x + ((box->w - text->w) / 2), y + (i * leading), 0, 0});
            SDL_FreeSurface(text);
        }
    }
}

#define MAX_SAMPLE_RATE 48000
#ifndef SAMPLES
#define SAMPLES 512
#endif

#ifndef SND_SPEAKER_PCM
#define SND_SPEAKER_PCM "plughw:0,0"
#endif
#define SND_STALL_MS 500U

static struct SND_Context
{
    bool initialized;
    double frame_rate;

    int32_t sample_rate_in;
    int32_t sample_rate_out;

    int32_t buffer_seconds;
    SND_Frame *buffer;
    size_t frame_count;

    size_t frame_in;
    size_t frame_out;
    size_t frame_filled;
} snd = {0};
static void SND_audioCallback(void *userdata, uint8_t *stream, int32_t len_arg)
{
    (void) userdata;

    if ((snd.frame_count != 0U) && (len_arg > 0))
    {
        int16_t *out = (int16_t *) stream;
        size_t o = 0;
        size_t len = (size_t) len_arg / (sizeof(int16_t) * 2U);

        while ((snd.frame_out != snd.frame_in) && (len > 0U))
        {
            out[o] = snd.buffer[snd.frame_out].left;
            out[o + 1U] = snd.buffer[snd.frame_out].right;
            o += 2U;

            snd.frame_filled = snd.frame_out;

            snd.frame_out += 1U;
            len -= 1U;

            if (snd.frame_out >= snd.frame_count)
            {
                snd.frame_out = 0U;
            }
        }

        bool zero = (len > 0U) && (len == (size_t) SAMPLES);
        if (zero)
        {
            (void) memset(&out[o], 0, len * (sizeof(int16_t) * 2U));
        }
        else
        {
            size_t in = o;
            while (len > 0U)
            {
                for (int32_t c = 0; c < 2; c++)
                {
                    int16_t v = 0;
                    if (in > 1U)
                    {
                        in -= 1U;
                        v = out[in - 1U];
                    }
                    out[o] = v;
                    o += 1U;
                }
                len -= 1U;
            }
        }
    }
}
static void SND_resizeBuffer(void)
{
    int32_t buffered = snd.buffer_seconds * snd.sample_rate_in;
    double frames = (double) buffered / snd.frame_rate;
    snd.frame_count = (size_t) frames;
    if (snd.frame_count != 0U)
    {
        SDL_LockAudio();

        size_t buffer_bytes = snd.frame_count * sizeof(SND_Frame);
        snd.buffer = safeRealloc(snd.buffer, buffer_bytes);

        (void) memset(snd.buffer, 0, buffer_bytes);

        snd.frame_in = 0U;
        snd.frame_out = 0U;
        snd.frame_filled = snd.frame_count - 1U;

        SDL_UnlockAudio();
    }
}
static void SND_reopenOnSpeaker(void);
#define SND_DRC_MAX 0.01
#define SND_DRC_SMOOTHING (0.05)
#define SND_FILL_TARGET   (0.5)
#define SND_FILL_SCALE    (2.0)
#define SND_RATE_MIN      (0.9)
#define SND_RATE_MAX      (1.1)
#define SND_POS_ONE       (65536U)
static double snd_rate_correction = 1.0;
static double snd_drc = 0.0;
static uint32_t snd_pos = 0;
static SND_Frame snd_prev = {0, 0};
static uint32_t snd_full_since = 0;

#define SND_FRAC_ONE 32768
static int16_t SND_lerp(int16_t a, int16_t b, int32_t t)
{
    int32_t product = ((int32_t) b - (int32_t) a) * t;
    int32_t step = product / SND_FRAC_ONE;
    if ((product % SND_FRAC_ONE) < 0)
    {
        step -= 1;
    }
    return (int16_t) ((int32_t) a + step);
}

static size_t SND_framesUsed(void)
{
    size_t used;
    if (snd.frame_in >= snd.frame_out)
    {
        used = snd.frame_in - snd.frame_out;
    }
    else
    {
        used = snd.frame_in + (snd.frame_count - snd.frame_out);
    }
    return used;
}

static void SND_resetResampler(void)
{
    snd_drc = 0.0;
    snd_pos = 0;
    snd_prev = (SND_Frame) {0, 0};
    snd_full_since = 0;
}
void SND_setRateCorrection(double ratio)
{
    double clamped = ratio;
    if (clamped < SND_RATE_MIN)
    {
        clamped = SND_RATE_MIN;
    }
    if (clamped > SND_RATE_MAX)
    {
        clamped = SND_RATE_MAX;
    }
    snd_rate_correction = clamped;
}
int32_t SND_getBufferOccupancy(void)
{
    int32_t occupancy = 0;
    if (snd.frame_count != 0U)
    {
        SDL_LockAudio();
        size_t count = snd.frame_count;
        size_t used = SND_framesUsed();
        SDL_UnlockAudio();
        uint64_t percent = ((uint64_t) used * (uint64_t) PERCENT_MAX) / (uint64_t) count;
        occupancy = (int32_t) percent;
    }
    return occupancy;
}

size_t SND_batchSamples(const SND_Frame *frames, size_t frame_count)
{
    size_t written = 0;
    if ((snd.frame_count != 0U) && (frames != NULL))
    {
        SDL_LockAudio();
        size_t count = snd.frame_count;
        size_t used = SND_framesUsed();

        double target = (((double) used / (double) count) - SND_FILL_TARGET) * SND_FILL_SCALE * SND_DRC_MAX;
        snd_drc += (target - snd_drc) * SND_DRC_SMOOTHING;
        double step = (double) snd.sample_rate_in / (double) snd.sample_rate_out * snd_rate_correction * (1.0 + snd_drc);
        double step_scaled = (step * (double) SND_POS_ONE) + 0.5;
        uint32_t step_fx = (uint32_t) step_scaled;
        if (step_fx == 0U)
        {
            step_fx = 1U;
        }

        int32_t dropped = 0;
        bool reopen = false;
        for (size_t i = 0; i < frame_count; i++)
        {
            SND_Frame f = frames[i];
            while (snd_pos < SND_POS_ONE)
            {
                if (snd.frame_in == snd.frame_filled)
                {
                    dropped++;
                }
                else
                {
                    uint32_t frac = snd_pos >> 1U;
                    int32_t t = (int32_t) frac;
                    SND_Frame o;
                    o.left = SND_lerp(snd_prev.left, f.left, t);
                    o.right = SND_lerp(snd_prev.right, f.right, t);
                    snd.buffer[snd.frame_in] = o;
                    snd.frame_in += 1U;
                    if (snd.frame_in >= count)
                    {
                        snd.frame_in = 0U;
                    }
                }
                snd_pos += step_fx;
            }
            snd_pos -= SND_POS_ONE;
            snd_prev = f;
        }

        if (dropped != 0)
        {
            uint32_t now = SDL_GetTicks();
            if (snd_full_since == 0U)
            {
                snd_full_since = (now != 0U) ? now : 1U;
            }
            else if ((now - snd_full_since) >= SND_STALL_MS)
            {
                reopen = true;
            }
            else
            {
            }
        }
        else
        {
            snd_full_since = 0;
        }

        SDL_UnlockAudio();
        if (reopen)
        {
            SND_reopenOnSpeaker();
        }
        written = frame_count;
    }
    return written;
}

void SND_init(double sample_rate, double frame_rate)
{
    LOG_info("SND_init\n");

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0)
    {
        LOG_error("SDL_InitSubSystem(audio) error: %s\n", SDL_GetError());
    }

#if defined(USE_SDL2)
    LOG_info("Available audio drivers:\n");
    for (int32_t i = 0; i < SDL_GetNumAudioDrivers(); i++)
    {
        LOG_info("- %s\n", SDL_GetAudioDriver(i));
    }
    LOG_info("Current audio driver: %s\n", SDL_GetCurrentAudioDriver());
#endif

    (void) memset(&snd, 0, sizeof(struct SND_Context));
    snd.frame_rate = frame_rate;

    SDL_AudioSpec spec_in;
    SDL_AudioSpec spec_out;

    spec_in.freq = PLAT_pickSampleRate((int32_t) sample_rate, MAX_SAMPLE_RATE);
    spec_in.format = AUDIO_S16;
    spec_in.channels = 2;
    spec_in.samples = SAMPLES;
    spec_in.callback = &SND_audioCallback;

    bool have_output = true;
    if (SDL_OpenAudio(&spec_in, &spec_out) < 0)
    {
        LOG_info("SDL_OpenAudio error: %s\n", SDL_GetError());
        bool opened = false;
        if (getenv("AUDIODEV") == NULL)
        {
            LOG_info("retrying on the speaker (%s)\n", SND_SPEAKER_PCM);
            (void) setenv("AUDIODEV", SND_SPEAKER_PCM, 1);
            opened = (SDL_OpenAudio(&spec_in, &spec_out) >= 0);
            if (!opened)
            {
                LOG_info("SDL_OpenAudio error: %s\n", SDL_GetError());
            }
        }
        if (!opened)
        {
            LOG_info("no audio output, running silent\n");
            snd.initialized = true;
            have_output = false;
        }
    }

    if (have_output)
    {
        snd.buffer_seconds = 5;
        snd.sample_rate_in = (int32_t) sample_rate;
        snd.sample_rate_out = spec_out.freq;

        SND_resetResampler();
        SND_resizeBuffer();

        SDL_PauseAudio(0);

        LOG_info("sample rate: %i (req) %i (rec) [samples %i]\n", snd.sample_rate_in, snd.sample_rate_out, SAMPLES);
        snd.initialized = true;
    }
}
void SND_quit(void)
{
    if (snd.initialized)
    {
        SDL_PauseAudio(1);
        SDL_CloseAudio();

        if (snd.buffer != NULL)
        {
            free(snd.buffer);
            snd.buffer = NULL;
        }
    }
}
static void SND_reopenOnSpeaker(void)
{
    static int32_t reopened = 0;
    double sample_rate = (double) snd.sample_rate_in;
    double frame_rate = snd.frame_rate;

    SND_quit();
    if (reopened != 0)
    {
        LOG_info("audio output stalled again, running silent\n");
        (void) memset(&snd, 0, sizeof(struct SND_Context));
        snd.initialized = true;
    }
    else
    {
        reopened = 1;
        LOG_info("audio output stalled for %ums, reopening on the speaker (%s)\n", SND_STALL_MS, SND_SPEAKER_PCM);
        (void) setenv("AUDIODEV", SND_SPEAKER_PCM, 1);
        SND_init(sample_rate, frame_rate);
    }
}

PAD_Context pad;

void PAD_reset(void)
{
    pad.just_pressed = BTN_NONE;
    pad.is_pressed = BTN_NONE;
    pad.just_released = BTN_NONE;
    pad.just_repeated = BTN_NONE;
}
FALLBACK_IMPLEMENTATION void PLAT_pollInput(void)
{
    pad.just_pressed = BTN_NONE;
    pad.just_released = BTN_NONE;
    pad.just_repeated = BTN_NONE;

    uint32_t tick = SDL_GetTicks();
    for (int32_t i = 0; i < BTN_ID_COUNT; i++)
    {
        uint32_t btn = (uint32_t) 1U << (uint32_t) i;
        if (((pad.is_pressed & btn) != 0U) && (tick >= pad.repeat_at[i]))
        {
            pad.just_repeated |= btn;
            pad.repeat_at[i] += PAD_REPEAT_INTERVAL;
        }
    }

    SDL_Event event;
    while (SDL_PollEvent(&event) != 0)
    {
        uint32_t btn = BTN_NONE;
        bool pressed = false;
        int32_t id = -1;
        if ((event.type == SDL_KEYDOWN) || (event.type == SDL_KEYUP))
        {
            int32_t code = (int32_t) event.key.keysym.scancode;
            pressed = (event.type == SDL_KEYDOWN);
            if (code == CODE_UP)
            {
                btn = BTN_DPAD_UP;
                id = BTN_ID_DPAD_UP;
            }
            else if (code == CODE_DOWN)
            {
                btn = BTN_DPAD_DOWN;
                id = BTN_ID_DPAD_DOWN;
            }
            else if (code == CODE_LEFT)
            {
                btn = BTN_DPAD_LEFT;
                id = BTN_ID_DPAD_LEFT;
            }
            else if (code == CODE_RIGHT)
            {
                btn = BTN_DPAD_RIGHT;
                id = BTN_ID_DPAD_RIGHT;
            }
            else if (code == CODE_A)
            {
                btn = BTN_A;
                id = BTN_ID_A;
            }
            else if (code == CODE_B)
            {
                btn = BTN_B;
                id = BTN_ID_B;
            }
            else if (code == CODE_X)
            {
                btn = BTN_X;
                id = BTN_ID_X;
            }
            else if (code == CODE_Y)
            {
                btn = BTN_Y;
                id = BTN_ID_Y;
            }
            else if (code == CODE_START)
            {
                btn = BTN_START;
                id = BTN_ID_START;
            }
            else if (code == CODE_SELECT)
            {
                btn = BTN_SELECT;
                id = BTN_ID_SELECT;
            }
            else if (code == CODE_MENU)
            {
                btn = BTN_MENU;
                id = BTN_ID_MENU;
            }
            else if (code == CODE_L1)
            {
                btn = BTN_L1;
                id = BTN_ID_L1;
            }
            else if (code == CODE_R1)
            {
                btn = BTN_R1;
                id = BTN_ID_R1;
            }
            else
            {
            }
        }

        if (btn == BTN_NONE)
        {
            continue;
        }

        if (!pressed)
        {
            pad.is_pressed &= ~btn;
            pad.just_repeated &= ~btn;
            pad.just_released |= btn;
        }
        else if ((pad.is_pressed & btn) == BTN_NONE)
        {
            pad.just_pressed |= btn;
            pad.just_repeated |= btn;
            pad.is_pressed |= btn;
            pad.repeat_at[id] = tick + PAD_REPEAT_DELAY;
        }
        else
        {
        }
    }
}
FALLBACK_IMPLEMENTATION int32_t PLAT_shouldWake(void)
{
    SDL_Event event;
    int32_t wake = 0;
    while ((wake == 0) && (SDL_PollEvent(&event) != 0))
    {
        if ((event.type == SDL_KEYUP) && (event.key.keysym.scancode == CODE_MENU))
        {
            wake = 1;
        }
    }
    return wake;
}

static int32_t PAD_hasButton(uint32_t mask, uint32_t btn)
{
    return ((mask & btn) != 0U) ? 1 : 0;
}

int32_t PAD_anyPressed(void)
{
    return (pad.is_pressed != BTN_NONE) ? 1 : 0;
}
int32_t PAD_anyJustReleased(void)
{
    return (pad.just_released != BTN_NONE) ? 1 : 0;
}

int32_t PAD_justPressed(uint32_t btn)
{
    return PAD_hasButton(pad.just_pressed, btn);
}
int32_t PAD_isPressed(uint32_t btn)
{
    return PAD_hasButton(pad.is_pressed, btn);
}
int32_t PAD_justReleased(uint32_t btn)
{
    return PAD_hasButton(pad.just_released, btn);
}
int32_t PAD_justRepeated(uint32_t btn)
{
    return PAD_hasButton(pad.just_repeated, btn);
}

int32_t PAD_tappedMenu(uint32_t now)
{
#define MENU_DELAY 250U
    static uint32_t menu_start = 0;
    static bool ignore_menu = false;
    if (PAD_justPressed(BTN_MENU) != 0)
    {
        ignore_menu = false;
        menu_start = now;
    }
    else if ((PAD_isPressed(BTN_MENU) != 0) && (BTN_MOD_BRIGHTNESS == BTN_MENU) &&
             ((PAD_justPressed(BTN_MOD_PLUS) != 0) || (PAD_justPressed(BTN_MOD_MINUS) != 0)))
    {
        ignore_menu = true;
    }
    else
    {
    }
    return (!ignore_menu && (PAD_justReleased(BTN_MENU) != 0) && ((now - menu_start) < MENU_DELAY)) ? 1 : 0;
}

static void PWR_updateBatteryStatus(void)
{
    PLAT_getBatteryStatus(&pwr.is_charging, &pwr.charge);
    PLAT_setLowBatteryLED(((pwr.is_charging == 0) && (pwr.charge <= PWR_LOW_CHARGE)) ? 1 : 0);
}

static void *PWR_monitorBattery(void *arg)
{
    (void) arg;
    while (true)
    {
        (void) sleep(5);
        PWR_updateBatteryStatus();
    }
    return NULL;
}

void PWR_init(void)
{
    pwr.can_sleep = true;
    pwr.can_poweroff = true;
    pwr.can_autosleep = true;

    pwr.requested_sleep = false;
    pwr.requested_wake = false;

    pwr.charge = PWR_LOW_CHARGE;

    PWR_updateBatteryStatus();
    if (pthread_create(&pwr.battery_pt, NULL, &PWR_monitorBattery, NULL) == 0)
    {
        pwr.initialized = true;
    }
    else
    {
        LOG_error("PWR_init: could not start the battery thread\n");
    }
}
void PWR_quit(void)
{
    if (pwr.initialized)
    {
        (void) pthread_cancel(pwr.battery_pt);
        (void) pthread_join(pwr.battery_pt, NULL);
    }
}

int32_t PWR_ignoreSettingInput(uint32_t btn, int32_t show_setting)
{
    return ((show_setting != 0) && ((btn == BTN_MOD_PLUS) || (btn == BTN_MOD_MINUS))) ? 1 : 0;
}

static void PWR_logBattery(void)
{
    int32_t up = 0;
    FILE *uf = fopen("/proc/uptime", "r");
    if (uf != NULL)
    {
        double s = 0.0;
        if (fscanf(uf, "%lf", &s) == 1)
        {
            up = (int32_t) s;
        }
        (void) fclose(uf);
    }
    FILE *f = fopen(USERDATA_PATH "/battery.csv", "a");
    if (f != NULL)
    {
        bool ok = true;
        if (fprintf(f, "%d,%d,%d\n", up, pwr.charge, pwr.is_charging) <= 0)
        {
            ok = false;
        }
        if (fclose(f) != 0)
        {
            ok = false;
        }
        if (!ok)
        {
            LOG_warn("battery log: append failed\n");
        }
    }
}

static void PWR_fauxSleep(void);
static int32_t PWR_preventAutosleep(void);

void PWR_update(int32_t *dirty_ptr, int32_t *show_setting_ptr, PWR_callback_t *before_sleep, PWR_callback_t *after_sleep)
{
    int32_t dirty = (dirty_ptr != NULL) ? *dirty_ptr : 0;
    int32_t show_setting = (show_setting_ptr != NULL) ? *show_setting_ptr : 0;

    static uint32_t last_input_at = 0;
    static uint32_t checked_charge_at = 0;
    static uint32_t power_pressed_at = 0;
    static int32_t was_muted = -1;
    if (was_muted == -1)
    {
        was_muted = GetMute();
    }

    static int32_t was_charging = -1;
    if (was_charging == -1)
    {
        was_charging = pwr.is_charging;
    }

    uint32_t now = SDL_GetTicks();
    if ((was_charging != 0) || (PAD_anyPressed() != 0) || (last_input_at == 0U))
    {
        last_input_at = now;
    }

#define CHARGE_DELAY 1000U
    if ((dirty != 0) || ((now - checked_charge_at) >= CHARGE_DELAY))
    {
        int32_t is_charging = pwr.is_charging;
        if (was_charging != is_charging)
        {
            was_charging = is_charging;
            dirty = 1;
        }
        checked_charge_at = now;
    }

    static uint32_t logged_battery_at = 0;
    if ((logged_battery_at == 0U) || ((now - logged_battery_at) >= BATTERY_LOG_MS))
    {
        PWR_logBattery();
        logged_battery_at = now;
    }

    if ((PAD_justReleased(BTN_POWEROFF) != 0) || ((power_pressed_at != 0U) && ((now - power_pressed_at) >= POWEROFF_HOLD_MS)))
    {
        if (before_sleep != NULL)
        {
            before_sleep();
        }
        PWR_powerOff();
    }

    if (PAD_justPressed(BTN_POWER) != 0)
    {
        power_pressed_at = now;
    }

#define SLEEP_DELAY 30000U
    if (((now - last_input_at) >= SLEEP_DELAY) && (PWR_preventAutosleep() != 0))
    {
        last_input_at = now;
    }

    if (pwr.requested_sleep ||
        ((now - last_input_at) >= SLEEP_DELAY) ||
        (pwr.can_sleep && (PAD_justReleased(BTN_SLEEP) != 0))
    )
    {
        pwr.requested_sleep = false;
        if (before_sleep != NULL)
        {
            before_sleep();
        }
        PWR_fauxSleep();
        if (after_sleep != NULL)
        {
            after_sleep();
        }

        now = SDL_GetTicks();
        last_input_at = now;
        power_pressed_at = 0;
        dirty = 1;
    }

    if ((show_setting != 0) && (PAD_isPressed(BTN_MOD_VOLUME) == 0) && (PAD_isPressed(BTN_MOD_BRIGHTNESS) == 0))
    {
        show_setting = 0;
        dirty = 1;
    }

    if ((PAD_isPressed(BTN_MOD_VOLUME) != 0) || (PAD_isPressed(BTN_MOD_BRIGHTNESS) != 0))
    {
        if (PAD_isPressed(BTN_MOD_BRIGHTNESS) != 0)
        {
            show_setting = 1;
        }
        else
        {
            show_setting = 2;
        }
    }

    int32_t muted = GetMute();
    if (muted != was_muted)
    {
        was_muted = muted;
        show_setting = 2;
    }

    if (show_setting != 0)
    {
        dirty = 1;
    }
    if (dirty_ptr != NULL)
    {
        *dirty_ptr = dirty;
    }
    if (show_setting_ptr != NULL)
    {
        *show_setting_ptr = show_setting;
    }
}

void PWR_disableSleep(void)
{
    pwr.can_sleep = false;
}
void PWR_enableSleep(void)
{
    pwr.can_sleep = true;
}

void PWR_powerOff(void)
{
    if (pwr.can_poweroff)
    {
        int32_t w = FIXED_WIDTH;
        int32_t h = FIXED_HEIGHT;
        int32_t p = FIXED_PITCH;
        if (GetHDMI() != 0)
        {
            w = HDMI_WIDTH;
            h = HDMI_HEIGHT;
            p = HDMI_PITCH;
        }
        gfx.screen = GFX_resize(w, h, p);

        const char *msg;
        if (HAS_POWER_BUTTON || HAS_POWEROFF_BUTTON)
        {
            msg = exists(AUTO_RESUME_PATH) ? "Quicksave created,\npowering off" : "Powering off";
        }
        else
        {
            msg = exists(AUTO_RESUME_PATH) ? "Quicksave created,\npower off now" : "Power off now";
        }

        PLAT_clearVideo(gfx.screen);
        GFX_blitMessage(font.large, msg, gfx.screen, &(SDL_Rect) {0, 0, gfx.screen->w, gfx.screen->h});
        GFX_flip(gfx.screen);
        PLAT_powerOff();
    }
}

static void PWR_enterSleep(void)
{
    SDL_PauseAudio(1);
    if (GetHDMI() != 0)
    {
        PLAT_clearVideo(gfx.screen);
        PLAT_flip(gfx.screen, 0);
    }
    else
    {
        SetRawVolume(MUTE_VOLUME_RAW);
        PLAT_enableBacklight(0);
    }
    if (signalProcesses("keymon.elf", SIGSTOP) != 0)
    {
        LOG_warn("could not pause keymon for sleep\n");
    }

    sync();
}
static void PWR_exitSleep(void)
{
    if (signalProcesses("keymon.elf", SIGCONT) != 0)
    {
        LOG_warn("could not resume keymon after sleep\n");
    }
    if (GetHDMI() != 0)
    {
    }
    else
    {
        PLAT_enableBacklight(1);
        SetVolume(GetVolume());
    }
    SDL_PauseAudio(0);

    sync();
}

static void PWR_waitForWake(void)
{
    uint32_t sleep_ticks = SDL_GetTicks();
    while (PAD_wake() == 0)
    {
        if (pwr.requested_wake)
        {
            pwr.requested_wake = false;
            break;
        }
        SDL_Delay(WAKE_POLL_MS);
        if (pwr.can_poweroff && ((SDL_GetTicks() - sleep_ticks) >= SLEEP_POWEROFF_MS))
        {
            if (pwr.is_charging != 0)
            {
                sleep_ticks += SLEEP_RECHECK_MS;
            }
            else
            {
                PWR_powerOff();
            }
        }
    }

    return;
}
static void PWR_fauxSleep(void)
{
    GFX_clear(gfx.screen);
    PAD_reset();
    PWR_enterSleep();
    PWR_waitForWake();
    PWR_exitSleep();
    PAD_reset();
}

void PWR_disableAutosleep(void)
{
    pwr.can_autosleep = false;
}
void PWR_enableAutosleep(void)
{
    pwr.can_autosleep = true;
}
static int32_t PWR_preventAutosleep(void)
{
    return ((pwr.is_charging != 0) || !pwr.can_autosleep || (GetHDMI() != 0)) ? 1 : 0;
}

int32_t PLAT_setDateTime(int32_t y, int32_t m, int32_t d, int32_t h, int32_t i, int32_t s)
{
    char when[64];
    (void) snprintf(when, sizeof(when), "%d-%d-%d %d:%d:%d", y, m, d, h, i, s);
    char date[] = "date";
    char set[] = "-s";
    char *const date_argv[] = {date, set, when, NULL};
    char hwclock[] = "hwclock";
    char utc[] = "--utc";
    char write_rtc[] = "-w";
    char *const hwclock_argv[] = {hwclock, utc, write_rtc, NULL};
    (void) runCommand(date_argv);
    return (runCommand(hwclock_argv) == 0) ? 0 : -1;
}
