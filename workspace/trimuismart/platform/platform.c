// platform (trimuismart): the device layer under api.c: the display engine
// and its ION buffers, screen layers and scaling, battery, LEDs, CPU speed,
// and the Wi-Fi and Bluetooth state.
//
// The vendor header sunxi_display2.h comes first: it declares its own
// "typedef int bool", which must be seen before <stdbool.h> makes bool a
// macro for _Bool (here or through another header). Its structs keep int
// bools, as the display driver expects; everything after it gets _Bool.

#include "sunxi_display2.h"

#include "platform.h"

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <msettings.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>

#include "defines.h"
#include "ion.h"
#include "ion_sunxi.h"

#include "api.h"
#include "scaler.h"
#include "utils.h"

void PLAT_initInput(void)
{
}
void PLAT_quitInput(void)
{
}

#define SCALER_CH     (1)
#define SCALER_LAYER  (0)
#define SCALER_ZORDER (10)
#define DEF_FB_CH     (2)
#define DEF_FB_LAYER  (0)
#define BEZEL_CH      (0)
#define BEZEL_LAYER   (0)
#define BEZEL_ZORDER  (5)

#define DE              (0x01000000)
#define RT_MIXER0       (DE + 0x00100000)
#define OVL_V           (RT_MIXER0 + 0x2000 + (SCALER_CH * 0x1000))
#define OVL_V_TOP_LADD0 (0x18 + (SCALER_LAYER * 0x30))

#define SYS_PAGE_FALLBACK (4096)

typedef struct
{
    uint32_t size;
    struct ion_handle *handle;
    int32_t fd;
    void *padd;
    uint8_t *vadd;
} ion_alloc_info_t;

static void ion_alloc(int32_t ion_fd, ion_alloc_info_t *info)
{
    struct ion_allocation_data iad;
    struct ion_fd_data ifd;
    struct ion_custom_data icd;
    sunxi_phys_data spd;

    iad.len = info->size;
    int32_t page_size = sysconf(_SC_PAGESIZE);
    size_t align = (size_t) SYS_PAGE_FALLBACK;
    if (page_size > 0)
    {
        align = (size_t) page_size;
    }
    iad.align = align;
    iad.heap_id_mask = (uint32_t) 1U << (uint32_t) ION_HEAP_TYPE_DMA;
    iad.flags = 0;
    if (ioctl(ion_fd, ION_IOC_ALLOC, &iad) < 0)
    {
        char err_text[ERROR_TEXT_SIZE];
        (void) fprintf(stderr, "ION_ALLOC failed %s\n", errorText(errno, err_text, sizeof(err_text)));
    }
    icd.cmd = ION_IOC_SUNXI_PHYS_ADDR;
    icd.arg = (uintptr_t) &spd;
    spd.handle = iad.handle;
    if (ioctl(ion_fd, ION_IOC_CUSTOM, &icd) < 0)
    {
        char err_text[ERROR_TEXT_SIZE];
        (void) fprintf(stderr, "ION_GET_PHY failed %s\n", errorText(errno, err_text, sizeof(err_text)));
    }
    ifd.handle = iad.handle;
    if (ioctl(ion_fd, ION_IOC_MAP, &ifd) < 0)
    {
        char err_text[ERROR_TEXT_SIZE];
        (void) fprintf(stderr, "ION_MAP failed %s\n", errorText(errno, err_text, sizeof(err_text)));
    }

    info->handle = iad.handle;
    info->fd = ifd.fd;
    info->padd = (void *) spd.phys_addr;
    info->vadd = mmap(0, info->size, PROT_READ | PROT_WRITE, MAP_SHARED, info->fd, 0);
    if (info->vadd == MAP_FAILED)
    {
        char err_text[ERROR_TEXT_SIZE];
        LOG_error("ION_MAP mmap failed %s\n", errorText(errno, err_text, sizeof(err_text)));
        exit(EXIT_FAILURE);
    }
    (void) fprintf(stderr, "allocated padd: 0x%" PRIxPTR " vadd: 0x%" PRIxPTR " size: 0x%x\n", (uintptr_t) info->padd,
            (uintptr_t) info->vadd, info->size);
}

static void ion_free(int32_t ion_fd, ion_alloc_info_t *info)
{
    struct ion_handle_data ihd;
    (void) munmap(info->vadd, info->size);
    (void) close(info->fd);
    ihd.handle = info->handle;
    if (ioctl(ion_fd, ION_IOC_FREE, &ihd) < 0)
    {
        char err_text[ERROR_TEXT_SIZE];
        (void) fprintf(stderr, "ION_FREE failed %s\n", errorText(errno, err_text, sizeof(err_text)));
    }
}

