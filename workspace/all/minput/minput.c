// minput: Button Test (Input.pak). Lights up each button as it's pressed.

#include <stdbool.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include <msettings.h>

#include "api.h"
#include "defines.h"
#include "sdl.h"
#include "utils.h"

#define WIDE_BUTTON_W (42)
#define META_PILL_W   (130)

static int32_t getButtonWidth(const char *label)
{
    int32_t w = 0;

    if (strlen(label) <= 2U)
    {
        w = SCALE1(BUTTON_SIZE);
    }
    else
    {
        SDL_Surface *text = TTF_RenderUTF8_Blended(font.tiny, label, COLOR_BUTTON_TEXT);
        w = SCALE1(BUTTON_SIZE) + text->w;
        SDL_FreeSurface(text);
    }
    return w;
}

static void blitButton(const char *label, SDL_Surface *dst, int32_t pressed, int32_t x, int32_t y, int32_t w_arg)
{
    int32_t w = w_arg;
    SDL_Rect point = {x, y, 0, 0};
    SDL_Surface *text;

    size_t len = strlen(label);
    if (len <= 2U)
    {
        text = TTF_RenderUTF8_Blended((len == 2U) ? font.small : font.medium, label, COLOR_BUTTON_TEXT);
        GFX_blitAsset((pressed != 0) ? ASSET_BUTTON : ASSET_HOLE, NULL, dst, &point);
        GFX_blitCentered(text, dst, point.x, point.y, SCALE1(BUTTON_SIZE), SCALE1(BUTTON_SIZE), (len == 1U) ? 1 : 0);
    }
    else
    {
        text = TTF_RenderUTF8_Blended(font.tiny, label, COLOR_BUTTON_TEXT);
        w = (w != 0) ? w : ((SCALE1(BUTTON_SIZE) / 2) + text->w);
        GFX_blitPill((pressed != 0) ? ASSET_BUTTON : ASSET_HOLE, dst, &(SDL_Rect) {point.x, point.y, w, SCALE1(BUTTON_SIZE)});
        GFX_blitCentered(text, dst, point.x, point.y, w, SCALE1(BUTTON_SIZE), 0);
    }

    SDL_FreeSurface(text);
}

