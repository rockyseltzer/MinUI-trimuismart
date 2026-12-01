// clock: the Clock tool. Sets the date and time with the D-pad and saves them
// to the hardware clock. Loosely based on
// https://github.com/gameblabla/clock_sdl_app

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <msettings.h>

#include "api.h"
#include "defines.h"
#include "utils.h"

#define DIGIT_WIDTH  (10)
#define DIGIT_HEIGHT (16)
#define CHAR_SLASH   (10)
#define CHAR_COLON   (11)
#define CHAR_COUNT   (12)

#define TM_YEAR_BASE     (1900)
#define YEAR_MIN         (1970)
#define YEAR_MAX         (2100)
#define MONTHS_PER_YEAR  (12)
#define FEBRUARY_DAYS    (28)
#define FEBRUARY_DAYS_LEAP (29)
#define SHORT_MONTH_DAYS (30)
#define LONG_MONTH_DAYS  (31)
#define LEAP_YEAR_EVERY  (4)
#define LEAP_SKIP_EVERY  (100)
#define LEAP_KEEP_EVERY  (400)
#define HOURS_PER_DAY    (24)
#define HOURS_PER_HALF_DAY (12)
#define MINUTES_PER_HOUR (60)
#define SECONDS_PER_MINUTE (60)

#define DECIMAL_TEN      (10)
#define DECIMAL_HUNDRED  (100)
#define DECIMAL_THOUSAND (1000)

#define SETTING_SHOW_MS (1000U)

#define CURSOR_BAR_Y      (19)
#define CURSOR_YEAR_W     (50)
#define CURSOR_FIELD_W    (30)

enum
{
    CURSOR_YEAR,
    CURSOR_MONTH,
    CURSOR_DAY,
    CURSOR_HOUR,
    CURSOR_MINUTE,
    CURSOR_SECOND,
    CURSOR_AMPM,
};

static uint32_t statusIcons(void)
{
    uint32_t online = (PLAT_isOnline() != 0) ? 1U : 0U;
    uint32_t bluetooth = (PLAT_isBluetoothOn() != 0) ? 2U : 0U;
    return online | bluetooth;
}

typedef struct
{
    int32_t year;
    int32_t month;
    int32_t day;
    int32_t hour;
    int32_t minute;
    int32_t second;
} DateTime;

typedef struct
{
    SDL_Surface *digits;
    SDL_Surface *screen;
} Canvas;