static void rotate_16bpp(const void *__restrict src, void *__restrict dst, int32_t sw_arg, int32_t sh_arg, int32_t sp_arg,
                         int32_t dp_arg)
{
    const uint16_t *s = (const uint16_t *) src;
    uint16_t *d = (uint16_t *) dst;
    uint32_t sw = 0U;
    uint32_t sh = 0U;
    uint32_t spx = 0U;
    uint32_t dpx = 0U;
    if ((sw_arg > 0) && (sh_arg > 0) && (sp_arg > 0) && (dp_arg > 0))
    {
        sw = (uint32_t) sw_arg;
        sh = (uint32_t) sh_arg;
        spx = (uint32_t) sp_arg / (uint32_t) FIXED_BPP;
        dpx = (uint32_t) dp_arg / (uint32_t) FIXED_BPP;
    }

    for (uint32_t y = 0; y < sh; y++)
    {
        for (uint32_t x = 0; x < sw; x++)
        {
            d[(x * dpx) + (dpx - y - 1U)] = s[((sh - 1U - y) * spx) + (sw - 1U - x)];
        }
    }
}

static struct VID_Context
{
    SDL_Surface *video;
    SDL_Surface *buffer;
    SDL_Surface *screen;
    SDL_Surface *special;

    GFX_Renderer *renderer;

    int32_t disp_fd;
    int32_t fb_fd;
    int32_t ion_fd;
    int32_t mem_fd;
    volatile uint32_t *mem_map;

    disp_layer_config fb_config;
    disp_layer_config buffer_config;
    ion_alloc_info_t buffer_info;
    ion_alloc_info_t screen_info;

    int32_t rotated_pitch;
    int32_t rotated_offset;
    int32_t source_offset;

    uint32_t page;
    int32_t width;
    int32_t height;
    int32_t pitch;

    bool cleared;
    bool resized;
} vid;
static int32_t vsync_crtc;

static struct BEZEL_Context
{
    ion_alloc_info_t info;
    disp_layer_config config;
    SDL_Rect window;
    bool wanted;
    bool shown;
    bool changed;
} bez;

#define DISP_CROP_ONE 4294967296LL
static int64_t cropFixed(int32_t pixels)
{
    return (int64_t) pixels * DISP_CROP_ONE;
}

static void BEZEL_setLayer(int32_t enable)
{
    (void) memset(&bez.config, 0, sizeof(disp_layer_config));
    bez.config.channel = BEZEL_CH;
    bez.config.layer_id = BEZEL_LAYER;
    bez.config.enable = (enable != 0);
    bez.config.info.mode = LAYER_MODE_BUFFER;
    bez.config.info.zorder = BEZEL_ZORDER;
    bez.config.info.fb.format = DISP_FORMAT_RGB_565;
    bez.config.info.fb.addr[0] = (uintptr_t) bez.info.padd;
    bez.config.info.fb.size[0].width = FIXED_HEIGHT;
    bez.config.info.fb.size[0].height = FIXED_WIDTH;
    bez.config.info.fb.crop.width = cropFixed(FIXED_HEIGHT);
    bez.config.info.fb.crop.height = cropFixed(FIXED_WIDTH);
    bez.config.info.screen_win.width = FIXED_HEIGHT;
    bez.config.info.screen_win.height = FIXED_WIDTH;
    uint32_t args[4] = {0, (uintptr_t) &bez.config, 1, 0};
    ioctl(vid.disp_fd, DISP_LAYER_SET_CONFIG, args);
}

static void ADC_init(void);
static void ADC_quit(void);

static void VT_reset(void)
{
    int32_t tty0 = open("/dev/tty0", O_RDWR | O_CLOEXEC);
    if (tty0 >= 0)
    {
        ioctl(tty0, VT_UNLOCKSWITCH, 1);
        struct vt_stat state;
        if (ioctl(tty0, VT_GETSTATE, &state) == 0)
        {
            char path[16];
            (void) snprintf(path, sizeof(path), "/dev/tty%d", state.v_active);
            int32_t tty = open(path, O_RDWR | O_CLOEXEC);
            int32_t mode = KD_TEXT;
            if ((tty >= 0) && (ioctl(tty, KDGETMODE, &mode) == 0) && (mode != KD_TEXT))
            {
                LOG_info("console %s was left in graphics mode\n", path);
                ioctl(tty, KDSETMODE, KD_TEXT);
            }
            if (tty >= 0)
            {
                (void) close(tty);
            }
        }
        (void) close(tty0);
    }
}

