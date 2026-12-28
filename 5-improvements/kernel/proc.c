#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"

struct cpu cpus[NCPU];

struct proc proc[NPROC];

// 프로젝트 2: nice 값(0~39)별 가중치. 리눅스와 같은 값을 쓴다.
uint64 nice_to_weight[40] = {
  88761, 71755, 56483, 46273, 36291,  // 0-4
  29154, 23254, 18705, 14949, 11916,  // 5-9
   9548,  7620,  6100,  4904,  3906,  // 10-14
   3121,  2501,  1991,  1586,  1277,  // 15-19
   1024,   820,   655,   526,   423,  // 20-24
    335,   272,   215,   172,   137,  // 25-29
    110,    87,    70,    56,    45,  // 30-34
     36,    29,    23,    18,    15   // 35-39
};

// 프로젝트 5: 실행할 수 있는 프로세스의 vruntime 중 가장 작은 값
static uint64 min_vruntime;

// 프로젝트 5: nice 값이 nice인 프로세스가 n tick 실행했을 때 늘어나는 vruntime
uint64
vtime(int n, int nice)
{
  return n * VTICK * 1024 / nice_to_weight[nice];
}

struct proc *initproc;

int nextpid = 1;
struct spinlock pid_lock;

extern uint64 memory_available(void);  // 프로젝트 1: kalloc.c에 있다
extern void forkret(void);
static void freeproc(struct proc *p);

extern char trampoline[]; // trampoline.S

// helps ensure that wakeups of wait()ing
// parents are not lost. helps obey the
// memory model when using p->parent.
// must be acquired before any p->lock.
struct spinlock wait_lock;

// Allocate a page for each process's kernel stack.
// Map it high in memory, followed by an invalid
// guard page.
void
proc_mapstacks(pagetable_t kpgtbl)
{
  struct proc *p;
  
  for(p = proc; p < &proc[NPROC]; p++) {
    char *pa = kalloc();
    if(pa == 0)
      panic("kalloc");
    uint64 va = KSTACK((int) (p - proc));
    kvmmap(kpgtbl, va, (uint64)pa, PGSIZE, PTE_R | PTE_W);
  }
}

// initialize the proc table.
void
procinit(void)
{
  struct proc *p;
  
  initlock(&pid_lock, "nextpid");
  initlock(&wait_lock, "wait_lock");
  for(p = proc; p < &proc[NPROC]; p++) {
      initlock(&p->lock, "proc");
      p->state = UNUSED;
      p->kstack = KSTACK((int) (p - proc));
  }
}

// Must be called with interrupts disabled,
// to prevent race with process being moved
// to a different CPU.
int
cpuid()
{
  int id = r_tp();
  return id;
}

// Return this CPU's cpu struct.
// Interrupts must be disabled.
struct cpu*
mycpu(void)
{
  int id = cpuid();
  struct cpu *c = &cpus[id];
  return c;
}

// Return the current struct proc *, or zero if none.
struct proc*
myproc(void)
{
  push_off();
  struct cpu *c = mycpu();
  struct proc *p = c->proc;
  pop_off();
  return p;
}

int
allocpid()
{
  int pid;
  
  acquire(&pid_lock);
  pid = nextpid;
  nextpid = nextpid + 1;
  release(&pid_lock);

  return pid;
}

