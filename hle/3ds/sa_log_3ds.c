/* Release candidate: no SD log, writer thread, queue, or fallback file. */
#include <stdio.h>
#include <stddef.h>
static FILE *sink,*previous;
void sa_log_write(const char*s,size_t n){(void)s;(void)n;}
static int discard(void*cookie,const char*s,int n){(void)cookie;(void)s;return n;}
void sa_log_start(void){
 previous=stderr;sink=funopen(NULL,NULL,discard,NULL,NULL);
 if(sink){setvbuf(sink,NULL,_IONBF,0);stderr=sink;}
}
void sa_log_stop(void){if(sink){stderr=previous;fclose(sink);sink=NULL;}}
