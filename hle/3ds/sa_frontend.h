#ifndef SA_FRONTEND_H
#define SA_FRONTEND_H
#include <stdint.h>
#include <stddef.h>
typedef struct { int music,sfx,subtitles,hud,invert; } SaFrontendPrefs;
extern SaFrontendPrefs sa_frontend_prefs;
extern char sa_frontend_save[128];
typedef struct { const uint8_t *rgba;unsigned w,h; } SaMenuImage;
typedef struct { const int16_t *pcm;unsigned rate,frames; } SaMenuSound;
typedef struct { void *memory;SaMenuImage images[6];const uint8_t *widths[2];SaMenuSound sounds[3]; } SaMenuAssets;
typedef struct { int page,row,category,start;unsigned count;char saves[8][128]; } SaMenuState;
enum { SA_MENU_UP=1,SA_MENU_DOWN=2,SA_MENU_LEFT=4,SA_MENU_RIGHT=8,SA_MENU_OK=16,SA_MENU_BACK=32 };
int sa_menu_assets(SaMenuAssets*,const char*);
void sa_menu_render(const SaMenuAssets*,const SaMenuState*,uint8_t *rgb);
int sa_menu_input(SaMenuState*,unsigned keys); /* -1 no sound; 0 move,1 select,2 back */
void sa_menu_scan(SaMenuState*,const char*);
void sa_menu_prefs_read(const char*);
void sa_menu_prefs_write(const char*);
int sa_frontend_run(void);
#endif