// Look in the process table for an UNUSED proc.
// If found, initialize state required to run in the kernel,
// and return with p->lock held.
// If there are no free procs, or a memory allocation fails, return 0.
static struct proc*
allocproc(void)
{
  struct proc *p;
  for(p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if(p->state == UNUSED) {
      goto found;
    } else {
      release(&p->lock);
    }
  }
  return 0;

found:
  p->pid = allocpid();
  p->state = USED;
  p->nice = 20;  // 프로젝트 1: 기본값

  // 프로젝트 2: EEVDF에서 쓰는 값
  p->runtime = 0;
  p->vruntime = 0;
  p->vdeadline = 0;
  p->timeslice = TIMESLICE;
  p->is_eligible = 1;

  // 프로젝트 4: kalloc()이 page를 디스크로 내보내느라 잠들 수 있다.
  // spinlock을 잡은 채로 잠들면 panic("sched locks")이 나므로 할당하는 동안 풀어 둔다.
  // 이미 USED로 바꿨기 때문에 다른 프로세스가 이 칸을 가져가지 않는다.
  release(&p->lock);

  // Allocate a trapframe page.
  if((p->trapframe = (struct trapframe *)kalloc()) == 0){
    acquire(&p->lock);
    freeproc(p);
    release(&p->lock);
    return 0;
  }

  // An empty user page table.
  p->pagetable = proc_pagetable(p);
  if(p->pagetable == 0){
    acquire(&p->lock);
    freeproc(p);
    release(&p->lock);
    return 0;
  }

  acquire(&p->lock);

  // Set up new context to start executing at forkret,
  // which returns to user space.
  memset(&p->context, 0, sizeof(p->context));
  p->context.ra = (uint64)forkret;
  p->context.sp = p->kstack + PGSIZE;

  return p;
}

// free a proc structure and the data hanging from it,
// including user pages.
// p->lock must be held.
static void
freeproc(struct proc *p)
{
  if(p->trapframe)
    kfree((void*)p->trapframe);
  p->trapframe = 0;
  if(p->pagetable)
    proc_freepagetable(p->pagetable, p->sz);
  p->pagetable = 0;
  p->sz = 0;
  p->pid = 0;
  p->parent = 0;
  p->name[0] = 0;
  p->chan = 0;
  p->killed = 0;
  p->xstate = 0;
  p->state = UNUSED;
}

// Create a user page table for a given process, with no user memory,
// but with trampoline and trapframe pages.
pagetable_t
proc_pagetable(struct proc *p)
{
  pagetable_t pagetable;

  // An empty page table.
  pagetable = uvmcreate();
  if(pagetable == 0)
    return 0;

  // map the trampoline code (for system call return)
  // at the highest user virtual address.
  // only the supervisor uses it, on the way
  // to/from user space, so not PTE_U.
  if(mappages(pagetable, TRAMPOLINE, PGSIZE,
              (uint64)trampoline, PTE_R | PTE_X) < 0){
    uvmfree(pagetable, 0);
    return 0;
  }

  // map the trapframe page just below the trampoline page, for
  // trampoline.S.
  if(mappages(pagetable, TRAPFRAME, PGSIZE,
              (uint64)(p->trapframe), PTE_R | PTE_W) < 0){
    uvmunmap(pagetable, TRAMPOLINE, 1, 0);
    uvmfree(pagetable, 0);
    return 0;
  }

  return pagetable;
}

// Free a process's page table, and free the
// physical memory it refers to.
void
proc_freepagetable(pagetable_t pagetable, uint64 sz)
{
  uvmunmap(pagetable, TRAMPOLINE, 1, 0);
  uvmunmap(pagetable, TRAPFRAME, 1, 0);
  uvmfree(pagetable, sz);
}

// Set up first user process.
void
userinit(void)
{
  struct proc *p;

  p = allocproc();
  initproc = p;
  
  p->cwd = namei("/");

  p->state = RUNNABLE;

  release(&p->lock);
}

// Grow or shrink user memory by n bytes.
// Return 0 on success, -1 on failure.
int
growproc(int n)
{
  uint64 sz;
  struct proc *p = myproc();

  sz = p->sz;
  if(n > 0){
    if(sz + n > TRAPFRAME) {
      return -1;
    }
    if((sz = uvmalloc(p->pagetable, sz, sz + n, PTE_W)) == 0) {
      return -1;
    }
  } else if(n < 0){
    sz = uvmdealloc(p->pagetable, sz, sz + n);
  }
  p->sz = sz;
  return 0;
}


