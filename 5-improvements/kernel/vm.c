#include "param.h"
#include "types.h"
#include "memlayout.h"
#include "elf.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "file.h"
#include "proc.h"

/*
 * the kernel's page table.
 */
pagetable_t kernel_pagetable;

extern char etext[];  // kernel.ld sets this to end of kernel code.

extern char trampoline[]; // trampoline.S

// Make a direct-map page table for the kernel.
pagetable_t
kvmmake(void)
{
  pagetable_t kpgtbl;

  kpgtbl = (pagetable_t) kalloc();
  memset(kpgtbl, 0, PGSIZE);

  // uart registers
  kvmmap(kpgtbl, UART0, UART0, PGSIZE, PTE_R | PTE_W);

  // virtio mmio disk interface
  kvmmap(kpgtbl, VIRTIO0, VIRTIO0, PGSIZE, PTE_R | PTE_W);

  // PLIC
  kvmmap(kpgtbl, PLIC, PLIC, 0x4000000, PTE_R | PTE_W);

  // map kernel text executable and read-only.
  kvmmap(kpgtbl, KERNBASE, KERNBASE, (uint64)etext-KERNBASE, PTE_R | PTE_X);

  // map kernel data and the physical RAM we'll make use of.
  kvmmap(kpgtbl, (uint64)etext, (uint64)etext, PHYSTOP-(uint64)etext, PTE_R | PTE_W);

  // map the trampoline for trap entry/exit to
  // the highest virtual address in the kernel.
  kvmmap(kpgtbl, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);

  // allocate and map a kernel stack for each process.
  proc_mapstacks(kpgtbl);
  
  return kpgtbl;
}

// add a mapping to the kernel page table.
// only used when booting.
// does not flush TLB or enable paging.
void
kvmmap(pagetable_t kpgtbl, uint64 va, uint64 pa, uint64 sz, int perm)
{
  if(mappages(kpgtbl, va, sz, pa, perm) != 0)
    panic("kvmmap");
}

// Initialize the kernel_pagetable, shared by all CPUs.
void
kvminit(void)
{
  kernel_pagetable = kvmmake();
}

// Switch the current CPU's h/w page table register to
// the kernel's page table, and enable paging.
void
kvminithart()
{
  // wait for any previous writes to the page table memory to finish.
  sfence_vma();

  w_satp(MAKE_SATP(kernel_pagetable));

  // flush stale entries from the TLB.
  sfence_vma();
}

// Return the address of the PTE in page table pagetable
// that corresponds to virtual address va.  If alloc!=0,
// create any required page-table pages.
//
// The risc-v Sv39 scheme has three levels of page-table
// pages. A page-table page contains 512 64-bit PTEs.
// A 64-bit virtual address is split into five fields:
//   39..63 -- must be zero.
//   30..38 -- 9 bits of level-2 index.
//   21..29 -- 9 bits of level-1 index.
//   12..20 -- 9 bits of level-0 index.
//    0..11 -- 12 bits of byte offset within the page.
pte_t *
walk(pagetable_t pagetable, uint64 va, int alloc)
{
  if(va >= MAXVA)
    panic("walk");

  for(int level = 2; level > 0; level--) {
    pte_t *pte = &pagetable[PX(level, va)];
    if(*pte & PTE_V) {
      pagetable = (pagetable_t)PTE2PA(*pte);
    } else {
      if(!alloc || (pagetable = (pde_t*)kalloc()) == 0)
        return 0;
      memset(pagetable, 0, PGSIZE);
      *pte = PA2PTE(pagetable) | PTE_V;
    }
  }
  return &pagetable[PX(0, va)];
}

// Look up a virtual address, return the physical address,
// or 0 if not mapped.
// Can only be used to look up user pages.
uint64
walkaddr(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  uint64 pa;

  if(va >= MAXVA)
    return 0;

  pte = walk(pagetable, va, 0);
  if(pte == 0)
    return 0;
  if((*pte & PTE_V) == 0)
    return 0;
  if((*pte & PTE_U) == 0)
    return 0;
  pa = PTE2PA(*pte);
  return pa;
}

