/* Private mission QA only. Snapshot once, never merge slots back. */
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#define QA_ROOT "sdmc:/3ds/resa/"
#define QA_CARD QA_ROOT "saves-qa"
#define QA_SLOT "/BESLES-52541GTA50000"
static int qa_card_init(void) {
    struct stat st;
    if (!stat(QA_CARD,&st)) return S_ISDIR(st.st_mode);
    if (errno != ENOENT) return 0;
    DIR *src=opendir(QA_ROOT "saves" QA_SLOT);
    if (!src) return errno==ENOENT && !mkdir(QA_CARD,0777);
    const char *tmp=QA_CARD ".pending";
    if ((mkdir(tmp,0777) && errno!=EEXIST) ||
        (mkdir(QA_CARD ".pending" QA_SLOT,0777) && errno!=EEXIST)) {
        closedir(src);return 0;
    }
    int ok=1;
    while (ok) {
        errno=0;
        struct dirent *e=readdir(src);
        /* libctru archive_dirnext reports ENOENT for normal EOF. */
        if (!e) {ok=errno==0 || errno==ENOENT;break;}
        if (*e->d_name=='.' || strchr(e->d_name,'/') || strchr(e->d_name,'\\')) continue;
        char from[512],to[512];
        if (snprintf(from,sizeof from,QA_ROOT "saves" QA_SLOT "/%s",e->d_name)>=(int)sizeof from ||
            snprintf(to,sizeof to,QA_CARD ".pending" QA_SLOT "/%s",e->d_name)>=(int)sizeof to ||
            stat(from,&st)) {ok=0;break;}
        if (!S_ISREG(st.st_mode)) continue;
        FILE *in=fopen(from,"rb"),*out=in?fopen(to,"wb"):NULL;
        if (!out) {if(in)fclose(in);ok=0;break;}
        static unsigned char buf[8192];
        size_t n,total=0;
        while ((n=fread(buf,1,sizeof buf,in))) {
            if(fwrite(buf,1,n,out)!=n){ok=0;break;}
            total+=n;
        }
        if(ferror(in) || total!=(size_t)st.st_size)ok=0;
        fclose(in);
        if(fclose(out))ok=0;
    }
    closedir(src);
    return ok && !rename(tmp,QA_CARD);
}
