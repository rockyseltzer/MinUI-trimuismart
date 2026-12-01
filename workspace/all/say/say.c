// say: shows a message on screen until A or B is pressed.
//
// usage: say.elf MESSAGE

#include <stdbool.h>
#include <stdio.h>

#include <msettings.h>

#include "api.h"
#include "defines.h"
#include "utils.h"

int main(int32_t argc, char *argv[])
{
    int32_t status = EXIT_SUCCESS;
    if (argc < 2)
    {
        status = EXIT_FAILURE;
    }
    else
    {
        char msg[1024];
        (void) snprintf(msg, sizeof(msg), "%s", argv[1]);

        PWR_setCPUSpeed(CPU_SPEED_MENU);

        SDL_Surface *screen = GFX_init(MODE_MAIN);
        PAD_init();
        PWR_init();
        InitSettings();

        bool quit = false;

        int32_t dirty = 1;
        while (!quit)
        {
            PAD_poll();
            if ((PAD_justPressed(BTN_A) != 0) || (PAD_justPressed(BTN_B) != 0))
            {
                quit = true;
            }

            if (dirty != 0)
            {
                GFX_clear(screen);

                GFX_blitMessage(font.large, msg, screen,
                                &(SDL_Rect) {0, 0, screen->w, screen->h - SCALE1(PADDING + PILL_SIZE + PADDING)});
                (void) GFX_blitButtonGroup((const char *[]) {"A", "OKAY", NULL}, 1, screen, 1);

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
    }
    return status;
}
