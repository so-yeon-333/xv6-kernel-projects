typedef unsigned int   uint;
typedef unsigned short ushort;
typedef unsigned char  uchar;

typedef unsigned char uint8;
typedef unsigned short uint16;
typedef unsigned int  uint32;
typedef unsigned long uint64;

typedef uint64 pde_t;

// 프로젝트 4: 물리 page 하나가 어느 page table의 어느 주소에 연결되었는지 기록한다.
struct page {
    struct page *next, *prev;
    uint64 *pagetable;  // pagetable_t와 같은 타입(riscv.h보다 먼저 불러와서 직접 적음)
    uint64       vaddr;
};