SDL_Surface *PLAT_initVideo(void)
{
    ADC_init();
    VT_reset();

    if (SDL_Init(SDL_INIT_VIDEO) < 0)
    {
        LOG_error("SDL_Init(video) error: %s\n", SDL_GetError());
    }
    SDL_ShowCursor(0);
    vid.video = SDL_SetVideoMode(FIXED_HEIGHT, FIXED_WIDTH, FIXED_DEPTH, SDL_HWSURFACE);
    if (vid.video == NULL)
    {
        LOG_error("SDL_SetVideoMode error: %s\n", SDL_GetError());
        exit(EXIT_FAILURE);
    }
    (void) memset(vid.video->pixels, 0, FIXED_SIZE);

    vid.disp_fd = open("/dev/disp", O_RDWR);
    vid.fb_fd = open("/dev/fb0", O_RDWR);
    vid.ion_fd = open("/dev/ion", O_RDWR);
    vid.mem_fd = open("/dev/mem", O_RDWR);
    vid.mem_map = mmap(0, sysconf(_SC_PAGESIZE), PROT_READ | PROT_WRITE, MAP_SHARED, vid.mem_fd, OVL_V);
    if ((vid.mem_map == MAP_FAILED) || (vid.disp_fd < 0) || (vid.fb_fd < 0) || (vid.ion_fd < 0) || (vid.mem_fd < 0))
    {
        char err_text[ERROR_TEXT_SIZE];
        LOG_error("display setup failed (%s)\n", errorText(errno, err_text, sizeof(err_text)));
        exit(EXIT_FAILURE);
    }

    (void) memset(&vid.fb_config, 0, sizeof(disp_layer_config));
    (void) memset(&vid.buffer_config, 0, sizeof(disp_layer_config));

    ioctl(vid.fb_fd, FBIO_WAITFORVSYNC, &vsync_crtc);

    uint32_t args[4] = {0, (uintptr_t) &vid.fb_config, 1, 0};
    vid.fb_config.channel = DEF_FB_CH;
    vid.fb_config.layer_id = DEF_FB_LAYER;
    ioctl(vid.disp_fd, DISP_LAYER_GET_CONFIG, args);

    vid.fb_config.enable = false;
    ioctl(vid.disp_fd, DISP_LAYER_SET_CONFIG, args);

    BEZEL_setLayer(0);

    vid.page = 1U;
    vid.width = FIXED_WIDTH;
    vid.height = FIXED_HEIGHT;
    vid.pitch = FIXED_PITCH;

    vid.screen_info.size = PAGE_SIZE;
    ion_alloc(vid.ion_fd, &vid.screen_info);
    vid.screen =
        SDL_CreateRGBSurfaceFrom(vid.screen_info.vadd, vid.width, vid.height, FIXED_DEPTH, vid.pitch, RGBA_MASK_565);

    vid.buffer_info.size = PAGE_SIZE * PAGE_COUNT;
    ion_alloc(vid.ion_fd, &vid.buffer_info);

    vid.buffer = SDL_CreateRGBSurfaceFrom(&vid.buffer_info.vadd[vid.page * (uint32_t) PAGE_SIZE], PAGE_HEIGHT, PAGE_WIDTH,
                                          FIXED_DEPTH, PAGE_HEIGHT * FIXED_BPP, RGBA_MASK_565);
    vid.buffer_config.channel = SCALER_CH;
    vid.buffer_config.layer_id = SCALER_LAYER;
    vid.buffer_config.enable = true;
    vid.buffer_config.info.fb.format = DISP_FORMAT_RGB_565;
    vid.buffer_config.info.fb.addr[0] = (uintptr_t) vid.buffer_info.padd;
    vid.buffer_config.info.fb.size[0].width = (uint32_t) FIXED_HEIGHT;
    vid.buffer_config.info.fb.size[0].height = (uint32_t) FIXED_WIDTH;
    vid.buffer_config.info.mode = LAYER_MODE_BUFFER;
    vid.buffer_config.info.zorder = SCALER_ZORDER;
    vid.buffer_config.info.alpha_mode = 0;
    vid.buffer_config.info.alpha_value = 0;
    vid.buffer_config.info.screen_win.x = 0;
    vid.buffer_config.info.screen_win.y = 0;
    vid.buffer_config.info.screen_win.width = (uint32_t) FIXED_HEIGHT;
    vid.buffer_config.info.screen_win.height = (uint32_t) FIXED_WIDTH;
    vid.buffer_config.info.fb.pre_multiply = false;
    vid.buffer_config.info.fb.crop.x = cropFixed(0);
    vid.buffer_config.info.fb.crop.y = cropFixed(0);
    vid.buffer_config.info.fb.crop.width = cropFixed(vid.height);
    vid.buffer_config.info.fb.crop.height = cropFixed(vid.width);

    args[1] = (uintptr_t) &vid.buffer_config;
    ioctl(vid.disp_fd, DISP_LAYER_SET_CONFIG, args);

    ioctl(vid.fb_fd, FBIO_WAITFORVSYNC, &vsync_crtc);

    (void) puts("--------------------------------");
    (void) fflush(stdout);

    return vid.screen;
}

