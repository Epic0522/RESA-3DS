/* Passive observation only. Native scheduling owns all cutscene time. */
#include "hle.h"
#include <stdio.h>
extern void hle_hitch_probe_capture(void) __attribute__((weak));
extern void audio_host_3ds_probe_reset(void);
extern void fn_0055a390(R5900Ctx*),fn_0055a490(R5900Ctx*);
/* Submit the initial native pause/rate in the key-on packet, before the
 * independent mixer can advance between regular manager service cycles. */
static unsigned initial_pause_mask,initial_keyons;
void sa_cutscene_keyon(R5900Ctx*c){
 if(hle_hitch_probe_capture)hle_hitch_probe_capture();
 uint32_t manager=c->r[4].w[0],gp=c->r[28].w[0];
 initial_pause_mask=(gb(gp+2380)?1:0)|(gb(gp+2384)?2:0)|(gb(manager+1)?4:0);++initial_keyons;
 fn_0055a390(c);
 R5900Ctx after=*c;
 c->r[4].w[0]=manager;fn_0055a490(c);
 *c=after;
}
static unsigned probe_count,probe_packets,probe_zero_stops;
static int32_t probe_progress[24],probe_previous[24];
void sa_cutscene_probe_dump(FILE*f){fprintf(f,"cutscene passive=1 packets=%u zero_stops=%u initial_keyons=%u initial_pause_mask=%u\n",probe_packets,probe_zero_stops,initial_keyons,initial_pause_mask);for(unsigned i=0;i<probe_count;i++)fprintf(f,"cutscene_progress[%u]=%d previous=%d\n",i,(int)probe_progress[i],(int)probe_previous[i]);}
int sa_cutscene_start_wait(R5900Ctx*c){(void)c;probe_count=probe_packets=probe_zero_stops=0;audio_host_3ds_probe_reset();return 0;}
void sa_cutscene_gain_staged(R5900Ctx*c){if(probe_count<24){probe_progress[probe_count]=(int32_t)gw(0x880ee0+40);probe_previous[probe_count++]=(int32_t)gw(c->r[28].w[0]-10608);}}
void sa_cutscene_packet_sent(void){++probe_packets;}
int sa_cutscene_clock_wait(R5900Ctx*c){(void)c;return 0;}
int sa_cutscene_gate_black(void){return 0;}
int sa_cutscene_zero_end_wait(void){++probe_zero_stops;return 0;}
