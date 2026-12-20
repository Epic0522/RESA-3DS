#ifndef SA_FINALE_EXIT_TRACE_H
#define SA_FINALE_EXIT_TRACE_H
#include <stdint.h>
#include <stdio.h>
/* Bounded RAM-only trace; no clock calls, allocation, decoding or file I/O
 * while playing. Repeated polling of the same opcode is coalesced. */
#define SA_EXIT_TRACE_N 64
typedef struct {uint32_t script,offset,opcode;uint64_t frame;} SaExitTraceEntry;
typedef struct {
 SaExitTraceEntry entries[SA_EXIT_TRACE_N];
 unsigned head,count;
} SaExitTrace;
static inline void sa_exit_trace_push(SaExitTrace *t,uint32_t script,uint32_t offset,uint32_t opcode,uint64_t frame)
{
 if(t->count){SaExitTraceEntry *p=&t->entries[(t->head-1)%SA_EXIT_TRACE_N];
  if(p->script==script&&p->offset==offset&&p->opcode==opcode){p->frame=frame;return;}}
 t->entries[t->head%SA_EXIT_TRACE_N]=(SaExitTraceEntry){script,offset,opcode,frame};
 t->head=(t->head+1)%SA_EXIT_TRACE_N;
 if(t->count<SA_EXIT_TRACE_N)++t->count;
}
static inline void sa_exit_trace_dump(const SaExitTrace *t,FILE *f)
{
 fprintf(f,"finalec_last_commands=%u offsets_relative_to_SCRIPT_NAME=1\n",t->count);
 for(unsigned i=0;i<t->count;++i){
  const SaExitTraceEntry *e=&t->entries[(t->head+SA_EXIT_TRACE_N-t->count+i)%SA_EXIT_TRACE_N];
  fprintf(f,"frame=%llu script=%08lx offset=%lu opcode=%04lx\n",
   (unsigned long long)e->frame,(unsigned long)e->script,(unsigned long)e->offset,(unsigned long)e->opcode);
 }
}
#endif
