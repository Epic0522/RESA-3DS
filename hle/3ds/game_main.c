/* Bring-up executable: translated SA, real HLE, PICA rendering and NDSP audio. */
#include <3ds.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "hle.h"
#include "hle_prof.h"
#include "hle_hitch.h"
#include "hle_render.h"
#include "hle_memcard.h"
#include "hle_audio_3ds.h"
#include "hle_audio_io_3ds.h"
#include "sa_boot_3ds.h"
#include "sa_startup_3ds.h"
#ifdef SA_MISSION_QA
#include "qa/card.h"
#endif

/* New3DS124MiB: give GPU streaming8MiB beyond libctru default32MiB.
 * The remaining ordinary heap still holds EE32MiB and decoded resources. */
u32 __ctru_linear_heap_size=44u<<20;

static int load_guest(const char *path, uint32_t *entry)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint8_t eh[52];
    int ok = 0;
    if (fread(eh, 1, sizeof eh, f) != sizeof eh || memcmp(eh, "\177ELF\1\1", 6)) goto done;
    uint32_t phoff; uint16_t phsize, phnum, machine;
    memcpy(entry, eh + 24, 4); memcpy(&phoff, eh + 28, 4);
    memcpy(&phsize, eh + 42, 2); memcpy(&phnum, eh + 44, 2); memcpy(&machine, eh + 18, 2);
    if (machine != 8 || phsize < 32 || *entry >= HLE_RAM_SIZE) goto done;
    for (unsigned i = 0; i < phnum; ++i) {
        uint32_t ph[8];
        if (fseek(f, phoff + i * phsize, SEEK_SET) || fread(ph, 1, sizeof ph, f) != sizeof ph) goto done;
        if (ph[0] != 1 || !ph[4]) continue;
        if (ph[4] > ph[5] || ph[2] >= HLE_RAM_SIZE || ph[5] > HLE_RAM_SIZE - ph[2]) goto done;
        if (fseek(f, ph[1], SEEK_SET) || fread(hle_ram + ph[2], 1, ph[4], f) != ph[4]) goto done;
        LOG("ELF segment %08lx file=%lu mem=%lu\n", (unsigned long)ph[2], (unsigned long)ph[4], (unsigned long)ph[5]);
    }
    ok = 1;
done:
    fclose(f);
    return ok;
}

void hle_3ds_disc_shutdown(void);
void sa_log_start(void);
void sa_log_stop(void);
void audio_host_3ds_stop(void);
void hle_gpu_close(void);
static int graphics_ready, input_ready;
void hle_3ds_cleanup(void)
{
    static int cleaned;
    if(cleaned) return;
    cleaned=1;
    sa_system_apt_close();
    audio_host_3ds_stop();
    hle_hitch_report();
    hle_3ds_audio_io_shutdown();
    hle_3ds_disc_shutdown();
    hle_3ds_audio_shutdown();
    hle_plat_mc_release();
    hle_gpu_close();
    sa_boot_assets_close();
    if(input_ready) { irrstExit(); input_ready=0; }
    if(graphics_ready) { gfxExit(); graphics_ready=0; }
    sa_log_stop();
}

int main(void)
{
    /* Match the existing re3/reVC/LCS New 3DS startup contract. */
    osSetSpeedupEnable(true);
    gfxInitDefault(); graphics_ready=1;
    atexit(hle_3ds_cleanup);
    gfxSetScreenFormat(GFX_BOTTOM, GSP_BGR8_OES);
    gfxSetDoubleBuffering(GFX_BOTTOM, true);
    input_ready=R_SUCCEEDED(irrstInit());
    sa_log_start();
    if (!sa_startup_validate()) { hle_3ds_cleanup(); return 4; }
    LOG("PS2RC 3DS game bootstrap\n");
    LOG("New 3DS higher CPU clock and L2 cache requested; emulator support must be verified separately\n");
    uint32_t fp;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(fp));
    fp = (fp & ~(3u << 22)) | (3u << 22) | (1u << 24);
    __asm__ volatile("vmsr fpscr, %0" :: "r"(fp));
    hle_ram = hle_plat_big_alloc(HLE_RAM_SIZE);
    hle_ram_end = HLE_RAM_SIZE;
    hle_elf_path = "sdmc:/3ds/resa/disc/SLES_525.41";
    hle_max_seconds = 0; /* No bring-up session deadline in the playable port. */
    uint32_t entry;
    if (!load_guest(hle_elf_path, &entry)) { LOG("Cannot load guest ELF\n"); return 4; }
    if (!hle_disc_init(hle_plat_disc_root(), "sdmc:/3ds/resa/discmap.txt",
                       "sdmc:/3ds/resa/iso_meta.bin")) return 4;
    hle_opt_frames_dir = "screen";
    setenv("TZ", "UTC0", 1);
    /* Loose PS2 save files; no raw memory-card image is allocated. */
