// 프로젝트 4: page를 디스크로 내보내고(swap-out) 다시 가져온다(swap-in)
//
// 디스크의 SWAPBASE부터 SWAPMAX개의 block을 page 크기의 slot으로 나누어 쓴다.
// 수업에서 받은 뼈대 코드에 swap_out()과 swap_in()을 구현했다.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"
#include "buf.h"

#define BLKS_PER_PAGE   (PGSIZE / BSIZE)
#define NSWAPSLOTS      (SWAPMAX / BLKS_PER_PAGE)  // slot 7000개

// swap으로 읽고 쓴 디스크 block 수
struct {
  struct spinlock lock;
  int nr_sectors_read;
  int nr_sectors_write;
} swapstats;

// slot을 쓰고 있으면 bit가 1이다
struct {
  struct spinlock lock;
  uchar          *bits;
  uint            next;  // 다음에 찾아볼 slot
} swapmap;

// 프로젝트 5: page를 내보내는 동안 다른 프로세스가 끼어들면 데이터가 섞인다.
//
// evict_lock  PTE를 확인하고 그 물리 page를 쓰는 동안 잡는다. 잡고 있으면 page가 나가지 않는다.
//             spinlock이라 잡은 채로 잠들 수 없다.
// swap_io     디스크에 쓰고 읽는 동안 잡는다. 아직 다 쓰지 않은 slot을 읽는 것을 막는다.
struct spinlock evict_lock;
static struct sleeplock swap_io;

void
swapinit(void)
{
  initlock(&swapstats.lock, "swapstats");
  swapstats.nr_sectors_read  = 0;
  swapstats.nr_sectors_write = 0;

  initlock(&evict_lock, "evict");
  initsleeplock(&swap_io, "swap_io");

  initlock(&swapmap.lock, "swapmap");
  swapmap.bits = (uchar *)kalloc();
  if(swapmap.bits == 0)
    panic("swapinit: kalloc bitmap");
  memset(swapmap.bits, 0, PGSIZE);
  swapmap.next = 0;
}

// 빈 slot을 하나 잡는다. 없으면 -1.
int
swap_alloc_slot(void)
{
  acquire(&swapmap.lock);
  for(uint tries = 0; tries < NSWAPSLOTS; tries++){
    uint i = (swapmap.next + tries) % NSWAPSLOTS;
    uint byte = i >> 3;
    uchar mask = 1 << (i & 7);
    if((swapmap.bits[byte] & mask) == 0){
      swapmap.bits[byte] |= mask;
      swapmap.next = (i + 1) % NSWAPSLOTS;
      release(&swapmap.lock);
      return (int)i;
    }
  }
  release(&swapmap.lock);
  return -1;
}

void
swap_free_slot(uint slot)
{
  if(slot >= NSWAPSLOTS)
    panic("swap_free_slot: bad slot");
  acquire(&swapmap.lock);
  uint byte = slot >> 3;
  uchar mask = 1 << (slot & 7);
  if((swapmap.bits[byte] & mask) == 0){
    release(&swapmap.lock);
    panic("swap_free_slot: double-free");
  }
  swapmap.bits[byte] &= ~mask;
  release(&swapmap.lock);
}

// slot의 내용을 물리 주소 ptr로 읽는다. blkno는 slot 번호이다.
void
swapread(uint64 ptr, int blkno)
{
  if(blkno < 0 || blkno >= NSWAPSLOTS)
    panic("swapread: bad slot");

  uint disk_blk = SWAPBASE + (uint)blkno * BLKS_PER_PAGE;
  char *dst = (char *)ptr;

  for(int i = 0; i < BLKS_PER_PAGE; i++){
    struct buf *b = bread(ROOTDEV, disk_blk + i);
    memmove(dst + i * BSIZE, b->data, BSIZE);
    brelse(b);
  }

  acquire(&swapstats.lock);
  swapstats.nr_sectors_read += BLKS_PER_PAGE;
  release(&swapstats.lock);
}

// 물리 주소 ptr의 page를 slot에 쓴다.
void
swapwrite(uint64 ptr, int blkno)
{
  if(blkno < 0 || blkno >= NSWAPSLOTS)
    panic("swapwrite: bad slot");

  uint disk_blk = SWAPBASE + (uint)blkno * BLKS_PER_PAGE;
  char *src = (char *)ptr;

  for(int i = 0; i < BLKS_PER_PAGE; i++){
    struct buf *b = bread(ROOTDEV, disk_blk + i);
    memmove(b->data, src + i * BSIZE, BSIZE);
    bwrite(b);
    brelse(b);
  }

  acquire(&swapstats.lock);
  swapstats.nr_sectors_write += BLKS_PER_PAGE;
  release(&swapstats.lock);
}

void
swapstat(int *nr_sectors_read, int *nr_sectors_write)
{
  acquire(&swapstats.lock);
  if(nr_sectors_read)  *nr_sectors_read  = swapstats.nr_sectors_read;
  if(nr_sectors_write) *nr_sectors_write = swapstats.nr_sectors_write;
  release(&swapstats.lock);
}

// page 하나를 디스크로 내보내고 비워진 물리 page를 돌려준다. 실패하면 0.
void *
swap_out(void)
{
  pagetable_t pt;
  uint64 va;

  int slot = swap_alloc_slot();
  if(slot < 0)
    return 0;

  acquiresleep(&swap_io);

  // 프로젝트 5: page를 고르고 PTE를 바꾸는 일을 한 번에 끝낸 다음 디스크에 쓴다.
  // 먼저 쓰고 나중에 바꾸면, 쓰는 동안 프로그램이 바꾼 값이 사라진다.
  acquire(&evict_lock);
  uint64 pa = lru_select_victim(&pt, &va);
  if(pa == 0){
    release(&evict_lock);
    releasesleep(&swap_io);
    swap_free_slot(slot);
    return 0;
  }
  // PTE에 메모리 주소 대신 slot 번호를 적는다. 권한 bit는 그대로 둔다.
  pte_t *pte = walk(pt, va, 0);
  uint64 flags = PTE_FLAGS(*pte);
  flags &= ~PTE_V;
  flags |=  PTE_S;
  *pte = SLOT2PTE(slot) | flags;
  sfence_vma();
  release(&evict_lock);

  swapwrite(pa, slot);
  releasesleep(&swap_io);

  return (void *)pa;
}

// 디스크로 내보낸 page를 다시 메모리로 가져온다. 성공하면 0, 실패하면 -1.
int
swap_in(pagetable_t pt, uint64 va)
{
  va = PGROUNDDOWN(va);

  pte_t *pte = walk(pt, va, 0);
  if(pte == 0)
    return -1;
  if((*pte & PTE_V) != 0 || (*pte & PTE_S) == 0)
    return -1;

  uint slot = PTE2SLOT(*pte);

  // 여기에서 다른 page를 내보내게 될 수도 있다.
  // 지금 가져오는 page는 아직 리스트에 없어서 다시 뽑히지 않는다.
  char *mem = kalloc();
  if(mem == 0)
    return -1;

  acquiresleep(&swap_io);
  swapread((uint64)mem, slot);
  releasesleep(&swap_io);
  swap_free_slot(slot);

  uint64 flags = PTE_FLAGS(*pte);
  flags |=  PTE_V;
  flags &= ~PTE_S;
  *pte = PA2PTE((uint64)mem) | flags;

  // 프로젝트 5: 사용자가 쓸 수 없는 guard page는 다시 내보내지 않는다.
  if(flags & PTE_U)
    lru_add(pt, va, (uint64)mem);

  sfence_vma();
  return 0;
}