void PLAT_quitVideo(void)
{
    (void) puts("--------------------------------");
    (void) fflush(stdout);

    ADC_quit();

    ioctl(vid.fb_fd, FBIO_WAITFORVSYNC, &vsync_crtc);

    (void) memset(vid.video->pixels, 0, FIXED_SIZE);

    SDL_FreeSurface(vid.screen);
    SDL_FreeSurface(vid.buffer);

    BEZEL_setLayer(0);
    if (bez.info.vadd != NULL)
    {
        ion_free(vid.ion_fd, &bez.info);
    }
    (void) memset(&bez, 0, sizeof(bez));

    vid.buffer_config.enable = false;
    vid.fb_config.enable = false;
    uint32_t args[4] = {0, (uintptr_t) &vid.fb_config, 1, 0};
    ioctl(vid.disp_fd, DISP_LAYER_SET_CONFIG, args);

    args[1] = (uintptr_t) &vid.buffer_config;
    ioctl(vid.disp_fd, DISP_LAYER_SET_CONFIG, args);

    vid.fb_config.enable = true;
    vid.fb_config.channel = DEF_FB_CH;
    vid.fb_config.layer_id = DEF_FB_LAYER;
    args[1] = (uintptr_t) &vid.fb_config;
    ioctl(vid.disp_fd, DISP_LAYER_SET_CONFIG, args);

    ion_free(vid.ion_fd, &vid.buffer_info);
    (void) munmap((void *) vid.mem_map, sysconf(_SC_PAGESIZE));
    (void) close(vid.mem_fd);
    (void) close(vid.ion_fd);
    (void) close(vid.fb_fd);
    (void) close(vid.disp_fd);

    SDL_Quit();
}

void PLAT_clearVideo(SDL_Surface *screen)
{
    (void) screen;
    if (!vid.cleared)
    {
        (void) memset(vid.screen->pixels, 0, vid.pitch * vid.height);
    }
    (void) memset(vid.buffer->pixels, 0, PAGE_SIZE);
}
void PLAT_clearAll(void)
{
    vid.cleared = true;
    PLAT_clearVideo(vid.buffer);
}

void PLAT_setVsync(int32_t vsync)
{
    (void) vsync;
}

SDL_Surface *PLAT_resizeVideo(int32_t w, int32_t h, int32_t pitch)
{
    if ((w <= 0) || (h <= 0) || (pitch <= 0) || (w > (pitch / FIXED_BPP)) || (h > (PAGE_SIZE / pitch)))
    {
        LOG_error("resize to %dx%d (pitch %d) doesn't fit the screen buffer: kept as it was\n", w, h, pitch);
    }
    else
    {
        SDL_FreeSurface(vid.screen);
        vid.width = w;
        vid.height = h;
        vid.pitch = pitch;

        vid.screen =
            SDL_CreateRGBSurfaceFrom(vid.screen_info.vadd, vid.width, vid.height, FIXED_DEPTH, vid.pitch, RGBA_MASK_565);
        (void) memset(vid.screen->pixels, 0, vid.pitch * vid.height);

        vid.resized = true;

        vid.rotated_pitch = 0;
        if (vid.renderer != NULL)
        {
            vid.renderer->src_w = 0;
        }
    }
    return vid.screen;
}

void PLAT_vsync(uint32_t remaining)
{
    (void) remaining;
    ioctl(vid.fb_fd, FBIO_WAITFORVSYNC, &vsync_crtc);
}

scaler_t *PLAT_getScaler(const GFX_Renderer *renderer)
{
    scaler_t *scaler;
    switch ((renderer != NULL) ? renderer->scale : 1)
    {
        case 6:
            scaler = &scale6x6_n16;
            break;
        case 5:
            scaler = &scale5x5_n16;
            break;
        case 4:
            scaler = &scale4x4_n16;
            break;
        case 3:
            scaler = &scale3x3_n16;
            break;
        case 2:
            scaler = &scale2x2_n16;
            break;
        default:
            scaler = &scale1x1_n16;
            break;
    }
    return scaler;
}

#define LED_RED_PATH     "/sys/devices/platform/sunxi-led/leds/led1"
#define LOW_BATTERY_FLAG "/tmp/low_battery"
void PLAT_setLowBatteryLED(int32_t enable)
{
    static int32_t current = -1;
    if (enable != current)
    {
        current = enable;
        if (enable != 0)
        {
            touch(LOW_BATTERY_FLAG);
            (void) putFile(LED_RED_PATH "/trigger", "doubleflash");
        }
        else
        {
            (void) unlink(LOW_BATTERY_FLAG);
            (void) putFile(LED_RED_PATH "/trigger", "none");
        }
    }
}