// Create PTEs for virtual addresses starting at va that refer to
// physical addresses starting at pa.
// va and size MUST be page-aligned.
// Returns 0 on success, -1 if walk() couldn't
// allocate a needed page-table page.
int
mappages(pagetable_t pagetable, uint64 va, uint64 size, uint64 pa, int perm)
{
  uint64 a, last;
  pte_t *pte;

  if((va % PGSIZE) != 0)
    panic("mappages: va not aligned");

  if((size % PGSIZE) != 0)
    panic("mappages: size not aligned");

  if(size == 0)
    panic("mappages: size");
  
  a = va;
  last = va + size - PGSIZE;
  for(;;){
    if((pte = walk(pagetable, a, 1)) == 0)
      return -1;
    if(*pte & PTE_V)
      panic("mappages: remap");
    *pte = PA2PTE(pa) | perm | PTE_V;

    // 프로젝트 5: 새 사용자 page는 PTE_A를 1로 시작한다. sbrk()는 프로그램이 쓰기 전에
    // page를 만들기 때문에, 0으로 두면 clock이 한 번도 쓰지 않은 page를 내보낸다.
    if(perm & PTE_U)
      *pte |= PTE_A;

    // 프로젝트 4: 사용자 page만 디스크로 내보낼 수 있으므로 사용자 page만 리스트에 넣는다.
    if(perm & PTE_U)
      lru_add(pagetable, a, pa);
    if(a == last)
      break;
    a += PGSIZE;
    pa += PGSIZE;
  }
  return 0;
}

// create an empty user page table.
// returns 0 if out of memory.
pagetable_t
uvmcreate()
{
  pagetable_t pagetable;
  pagetable = (pagetable_t) kalloc();
  if(pagetable == 0)
    return 0;
  memset(pagetable, 0, PGSIZE);
  return pagetable;
}

// Remove npages of mappings starting from va. va must be
// page-aligned. It's OK if the mappings don't exist.
// Optionally free the physical memory.
void
uvmunmap(pagetable_t pagetable, uint64 va, uint64 npages, int do_free)
{
  uint64 a;
  pte_t *pte;

  if((va % PGSIZE) != 0)
    panic("uvmunmap: not aligned");

  for(a = va; a < va + npages*PGSIZE; a += PGSIZE){
    if((pte = walk(pagetable, a, 0)) == 0) // leaf page table entry allocated?
      continue;

    // 프로젝트 5: 확인하고 지우는 사이에 page가 나가지 않게 한다.
    acquire(&evict_lock);

    // 프로젝트 4: 디스크로 내보낸 page라면 메모리 대신 swap slot을 돌려준다.
    if((*pte & PTE_V) == 0){
      if(*pte & PTE_S){
        swap_free_slot(PTE2SLOT(*pte));
        *pte = 0;
      }
      release(&evict_lock);
      continue;
    }

    // 메모리를 돌려주기 전에 리스트에서 뺀다. 그래야 clock이 사라진 page를 고르지 않는다.
    if(*pte & PTE_U)
      lru_remove(PTE2PA(*pte));

    if(do_free){
      uint64 pa = PTE2PA(*pte);
      kfree((void*)pa);
    }
    *pte = 0;
    release(&evict_lock);
  }
}

