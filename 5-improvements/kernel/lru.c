// 프로젝트 4: 디스크로 내보낼 page를 고르는 clock 알고리즘
//
// 사용자 page를 원형 리스트로 연결한다. head가 가장 오래된 page이고,
// head 바로 앞이 가장 최근에 넣은 page이다.
// 수업에서 받은 뼈대 코드에 lru_add(), lru_remove(), lru_select_victim()을 구현했다.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

// 실제 메모리가 있는 KERNBASE부터 PHYSTOP까지만 관리한다.
#define NPHYS_PAGES ((PHYSTOP - KERNBASE) / PGSIZE)
struct page pages[NPHYS_PAGES];  // pagetable이 0이면 리스트에 없는 page

struct {
  struct spinlock lock;
  struct page    *head;
  int             count;
} lru;

static inline struct page *
pa_to_page(uint64 pa)
{
  if(pa < KERNBASE || pa >= PHYSTOP)
    panic("pa_to_page: bad pa");
  return &pages[(pa - KERNBASE) / PGSIZE];
}

void
lruinit(void)
{
  initlock(&lru.lock, "lru");
  lru.head  = 0;
  lru.count = 0;
  for(int i = 0; i < NPHYS_PAGES; i++){
    pages[i].next      = 0;
    pages[i].prev      = 0;
    pages[i].pagetable = 0;
    pages[i].vaddr     = 0;
  }
}

int
lru_size(void)
{
  int n;
  acquire(&lru.lock);
  n = lru.count;
  release(&lru.lock);
  return n;
}

// page를 리스트의 끝에 넣는다. 이미 있으면 빼고 다시 넣는다.
void
lru_add(pagetable_t pt, uint64 va, uint64 pa)
{
  struct page *pg = pa_to_page(pa);

  acquire(&lru.lock);

  if(pg->pagetable != 0){
    if(pg->next == pg){
      lru.head = 0;
    } else {
      pg->prev->next = pg->next;
      pg->next->prev = pg->prev;
      if(lru.head == pg)
        lru.head = pg->next;
    }
    lru.count--;
  }

  pg->pagetable = pt;
  pg->vaddr     = va;

  if(lru.head == 0){
    pg->next = pg;
    pg->prev = pg;
    lru.head = pg;
  } else {
    struct page *tail = lru.head->prev;
    tail->next     = pg;
    pg->prev       = tail;
    pg->next       = lru.head;
    lru.head->prev = pg;
  }

  lru.count++;
  release(&lru.lock);
}

// page를 리스트에서 뺀다. 리스트에 없으면 아무것도 하지 않는다.
void
lru_remove(uint64 pa)
{
  struct page *pg = pa_to_page(pa);

  acquire(&lru.lock);

  if(pg->pagetable == 0){
    release(&lru.lock);
    return;
  }

  if(pg->next == pg){
    lru.head = 0;
  } else {
    pg->prev->next = pg->next;
    pg->next->prev = pg->prev;
    if(lru.head == pg)
      lru.head = pg->next;
  }

  pg->pagetable = 0;
  pg->vaddr     = 0;
  pg->next      = 0;
  pg->prev      = 0;

  lru.count--;
  release(&lru.lock);
}

// 내보낼 page를 골라 리스트에서 빼고 물리 주소를 돌려준다. 고를 page가 없으면 0.
// out_pt와 out_va에는 그 page가 연결된 page table과 가상 주소를 적는다.
uint64
lru_select_victim(pagetable_t *out_pt, uint64 *out_va)
{
  acquire(&lru.lock);

  if(lru.head == 0){
    release(&lru.lock);
    return 0;
  }

  // 한 바퀴를 돌면 모든 PTE_A가 0이 되므로 두 바퀴 안에는 고를 수 있다.
  int bound = 2 * lru.count + 1;

  for(int i = 0; i < bound && lru.head != 0; i++){
    struct page *pg = lru.head;
    pte_t *pte = walk(pg->pagetable, pg->vaddr, 0);

    // 이미 사라진 page라면 리스트에서 뺀다.
    if(pte == 0 || (*pte & PTE_V) == 0){
      if(pg->next == pg){
        lru.head = 0;
      } else {
        pg->prev->next = pg->next;
        pg->next->prev = pg->prev;
        lru.head = pg->next;
      }
      pg->pagetable = 0;
      pg->vaddr = 0;
      pg->next = 0;
      pg->prev = 0;
      lru.count--;
      continue;
    }

#ifndef FIFO  // 프로젝트 5: FIFO로 빌드하면 PTE_A를 보지 않는다
    // 최근에 접근한 page는 한 번 봐주고 다음으로 넘어간다.
    // TLB에 예전 정보가 남으면 PTE_A가 다시 1이 되지 않을 수 있어서 함께 비운다.
    if(*pte & PTE_A){
      *pte &= ~PTE_A;
      sfence_vma();
      lru.head = pg->next;
      continue;
    }
#endif

    // PTE_A가 0인 page를 내보낸다.
    uint64 pa = PTE2PA(*pte);
    *out_pt = pg->pagetable;
    *out_va = pg->vaddr;

    if(pg->next == pg){
      lru.head = 0;
    } else {
      pg->prev->next = pg->next;
      pg->next->prev = pg->prev;
      lru.head = pg->next;
    }
    pg->pagetable = 0;
    pg->vaddr = 0;
    pg->next = 0;
    pg->prev = 0;
    lru.count--;

    release(&lru.lock);
    return pa;
  }

  release(&lru.lock);
  return 0;
}