#define SETTING_OVERLAY_MS 1000U
static int32_t SET_composite(uint16_t *page)
{
    static int32_t last_volume = -1;
    static int32_t last_brightness = -1;
    static SDL_Surface *corner = NULL;

    int32_t v = GetVolume();
    int32_t b = GetBrightness();
    uint32_t now = SDL_GetTicks();
    int32_t showing = 0;
    if (last_volume == -1)
    {
        last_volume = v;
        last_brightness = b;
    }
    else
    {
        static int32_t which = 0;
        static uint32_t changed_at = 0;
        if (v != last_volume)
        {
            which = 2;
            changed_at = now;
            last_volume = v;
        }
        if (b != last_brightness)
        {
            which = 1;
            changed_at = now;
            last_brightness = b;
        }
        if ((which != 0) && ((now - changed_at) < SETTING_OVERLAY_MS))
        {
            int32_t W = vid.width;
            int32_t H = vid.height;
            int32_t cw = SCALE1(PILL_SIZE + SETTINGS_WIDTH + 10 + 4) + SCALE1(PADDING) * 2;
            int32_t ch = SCALE1(PILL_SIZE) + SCALE1(PADDING) * 2;
            if ((cw <= W) && (ch <= H))
            {
                if ((corner == NULL) || (corner->w != cw) || (corner->h != ch))
                {
                    if (corner != NULL)
                    {
                        SDL_FreeSurface(corner);
                    }
                    corner = SDL_CreateRGBSurface(SDL_SWSURFACE, cw, ch, FIXED_DEPTH, RGBA_MASK_565);
                }
                if (corner != NULL)
                {
                int32_t x0 = W - cw;
                int32_t cp = corner->pitch / FIXED_BPP;
                uint16_t *c = (uint16_t *) corner->pixels;
                for (int32_t x = 0; x < cw; x++)
                {
                    const uint16_t *src = &page[(W - 1 - (x0 + x)) * H];
                    for (int32_t y = 0; y < ch; y++)
                    {
                        c[(y * cp) + x] = src[y];
                    }
                }
                (void) GFX_blitHardwareGroup(corner, which);
                for (int32_t x = 0; x < cw; x++)
                {
                    uint16_t *dst = &page[(W - 1 - (x0 + x)) * H];
                    for (int32_t y = 0; y < ch; y++)
                    {
                        dst[y] = c[(y * cp) + x];
                    }
                }
                    showing = 1;
                }
            }
        }
    }
    return showing;
}

void PLAT_blitRenderer(GFX_Renderer *renderer)
{
    if (renderer != NULL)
    {
        vid.renderer = renderer;
        int32_t p = ((renderer->src_h + 7) / 8) * 8 * FIXED_BPP;
        if ((vid.special == NULL) || (vid.special->w != renderer->src_h) || (vid.special->h != renderer->src_w) ||
            (vid.special->pitch != p) || (vid.rotated_pitch == 0))
        {
            if (vid.special != NULL)
            {
                SDL_FreeSurface(vid.special);
            }

            vid.special = SDL_CreateRGBSurface(SDL_SWSURFACE, renderer->src_h, renderer->src_w, FIXED_DEPTH, RGBA_MASK_565);
            vid.rotated_pitch =
                vid.height *
                FIXED_BPP;
            vid.rotated_offset = (renderer->dst_x * vid.rotated_pitch) + (renderer->dst_y * FIXED_BPP);
            vid.source_offset = (renderer->src_x * vid.special->pitch) + (renderer->src_y * FIXED_BPP);

            LOG_info(
                "PLAT_blitRenderer >> src:%p dst:%p blit:%p src:%ix%i (%i) dst:%i,%i %ix%i (%i) vid: %ix%i (%i) (%i)\n",
                vid.renderer->src,
                vid.renderer->dst,
                vid.renderer->blit,

                vid.renderer->src_w, vid.renderer->src_h,
                vid.renderer->src_p,

                vid.renderer->dst_x, vid.renderer->dst_y,
                vid.renderer->dst_w,
                vid.renderer->dst_h,
                vid.renderer->dst_p,

                vid.width, vid.height, vid.pitch, vid.rotated_pitch);
        }
        rotate_16bpp(renderer->src, vid.special->pixels, renderer->src_w, renderer->src_h, renderer->src_p,
                     (int32_t) vid.special->pitch);
        ((scaler_t *) renderer->blit)(vid.special->pixels + vid.source_offset, vid.buffer->pixels + vid.rotated_offset,
                                    vid.special->w, vid.special->h, vid.special->pitch, vid.renderer->dst_h,
                                    vid.renderer->dst_w, vid.rotated_pitch);
    }
}