static int32_t blit(const Canvas *canvas, int32_t i, int32_t x, int32_t y)
{
    (void) SDL_BlitSurface(canvas->digits, &(SDL_Rect) {i * SCALE1(DIGIT_WIDTH), 0, SCALE2(DIGIT_WIDTH, DIGIT_HEIGHT)}, canvas->screen, &(SDL_Rect) {x, y, 0, 0});
    return x + SCALE1(DIGIT_WIDTH);
}
static void blitBar(SDL_Surface *screen, int32_t x, int32_t y, int32_t w)
{
    GFX_blitPill(ASSET_UNDERLINE, screen, &(SDL_Rect) {x, y, w, 0});
}
static int32_t blitNumber(const Canvas *canvas, int32_t number, int32_t x, int32_t y)
{
    int32_t num = number;
    int32_t next_x = x;
    int32_t n;
    if (num >= DECIMAL_THOUSAND)
    {
        n = num / DECIMAL_THOUSAND;
        num %= DECIMAL_THOUSAND;
        next_x = blit(canvas, n, next_x, y);

        n = num / DECIMAL_HUNDRED;
        num %= DECIMAL_HUNDRED;
        next_x = blit(canvas, n, next_x, y);
    }
    n = num / DECIMAL_TEN;
    num %= DECIMAL_TEN;
    next_x = blit(canvas, n, next_x, y);

    n = num;
    next_x = blit(canvas, n, next_x, y);

    return next_x;
}
static void validate(DateTime *dt)
{
    int32_t february_days = FEBRUARY_DAYS;
    if ((((dt->year % LEAP_YEAR_EVERY) == 0) && ((dt->year % LEAP_SKIP_EVERY) != 0)) ||
        ((dt->year % LEAP_KEEP_EVERY) == 0))
    {
        february_days = FEBRUARY_DAYS_LEAP;
    }

    if (dt->month > MONTHS_PER_YEAR)
    {
        dt->month -= MONTHS_PER_YEAR;
    }
    else if (dt->month < 1)
    {
        dt->month += MONTHS_PER_YEAR;
    }
    else
    {
    }

    if (dt->year > YEAR_MAX)
    {
        dt->year = YEAR_MAX;
    }
    else if (dt->year < YEAR_MIN)
    {
        dt->year = YEAR_MIN;
    }
    else
    {
    }

    switch (dt->month)
    {
        case 2:
            if (dt->day > february_days)
            {
                dt->day -= february_days;
            }
            else if (dt->day < 1)
            {
                dt->day += february_days;
            }
            else
            {
            }
            break;
        case 4:
        case 6:
        case 9:
        case 11:
            if (dt->day > SHORT_MONTH_DAYS)
            {
                dt->day -= SHORT_MONTH_DAYS;
            }
            else if (dt->day < 1)
            {
                dt->day += SHORT_MONTH_DAYS;
            }
            else
            {
            }

            break;
        default:
            if (dt->day > LONG_MONTH_DAYS)
            {
                dt->day -= LONG_MONTH_DAYS;
            }
            else if (dt->day < 1)
            {
                dt->day += LONG_MONTH_DAYS;
            }
            else
            {
            }
            break;
    }

    if (dt->hour >= HOURS_PER_DAY)
    {
        dt->hour -= HOURS_PER_DAY;
    }
    else if (dt->hour < 0)
    {
        dt->hour += HOURS_PER_DAY;
    }
    else
    {
    }
    if (dt->minute >= MINUTES_PER_HOUR)
    {
        dt->minute -= MINUTES_PER_HOUR;
    }
    else if (dt->minute < 0)
    {
        dt->minute += MINUTES_PER_HOUR;
    }
    else
    {
    }
    if (dt->second >= SECONDS_PER_MINUTE)
    {
        dt->second -= SECONDS_PER_MINUTE;
    }
    else if (dt->second < 0)
    {
        dt->second += SECONDS_PER_MINUTE;
    }
    else
    {
    }
}

