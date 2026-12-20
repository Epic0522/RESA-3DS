#ifndef SA_LOG_QUEUE_H
#define SA_LOG_QUEUE_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#define SA_LOG_BYTES (128u*1024u)
typedef struct {char data[SA_LOG_BYTES];uint32_t rd,wr;uint64_t dropped;} SaLogQueue;
/* Caller holds the short queue lock. No IO and no waiting in either operation. */
static inline void sa_log_push(SaLogQueue*q,const char*s,size_t n){
 if(n>SA_LOG_BYTES-(q->wr-q->rd)){q->dropped+=n;return;}
 size_t offset=q->wr%SA_LOG_BYTES,first=SA_LOG_BYTES-offset;if(first>n)first=n;
 memcpy(q->data+offset,s,first);memcpy(q->data,s+first,n-first);q->wr+=(uint32_t)n;
}
static inline size_t sa_log_pop(SaLogQueue*q,char*out,size_t cap){
 size_t n=q->wr-q->rd;if(n>cap)n=cap;size_t offset=q->rd%SA_LOG_BYTES,first=SA_LOG_BYTES-offset;if(first>n)first=n;
 memcpy(out,q->data+offset,first);memcpy(out+first,q->data,n-first);q->rd+=(uint32_t)n;return n;
}
#endif
