// 프로젝트 5: mmap 영역이 swap, fork, exit, exec과 함께 쓰일 때를 확인하는 테스트
//
// mmap_test 1   munmap() 없이 끝나도 메모리와 mmap 영역이 모두 정리되는지
// mmap_test 2   mmap()을 부른 프로세스가 exec을 해도 되는지
// mmap_test 3   디스크로 나간 page를 fork해도 내용이 그대로인지
// mmap_test 4   디스크로 나간 page를 system call에 넘겨도 내용이 그대로인지

#include "kernel/types.h"
#include "kernel/param.h"
#include "kernel/riscv.h"
#include "user/user.h"

#define NPAGE 100

static void
check(char *name, int ok)
{
  printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
}

static char *
map(int npages)
{
  char *p = (char *)mmap(0, npages * PGSIZE, PROT_READ | PROT_WRITE,
                         MAP_ANONYMOUS, -1, 0);
  if(p == 0){
    printf("FAIL: mmap\n");
    exit(1);
  }
  return p;
}

// 메모리를 많이 써서 앞에서 만든 page를 디스크로 밀어낸다.
static void
pressure(void)
{
  int r0, w0, r1, w1;
  swapstat(&r0, &w0);
  char *h = sbrk(900 * PGSIZE);
  if(h == SBRK_ERROR){
    printf("FAIL: sbrk\n");
    exit(1);
  }
  for(int i = 0; i < 900; i++)
    h[i * PGSIZE] = 1;
  swapstat(&r1, &w1);
  printf("swap-out: %d pages\n", (w1 - w0) / 4);
}

static void
test_exit(void)
{
  int before = freemem(), ok = 1;

  // MAXMMAP(64)보다 많이 반복해서 영역이 남으면 mmap()이 실패하게 한다.
  for(int i = 0; i < 100; i++){
    int st;
    if(fork() == 0){
      char *p = map(4);
      if(i % 2)
        p[0] = p[2 * PGSIZE] = 1;   // 절반은 page에 접근한다
      exit(0);
    }
    wait(&st);
    if(st != 0)
      ok = 0;
  }
  check("exit without munmap", ok);
  int after = freemem();
  printf("freemem: %d -> %d\n", before, after);
  check("no page leaked", before == after);
}

static void
test_exec(void)
{
  int st;
  if(fork() == 0){
    char *argv[] = { "echo", "exec ok", 0 };
    char *p = map(4);
    p[0] = 1;
    exec("echo", argv);
    exit(1);
  }
  wait(&st);
  check("exec with a mapping", st == 0);
}

static void
test_fork(void)
{
  int st, wrong = 0;
  char *p = map(NPAGE);
  for(int i = 0; i < NPAGE; i++)
    p[i * PGSIZE] = i + 1;
  pressure();

  if(fork() == 0){
    for(int i = 0; i < NPAGE; i++)
      if(p[i * PGSIZE] != i + 1)
        wrong++;
    printf("child: %d / %d wrong pages\n", wrong, NPAGE);
    exit(wrong != 0);
  }
  wait(&st);
  for(int i = 0; i < NPAGE; i++)
    if(p[i * PGSIZE] != i + 1)
      wrong++;
  check("fork keeps swapped pages", st == 0 && wrong == 0);
}

static void
test_syscall(void)
{
  int fds[2], wrong = 0;
  char *p = map(NPAGE);
  for(int i = 0; i < NPAGE; i++)
    p[i * PGSIZE] = i + 1;
  pressure();

  pipe(fds);
  for(int i = 0; i < NPAGE; i++){
    char c = 0;
    write(fds[1], &p[i * PGSIZE], 1);
    read(fds[0], &c, 1);
    if(c != i + 1)
      wrong++;
  }
  printf("%d / %d wrong pages\n", wrong, NPAGE);
  check("system call reads swapped pages", wrong == 0);
}

int
main(int argc, char *argv[])
{
  int n = argc > 1 ? atoi(argv[1]) : 0;
  if(n == 0 || n == 1) test_exit();
  if(n == 0 || n == 2) test_exec();
  // 3번과 4번은 메모리를 많이 쓰므로 각각 다른 프로세스에서 실행한다.
  if(n == 0 || n == 3){ if(fork() == 0){ test_fork(); exit(0); } wait(0); }
  if(n == 0 || n == 4){ if(fork() == 0){ test_syscall(); exit(0); } wait(0); }
  exit(0);
}
