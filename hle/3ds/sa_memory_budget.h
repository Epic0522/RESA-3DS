#ifndef SA_MEMORY_BUDGET_H
#define SA_MEMORY_BUDGET_H
/* Both normal/linear heaps are bounded by the existing New3DS 124MB layout.
 * Reserve converted geometry/index capacity before assigning texture space. */
#define SA_SOURCE_CACHE_KIB 12288
#define SA_SOURCE_CACHE_ENTRIES 6144
#define SA_SOURCE_CACHE_BLOCKS 12288
#define SA_PICA_MESH_BYTES (14u<<20)
/* CPU-only validation mirrors need no GPU-addressable linear allocation. */
#define SA_MESH_MIRROR_BYTES (2u<<20)
#define SA_PICA_INDEX_BYTES (2u<<20)
#define SA_CPU_TEXTURE_BYTES (8u<<20)
#define SA_PICA_RESERVED_BYTES (SA_PICA_MESH_BYTES+SA_PICA_INDEX_BYTES+(256u<<10))
#endif