void PLAT_setBezel(SDL_Surface *bezel, const SDL_Rect *window)
{
    if (!bezel || !window)
    {
        bez.wanted = false;
    }
    else if ((bezel->w != FIXED_WIDTH) || (bezel->h != FIXED_HEIGHT))
    {
        LOG_error("bezel is %ix%i, not %ix%i\n", bezel->w, bezel->h, FIXED_WIDTH, FIXED_HEIGHT);
        bez.wanted = false;
    }
    else
    {
        SDL_Surface *flat = SDL_CreateRGBSurface(SDL_SWSURFACE, FIXED_WIDTH, FIXED_HEIGHT, FIXED_DEPTH, RGBA_MASK_565);
        if (!flat)
        {
            bez.wanted = false;
        }
        else
        {
            if (bez.info.vadd == NULL)
            {
                bez.info.size = FIXED_SIZE;
                ion_alloc(vid.ion_fd, &bez.info);
            }
            (void) SDL_FillRect(flat, NULL, 0);
            (void) SDL_BlitSurface(bezel, NULL, flat, NULL);
            rotate_16bpp(flat->pixels, bez.info.vadd, FIXED_WIDTH, FIXED_HEIGHT, (int32_t) flat->pitch, FIXED_HEIGHT * FIXED_BPP);
            SDL_FreeSurface(flat);

            bez.window = *window;
            bez.wanted = true;
            bez.changed = true;
        }
    }
}

void PLAT_flip(SDL_Surface *screen, int32_t sync)
{
    (void) screen;
    if (vid.renderer == NULL)
    {
        rotate_16bpp(vid.screen->pixels, vid.buffer->pixels, vid.width, vid.height, vid.pitch, vid.height * FIXED_BPP);
    }
    if (vid.renderer != NULL)
    {
        (void) SET_composite((uint16_t *) vid.buffer->pixels);
    }

    uintptr_t page_addr = (uintptr_t) vid.buffer_info.padd + (vid.page * (uint32_t) PAGE_SIZE);
    vid.buffer_config.info.fb.addr[0] = page_addr;
    vid.mem_map[OVL_V_TOP_LADD0 / 4] = page_addr;

    bool bezel = bez.wanted && (vid.renderer != NULL);
    if (vid.resized || (bezel != bez.shown) || (bezel && bez.changed))
    {
        vid.buffer_config.info.fb.size[0].width = (uint32_t) vid.height;
        vid.buffer_config.info.fb.size[0].height = (uint32_t) vid.width;
        vid.buffer_config.info.fb.crop.width = cropFixed(vid.height);
        vid.buffer_config.info.fb.crop.height = cropFixed(vid.width);
        disp_rect *win = &vid.buffer_config.info.screen_win;
        if (bezel)
        {
            win->x = bez.window.y;
            win->y = FIXED_WIDTH - bez.window.x - bez.window.w;
            win->width = bez.window.h;
            win->height = bez.window.w;
            BEZEL_setLayer(1);
        }
        else
        {
            win->x = 0;
            win->y = 0;
            win->width = FIXED_HEIGHT;
            win->height = FIXED_WIDTH;
        }
        uint32_t args[4] = {0, (uintptr_t) &vid.buffer_config, 1, 0};
        ioctl(vid.disp_fd, DISP_LAYER_SET_CONFIG, args);
        if (!bezel && bez.shown)
        {
            BEZEL_setLayer(0);
        }
        bez.shown = bezel;
        bez.changed = false;
        vid.resized = false;
    }

    vid.page ^= 1U;
    vid.buffer->pixels = &vid.buffer_info.vadd[vid.page * (uint32_t) PAGE_SIZE];

    if (sync != 0)
    {
        PLAT_vsync(0);
    }

    if (vid.cleared)
    {
        PLAT_clearVideo(vid.buffer);
        vid.cleared = false;
    }

    vid.renderer = NULL;
}

#define LRADC       0x01C22800U
#define LRADC_VALUE 0x10
#define LRADC_CTRL_START 0xC0004DU
static struct ADC_Context
{
    int32_t mem_fd;
    size_t map_size;
    volatile uint8_t *mem_map;
    volatile uint8_t *adc_addr;
} adc;

