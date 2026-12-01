// battery: the battery level over time (sampled by the launcher into
// battery.csv) as a filled graph, with a time axis and an estimate of the
// time left
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <msettings.h>

#include "api.h"
#include "defines.h"
#include "utils.h"

#define BATTERY_CSV USERDATA_PATH "/battery.csv"
#define MAXP        1024

#define SECS_PER_MIN       (60)
#define SECS_PER_HOUR      (3600)
#define SECS_PER_DAY       (86400)
#define ESTIMATE_MIN_SECS  (300)
#define ESTIMATE_MAX_HOURS (99)
#define PCT_MAX            (100)
#define GRID_STEP_PCT      (50)
#define GRAPH_MARGIN_LEFT   (10)
#define GRAPH_MARGIN_RIGHT  (28)
#define GRAPH_MARGIN_BOTTOM (44)
#define GRID_LEVEL  (70U)
#define FILL_R      (52U)
#define FILL_G      (168U)
#define FILL_B      (83U)
#define LINE_R      (130U)
#define LINE_G      (225U)
#define LINE_B      (140U)
#define CHARGE_R    (190U)
#define CHARGE_G    (245U)
#define CHARGE_B    (200U)

static int32_t ups[MAXP];
static int32_t pcts[MAXP];
static int32_t chgs[MAXP];

static int32_t read_field(const char **p, int32_t *out, int32_t last)
{
    int32_t ok = 0;
    char *end = NULL;
    errno = 0;
    int32_t value = strtol(*p, &end, 10);
    if ((end != *p) && (errno == 0) && (value >= 0) && ((last != 0) || (*end == ',')))
    {
        *out = value;
        *p = (last == 0) ? &end[1] : end;
        ok = 1;
    }
    return ok;
}