// Create a new process, copying the parent.
// Sets up child kernel stack to return as if from fork() system call.
int
kfork(void)
{
  int i, pid;
  struct proc *np;
  struct proc *p = myproc();

  // Allocate process.
  if((np = allocproc()) == 0){
    return -1;
  }

  // 프로젝트 4: uvmcopy()와 mmap_copy()도 잠들 수 있어서 lock을 풀어 둔다.
  // np는 아직 RUNNABLE이 아니라서 다른 곳에서 건드리지 않는다.
  release(&np->lock);

  // Copy user memory from parent to child.
  if(uvmcopy(p->pagetable, np->pagetable, p->sz) < 0){
    acquire(&np->lock);
    freeproc(np);
    release(&np->lock);
    return -1;
  }
  np->sz = p->sz;

  // 프로젝트 3: uvmcopy()는 0부터 p->sz까지만 복사하므로
  // 그 위에 있는 mmap 영역은 따로 복사한다.
  if (mmap_copy(p, np) < 0) {
    mmap_cleanup(np);  // 프로젝트 5: 복사하다 만 영역을 정리한다
    acquire(&np->lock);
    freeproc(np);
    release(&np->lock);
    return -1;
  }

  acquire(&np->lock);

  // copy saved user registers.
  *(np->trapframe) = *(p->trapframe);

  // Cause fork to return 0 in the child.
  np->trapframe->a0 = 0;

  // increment reference counts on open file descriptors.
  for(i = 0; i < NOFILE; i++)
    if(p->ofile[i])
      np->ofile[i] = filedup(p->ofile[i]);
  np->cwd = idup(p->cwd);

  safestrcpy(np->name, p->name, sizeof(p->name));

  pid = np->pid;

  release(&np->lock);

  acquire(&wait_lock);
  np->parent = p;
  release(&wait_lock);

  acquire(&np->lock);

  // 프로젝트 2: vruntime과 nice는 부모의 값을 이어받고, 나머지는 새로 시작한다.
  np->vruntime = p->vruntime;
  np->nice = p->nice;
  np->runtime = 0;
  np->timeslice = TIMESLICE;
  np->vdeadline = np->vruntime + vtime(TIMESLICE, np->nice);
  np->is_eligible = 1;

  np->state = RUNNABLE;
  release(&np->lock);

  return pid;
}

// Pass p's abandoned children to init.
// Caller must hold wait_lock.
void
reparent(struct proc *p)
{
  struct proc *pp;

  for(pp = proc; pp < &proc[NPROC]; pp++){
    if(pp->parent == p){
      pp->parent = initproc;
      wakeup(initproc);
    }
  }
}

// Exit the current process.  Does not return.
// An exited process remains in the zombie state
// until its parent calls wait().
void
kexit(int status)
{
  struct proc *p = myproc();

  if(p == initproc)
    panic("init exiting");

  // 프로젝트 5: munmap()을 부르지 않은 mmap 영역을 정리한다.
  mmap_cleanup(p);

  // Close all open files.
  for(int fd = 0; fd < NOFILE; fd++){
    if(p->ofile[fd]){
      struct file *f = p->ofile[fd];
      fileclose(f);
      p->ofile[fd] = 0;
    }
  }

  begin_op();
  iput(p->cwd);
  end_op();
  p->cwd = 0;

  acquire(&wait_lock);

  // Give any children to init.
  reparent(p);

  // Parent might be sleeping in wait().
  wakeup(p->parent);
  
  acquire(&p->lock);

  p->xstate = status;
  p->state = ZOMBIE;

  release(&wait_lock);

  // Jump into the scheduler, never to return.
  sched();
  panic("zombie exit");
}

// Wait for a child process to exit and return its pid.
// Return -1 if this process has no children.
int
kwait(uint64 addr)
{
  struct proc *pp;
  int havekids, pid;
  struct proc *p = myproc();

  acquire(&wait_lock);

  for(;;){
    // Scan through table looking for exited children.
    havekids = 0;
    for(pp = proc; pp < &proc[NPROC]; pp++){
      if(pp->parent == p){
        // make sure the child isn't still in exit() or swtch().
        acquire(&pp->lock);

        havekids = 1;
        if(pp->state == ZOMBIE){
          // Found one.
          pid = pp->pid;
          int xstate = pp->xstate;
          freeproc(pp);
          release(&pp->lock);
          release(&wait_lock);
          // 프로젝트 5: page를 디스크에서 가져오느라 잠들 수 있어서
          // lock을 모두 푼 뒤에 옮긴다.
          if(addr != 0 && copyout(p->pagetable, addr, (char *)&xstate,
                                  sizeof(xstate)) < 0)
            return -1;
          return pid;
        }
        release(&pp->lock);
      }
    }

    // No point waiting if we don't have any children.
    if(!havekids || killed(p)){
      release(&wait_lock);
      return -1;
    }
    
    // Wait for a child to exit.
    sleep(p, &wait_lock);  //DOC: wait-sleep
  }
}