static void ADC_init(void)
{
    int32_t sys_page_size = sysconf(_SC_PAGESIZE);
    uint32_t page_size = (uint32_t) SYS_PAGE_FALLBACK;
    if ((sys_page_size > 0) && (sys_page_size <= (INT32_MAX / 2)))
    {
        page_size = (uint32_t) sys_page_size;
    }
    adc.map_size = (size_t) page_size * 2U;
    uint32_t page_mask = ~(page_size - 1U);
    uint32_t addr_start = LRADC & page_mask;
    uint32_t addr_offset = LRADC & ~page_mask;

    adc.mem_fd = open("/dev/mem", O_RDWR);
    adc.mem_map = mmap(0, adc.map_size, PROT_READ | PROT_WRITE, MAP_SHARED, adc.mem_fd, (off_t) addr_start);
    if ((adc.mem_map == MAP_FAILED) || (adc.mem_fd < 0))
    {
        char err_text[ERROR_TEXT_SIZE];
        LOG_error("battery ADC setup failed (%s)\n", errorText(errno, err_text, sizeof(err_text)));
        adc.mem_map = NULL;
        adc.adc_addr = NULL;
    }
    else
    {
        adc.adc_addr = &adc.mem_map[addr_offset];
        *(volatile uint32_t *) adc.adc_addr = LRADC_CTRL_START;
    }
}
static int32_t ADC_read(void)
{
    int32_t reading = 0;
    if (adc.adc_addr != NULL)
    {
        uint32_t value = *(volatile uint32_t *) &adc.adc_addr[LRADC_VALUE];
        reading = INT32_MAX;
        if (value <= (uint32_t) INT32_MAX)
        {
            reading = (int32_t) value;
        }
    }
    return reading;
}
static void ADC_quit(void)
{
    if (adc.mem_map != NULL)
    {
        (void) munmap((void *) adc.mem_map, adc.map_size);
        (void) close(adc.mem_fd);
    }
}

#define BATTERY_CHARGING "/sys/devices/platform/lradc_battery/charging"
#define BATTERY_CHARGE_LOW 10
void PLAT_getBatteryStatus(int32_t *is_charging, int32_t *charge)
{
    if ((is_charging != NULL) && (charge != NULL))
    {
        *is_charging = (getInt(BATTERY_CHARGING) == 1) ? 1 : 0;

        int32_t i = ADC_read();
        static const struct
        {
            int32_t above;
            int32_t charge;
        } battery_levels[] = {{43, 100}, {41, 80}, {40, 60}, {39, 40}, {38, 20}};
        int32_t level = BATTERY_CHARGE_LOW;
        for (size_t k = 0U; k < (sizeof(battery_levels) / sizeof(battery_levels[0])); k++)
        {
            if (i > battery_levels[k].above)
            {
                level = battery_levels[k].charge;
                break;
            }
        }
        *charge = level;
    }
}

static void setLEDs(int32_t on)
{
    char leds_on[] = "leds_on";
    char leds_off[] = "leds_off";
    char *const argv[] = {(on != 0) ? leds_on : leds_off, NULL};
    (void) runCommand(argv);
}

void PLAT_enableBacklight(int32_t enable)
{
    if (enable != 0)
    {
        SetBrightness(GetBrightness());
        setLEDs(0);
    }
    else
    {
        SetRawBrightness(0);
        setLEDs(1);
    }
}

_Noreturn void PLAT_powerOff(void)
{
    setLEDs(1);
    (void) sleep(2);

    SetRawVolume(MUTE_VOLUME_RAW);
    PLAT_enableBacklight(0);
    SND_quit();
    PWR_quit();
    GFX_quit();

    touch("/tmp/poweroff");
    exit(0);
}