static void prune_file(int32_t total, int32_t base)
{
    FILE *o = fopen(BATTERY_CSV ".tmp", "w");
    if (o != NULL)
    {
        bool ok = true;
        int32_t k;
        for (k = 0; k < total; k++)
        {
            int32_t i = (base + k) % MAXP;
            if (fprintf(o, "%d,%d,%d\n", ups[i], pcts[i], chgs[i]) < 0)
            {
                ok = false;
                break;
            }
        }
        if (fflush(o) != 0)
        {
            ok = false;
        }
        ok = (fsync(fileno(o)) == 0) && ok;
        if (fclose(o) != 0)
        {
            ok = false;
        }
        if (!ok || (rename(BATTERY_CSV ".tmp", BATTERY_CSV) != 0))
        {
            (void) unlink(BATTERY_CSV ".tmp");
        }
    }
}
int main(void)
{
    PWR_setCPUSpeed(CPU_SPEED_MENU);

    SDL_Surface *screen = GFX_init(MODE_MAIN);
    PAD_init();
    PWR_init();
    InitSettings();

    int32_t count = 0;
    FILE *f = fopen(BATTERY_CSV, "r");
    if (f != NULL)
    {
        char line[64];
        int32_t up, pct, chg;
        while (fgets(line, sizeof(line), f) != NULL)
        {
            const char *p = line;
            if ((read_field(&p, &up, 0) != 0) && (read_field(&p, &pct, 0) != 0) && (read_field(&p, &chg, 1) != 0))
            {
                int32_t i = count % MAXP;
                ups[i] = up;
                pcts[i] = (int32_t) pct;
                chgs[i] = (int32_t) chg;
                count++;
                if (count > (2 * MAXP))
                {
                    count -= MAXP;
                }
            }
        }
        (void) fclose(f);
    }
    int32_t total = (count < MAXP) ? count : MAXP;
    int32_t base = (count <= MAXP) ? 0 : (count % MAXP);
    if (count > MAXP)
    {
        prune_file(total, base);
    }

    int32_t s = (total > 0) ? (total - 1) : 0;
    while (s > 0)
    {
        int32_t a = ups[(base + s - 1) % MAXP];
        int32_t b = ups[(base + s) % MAXP];
        if (a > b)
        {
            break;
        }
        s--;
    }
    int32_t sn = total - s;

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
        PWR_update(&dirty, &show_setting, NULL, NULL);
        if (dirty == 0)
        {
            GFX_sync();
            continue;
        }

        GFX_clear(screen);
        (void) GFX_blitHardwareGroup(screen, show_setting);

        int32_t cur_pct = (sn > 0) ? pcts[(base + s + sn - 1) % MAXP] : -1;
        int32_t cur_chg = (sn > 0) ? chgs[(base + s + sn - 1) % MAXP] : 0;
        int32_t now_up = (sn > 0) ? ups[(base + s + sn - 1) % MAXP] : 0;
        int32_t first_up = (sn > 0) ? ups[(base + s) % MAXP] : 0;
        int32_t span = now_up - first_up;
        if (span < 1)
        {
            span = 1;
        }

        char title[48];
        if (cur_pct >= 0)
        {
            (void) snprintf(title, sizeof(title), "Battery %d%%", cur_pct);
        }
        else
        {
            (void) snprintf(title, sizeof(title), "Battery");
        }
        SDL_Surface *t = TTF_RenderUTF8_Blended(font.large, title, COLOR_WHITE);
        int32_t ty = SCALE1(6);
        (void) SDL_BlitSurface(t, NULL, screen, &(SDL_Rect) {SCALE1(10), ty, 0, 0});
        int32_t title_h = t->h;
        SDL_FreeSurface(t);

        char rem[48];
        if (cur_pct < 0)
        {
            (void) snprintf(rem, sizeof(rem), "Remaining: --");
        }
        else if (cur_chg != 0)
        {
            (void) snprintf(rem, sizeof(rem), "Remaining: charging");
        }
        else
        {
            int32_t j = sn - 1;
            while ((j > 0) && (chgs[(base + s + j - 1) % MAXP] == 0))
            {
                j--;
            }
            int32_t run_pct = pcts[(base + s + j) % MAXP];
            int32_t run_up = ups[(base + s + j) % MAXP];
            int32_t drop = run_pct - cur_pct;
            int32_t dt = now_up - run_up;
            if ((drop <= 0) || (dt < ESTIMATE_MIN_SECS))
            {
                (void) snprintf(rem, sizeof(rem), "Remaining: calculating");
            }
            else
            {
                double secs_left = (double) cur_pct * (double) dt / (double) drop;
                int32_t secs = (int32_t) secs_left;
                int32_t hh = secs / SECS_PER_HOUR;
                if (hh > ESTIMATE_MAX_HOURS)
                {
                    (void) snprintf(rem, sizeof(rem), "Remaining: 99h+");
                }
                else
                {
                    int32_t mm = (secs % SECS_PER_HOUR) / SECS_PER_MIN;
                    (void) snprintf(rem, sizeof(rem), "Remaining: %dh %02dm", hh, mm);
                }
            }
        }
        SDL_Surface *r = TTF_RenderUTF8_Blended(font.small, rem, COLOR_WHITE);
        int32_t rem_h = r->h;
        (void) SDL_BlitSurface(r, NULL, screen, &(SDL_Rect) {SCALE1(10), ty + title_h + SCALE1(2), 0, 0});
        SDL_FreeSurface(r);
        SDL_Surface *cap = TTF_RenderUTF8_Blended(font.tiny, "Graph resets each session", COLOR_GRAY);
        int32_t cap_h = cap->h;
        (void) SDL_BlitSurface(cap, NULL, screen,
                        &(SDL_Rect) {SCALE1(10), ty + title_h + SCALE1(2) + rem_h + SCALE1(1), 0, 0});
        SDL_FreeSurface(cap);

        int32_t ml = SCALE1(GRAPH_MARGIN_LEFT), mr = SCALE1(GRAPH_MARGIN_RIGHT);
        int32_t mt = ty + title_h + SCALE1(2) + rem_h + SCALE1(1) + cap_h + SCALE1(6);
        int32_t mb = SCALE1(GRAPH_MARGIN_BOTTOM);
        int32_t px = ml;
        int32_t pw = screen->w - ml - mr;
        int32_t py = mt;
        int32_t ph = screen->h - mt - mb;
        int32_t baseY = py + ph;

        Uint32 c_grid = SDL_MapRGB(screen->format, GRID_LEVEL, GRID_LEVEL, GRID_LEVEL);
        Uint32 c_fill = SDL_MapRGB(screen->format, FILL_R, FILL_G, FILL_B);
        Uint32 c_line = SDL_MapRGB(screen->format, LINE_R, LINE_G, LINE_B);
        Uint32 c_charge = SDL_MapRGB(screen->format, CHARGE_R, CHARGE_G, CHARGE_B);

        int32_t g;
        for (g = 0; g <= PCT_MAX; g += GRID_STEP_PCT)
        {
            int32_t gy = baseY - (ph * g) / PCT_MAX;
            (void) SDL_FillRect(screen, &(SDL_Rect) {px, gy, pw, 1}, c_grid);
            char pl[8];
            (void) snprintf(pl, sizeof(pl), "%d%%", g);
            SDL_Surface *pls = TTF_RenderUTF8_Blended(font.tiny, pl, COLOR_GRAY);
            (void) SDL_BlitSurface(pls, NULL, screen, &(SDL_Rect) {px + pw + SCALE1(3), gy - (pls->h / 2), 0, 0});
            SDL_FreeSurface(pls);
        }

        if (sn <= 0)
        {
            SDL_Surface *m = TTF_RenderUTF8_Blended(font.large, "No battery data yet", COLOR_WHITE);
            (void) SDL_BlitSurface(m, NULL, screen, &(SDL_Rect) {(screen->w - m->w) / 2, py + (ph - m->h) / 2, 0, 0});
            SDL_FreeSurface(m);
        }
        else
        {
            const int32_t tickset[] = {300, 600, 900, 1800, 3600, 7200, 14400, 21600, 43200, 86400};
            int32_t tick = SECS_PER_DAY;
            int32_t ti;
            for (ti = 0; ti < 10; ti++)
            {
                if ((span / tickset[ti]) <= 5)
                {
                    tick = tickset[ti];
                    break;
                }
            }
            int32_t tk;
            for (tk = tick; tk <= span; tk += tick)
            {
                double tick_x = (double) tk * (double) pw / (double) span;
                int32_t gx = px + pw - (int32_t) tick_x;
                (void) SDL_FillRect(screen, &(SDL_Rect) {gx, py, 1, ph}, c_grid);
                char lab[12];
                if (tick >= SECS_PER_HOUR)
                {
                    (void) snprintf(lab, sizeof(lab), "%dh", tk / SECS_PER_HOUR);
                }
                else
                {
                    (void) snprintf(lab, sizeof(lab), "%dm", tk / SECS_PER_MIN);
                }
                SDL_Surface *l = TTF_RenderUTF8_Blended(font.small, lab, COLOR_GRAY);
                (void) SDL_BlitSurface(l, NULL, screen, &(SDL_Rect) {gx - (l->w / 2), baseY + SCALE1(3), 0, 0});
                SDL_FreeSurface(l);
            }

            int32_t j2;
            int32_t prev_x = -1;
            int32_t prev_y = -1;
            int32_t prev_chg = 0;
            for (j2 = 0; j2 < sn; j2++)
            {
                int32_t up = ups[(base + s + j2) % MAXP];
                int32_t pct = pcts[(base + s + j2) % MAXP];
                int32_t chg = chgs[(base + s + j2) % MAXP];
                if (pct < 0)
                {
                    pct = 0;
                }
                if (pct > PCT_MAX)
                {
                    pct = PCT_MAX;
                }
                int32_t since = up - first_up;
                double point_x = (double) since * (double) pw / (double) span;
                int32_t x = px + (int32_t) point_x;
                int32_t y = baseY - (ph * pct) / PCT_MAX;
                if (prev_x >= 0)
                {
                    int32_t w = ((x - prev_x) > 0) ? (x - prev_x) : 1;
                    (void) SDL_FillRect(screen, &(SDL_Rect) {prev_x, prev_y, w, baseY - prev_y}, c_fill);
                    (void) SDL_FillRect(screen, &(SDL_Rect) {prev_x, prev_y, w, 1}, c_line);
                    int32_t y0 = (prev_y < y) ? prev_y : y;
                    int32_t hh = ((prev_y < y) ? (y - prev_y) : (prev_y - y)) + 1;
                    (void) SDL_FillRect(screen, &(SDL_Rect) {x, y0, 1, hh}, c_line);
                    if (prev_chg != 0)
                    {
                        (void) SDL_FillRect(screen, &(SDL_Rect) {prev_x, baseY - SCALE1(3), w, SCALE1(3)}, c_charge);
                    }
                }
                prev_x = x;
                prev_y = y;
                prev_chg = chg;
            }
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
    return 0;
}
