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

// 프로젝트 3: mmap
#define PROT_READ     0x1
#define PROT_WRITE    0x2
#define MAP_ANONYMOUS 0x1
#define MAP_POPULATE  0x2
#define MMAPBASE      0x40000000L  // mmap 영역이 시작하는 주소
#define MAXMMAP       64       // 시스템 전체에서 연결할 수 있는 영역 수