int main(void)
{
    PWR_setCPUSpeed(CPU_SPEED_MENU);

    SDL_Surface *screen = GFX_init(MODE_MAIN);
    PAD_init();
    PWR_init();
    InitSettings();

    int32_t oy = SCALE1(PADDING + PILL_SIZE);

    bool quit = false;
    int32_t dirty = 1;
    while (!quit)
    {
        PAD_poll();

        if ((PAD_anyPressed() != 0) || (PAD_anyJustReleased() != 0))
        {
            dirty = 1;
        }
        if ((PAD_isPressed(BTN_SELECT) != 0) && (PAD_isPressed(BTN_START) != 0))
        {
            quit = true;
        }

        if (dirty != 0)
        {
            GFX_clear(screen);

            {
                int32_t x = SCALE1(BUTTON_MARGIN + PADDING + PILL_SIZE);
                int32_t y = oy;
                int32_t w = getButtonWidth("L1") + SCALE1(BUTTON_MARGIN) * 2;
                GFX_blitPill(ASSET_DARK_GRAY_PILL, screen, &(SDL_Rect) {x, y, w, 0});
                blitButton("L1", screen, PAD_isPressed(BTN_L1), x + SCALE1(BUTTON_MARGIN), y + SCALE1(BUTTON_MARGIN),
                           0);
            }

            {
                int32_t y = oy;
                int32_t w = getButtonWidth("R1") + SCALE1(BUTTON_MARGIN) * 2;
                int32_t x = FIXED_WIDTH - w - SCALE1(BUTTON_MARGIN + PADDING + PILL_SIZE);
                GFX_blitPill(ASSET_DARK_GRAY_PILL, screen, &(SDL_Rect) {x, y, w, 0});
                blitButton("R1", screen, PAD_isPressed(BTN_R1), x + SCALE1(BUTTON_MARGIN), y + SCALE1(BUTTON_MARGIN),
                           0);
            }

            {
                int32_t x = SCALE1(PADDING + PILL_SIZE);
                int32_t y = oy + SCALE1(PILL_SIZE * 2);
                int32_t o = SCALE1(BUTTON_MARGIN);

                (void) SDL_FillRect(screen,
                             &(SDL_Rect) {x, y + SCALE1(PILL_SIZE / 2), SCALE1(PILL_SIZE), SCALE1(PILL_SIZE * 2)},
                             RGB_DARK_GRAY);
                GFX_blitPill(ASSET_DARK_GRAY_PILL, screen, &(SDL_Rect) {x, y, 0, 0});
                blitButton("U", screen, PAD_isPressed(BTN_DPAD_UP), x + o, y + o, 0);

                y += SCALE1(PILL_SIZE * 2);
                GFX_blitPill(ASSET_DARK_GRAY_PILL, screen, &(SDL_Rect) {x, y, 0, 0});
                blitButton("D", screen, PAD_isPressed(BTN_DPAD_DOWN), x + o, y + o, 0);

                x -= SCALE1(PILL_SIZE);
                y -= SCALE1(PILL_SIZE);

                (void) SDL_FillRect(screen,
                             &(SDL_Rect) {x + SCALE1(PILL_SIZE / 2), y, SCALE1(PILL_SIZE * 2), SCALE1(PILL_SIZE)},
                             RGB_DARK_GRAY);

                GFX_blitPill(ASSET_DARK_GRAY_PILL, screen, &(SDL_Rect) {x, y, 0, 0});
                blitButton("L", screen, PAD_isPressed(BTN_DPAD_LEFT), x + o, y + o, 0);

                x += SCALE1(PILL_SIZE * 2);
                GFX_blitPill(ASSET_DARK_GRAY_PILL, screen, &(SDL_Rect) {x, y, 0, 0});
                blitButton("R", screen, PAD_isPressed(BTN_DPAD_RIGHT), x + o, y + o, 0);
            }

            {
                int32_t x = FIXED_WIDTH - SCALE1(PADDING + (PILL_SIZE * 3)) + SCALE1(PILL_SIZE);
                int32_t y = oy + SCALE1(PILL_SIZE * 2);
                int32_t o = SCALE1(BUTTON_MARGIN);

                GFX_blitPill(ASSET_DARK_GRAY_PILL, screen, &(SDL_Rect) {x, y, 0, 0});
                blitButton("X", screen, PAD_isPressed(BTN_X), x + o, y + o, 0);

                y += SCALE1(PILL_SIZE * 2);
                GFX_blitPill(ASSET_DARK_GRAY_PILL, screen, &(SDL_Rect) {x, y, 0, 0});
                blitButton("B", screen, PAD_isPressed(BTN_B), x + o, y + o, 0);

                x -= SCALE1(PILL_SIZE);
                y -= SCALE1(PILL_SIZE);

                GFX_blitPill(ASSET_DARK_GRAY_PILL, screen, &(SDL_Rect) {x, y, 0, 0});
                blitButton("Y", screen, PAD_isPressed(BTN_Y), x + o, y + o, 0);

                x += SCALE1(PILL_SIZE * 2);
                GFX_blitPill(ASSET_DARK_GRAY_PILL, screen, &(SDL_Rect) {x, y, 0, 0});
                blitButton("A", screen, PAD_isPressed(BTN_A), x + o, y + o, 0);
            }

            {
                int32_t bw = WIDE_BUTTON_W;
                int32_t pw = bw + (BUTTON_MARGIN * 2);
                int32_t x = (FIXED_WIDTH - SCALE1(pw)) / 2;
                int32_t y = oy + SCALE1(PILL_SIZE * 3);

                GFX_blitPill(ASSET_DARK_GRAY_PILL, screen, &(SDL_Rect) {x, y, SCALE1(pw), 0});
                blitButton("MENU", screen, PAD_isPressed(BTN_MENU), x + SCALE1(BUTTON_MARGIN),
                           y + SCALE1(BUTTON_MARGIN), SCALE1(bw));
            }

            {
                int32_t x = (FIXED_WIDTH - SCALE1(META_PILL_W)) / 2;
                int32_t y = oy + SCALE1(PILL_SIZE * 5);
                int32_t w = SCALE1(WIDE_BUTTON_W);

                GFX_blitPill(ASSET_DARK_GRAY_PILL, screen, &(SDL_Rect) {x, y, SCALE1(META_PILL_W), 0});
                x += SCALE1(BUTTON_MARGIN);
                y += SCALE1(BUTTON_MARGIN);
                blitButton("SELECT", screen, PAD_isPressed(BTN_SELECT), x, y, w);
                x += w + SCALE1(BUTTON_MARGIN);
                blitButton("START", screen, PAD_isPressed(BTN_START), x, y, w);
                x += w + SCALE1(BUTTON_MARGIN);

                SDL_Surface *text = TTF_RenderUTF8_Blended(font.tiny, "QUIT", COLOR_LIGHT_TEXT);
                int32_t text_y = y + GFX_textY(font.tiny, SCALE1(BUTTON_SIZE));
                (void) SDL_BlitSurface(text, NULL, screen, &(SDL_Rect) {x, text_y, 0, 0});
                SDL_FreeSurface(text);
            }

            GFX_flip(screen);
            dirty = 0;
        }
        else
        {
            GFX_sync();
        }
    }

    QuitSettings();
    PWR_quit();
    PAD_quit();
    GFX_quit();

    return EXIT_SUCCESS;
}
