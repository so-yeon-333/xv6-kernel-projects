#define NPROC        64  // maximum number of processes
#define NCPU          8  // maximum number of CPUs
#define NOFILE       16  // open files per process
#define NFILE       100  // open files per system
#define NINODE       50  // maximum number of active i-nodes
#define NDEV         10  // maximum major device number
#define ROOTDEV       1  // device number of file system root disk
#define MAXARG       32  // max exec arguments
#define MAXOPBLOCKS  10  // max # of blocks any FS op writes
#define LOGBLOCKS    (MAXOPBLOCKS*3)  // max data blocks in on-disk log
#define NBUF         (MAXOPBLOCKS*3)  // size of disk block cache
#define FSSIZE       30000  // size of file system in blocks (프로젝트 4: swap 영역을 넣으려고 2000에서 늘림)
#define MAXPATH      128   // maximum file path name
#define USERSTACK    1     // user stack pages

// 프로젝트 5: nice 20인 프로세스가 1 tick 실행했을 때 늘어나는 vruntime.
// 1로 두면 가중치가 1024보다 큰 프로세스는 1024 / 가중치가 0이 되어 vruntime이 늘지 않는다.
// 2의 16제곱 배로 저장해서 소수점 아래를 남긴다.
#define VTICK        (1UL << 16)
#define TIMESLICE    5   // 한 번에 받는 time slice(tick)

// 프로젝트 3: mmap
#define PROT_READ     0x1
#define PROT_WRITE    0x2
#define MAP_ANONYMOUS 0x1
#define MAP_POPULATE  0x2
#define MMAPBASE      0x40000000L  // mmap 영역이 시작하는 주소
#define MAXMMAP       64       // 시스템 전체에서 연결할 수 있는 영역 수