#define CPUFREQ_PATH         "/sys/devices/system/cpu/cpu0/cpufreq"
#define CONSERVATIVE_PATH    "/sys/devices/system/cpu/cpufreq/conservative"
#define CPU_FREQ_LOWEST      60000
#define CPU_AUTO_MIN_DEFAULT 816000
#define CPU_AUTO_MAX         1440000
#define CONSERVATIVE_UP_THRESHOLD   75
#define CONSERVATIVE_DOWN_THRESHOLD 50
#define CONSERVATIVE_FREQ_STEP      10
#define CONSERVATIVE_SAMPLING_RATE  100000
#define CONSERVATIVE_SAMPLING_DOWN  5
#define CPU_FREQ_MENU      504000
#define CPU_FREQ_OFF       1200000
#define CPU_FREQ_ENHANCED  1440000
#define CPU_FREQ_UNLEASHED 1536000
static void setCPUFile(const char *path, int32_t value)
{
    char text[16];
    (void) snprintf(text, sizeof(text), "%i", value);
    (void) putFile(path, text);
}
static void setCPUAuto(void)
{
    const char *env = getenv("CPU_AUTO_MIN");
    int32_t min = CPU_AUTO_MIN_DEFAULT;
    if (env != NULL)
    {
        char *end = NULL;
        errno = 0;
        int32_t value = strtol(env, &end, 10);
        if ((end != env) && (errno == 0) && (value >= CPU_FREQ_LOWEST) && (value <= CPU_AUTO_MAX))
        {
            min = (int32_t) value;
        }
    }
    (void) putFile(CPUFREQ_PATH "/scaling_governor", "conservative");
    setCPUFile(CONSERVATIVE_PATH "/up_threshold", CONSERVATIVE_UP_THRESHOLD);
    setCPUFile(CONSERVATIVE_PATH "/down_threshold", CONSERVATIVE_DOWN_THRESHOLD);
    setCPUFile(CONSERVATIVE_PATH "/freq_step", CONSERVATIVE_FREQ_STEP);
    setCPUFile(CONSERVATIVE_PATH "/sampling_rate", CONSERVATIVE_SAMPLING_RATE);
    setCPUFile(CONSERVATIVE_PATH "/sampling_down_factor", CONSERVATIVE_SAMPLING_DOWN);
    setCPUFile(CPUFREQ_PATH "/scaling_min_freq", CPU_FREQ_LOWEST);
    setCPUFile(CPUFREQ_PATH "/scaling_max_freq", CPU_AUTO_MAX);
    setCPUFile(CPUFREQ_PATH "/scaling_min_freq", min);
}
void PLAT_setCPUSpeed(int32_t speed)
{
    int32_t freq = 0;
    switch (speed)
    {
        case CPU_SPEED_AUTO:
            setCPUAuto();
            break;
        case CPU_SPEED_MENU:
            freq = CPU_FREQ_MENU;
            break;
        case CPU_SPEED_OFF:
            freq = CPU_FREQ_OFF;
            break;
        case CPU_SPEED_ENHANCED:
            freq = CPU_FREQ_ENHANCED;
            break;
        case CPU_SPEED_UNLEASHED:
            freq = CPU_FREQ_UNLEASHED;
            break;
        default:
            break;
    }
    if (freq != 0)
    {
        (void) putFile(CPUFREQ_PATH "/scaling_governor", "userspace");
        setCPUFile(CPUFREQ_PATH "/scaling_min_freq", CPU_FREQ_LOWEST);
        setCPUFile(CPUFREQ_PATH "/scaling_max_freq", freq);
        setCPUFile(CPUFREQ_PATH "/scaling_min_freq", freq);
        setCPUFile(CPUFREQ_PATH "/scaling_setspeed", freq);
    }
}

int32_t PLAT_pickSampleRate(int32_t requested, int32_t max)
{
    return MIN(requested, max);
}

const char *PLAT_getModel(void)
{
    return "TRIMUI Smart";
}

#define STATUS_CACHE_MS 1000U
int32_t PLAT_isOnline(void)
{
    static uint32_t checked_at = 0;
    static int32_t online = 0;
    uint32_t now = SDL_GetTicks();
    if ((checked_at == 0U) || ((now - checked_at) >= STATUS_CACHE_MS))
    {
        checked_at = now;

        online = 0;
        struct ifaddrs *ifs = NULL;
        if (getifaddrs(&ifs) == 0)
        {
            for (const struct ifaddrs *ifa = ifs; ifa != NULL; ifa = ifa->ifa_next)
            {
                if ((ifa->ifa_name == NULL) || (strcmp(ifa->ifa_name, "wlan0") != 0))
                {
                    continue;
                }
                if ((ifa->ifa_addr == NULL) || (ifa->ifa_addr->sa_family != AF_INET))
                {
                    continue;
                }
                if ((ifa->ifa_flags & (IFF_UP | IFF_RUNNING)) == (IFF_UP | IFF_RUNNING))
                {
                    online = 1;
                    break;
                }
            }
            freeifaddrs(ifs);
        }
    }
    return online;
}

#define BT_AF_BLUETOOTH 31
#define BT_PROTO_HCI    1
#define BT_HCIGETDEVINFO _IOR('H', 211, int32_t)
#define BT_HCI_UP       0U
int32_t PLAT_isBluetoothOn(void)
{
    static uint32_t checked_at = 0;
    static int32_t on = 0;
    uint32_t now = SDL_GetTicks();
    if ((checked_at == 0U) || ((now - checked_at) >= STATUS_CACHE_MS))
    {
        checked_at = now;

        on = 0;
        int32_t fd = socket(BT_AF_BLUETOOTH, SOCK_RAW, BT_PROTO_HCI);
        if (fd >= 0)
        {
            struct
            {
                uint16_t dev_id;
                char name[8];
                uint8_t bdaddr[6];
                uint32_t flags;
                uint8_t rest[96];
            } info;
            (void) memset(&info, 0, sizeof(info));
            info.dev_id = 0;
            if (ioctl(fd, BT_HCIGETDEVINFO, &info) == 0)
            {
                on = (((info.flags >> BT_HCI_UP) & 1U) != 0U) ? 1 : 0;
            }
            (void) close(fd);
        }
    }
    return on;
}