// Per-CPU process scheduler.
// Each CPU calls scheduler() after setting itself up.
// Scheduler never returns.  It loops, doing:
//  - choose a process to run.
//  - swtch to start running that process.
//  - eventually that process transfers control
//    via swtch back to the scheduler.

void
scheduler(void)
{
  struct proc *p;
  struct cpu *c = mycpu();

  c->proc = 0;
  for(;;){
    intr_on();
    intr_off();

    // 프로젝트 2: Round Robin 대신 EEVDF로 다음 프로세스를 고른다.
    uint64 v0 = ~0ULL;  // 가장 작은 vruntime
    uint64 sum_w = 0;  // 가중치의 합
    uint64 sum_vw = 0;  // (vruntime - v0) * 가중치의 합

    for(p = proc; p < &proc[NPROC]; p++){
      acquire(&p->lock);
      if(p->state == RUNNABLE || p->state == RUNNING){
        if(p->vruntime < v0)
          v0 = p->vruntime;
      }
      release(&p->lock);
    }

    if(v0 == ~0ULL) v0 = 0;
    if(v0 > min_vruntime) min_vruntime = v0;

    for(p = proc; p < &proc[NPROC]; p++){
      acquire(&p->lock);
      if(p->state == RUNNABLE || p->state == RUNNING){
        sum_w += nice_to_weight[p->nice];
        sum_vw += (p->vruntime - v0) * nice_to_weight[p->nice];
      }
      release(&p->lock);
    }

    for(p = proc; p < &proc[NPROC]; p++){
      acquire(&p->lock);
      if(p->state == RUNNABLE || p->state == RUNNING){
        // vruntime이 가중 평균(v0 + sum_vw / sum_w) 이하이면 eligible이다.
        // 정수 나눗셈으로 값이 잘리지 않도록 양쪽에 sum_w를 곱해서 비교한다.
        if(sum_vw >= (p->vruntime - v0) * sum_w)
          p->is_eligible = 1;
        else
          p->is_eligible = 0;
      }
      release(&p->lock);
    }

    // eligible인 프로세스 중에서 vdeadline이 가장 빠른 것을 고른다.
    struct proc *chosen = 0;
    for(p = proc; p < &proc[NPROC]; p++){
      acquire(&p->lock);
      if(p->state == RUNNABLE && p->is_eligible){
        if(chosen == 0 || p->vdeadline < chosen->vdeadline)
          chosen = p;
      }
      release(&p->lock);
    }

    // 없으면 실행할 수 있는 프로세스 전체에서 고른다.
    if(chosen == 0){
      for(p = proc; p < &proc[NPROC]; p++){
        acquire(&p->lock);
        if(p->state == RUNNABLE){
          if(chosen == 0 || p->vdeadline < chosen->vdeadline)
            chosen = p;
        }
        release(&p->lock);
      }
    }

    if(chosen != 0){
      acquire(&chosen->lock);
      // 새 time slice를 주고 vdeadline을 다시 계산한다.
      chosen->vdeadline = chosen->vruntime + vtime(TIMESLICE, chosen->nice);
      chosen->timeslice = TIMESLICE;
      chosen->state = RUNNING;
      c->proc = chosen;
      swtch(&c->context, &chosen->context);
      c->proc = 0;
      release(&chosen->lock);
    } else {
      asm volatile("wfi");
    }
  }
}


