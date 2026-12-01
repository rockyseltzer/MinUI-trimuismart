// info: a read-only page of facts, laid out like the About screen: gray
// labels and white values, left-aligned, in a small font. Labels take at most
// half the width, and labels or values too wide end in "...". Up/Down scroll
// a line, Left/Right a page, B exits.
//
// usage: info.elf TITLE FILE
//   FILE: one "label<TAB>value" per line (Hardware.pak writes it)
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <msettings.h>

#include "api.h"
#include "defines.h"
#include "utils.h"

#define MAX_ROWS    64
#define MAX_TEXT    128
#define LINE_HEIGHT 16
#define SCROLL_ARROW_W (24)

static char labels[MAX_ROWS][MAX_TEXT];
static char values[MAX_ROWS][MAX_TEXT];
static int32_t count = 0;

static void load(const char *path)
{
    FILE *file = fopen(path, "r");
    if (file != NULL)
    {
        char line[MAX_TEXT * 2];
        while ((count < MAX_ROWS) && (fgets(line, sizeof(line), file) != NULL))
        {
            normalizeNewline(line);
            trimTrailingNewlines(line);
            char *tab = strchr(line, '\t');
            if (tab == NULL)
            {
                continue;
            }
            *tab = '\0';
            (void) snprintf(labels[count], MAX_TEXT, "%s", line);
            (void) snprintf(values[count], MAX_TEXT, "%s", &tab[1]);
            count++;
        }
        (void) fclose(file);
    }
}

static void fit(TTF_Font *ttf, const char *text, char *out, size_t size, int32_t max_width)
{
    int32_t w;
    (void) snprintf(out, size, "%s", text);
    TTF_SizeUTF8(ttf, out, &w, NULL);
    bool fits = (w <= max_width);
    size_t len = strlen(out);
    while (!fits && (len > 0U))
    {
        len--;
        while ((len > 0U) && (((uint8_t) out[len] & UTF8_CONTINUATION_MASK) == UTF8_CONTINUATION))
        {
            len--;
        }
        if ((len + 4U) <= size)
        {
            (void) snprintf(&out[len], size - len, "...");
            TTF_SizeUTF8(ttf, out, &w, NULL);
            fits = (w <= max_width);
        }
    }
    if (!fits)
    {
        (void) snprintf(out, size, "...");
    }
}

int main(int32_t argc, char *argv[])
{
    int32_t status = 0;
    if (argc < 3)
    {
        (void) puts("usage: info.elf TITLE FILE");
        status = 1;
    }
    else
    {
        const char *title = argv[1];
        load(argv[2]);

        PWR_setCPUSpeed(CPU_SPEED_MENU);
        SDL_Surface *screen = GFX_init(MODE_MAIN);
        PAD_init();
        PWR_init();
        InitSettings();

        int32_t x = SCALE1(PADDING + BUTTON_PADDING);
        int32_t label_max = (screen->w - (x * 2)) / 2;
        int32_t label_w = 0;
        for (int32_t i = 0; i < count; i++)
        {
            int32_t w;
            TTF_SizeUTF8(font.small, labels[i], &w, NULL);
            label_w = MAX(label_w, w);
        }
        label_w = MIN(label_w, label_max);
        int32_t value_x = x + label_w + SCALE1(8);
        int32_t value_w = screen->w - value_x - SCALE1(PADDING + BUTTON_PADDING);
        int32_t top = SCALE1(PADDING + PILL_SIZE + 4);
        int32_t bottom = screen->h - SCALE1(PADDING + PILL_SIZE + 4);
        int32_t per_page = 0;
        if (bottom > top)
        {
            per_page = (bottom - top) / SCALE1(LINE_HEIGHT);
        }
        int32_t max_start = (count > per_page) ? (count - per_page) : 0;

        int32_t start = 0;
        bool quit = false;
        int32_t dirty = 1;
        int32_t show_setting = 0;
        while (!quit)
        {
            PAD_poll();
            if (PAD_justPressed(BTN_B) != 0)
            {
                quit = true;
            }
            int32_t old = start;
            if (PAD_justRepeated(BTN_UP) != 0)
            {
                start--;
            }
            if (PAD_justRepeated(BTN_DOWN) != 0)
            {
                start++;
            }
            if (PAD_justRepeated(BTN_LEFT) != 0)
            {
                start -= per_page;
            }
            if (PAD_justRepeated(BTN_RIGHT) != 0)
            {
                start += per_page;
            }
            start = MAX(0, MIN(start, max_start));
            if (start != old)
            {
                dirty = 1;
            }

            PWR_update(&dirty, &show_setting, NULL, NULL);
            if (dirty == 0)
            {
                GFX_sync();
                continue;
            }

            GFX_clear(screen);
            (void) GFX_blitHardwareGroup(screen, show_setting);

            SDL_Surface *text = TTF_RenderUTF8_Blended(font.medium, title, COLOR_GRAY);
            int32_t title_y = SCALE1(PADDING) + GFX_textY(font.medium, SCALE1(PILL_SIZE));
            (void) SDL_BlitSurface(text, NULL, screen, &(SDL_Rect) {x, title_y, 0, 0});
            SDL_FreeSurface(text);

            int32_t y = top;
            if (count == 0)
            {
                text = TTF_RenderUTF8_Blended(font.small, "Nothing to show", COLOR_DARK_TEXT);
                (void) SDL_BlitSurface(text, NULL, screen, &(SDL_Rect) {x, y, 0, 0});
                SDL_FreeSurface(text);
            }
            for (int32_t i = start; (i < count) && (i < (start + per_page)); i++)
            {
                char shown[MAX_TEXT];
                fit(font.small, labels[i], shown, sizeof(shown), label_w);
                text = TTF_RenderUTF8_Blended(font.small, shown, COLOR_DARK_TEXT);
                (void) SDL_BlitSurface(text, NULL, screen, &(SDL_Rect) {x, y, 0, 0});
                SDL_FreeSurface(text);

                fit(font.small, values[i], shown, sizeof(shown), value_w);
                text = TTF_RenderUTF8_Blended(font.small, shown, COLOR_WHITE);
                (void) SDL_BlitSurface(text, NULL, screen, &(SDL_Rect) {value_x, y, 0, 0});
                SDL_FreeSurface(text);
                y += SCALE1(LINE_HEIGHT);
            }

            int32_t ax = (screen->w - SCALE1(SCROLL_ARROW_W)) / 2;
            if (start > 0)
            {
                GFX_blitAsset(ASSET_SCROLL_UP, NULL, screen, &(SDL_Rect) {ax, top - SCALE1(6 + 2), 0, 0});
            }
            if (start < max_start)
            {
                GFX_blitAsset(ASSET_SCROLL_DOWN, NULL, screen, &(SDL_Rect) {ax, bottom + SCALE1(2), 0, 0});
            }

            if (show_setting != 0)
            {
                GFX_blitHardwareHints(screen, show_setting);
            }
            else
            {
                (void) GFX_blitButtonGroup((const char *[]) {"B", "BACK", NULL}, 0, screen, 1);
            }

            GFX_flip(screen);
            dirty = 0;
        }

        QuitSettings();
        PWR_quit();
        GFX_quit();
    }
    return status;
}
