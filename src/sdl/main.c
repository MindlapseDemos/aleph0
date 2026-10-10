#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <limits.h>
#include <ctype.h>
#include <SDL/SDL.h>
#include "demo.h"
#include "tinyfps.h"
#include "timer.h"
#include "cfgopt.h"
#include "sball.h"
#include "vmath.h"
#include "gfxutil.h"
#include "cpuid.h"
#include "util.h"
#include "audio.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif


static void mainloop_iter(void);
static void handle_event(SDL_Event *ev);
static void toggle_fullscreen(void);
#ifdef __MINT__
static int init_demosurf(void);
#endif

static int handle_sball_event(sball_event *ev);
static void recalc_sball_matrix(float *xform);

static int sdlkey_to_demokey(int sdlkey, unsigned int mod);


static int quit;
static SDL_Surface *fbsurf;

static int fbscale = -1;
static int xsz, ysz, sdlbpp;
#ifdef __MINT__
static unsigned int sdl_flags = SDL_HWSURFACE | SDL_TRIPLEBUF | SDL_FULLSCREEN;
static int byteswap565;
static SDL_Surface *demosurf;
#else
static unsigned int sdl_flags = SDL_SWSURFACE;
#endif

#define MODE(w, h)	\
	{0, w, h, 16, w * 2, 5, 6, 5, 11, 5, 0, 0xf800, 0x7e0, 0x1f, 0xbadf00d, 2, 0}
static struct video_mode vmodes[] = {
	MODE(320, 240), MODE(400, 300), MODE(512, 384), MODE(640, 480),
	MODE(800, 600), MODE(1024, 768), MODE(1280, 960), MODE(1280, 1024),
	MODE(1920, 1080), MODE(1600, 1200), MODE(1920, 1200)
};
static struct video_mode *cur_vmode;

static unsigned int num_pressed;
static unsigned char keystate[256];

static int use_sball;
cgm_vec3 sball_pos = {0, 0, 0};
cgm_quat sball_rot = {0, 0, 0, 1};

cgm_vec3 sball_view_pos = {0, 0, 0};
cgm_quat sball_view_rot = {0, 0, 0, 1};


int main(int argc, char **argv)
{
	int s;
	char *env;

	if(demo_init_cfgopt(argc, argv) == -1) {
		return 1;
	}

#ifdef __MINT__
	fbscale = 1;
	if(!opt.fullscreen) {
		sdl_flags &= ~SDL_FULLSCREEN;
	}
	if(!opt.vsync) {
		sdl_flags &= ~SDL_TRIPLEBUF;
	}
#else
	if((env = getenv("FBSCALE")) && (s = atoi(env))) {
		fbscale = s;
		printf("Framebuffer scaling x%d\n", fbscale);
	}
#endif

	xsz = FB_WIDTH * fbscale;
	ysz = FB_HEIGHT * fbscale;

	SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER | SDL_INIT_NOPARACHUTE);

	if(!(fbsurf = SDL_SetVideoMode(xsz, ysz, 16, sdl_flags))) {
		if(!(fbsurf = SDL_SetVideoMode(xsz, ysz, 32, sdl_flags))) {
			fprintf(stderr, "failed to set video mode %dx%d %dbpp\n", FB_WIDTH, FB_HEIGHT, FB_BPP);
			SDL_Quit();
			return 1;
		}
		printf("SDL 32bpp video mode\n");
		sdlbpp = 32;
	} else {
		printf("SDL 16bpp video mode\n");
		sdlbpp = 16;
	}
#ifdef __MINT__
	printf("%s buffering\n", (fbsurf->flags & SDL_TRIPLEBUF) == SDL_TRIPLEBUF ? "triple" :
			(fbsurf->flags & SDL_DOUBLEBUF) ? "double" : "single");
	if(init_demosurf() == -1) {
		SDL_Quit();
		return 1;
	}
#endif
	SDL_WM_SetCaption("aleph null / mindlapse (SDL)", 0);
	SDL_ShowCursor(0);

#ifndef NO_ASM
	if(read_cpuid(&cpuid) == 0) {
		print_cpuid(&cpuid);
	}
#endif

	if(!set_video_mode(match_video_mode(FB_WIDTH, FB_HEIGHT, FB_BPP), 1)) {
		return 1;
	}

	time_msec = 0;
	if(au_init() == -1 || demo_init() == -1) {
		SDL_Quit();
		return 1;
	}
	vmem = fb_pixels;

	if(fbscale == -1) {	/* if not overriden by env var */
		fbscale = opt.scale;
	}

	if(opt.sball && sball_init() == 0) {
		use_sball = 1;
	}

	reset_timer(0);