// Switch to scheduler.  Must hold only p->lock
// and have changed proc->state. Saves and restores
// intena because intena is a property of this
// kernel thread, not this CPU. It should
// be proc->intena and proc->noff, but that would
// break in the few places where a lock is held but
// there's no process.
void
sched(void)
{
  int intena;
  struct proc *p = myproc();

  if(!holding(&p->lock))
    panic("sched p->lock");
  if(mycpu()->noff != 1)
    panic("sched locks");
  if(p->state == RUNNING)
    panic("sched RUNNING");
  if(intr_get())
    panic("sched interruptible");

  intena = mycpu()->intena;
  swtch(&p->context, &mycpu()->context);
  mycpu()->intena = intena;
}

// Give up the CPU for one scheduling round.
void
yield(void)
{
  struct proc *p = myproc();
  acquire(&p->lock);
  p->state = RUNNABLE;
  sched();
  release(&p->lock);
}

// A fork child's very first scheduling by scheduler()
// will swtch to forkret.
void
forkret(void)
{
  extern char userret[];
  static int first = 1;
  struct proc *p = myproc();

  // Still holding p->lock from scheduler.
  release(&p->lock);

  if (first) {
    // File system initialization must be run in the context of a
    // regular process (e.g., because it calls sleep), and thus cannot
    // be run from main().
    fsinit(ROOTDEV);

    first = 0;
    // ensure other cores see first=0.
    __sync_synchronize();

    // We can invoke kexec() now that file system is initialized.
    // Put the return value (argc) of kexec into a0.
    p->trapframe->a0 = kexec("/init", (char *[]){ "/init", 0 });
    if (p->trapframe->a0 == -1) {
      panic("exec");
    }
  }

  // return to user space, mimicing usertrap()'s return.
  prepare_return();
  uint64 satp = MAKE_SATP(p->pagetable);
  uint64 trampoline_userret = TRAMPOLINE + (userret - trampoline);
  ((void (*)(uint64))trampoline_userret)(satp);
}

// Sleep on channel chan, releasing condition lock lk.
// Re-acquires lk when awakened.
void
sleep(void *chan, struct spinlock *lk)
{
  struct proc *p = myproc();
  
  // Must acquire p->lock in order to
  // change p->state and then call sched.
  // Once we hold p->lock, we can be
  // guaranteed that we won't miss any wakeup
  // (wakeup locks p->lock),
  // so it's okay to release lk.

  acquire(&p->lock);  //DOC: sleeplock1
  release(lk);

  // Go to sleep.
  p->chan = chan;
  p->state = SLEEPING;

  sched();

  // Tidy up.
  p->chan = 0;

  // Reacquire original lock.
  release(&p->lock);
  acquire(lk);
}

// Wake up all processes sleeping on channel chan.
// Caller should hold the condition lock.
void
wakeup(void *chan)
{
  struct proc *p;

  for(p = proc; p < &proc[NPROC]; p++) {
    if(p != myproc()){
      acquire(&p->lock);
      if(p->state == SLEEPING && p->chan == chan) {

        p->state = RUNNABLE;
        // 프로젝트 5: 자는 동안에는 vruntime이 늘지 않는다. 그대로 두면 깨어난 뒤에
        // 다른 프로세스를 따라잡을 때까지 CPU를 독차지하므로 최솟값까지 올린다.
        if(p->vruntime < min_vruntime)
          p->vruntime = min_vruntime;

        // 프로젝트 2: 깨어나면 time slice와 vdeadline을 새로 계산한다.
        p->timeslice = TIMESLICE;
        p->vdeadline = p->vruntime + vtime(TIMESLICE, p->nice);
        p->is_eligible = 1;

        p->state = RUNNABLE;
      }
      release(&p->lock);
    }
  }
}

// Kill the process with the given pid.
// The victim won't exit until it tries to return
// to user space (see usertrap() in trap.c).
int
kkill(int pid)
{
  struct proc *p;

  for(p = proc; p < &proc[NPROC]; p++){
    acquire(&p->lock);
    if(p->pid == pid){
      p->killed = 1;
      if(p->state == SLEEPING){
        // Wake process from sleep().
        p->state = RUNNABLE;
      }
      release(&p->lock);
      return 0;
    }
    release(&p->lock);
  }
  return -1;
}

