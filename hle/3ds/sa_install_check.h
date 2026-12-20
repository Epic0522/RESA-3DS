#pragma once
#include "sa_install_manifest.h"
#include "Sha256.h"
#include <stdio.h>
#include <sys/stat.h>
#include <string.h>
/* Same scope as the trilogy: exact curated overrides; original archives only
 * need to exist. No fingerprints of saves, preferences or generated caches. */
static bool sa_install_validate(const char*root,int(*service)(const char*),char error[384])
{
 const char*core[]={"disc/SLES_525.41","disc/MODELS/GTA3.IMG","disc/MODELS/GTA_INT.IMG",
  "disc/MODELS/FONTS.TXD","disc/DATA/GTA.DAT","disc/SYSTEM/IOPAUDIO.IRX","discmap.txt","iso_meta.bin"};
 char path[768];const char*failed="";const char*why="";struct stat st;
 for(unsigned i=0;i<sizeof core/sizeof *core;++i){
  snprintf(path,sizeof path,"%s/%s",root,core[i]);
  if(stat(path,&st)||!S_ISREG(st.st_mode)||st.st_size<=0){failed=core[i];why="Missing or empty original file";goto fail;}
 }
 for(unsigned i=0;i<sizeof sa_install_entries/sizeof *sa_install_entries;++i){
  const SaInstallEntry &e=sa_install_entries[i];failed=e.path;
  if(service&&!service(e.path)){snprintf(error,384,"Installation check cancelled.");return false;}
  snprintf(path,sizeof path,"%s/%s",root,e.path);
  if(stat(path,&st)||!S_ISREG(st.st_mode)){why="Missing project file";goto fail;}
  if((uint64_t)st.st_size!=e.size){why="Incorrect file size";goto fail;}
  FILE*f=fopen(path,"rb");if(!f){why="Cannot read file";goto fail;}
  RegtaInstall::Sha256 hash;unsigned char buffer[16384];size_t n,total=0;
  bool cancelled=false;
  while((n=fread(buffer,1,sizeof buffer,f))!=0){hash.update(buffer,n);total+=n;
   if(service&&!service(NULL)){cancelled=true;break;}}
  unsigned char digest[32];hash.finish(digest);
  bool ok=!ferror(f)&&total==e.size&&!memcmp(digest,e.sha256,32);fclose(f);
  if(cancelled){snprintf(error,384,"Installation check cancelled.");return false;}
  if(!ok){why="Incorrect or unreadable project file";goto fail;}
 }
 error[0]=0;return true;
fail:
 snprintf(error,384,"Game installation incomplete.\n%s\n%s\nReinstall the game files.",failed,why);
 snprintf(path,sizeof path,"%s/regta-install-check.log",root);FILE*f=fopen(path,"w");
 if(f){fprintf(f,"%s\n",error);fclose(f);}return false;
}