#ifdef SA_MISSION_QA
    if (!qa_card_init()) {printf("QA save snapshot failed. Check SD space.\n");return 4;}
    hle_mc_host_dir = QA_CARD;
    FILE *qa_log=fopen(QA_ROOT "mission-qa.log","a");
    if(!qa_log)return 4;
    fprintf(qa_log,"SESSION SA-QA-1 saves-qa\n");
    if(fclose(qa_log))return 4;
#else
    hle_mc_host_dir = "sdmc:/3ds/resa/saves";
#endif
    setenv("HLE_WORLD3D", "1", 1);
    /* Like PSP, do not also build a discarded PS2 VU1 packet after a model
       was handled by the native backend. Unsupported nodes still fall back. */
    setenv("HLE_MESH_GUEST", "0", 1);
    setenv("HLE_WATER", "1", 1);
    setenv("HLE_WATER_WAVES", "1", 1);
    setenv("HLE_WATER_GRID", "8", 1);
    /* Reuse PSP's clean-frame native getter and reduced hook clock sampling.
       Dirty frame hierarchies still execute the translated synchronization. */
    setenv("HLE_W3D_BB", "3", 1);
    /* Match PSP player_en.cfg's visibility and population/simulation budget. */
    setenv("HLE_TUNE_FAR", "40", 1);
    setenv("HLE_TUNE_FOG", "250", 1);
    setenv("HLE_TUNE_FOGMAX", "80", 1);
    setenv("HLE_TUNE_LOD", "100", 1);
    setenv("HLE_TUNE_DRIVEFAR", "75", 1);
    setenv("HLE_TUNE_PEDS", "80", 1);
    setenv("HLE_TUNE_CARS", "80", 1);
    setenv("HLE_W3D_KB", "12288", 1);
    setenv("HLE_X_AGFAR", "20", 1);
    setenv("HLE_X_AGFRZ", "300", 1);
    setenv("HLE_X_FARCOL", "20", 1);
    setenv("HLE_X_AGCAM", "25", 1);
    setenv("HLE_X_MIRROR", "0", 1);
    /* Use PSP's PAL cap path: 50 Hz guest VBlanks / 2, plus its 40 ms
       real-time cap. Physical presentation refresh remains independent. */
    setenv("HLE_X_FPSCAP", "25", 1);
    setenv("HLE_X_PACE", "2", 1);
    setenv("HLE_X_CLOCKLOG", "10", 1);
    LOG("3DS PSP budget: peds80%% / traffic80%%, source cache12MiB / CPU textures8MiB / PICA mesh14MiB / indices2MiB, linear44MiB, far AI/collision 20m, freeze 300m, camera reuse 25cm, mirrors off\n");
    hle_set_vcallms_mode(VCALLMS_HLE);
    FILE *profile = fopen("sdmc:/3ds/resa/profile.enable", "r");
    if (profile) { fclose(profile); hle_pz_opt_on = 1; }
    hle_pz_init();
    LOG("Starting guest at %08lx\n", (unsigned long)entry);
    hle_boot_init(entry);
    hle_sched_run();
    extern void sa_3ds_exit_probe_write(int);
    hle_set_exit_reason("guest scheduler returned");
    sa_3ds_exit_probe_write(0);
    hle_3ds_cleanup();
    return 0;
}