// Allocate PTEs and physical memory to grow a process from oldsz to
// newsz, which need not be page aligned.  Returns new size or 0 on error.
uint64
uvmalloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz, int xperm)
{
  char *mem;
  uint64 a;

  if(newsz < oldsz)
    return oldsz;

  oldsz = PGROUNDUP(oldsz);
  for(a = oldsz; a < newsz; a += PGSIZE){
    mem = kalloc();
    if(mem == 0){
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
    memset(mem, 0, PGSIZE);
    if(mappages(pagetable, a, PGSIZE, (uint64)mem, PTE_R|PTE_U|xperm) != 0){
      kfree(mem);
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
  }
  return newsz;
}

// Deallocate user pages to bring the process size from oldsz to
// newsz.  oldsz and newsz need not be page-aligned, nor does newsz
// need to be less than oldsz.  oldsz can be larger than the actual
// process size.  Returns the new process size.
uint64
uvmdealloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz)
{
  if(newsz >= oldsz)
    return oldsz;

  if(PGROUNDUP(newsz) < PGROUNDUP(oldsz)){
    int npages = (PGROUNDUP(oldsz) - PGROUNDUP(newsz)) / PGSIZE;
    uvmunmap(pagetable, PGROUNDUP(newsz), npages, 1);
  }

  return newsz;
}

// Recursively free page-table pages.
// All leaf mappings must already have been removed.
void
freewalk(pagetable_t pagetable)
{
  // there are 2^9 = 512 PTEs in a page table.
  for(int i = 0; i < 512; i++){
    pte_t pte = pagetable[i];
    if((pte & PTE_V) && (pte & (PTE_R|PTE_W|PTE_X)) == 0){
      // this PTE points to a lower-level page table.
      uint64 child = PTE2PA(pte);
      freewalk((pagetable_t)child);
      pagetable[i] = 0;
    } else if(pte & PTE_V){
      panic("freewalk: leaf");
    }
  }
  kfree((void*)pagetable);
}

// Free user memory pages,
// then free page-table pages.
void
uvmfree(pagetable_t pagetable, uint64 sz)
{
  if(sz > 0)
    uvmunmap(pagetable, 0, PGROUNDUP(sz)/PGSIZE, 1);
  freewalk(pagetable);
}

// 프로젝트 5: va의 page를 메모리에 두고 물리 주소를 돌려준다.
// 성공하면 evict_lock을 잡은 채로 돌아오므로, 다 쓴 뒤에 풀어야 한다. 실패하면 0.
static uint64
hold_page(pagetable_t pagetable, uint64 va, int read)
{
  uint64 pa;

  for(;;){
    acquire(&evict_lock);
    if((pa = walkaddr(pagetable, va)) != 0)
      return pa;
    release(&evict_lock);
    if(vmfault(pagetable, va, read) == 0)
      return 0;
  }
}

// 프로젝트 5: pagetable의 va에 있는 page를 mem으로 복사한다.
// 디스크에 있으면 먼저 가져온다. 성공하면 0, 실패하면 -1.
static int
copy_page(pagetable_t pagetable, uint64 va, char *mem, uint *flags)
{
  pte_t *pte = walk(pagetable, va, 0);

  for(;;){
    acquire(&evict_lock);
    if(*pte & PTE_V){
      memmove(mem, (char *)PTE2PA(*pte), PGSIZE);
      *flags = PTE_FLAGS(*pte);
      release(&evict_lock);
      return 0;
    }
    release(&evict_lock);
    if(swap_in(pagetable, va) < 0)
      return -1;
  }
}

// 프로젝트 5: 커널의 buf에서 va의 page로 n byte를 옮긴다. exec이 프로그램을 읽어 올 때 쓴다.
int
fill_page(pagetable_t pagetable, uint64 va, char *buf, uint n)
{
  uint64 pa = hold_page(pagetable, va, 1);
  if(pa == 0)
    return -1;
  memmove((char *)pa, buf, n);
  release(&evict_lock);
  return 0;
}

// Given a parent process's page table, copy
// its memory into a child's page table.
// Copies both the page table and the
// physical memory.
// returns 0 on success, -1 on failure.
// frees any allocated pages on failure.
int
uvmcopy(pagetable_t old, pagetable_t new, uint64 sz)
{
  pte_t *pte;
  uint64 i;
  uint flags;
  char *mem;

  for(i = 0; i < sz; i += PGSIZE){
    if((pte = walk(old, i, 0)) == 0)
      continue;   // page table entry hasn't been allocated

    if((*pte & (PTE_V | PTE_S)) == 0)
      continue;

    // 프로젝트 5: 메모리를 먼저 받는다. 부모의 page를 확인한 뒤에 받으면
    // 받는 동안 그 page가 디스크로 나가서 엉뚱한 내용을 복사할 수 있다.
    if((mem = kalloc()) == 0)
      goto err;
    if(copy_page(old, i, mem, &flags) < 0){
      kfree(mem);
      goto err;
    }
    if(mappages(new, i, PGSIZE, (uint64)mem, flags) != 0){
      kfree(mem);
      goto err;
    }
  }
  return 0;

 err:
  uvmunmap(new, 0, i / PGSIZE, 1);
  return -1;
}

// mark a PTE invalid for user access.
// used by exec for the user stack guard page.
void
uvmclear(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  
  pte = walk(pagetable, va, 0);
  if(pte == 0)
    panic("uvmclear");

  acquire(&evict_lock);

  // 프로젝트 4: stack 아래의 guard page는 PTE_U가 지워지면 uvmunmap()이 리스트에서 빼지 않는다.
  // 그대로 두면 프로세스가 끝난 뒤에 clock이 사라진 page table을 따라가므로 여기에서 뺀다.
  if((*pte & PTE_V) && (*pte & PTE_U))
    lru_remove(PTE2PA(*pte));

  *pte &= ~PTE_U;
  release(&evict_lock);
}

// Copy from kernel to user.
// Copy len bytes from src to virtual address dstva in a given page table.
// Return 0 on success, -1 on error.
int
copyout(pagetable_t pagetable, uint64 dstva, char *src, uint64 len)
{
  uint64 n, va0, pa0;
  pte_t *pte;

  while(len > 0){
    va0 = PGROUNDDOWN(dstva);
    if(va0 >= MAXVA)
      return -1;
  
    // 프로젝트 5: 옮기는 동안 page가 디스크로 나가지 않게 한다.
    if((pa0 = hold_page(pagetable, va0, 0)) == 0)
      return -1;

    pte = walk(pagetable, va0, 0);
    // forbid copyout over read-only user text pages.
    if((*pte & PTE_W) == 0){
      release(&evict_lock);
      return -1;
    }
      
    n = PGSIZE - (dstva - va0);
    if(n > len)
      n = len;
    memmove((void *)(pa0 + (dstva - va0)), src, n);
    release(&evict_lock);

    len -= n;
    src += n;
    dstva = va0 + PGSIZE;
  }
  return 0;
}

// Copy from user to kernel.
// Copy len bytes to dst from virtual address srcva in a given page table.
// Return 0 on success, -1 on error.
int
copyin(pagetable_t pagetable, char *dst, uint64 srcva, uint64 len)
{
  uint64 n, va0, pa0;

  while(len > 0){
    va0 = PGROUNDDOWN(srcva);
    if((pa0 = hold_page(pagetable, va0, 1)) == 0)
      return -1;
    n = PGSIZE - (srcva - va0);
    if(n > len)
      n = len;
    memmove(dst, (void *)(pa0 + (srcva - va0)), n);
    release(&evict_lock);

    len -= n;
    dst += n;
    srcva = va0 + PGSIZE;
  }
  return 0;
}

// Copy a null-terminated string from user to kernel.
// Copy bytes to dst from virtual address srcva in a given page table,
// until a '\0', or max.
// Return 0 on success, -1 on error.
int
copyinstr(pagetable_t pagetable, char *dst, uint64 srcva, uint64 max)
{
  uint64 n, va0, pa0;
  int got_null = 0;

  while(got_null == 0 && max > 0){
    va0 = PGROUNDDOWN(srcva);
    // 프로젝트 5: 문자열이 있는 page도 디스크에 있을 수 있다.
    if((pa0 = hold_page(pagetable, va0, 1)) == 0)
      return -1;
    n = PGSIZE - (srcva - va0);
    if(n > max)
      n = max;

    char *p = (char *) (pa0 + (srcva - va0));
    while(n > 0){
      if(*p == '\0'){
        *dst = '\0';
        got_null = 1;
        break;
      } else {
        *dst = *p;
      }
      --n;
      --max;
      p++;
      dst++;
    }
    release(&evict_lock);

    srcva = va0 + PGSIZE;
  }
  if(got_null){
    return 0;
  } else {
    return -1;
  }
}

// allocate and map user memory if process is referencing a page
// that was lazily allocated in sys_sbrk().
// returns 0 if va is invalid or already mapped, or if
// out of physical memory, and physical address if successful.
uint64
vmfault(pagetable_t pagetable, uint64 va, int read)
{
  uint64 mem;
  struct proc *p = myproc();

  // 프로젝트 4: PTE_V가 0이어도 디스크로 내보낸 page일 수 있다.
  // 확인하지 않으면 아래에서 0으로 채운 page를 주게 되어 내용이 사라진다.
  // 프로젝트 5: mmap 영역의 page도 디스크로 나가므로 가장 먼저 확인한다.
  if (va < MAXVA) {
    pte_t *pte = walk(pagetable, va, 0);
    if(pte != 0 && (*pte & PTE_V) == 0 && (*pte & PTE_S)){
      if(swap_in(pagetable, PGROUNDDOWN(va)) < 0)
        return 0;
      // 프로젝트 5: 여기에서 바로 다시 나갈 수도 있으므로 주소 대신 성공했다는 것만 알린다.
      return 1;
    }
  }

  // 프로젝트 3: mmap 영역은 항상 p->sz보다 위에 있어서 아래 검사보다 먼저 확인한다.
  // read는 읽기일 때 1이고 mmap_fault()는 쓰기일 때 1을 받으므로 뒤집어서 넘긴다.
  if (va >= MMAPBASE) {
    return mmap_fault(pagetable, va, !read);
  }

  if (va >= p->sz)
    return 0;
  va = PGROUNDDOWN(va);
  if(ismapped(pagetable, va)) {
    return 0;
  }

  mem = (uint64) kalloc();
  if(mem == 0)
    return 0;
  memset((void *) mem, 0, PGSIZE);
  if (mappages(p->pagetable, va, PGSIZE, mem, PTE_W|PTE_U|PTE_R) != 0) {
    kfree((void *)mem);
    return 0;
  }
  return mem;
}

int
ismapped(pagetable_t pagetable, uint64 va)
{
  pte_t *pte = walk(pagetable, va, 0);
  if (pte == 0) {
    return 0;
  }
  if (*pte & PTE_V){
    return 1;
  }
  return 0;
}


// 프로젝트 3: mmap
// 모든 프로세스가 함께 쓰는 배열이다.
struct mmap_area mmap_areas[MAXMMAP];

// 프로젝트 5: 빈 칸을 찾고 채우는 동안 잡는다. CPU가 1개여도 timer interrupt로
// 다른 프로세스가 끼어들어 같은 칸을 잡을 수 있다.
static struct spinlock mmap_lock;

void
mmapinit(void)
{
  initlock(&mmap_lock, "mmap");
}

// mmap의 권한을 PTE의 권한 bit로 바꾼다.
static int
prot_to_pteflags(int prot)
{
  int flags = PTE_U;
  if (prot & PROT_READ)
    flags |= PTE_R;
  if (prot & PROT_WRITE)
    flags |= PTE_W;
  return flags;
}

// 메모리 한 page를 준비해서 va에 연결한다. 바로 준비할 때와 page fault가 났을 때 모두 쓴다.
// 성공하면 물리 주소, 실패하면 0.
static uint64
mmap_install_page(pagetable_t pgtbl,
                  uint64 va,
                  int prot,
                  int flags,
                  struct file *f,
                  int file_off)
{
  char *mem = kalloc();
  if (mem == 0)
    return 0;
  memset(mem, 0, PGSIZE);

  if (!(flags & MAP_ANONYMOUS)) {
    if (f == 0 || f->type != FD_INODE) {
      kfree(mem);
      return 0;
    }
    ilock(f->ip);
    // 파일이 page 중간에서 끝나면 나머지는 0으로 남는다.
    readi(f->ip, 0, (uint64)mem, (uint)file_off, PGSIZE);
    iunlock(f->ip);
  }

  int pteflags = prot_to_pteflags(prot);
  if (mappages(pgtbl, va, PGSIZE, (uint64)mem, pteflags) != 0) {
    kfree(mem);
    return 0;
  }
  return (uint64)mem;
}

// mmap 영역에서 생긴 page fault를 처리한다. 성공하면 물리 주소, 잘못된 접근이면 0.
uint64
mmap_fault(pagetable_t pagetable, uint64 va, int write)
{
  struct proc *p = myproc();
  uint64 page_va = PGROUNDDOWN(va);

  struct mmap_area *m = 0;
  for (int i = 0; i < MAXMMAP; i++) {
    struct mmap_area *cand = &mmap_areas[i];
    if (cand->p != p)
      continue;
    if (page_va >= cand->addr && page_va < cand->addr + cand->length) {
      m = cand;
      break;
    }
  }
  if (m == 0)
    return 0;

  // 읽기 전용 영역에 쓰려고 하면 잘못된 접근이다.
  if (write && !(m->prot & PROT_WRITE))
    return 0;

  if (ismapped(pagetable, page_va))
    return 0;

  int file_off = m->offset + (int)(page_va - m->addr);
  return mmap_install_page(pagetable, page_va,
                           m->prot, m->flags, m->f, file_off);
}

// MMAPBASE + addr에 length만큼 연결하고 시작 주소를 돌려준다. 실패하면 0.
// MAP_ANONYMOUS가 있으면 0으로 채운 메모리를, 없으면 파일을 연결한다.
uint64
mmap(uint64 addr, int length, int prot, int flags, int fd, int offset)
{
  struct proc *p = myproc();

  if ((addr % PGSIZE) != 0)
    return 0;
  if (length <= 0 || (length % PGSIZE) != 0)
    return 0;
  if (prot != PROT_READ && prot != (PROT_READ | PROT_WRITE))
    return 0;

  uint64 start = MMAPBASE + addr;
  if (start + (uint64)length > TRAPFRAME)
    return 0;

  struct file *f = 0;
  if (flags & MAP_ANONYMOUS) {
    if (fd != -1)
      return 0;
  } else {
    if (fd < 0 || fd >= NOFILE)
      return 0;
    f = p->ofile[fd];
    if (f == 0)
      return 0;
    if ((prot & PROT_READ) && !f->readable)
      return 0;
    if ((prot & PROT_WRITE) && !f->writable)
      return 0;
    if (f->type != FD_INODE)
      return 0;
  }

  // 이미 연결한 영역과 겹치면 안 된다.
  uint64 end = start + (uint64)length;
  for (int i = 0; i < MAXMMAP; i++) {
    struct mmap_area *m = &mmap_areas[i];
    if (m->p != p)
      continue;
    uint64 m_end = m->addr + m->length;
    if (start < m_end && m->addr < end)
      return 0;
  }

  acquire(&mmap_lock);
  struct mmap_area *slot = 0;
  for (int i = 0; i < MAXMMAP; i++) {
    if (mmap_areas[i].p == 0) {
      slot = &mmap_areas[i];
      break;
    }
  }
  if (slot == 0) {
    release(&mmap_lock);
    return 0;
  }

  slot->addr = start;
  slot->length = length;
  slot->offset = offset;
  slot->prot = prot;
  slot->flags = flags;
  slot->f = f;
  slot->p = p;
  release(&mmap_lock);
  if (f)
    filedup(f);

  // MAP_POPULATE가 있으면 지금 모두 준비하고, 없으면 접근할 때 mmap_fault()가 준비한다.
  if (flags & MAP_POPULATE) {
    int npages = length / PGSIZE;
    for (int i = 0; i < npages; i++) {
      uint64 page_va = start + (uint64)i * PGSIZE;
      int file_off = offset + (int)(page_va - start);
      if (mmap_install_page(p->pagetable, page_va,
                            prot, flags, f, file_off) == 0) {
        // 중간에 메모리가 부족하면 지금까지 한 일을 되돌린다.
        for (int j = 0; j < i; j++) {
          uint64 va_j = start + (uint64)j * PGSIZE;
          uvmunmap(p->pagetable, va_j, 1, 1);
        }
        if (f)
          fileclose(f);
        slot->p = 0;
        slot->f = 0;
        return 0;
      }
    }
  }

  return start;
}

// 프로젝트 5: 영역 하나의 메모리와 파일을 돌려주고 빈 칸으로 만든다.
// 한 번도 접근하지 않은 page는 uvmunmap()이 건너뛰고,
// 디스크로 내보낸 page는 swap slot을 돌려준다.
static void
mmap_free(struct mmap_area *m)
{
  uvmunmap(m->p->pagetable, m->addr, m->length / PGSIZE, 1);
  if (m->f)
    fileclose(m->f);
  m->f = 0;
  m->p = 0;
}

// 프로젝트 5: 프로세스의 mmap 영역을 모두 정리한다.
// 끝나거나 exec할 때 남겨 두면 page table을 지우다가 panic("freewalk: leaf")이 난다.
void
mmap_cleanup(struct proc *p)
{
  for (int i = 0; i < MAXMMAP; i++)
    if (mmap_areas[i].p == p)
      mmap_free(&mmap_areas[i]);
}

// addr에서 시작하는 영역의 연결을 끊는다. 성공하면 1, 실패하면 -1.
int
munmap(uint64 addr)
{
  struct proc *p = myproc();

  if ((addr % PGSIZE) != 0)
    return -1;

  struct mmap_area *m = 0;
  for (int i = 0; i < MAXMMAP; i++) {
    if (mmap_areas[i].p == p && mmap_areas[i].addr == addr) {
      m = &mmap_areas[i];
      break;
    }
  }
  if (m == 0)
    return -1;

  mmap_free(m);
  return 1;
}

// 남은 메모리를 page 수로 돌려준다.
int
freemem(void)
{
  return (int)(memory_available() / PGSIZE);
}

// fork할 때 부모의 mmap 영역을 자식에게 복사한다. 성공하면 0, 실패하면 -1.
int
mmap_copy(struct proc *parent, struct proc *child)
{
  for (int i = 0; i < MAXMMAP; i++) {
    struct mmap_area *pm = &mmap_areas[i];
    if (pm->p != parent)
      continue;

    acquire(&mmap_lock);
    struct mmap_area *cm = 0;
    for (int j = 0; j < MAXMMAP; j++) {
      if (mmap_areas[j].p == 0) {
        cm = &mmap_areas[j];
        break;
      }
    }
    if (cm == 0) {
      release(&mmap_lock);
      return -1;
    }

    *cm = *pm;
    cm->p = child;
    release(&mmap_lock);
    if (cm->f)
      filedup(cm->f);


    // 메모리가 있는 page는 내용을 복사하고, 아직 접근하지 않은 page는 그대로 둔다.
    int npages = pm->length / PGSIZE;
    for (int k = 0; k < npages; k++) {
      uint64 va = pm->addr + (uint64)k * PGSIZE;
      pte_t *ppte = walk(parent->pagetable, va, 0);
      if (ppte == 0 || (*ppte & (PTE_V | PTE_S)) == 0)
        continue;

      uint pteflags;
      char *cmem = kalloc();
      if (cmem == 0)
        return -1;
      if (copy_page(parent->pagetable, va, cmem, &pteflags) < 0) {
        kfree(cmem);
        return -1;
      }
      if (mappages(child->pagetable, va, PGSIZE,
                   (uint64)cmem, pteflags) != 0) {
        kfree(cmem);
        return -1;
      }
    }
  }

  return 0;
}