int main(void)
{
    PWR_setCPUSpeed(CPU_SPEED_MENU);

    SDL_Surface *screen = GFX_init(MODE_MAIN);
    PAD_init();
    PWR_init();
    InitSettings();

    SDL_Surface *digits = SDL_CreateRGBSurface(SDL_SWSURFACE, SCALE2(DIGIT_WIDTH * CHAR_COUNT, DIGIT_HEIGHT), FIXED_DEPTH, RGBA_MASK_AUTO);
    int32_t exit_code = EXIT_SUCCESS;
    if (!digits)
    {
        LOG_error("clock: no memory for the digits\n");
        QuitSettings();
        PWR_quit();
        PAD_quit();
        GFX_quit();
        exit_code = EXIT_FAILURE;
    }
    else
    {
        (void) SDL_FillRect(digits, NULL, RGB_BLACK);

        const char *chars[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "/", ":", NULL};
        const char *c;
        int32_t i = 0;
        c = chars[i];
        while (c != NULL)
        {
            SDL_Surface *digit = TTF_RenderUTF8_Blended(font.large, c, COLOR_WHITE);
            double y_offset = (i == CHAR_COLON) ? (-1.5 * (double) FIXED_SCALE) : 0.0;
            int32_t y = (int32_t) y_offset;
            (void) SDL_BlitSurface(digit, NULL, digits,
                            &(SDL_Rect) {(i * SCALE1(DIGIT_WIDTH)) + (SCALE1(DIGIT_WIDTH) - digit->w) / 2,
                                         y + (SCALE1(DIGIT_HEIGHT) - digit->h) / 2, 0, 0});
            SDL_FreeSurface(digit);
            i += 1;
            c = chars[i];
        }

        const Canvas canvas = {digits, screen};
        bool quit = false;
        bool save_changes = false;
        int32_t select_cursor = 0;
        bool show_24hour = (exists(USERDATA_PATH "/show_24hour") != 0);

        time_t t = time(NULL);
        struct tm tm;
        (void) memset(&tm, 0, sizeof(tm));
        struct tm now;
        if (localtime_r(&t, &now) != NULL)
        {
            tm = now;
        }
        else
        {
            LOG_warn("clock: no local time, starting from 1900-01-01\n");
        }

        DateTime dt;
        dt.day = tm.tm_mday;
        dt.month = tm.tm_mon + 1;
        dt.year = tm.tm_year + TM_YEAR_BASE;
        dt.hour = tm.tm_hour;
        dt.minute = tm.tm_min;
        dt.second = tm.tm_sec;
        bool am_selected = (tm.tm_hour < HOURS_PER_HALF_DAY);

        int32_t option_count = 7;

        int32_t dirty = 1;
        int32_t show_setting = 0;
        uint32_t was_status = statusIcons();
        int32_t last_volume = GetVolume();
        int32_t last_brightness = GetBrightness();
        uint32_t setting_changed_at = 0;
        while (!quit)
        {
            PAD_poll();

            if (PAD_justRepeated(BTN_UP) != 0)
            {
                dirty = 1;
                switch (select_cursor)
                {
                    case CURSOR_YEAR:
                        dt.year++;
                        break;
                    case CURSOR_MONTH:
                        dt.month++;
                        break;
                    case CURSOR_DAY:
                        dt.day++;
                        break;
                    case CURSOR_HOUR:
                        dt.hour++;
                        break;
                    case CURSOR_MINUTE:
                        dt.minute++;
                        break;
                    case CURSOR_SECOND:
                        dt.second++;
                        break;
                    case CURSOR_AMPM:
                        dt.hour += HOURS_PER_HALF_DAY;
                        break;
                    default:
                        break;
                }
            }
            else if (PAD_justRepeated(BTN_DOWN) != 0)
            {
                dirty = 1;
                switch (select_cursor)
                {
                    case CURSOR_YEAR:
                        dt.year--;
                        break;
                    case CURSOR_MONTH:
                        dt.month--;
                        break;
                    case CURSOR_DAY:
                        dt.day--;
                        break;
                    case CURSOR_HOUR:
                        dt.hour--;
                        break;
                    case CURSOR_MINUTE:
                        dt.minute--;
                        break;
                    case CURSOR_SECOND:
                        dt.second--;
                        break;
                    case CURSOR_AMPM:
                        dt.hour -= HOURS_PER_HALF_DAY;
                        break;
                    default:
                        break;
                }
            }
            else if (PAD_justRepeated(BTN_LEFT) != 0)
            {
                dirty = 1;
                select_cursor--;
                if (select_cursor < 0)
                {
                    select_cursor += option_count;
                }
            }
            else if (PAD_justRepeated(BTN_RIGHT) != 0)
            {
                dirty = 1;
                select_cursor++;
                if (select_cursor >= option_count)
                {
                    select_cursor -= option_count;
                }
            }
            else if (PAD_justPressed(BTN_A) != 0)
            {
                save_changes = true;
                quit = true;
            }
            else if (PAD_justPressed(BTN_B) != 0)
            {
                quit = true;
            }
            else if (PAD_justPressed(BTN_SELECT) != 0)
            {
                dirty = 1;
                show_24hour = !show_24hour;
                option_count = (show_24hour ? CURSOR_SECOND : CURSOR_AMPM) + 1;
                if (select_cursor >= option_count)
                {
                    select_cursor -= option_count;
                }

                if (show_24hour)
                {
                    touch(USERDATA_PATH "/show_24hour");
                    if (exists(USERDATA_PATH "/show_24hour") == 0)
                    {
                        LOG_warn("clock: could not save the 24-hour setting\n");
                    }
                }
                else
                {
                    if (unlink(USERDATA_PATH "/show_24hour") != 0)
                    {
                        LOG_warn("clock: could not save the 12-hour setting\n");
                    }
                }
            }
            else
            {
            }

            PWR_update(&dirty, NULL, NULL, NULL);

            int32_t volume = GetVolume();
            int32_t brightness = GetBrightness();
            if ((volume != last_volume) || (brightness != last_brightness))
            {
                show_setting = (brightness != last_brightness) ? 1 : 2;
                setting_changed_at = SDL_GetTicks();
                last_volume = volume;
                last_brightness = brightness;
                dirty = 1;
            }
            else if ((show_setting != 0) && ((SDL_GetTicks() - setting_changed_at) >= SETTING_SHOW_MS))
            {
                show_setting = 0;
                dirty = 1;
            }
            else
            {
            }

            uint32_t status = statusIcons();
            if (status != was_status)
            {
                dirty = 1;
            }
            was_status = status;

            if (dirty != 0)
            {
                validate(&dt);

                GFX_clear(screen);

                (void) GFX_blitHardwareGroup(screen, show_setting);

                if (show_setting != 0)
                {
                    GFX_blitHardwareHints(screen, show_setting);
                }
                else
                {
                    (void) GFX_blitButtonGroup((const char *[]) {"SELECT", show_24hour ? "12 HOUR" : "24 HOUR", NULL}, 0, screen,
                                        0);
                }

                (void) GFX_blitButtonGroup((const char *[]) {"B", "CANCEL", "A", "SET", NULL}, 1, screen, 1);

                int32_t ox = (screen->w - (show_24hour ? SCALE1(188) : SCALE1(223))) / 2;

                int32_t x = ox;
                int32_t y = SCALE1((((FIXED_HEIGHT / FIXED_SCALE) - PILL_SIZE - DIGIT_HEIGHT) / 2));

                x = blitNumber(&canvas, dt.year, x, y);
                x = blit(&canvas, CHAR_SLASH, x, y);
                x = blitNumber(&canvas, dt.month, x, y);
                x = blit(&canvas, CHAR_SLASH, x, y);
                x = blitNumber(&canvas, dt.day, x, y);
                x += SCALE1(10);

                am_selected = (dt.hour < HOURS_PER_HALF_DAY);
                if (show_24hour)
                {
                    x = blitNumber(&canvas, dt.hour, x, y);
                }
                else
                {
                    int32_t hour = dt.hour;
                    if (hour == 0)
                    {
                        hour = HOURS_PER_HALF_DAY;
                    }
                    else if (hour > HOURS_PER_HALF_DAY)
                    {
                        hour -= HOURS_PER_HALF_DAY;
                    }
                    else
                    {
                    }
                    x = blitNumber(&canvas, hour, x, y);
                }
                x = blit(&canvas, CHAR_COLON, x, y);
                x = blitNumber(&canvas, dt.minute, x, y);
                x = blit(&canvas, CHAR_COLON, x, y);
                x = blitNumber(&canvas, dt.second, x, y);

                int32_t ampm_w = 0;
                if (!show_24hour)
                {
                    x += SCALE1(10);
                    SDL_Surface *text = TTF_RenderUTF8_Blended(font.large, am_selected ? "AM" : "PM", COLOR_WHITE);
                    ampm_w = text->w + SCALE1(2);
                    (void) SDL_BlitSurface(text, NULL, screen,
                                    &(SDL_Rect) {x, y + (SCALE1(DIGIT_HEIGHT) - text->h) / 2, 0, 0});
                    SDL_FreeSurface(text);
                }

                x = ox;
                y += SCALE1(CURSOR_BAR_Y);
                if (select_cursor != CURSOR_YEAR)
                {
                    x += SCALE1(CURSOR_YEAR_W);
                    x += (select_cursor - 1) * SCALE1(CURSOR_FIELD_W);
                }
                blitBar(screen, x, y,
                        ((select_cursor == CURSOR_YEAR) ? SCALE1(40) : ((select_cursor == CURSOR_AMPM) ? ampm_w : SCALE1(20))));

                GFX_flip(screen);
                dirty = 0;
            }
            else
            {
                GFX_sync();
            }
        }

        SDL_FreeSurface(digits);

        QuitSettings();
        PWR_quit();
        PAD_quit();
        GFX_quit();

        if (save_changes)
        {
            if (PLAT_setDateTime(dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second) != 0)
            {
                LOG_error("clock: setting the date and time failed\n");
            }
        }
    }
    return exit_code;
}