void
setkilled(struct proc *p)
{
  acquire(&p->lock);
  p->killed = 1;
  release(&p->lock);
}

int
killed(struct proc *p)
{
  int k;
  
  acquire(&p->lock);
  k = p->killed;
  release(&p->lock);
  return k;
}

// Copy to either a user address, or kernel address,
// depending on usr_dst.
// Returns 0 on success, -1 on error.
int
either_copyout(int user_dst, uint64 dst, void *src, uint64 len)
{
  struct proc *p = myproc();
  if(user_dst){
    return copyout(p->pagetable, dst, src, len);
  } else {
    memmove((char *)dst, src, len);
    return 0;
  }
}

// Copy from either a user address, or kernel address,
// depending on usr_src.
// Returns 0 on success, -1 on error.
int
either_copyin(void *dst, int user_src, uint64 src, uint64 len)
{
  struct proc *p = myproc();
  if(user_src){
    return copyin(p->pagetable, dst, src, len);
  } else {
    memmove(dst, (char*)src, len);
    return 0;
  }
}

// Print a process listing to console.  For debugging.
// Runs when user types ^P on console.
// No lock to avoid wedging a stuck machine further.
void
procdump(void)
{
  static char *states[] = {
  [UNUSED]    "unused",
  [USED]      "used",
  [SLEEPING]  "sleep ",
  [RUNNABLE]  "runble",
  [RUNNING]   "run   ",
  [ZOMBIE]    "zombie"
  };
  struct proc *p;
  char *state;

  printf("\n");
  for(p = proc; p < &proc[NPROC]; p++){
    if(p->state == UNUSED)
      continue;
    if(p->state >= 0 && p->state < NELEM(states) && states[p->state])
      state = states[p->state];
    else
      state = "???";
    printf("%d %s %s", p->pid, state, p->name);
    printf("\n");
  }
}

// 프로젝트 1: pid가 같은 프로세스의 nice 값을 돌려준다. 없으면 -1.
int
getnice(int pid)
{
    // 프로젝트 5: 빈 칸은 pid가 0이므로 찾지 않는다.
    if (pid <= 0)
        return -1;
    int i = 0;
    while (i < NPROC) {
        struct proc *p = &proc[i]; 
        acquire(&p->lock);
        if (p->pid == pid) {
            int niceValue = p->nice;  // lock을 풀기 전에 복사해 둔다
            release(&p->lock);
            return niceValue;
        }
        release(&p->lock); 
        i = i + 1;
    }
    return -1;
}

// 프로젝트 1: nice 값(0~39)을 바꾼다. 성공하면 0, 실패하면 -1.
int
setnice(int pid, int value)
{
    if (pid <= 0 || value < 0 || value > 39) {
        return -1;  
    }
    int i = 0;
    while (i < NPROC) {

        struct proc *p = &proc[i];
        acquire(&p->lock);
        if (p->pid == pid) {
            p->nice = value;

            // 프로젝트 2: 가중치가 바뀌었으므로 vdeadline도 다시 계산한다.
            p->vdeadline = p->vruntime + vtime(TIMESLICE, p->nice);
            p->is_eligible = 1;

            release(&p->lock);
            return 0;
        }
        release(&p->lock);
        i = i + 1;
    }
    return -1;
}