#ifdef __EMSCRIPTEN__
	emscripten_set_main_loop(mainloop_iter, -1, 0);
	return 0;
#else
	while(!quit) {
		mainloop_iter();
	}
#endif

	demo_cleanup();
	au_shutdown();
	SDL_Quit();
	return 0;
}

static void mainloop_iter(void)
{
	SDL_Event ev;
	while(SDL_PollEvent(&ev)) {
		handle_event(&ev);
		if(quit) return;
	}

	if(use_sball) {
		while(sball_pending()) {
			sball_event ev;
			sball_getevent(&ev);
			handle_sball_event(&ev);
		}
		recalc_sball_matrix(sball_matrix);
	}

	time_msec = get_msec();
	demo_draw();
}

void demo_quit(void)
{
	quit = 1;
}

void demo_abort(void)
{
	abort();
}

struct video_mode *video_modes(void)
{
	return vmodes;
}

int num_video_modes(void)
{
	return sizeof vmodes / sizeof *vmodes;
}

struct video_mode *get_video_mode(int idx)
{
	if(idx == VMODE_CURRENT) {
		return cur_vmode;
	}
	return vmodes + idx;
}

int match_video_mode(int xsz, int ysz, int bpp)
{
	struct video_mode *vm = vmodes;
	int i, count = num_video_modes();

	for(i=0; i<count; i++) {
		if(vm->xsz == xsz && vm->ysz == ysz && vm->bpp == bpp) {
			return i;
		}
		vm++;
	}
	return -1;
}

void *set_video_mode(int idx, int nbuf)
{
	struct video_mode *vm = vmodes + idx;

	if(cur_vmode == vm) {
		return vmem;
	}

	if(demo_resizefb(vm->xsz, vm->ysz, vm->bpp) == -1) {
		fprintf(stderr, "failed to allocate virtual framebuffer\n");
		return 0;
	}
	vmem = fb_pixels;

	cur_vmode = vm;
	return vmem;
}


void wait_vsync(void)
{
	unsigned long start = SDL_GetTicks();
	unsigned long until = (start | 0xf) + 1;
	while(SDL_GetTicks() <= until);
}

#ifdef __MINT__
void blit_frame(void *pixels, int vsync)
{
	int i, j;
	uint16_t *sptr = pixels;
	uint16_t *dptr;

	demo_post_draw(pixels);

	if(byteswap565) {
		if(SDL_MUSTLOCK(fbsurf)) {
			SDL_LockSurface(fbsurf);
		}
		for(i=0; i<FB_HEIGHT; i++) {
			dptr = (uint16_t*)((char*)fbsurf->pixels + i * fbsurf->pitch);
			for(j=0; j<FB_WIDTH; j++) {
				*dptr++ = __builtin_bswap16(*sptr++);
			}
		}
		if(SDL_MUSTLOCK(fbsurf)) {
			SDL_UnlockSurface(fbsurf);
		}
	} else {
		demosurf->pixels = pixels;
		SDL_BlitSurface(demosurf, 0, fbsurf, 0);
	}
	/* waits for vblank when double buffered; when triple buffered, until a
	 * vblank has passed since the previous flip returned and the next buffer
	 * to draw into is no longer shown
	 */
	SDL_Flip(fbsurf);
}
#else
void blit_frame(void *pixels, int vsync)
{
	int i, j;
	uint16_t *sptr, *dptr16;
	uint32_t *dptr32;

	demo_post_draw(pixels);

	if(vsync) {
		wait_vsync();
	}

	if(SDL_MUSTLOCK(fbsurf)) {
		SDL_LockSurface(fbsurf);
	}

	sptr = fb_pixels;
	switch(sdlbpp) {
	case 16:
		if(fbscale == 1) {
			memcpy(fbsurf->pixels, sptr, FB_WIDTH * FB_HEIGHT * 2);
			break;
		}
		dptr16 = (uint16_t*)fbsurf->pixels + (fbsurf->w - xsz) / 2;
		dptr32 = (uint32_t*)dptr16;

		switch(fbscale) {
		case 2:
			for(i=0; i<FB_HEIGHT; i++) {
				for(j=0; j<FB_WIDTH; j++) {
					uint32_t pixel = *sptr++;
					pixel |= pixel << 16;
					dptr32[0] = pixel;
					dptr32[320] = pixel;
					dptr32++;
				}
				dptr32 += fbsurf->w - FB_WIDTH;
			}
			break;

		case 3:
			for(i=0; i<FB_HEIGHT; i++) {
				for(j=0; j<FB_WIDTH; j++) {
					uint16_t pixel = *sptr++;
					dptr16[0] = dptr16[1] = dptr16[2] = pixel;
					dptr16[960] = dptr16[961] = dptr16[962] = pixel;
					dptr16[1920] = dptr16[1921] = dptr16[1922] = pixel;
					dptr16 += 3;
				}
				dptr16 += (fbsurf->w - FB_WIDTH) * 3;
			}
			break;

		case 4:
			for(i=0; i<FB_HEIGHT; i++) {
				for(j=0; j<FB_WIDTH; j++) {
					uint32_t pixel = *sptr++;
					pixel |= pixel << 16;
					dptr32[0] = dptr32[1] = pixel;
					dptr32[640] = dptr32[641] = pixel;
					dptr32[1280] = dptr32[1281] = pixel;
					dptr32[1920] = dptr32[1921] = pixel;
					dptr32 += 2;
				}
				dptr32 += (fbsurf->w - FB_WIDTH) << 1;
			}
			break;

		default:
			for(i=0; i<FB_HEIGHT; i++) {
				for(j=0; j<FB_WIDTH; j++) {
					int x, y;
					uint16_t pixel = *sptr++;
					for(y=0; y<fbscale; y++) {
						for(x=0; x<fbscale; x++) {
							dptr16[y * fbsurf->w + x] = pixel;
						}
					}
					dptr16 += fbscale;
				}
				dptr16 += (fbsurf->w - FB_WIDTH) * fbscale;
			}
		}
		break;

	case 32:
		dptr32 = (uint32_t*)fbsurf->pixels + (fbsurf->w - xsz) / 2;
		for(i=0; i<FB_HEIGHT; i++) {
			for(j=0; j<FB_WIDTH; j++) {
				int x, y;
				uint16_t pixel = *sptr++;

				int r = UNPACK_R16(pixel);
				int g = UNPACK_G16(pixel);
				int b = UNPACK_B16(pixel);
#ifdef __EMSCRIPTEN__
				uint32_t pix32 = PACK_RGB32(b, g, r);
#else
				uint32_t pix32 = PACK_RGB32(r, g, b);
#endif

				for(y=0; y<fbscale; y++) {
					for(x=0; x<fbscale; x++) {
						dptr32[y * fbsurf->w + x] = pix32;
					}
				}
				dptr32 += fbscale;
			}
			dptr32 += (fbsurf->w - FB_WIDTH) * fbscale;
		}
		break;

	default:
		break;
	}

	if(SDL_MUSTLOCK(fbsurf)) {
		SDL_UnlockSurface(fbsurf);
	}
	SDL_Flip(fbsurf);
}
#endif

int kb_isdown(int key)
{
	switch(key) {
	case KB_ANY:
		return num_pressed;

	case KB_ALT:
		return keystate[KB_LALT] + keystate[KB_RALT];

	case KB_CTRL:
		return keystate[KB_LCTRL] + keystate[KB_RCTRL];
	}

	if(isalpha(key)) {
		key = tolower(key);
	}
	return keystate[key];
}

static int bnmask(int sdlbn)
{
	switch(sdlbn) {
	case SDL_BUTTON_LEFT:
		return MOUSE_BN_LEFT;
	case SDL_BUTTON_RIGHT:
		return MOUSE_BN_RIGHT;
	case SDL_BUTTON_MIDDLE:
		return MOUSE_BN_MIDDLE;
	default:
		break;
	}
	return 0;
}

static void handle_event(SDL_Event *ev)
{
	int key;

	switch(ev->type) {
	case SDL_QUIT:
		quit = 1;
		break;

	case SDL_KEYDOWN:
	case SDL_KEYUP:
		if(ev->key.keysym.sym == SDLK_RETURN && (SDL_GetModState() & KMOD_ALT) &&
				ev->key.state == SDL_PRESSED) {
			toggle_fullscreen();
			break;
		}
		key = sdlkey_to_demokey(ev->key.keysym.sym, ev->key.keysym.mod);
		if(ev->key.state == SDL_PRESSED) {
			keystate[key] = 1;
			demo_keyboard(key, 1);
		} else {
			keystate[key] = 0;
			demo_keyboard(key, 0);
		}
		break;

	case SDL_MOUSEMOTION:
		mouse_x = ev->motion.x / fbscale;
		mouse_y = ev->motion.y / fbscale;
		break;

	case SDL_MOUSEBUTTONDOWN:
		mouse_bmask |= bnmask(ev->button.button);
		if(0) {
	case SDL_MOUSEBUTTONUP:
			mouse_bmask &= ~bnmask(ev->button.button);
		}
		mouse_x = ev->button.x / fbscale;
		mouse_y = ev->button.y / fbscale;
		break;

	default:
		break;
	}
}