// 프로젝트 1: 프로세스 정보를 출력한다. pid가 0이면 모두 출력하고,
// pid가 같은 프로세스가 없으면 아무것도 출력하지 않는다.
void
ps(int pid)
{
  static char *states[] = {
    [UNUSED]    "UNUSED",
    [USED]      "USED",
    [SLEEPING]  "SLEEPING",
    [RUNNABLE]  "RUNNABLE",
    [RUNNING]   "RUNNING",
    [ZOMBIE]    "ZOMBIE"
  };

  int printed = 0;  // 표의 제목을 한 번만 출력하기 위한 표시
  int i = 0;
  while (i < NPROC){
    struct proc *p = &proc[i];  

    // 자기 자신의 정보는 lock 없이 읽는다.
    if(p == myproc()){
      if(pid == 0 || p->pid == pid){
        if(printed == 0){
          printf("name\t\tpid\tstate\t\tpriority\truntime/weight\truntime\tvruntime\tvdeadline\teligible\ttick\n");
          printed = 1;
        }
        printf("%s\t\tpid:%d\t%s\tpriority:%d\truntime/weight:%lu\truntime:%lu\tvruntime:%lu\tvdeadline:%lu\teligible:%d\ttick:%u\n",
          p->name,
          p->pid,
          states[p->state],
          p->nice,
          (p->runtime * 1000) / nice_to_weight[p->nice],
          p->runtime * 1000,
          p->vruntime * 1000 / VTICK,
          p->vdeadline * 1000 / VTICK,
          p->is_eligible,
          ticks * 1000
        );
        if(pid != 0) return;
      }
      i++;
      continue;
    }
  
    acquire(&p->lock);
    if(pid == 0){
      if(p->state != UNUSED){
        if(printed == 0){ 
          printf("name\t\tpid\tstate\t\tpriority\truntime/weight\truntime\tvruntime\tvdeadline\teligible\ttick\n");
          printed = 1; 
        }
        printf("%s\t\tpid:%d\t%s\tpriority:%d\truntime/weight:%lu\truntime:%lu\tvruntime:%lu\tvdeadline:%lu\teligible:%d\ttick:%u\n",
          p->name,
          p->pid,
          states[p->state],
          p->nice,
          (p->runtime * 1000) / nice_to_weight[p->nice],
          p->runtime * 1000,
          p->vruntime * 1000 / VTICK,
          p->vdeadline * 1000 / VTICK,
          p->is_eligible,
          ticks * 1000
        );
      }
    } else {
      if(p->pid == pid){
        printf("name\t\tpid\tstate\t\tpriority\truntime/weight\truntime\tvruntime\tvdeadline\teligible\ttick\n");
        printf("%s\t\tpid:%d\t%s\tpriority:%d\truntime/weight:%lu\truntime:%lu\tvruntime:%lu\tvdeadline:%lu\teligible:%d\ttick:%u\n",
          p->name,
          p->pid,
          states[p->state],
          p->nice,
          (p->runtime * 1000) / nice_to_weight[p->nice],
          p->runtime * 1000,
          p->vruntime * 1000 / VTICK,
          p->vdeadline * 1000 / VTICK,
          p->is_eligible,
          ticks * 1000
        );
        release(&p->lock);
        return;
      }
    }
    release(&p->lock);
    i++;
  }
}

// 프로젝트 1: 남은 메모리의 크기(byte)를 돌려준다.
uint64
meminfo(void)
{
  return memory_available();
}


// 프로젝트 1: pid가 같은 자식이 끝날 때까지 기다린다.
// wait()는 자식 중 아무나 끝나면 돌아오지만, waitpid()는 지정한 자식만 기다린다.
// 성공하면 0, 그런 자식이 없으면 -1.
int
waitpid(int pid)
{
  struct proc *myp = myproc();

  // 자식이 살아 있는 것을 확인하고 잠들기 전에 자식이 끝나면
  // wakeup을 놓치므로, 확인하기 전부터 wait_lock을 잡는다.
  acquire(&wait_lock);

  while (1){
    int found = 0;
    int i = 0;
    while (i < NPROC){
      struct proc *p = &proc[i];
      acquire(&p->lock);
      if(p->pid == pid && p->parent == myp){
        found = 1;
        if(p->state == ZOMBIE){
          freeproc(p);
          release(&p->lock);
          release(&wait_lock);
          return 0;
        }

        release(&p->lock);
        break;
      }
      release(&p->lock);
      i++;
    }

    // 프로젝트 5: 기다리는 중에 kill되면 자식을 기다리지 않고 끝낸다.
    if(found == 0 || killed(myp)){
      release(&wait_lock);
      return -1;
    }

    // sleep()은 wait_lock을 풀고 잠들며, 깨어날 때 다시 잡는다.
    // 다른 자식이 깨웠을 수도 있으므로 처음부터 다시 확인한다.
    sleep(myp, &wait_lock);

  }
}