static void toggle_fullscreen(void)
{
	SDL_Surface *newsurf;
	unsigned int newflags = sdl_flags ^ SDL_FULLSCREEN;

	if(!(newsurf = SDL_SetVideoMode(xsz, ysz, FB_BPP, newflags))) {
		fprintf(stderr, "failed to go %s\n", newflags & SDL_FULLSCREEN ? "fullscreen" : "windowed");
		return;
	}

	fbsurf = newsurf;
	sdl_flags = newflags;
#ifdef __MINT__
	if(init_demosurf() == -1) {
		quit = 1;
	}
#endif
}

#ifdef __MINT__
/* (re)create the surface used to blit the demo framebuffer, whenever the
 * video mode changes
 */
static int init_demosurf(void)
{
	if(demosurf) {
		SDL_FreeSurface(demosurf);
		demosurf = 0;
	}

	/* little endian 565 (NOVA, GEM on graphics cards) splits green over
	 * both bytes, which SDL's blit can't describe with a mask; blit_frame()
	 * swaps the bytes itself instead, so no demo surface is needed
	 */
	byteswap565 = fbsurf->format->BitsPerPixel == 16 &&
		fbsurf->format->Rmask == 0x00f8 && fbsurf->format->Bmask == 0x1f00;
	if(byteswap565) {
		return 0;
	}

	/* green isn't checked: some drivers (e.g. NVDI on Falcon) report
	 * bit 5 as overlay, giving Gmask 0x07c0 for a 565 layout
	 */
	if(fbsurf->format->Rmask == 0xf800 && fbsurf->format->Bmask == 0x001f) {
		/* same format as the screen, so blitting is a plain copy */
		demosurf = SDL_CreateRGBSurfaceFrom(0, FB_WIDTH, FB_HEIGHT, 16, FB_WIDTH * 2,
				fbsurf->format->Rmask, fbsurf->format->Gmask, fbsurf->format->Bmask, 0);
	} else {
		/* any other layout is converted by the blit */
		demosurf = SDL_CreateRGBSurfaceFrom(0, FB_WIDTH, FB_HEIGHT, 16, FB_WIDTH * 2,
				0xf800, 0x07e0, 0x001f, 0);
	}
	if(!demosurf) {
		fprintf(stderr, "failed to create demo surface: %s\n", SDL_GetError());
		return -1;
	}
	return 0;
}
#endif



#define TX(ev)	((ev)->motion.motion[0])
#define TY(ev)	((ev)->motion.motion[1])
#define TZ(ev)	((ev)->motion.motion[2])
#define RX(ev)	((ev)->motion.motion[3])
#define RY(ev)	((ev)->motion.motion[4])
#define RZ(ev)	((ev)->motion.motion[5])

static int handle_sball_event(sball_event *ev)
{
	switch(ev->type) {
	case SBALL_EV_MOTION:
		if(RX(ev) | RY(ev) | RZ(ev)) {
			float rx = (float)RX(ev);
			float ry = (float)RY(ev);
			float rz = (float)RZ(ev);

			float s = (float)fast_rsqrt(rx * rx + ry * ry + rz * rz);
			cgm_qrotate(&sball_rot, 0.001 / s, -rx * s, -ry * s, - rz * s);
		}

		sball_pos.x += TX(ev) * 0.001;
		sball_pos.y += TY(ev) * 0.001;
		sball_pos.z += TZ(ev) * 0.001;
		break;

	case SBALL_EV_BUTTON:
		if(ev->button.pressed) {
			cgm_vcons(&sball_pos, 0, 0, 0);
			cgm_qcons(&sball_rot, 0, 0, 0, 1);
		}
		break;
	}

	return 0;
}

static void recalc_sball_matrix(float *xform)
{
	cgm_mrotation_quat(xform, &sball_rot);
	xform[12] = sball_pos.x;
	xform[13] = sball_pos.y;
	xform[14] = sball_pos.z;
}

#define SSORG	'\''
#define SSEND	'`'
static char symshift[] = {
	'"', 0, 0, 0, 0, '<', '_', '>', '?',
	')', '!', '@', '#', '$', '%', '^', '&', '*', '(',
	0, ':', 0, '+', 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	'{', '|', '}', 0, 0, '~'
};


static int sdlkey_to_demokey(int sdlkey, unsigned int mod)
{
	if(sdlkey < 128) {
		if(mod & (KMOD_SHIFT)) {
			if(sdlkey >= 'a' && sdlkey <= 'z') {
				sdlkey = toupper(sdlkey);
			} else if(sdlkey >= SSORG && sdlkey <= SSEND) {
				sdlkey = symshift[sdlkey - SSORG];
			}
		}
		return sdlkey;
	}
	if(sdlkey < 256) return 0;
	return sdlkey - 128;
}
