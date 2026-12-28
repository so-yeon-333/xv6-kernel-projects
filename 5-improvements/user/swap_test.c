// 프로젝트 5: 여러 프로세스가 동시에 메모리를 많이 쓸 때 데이터가 섞이지 않는지 확인하는 테스트
//
// 각 프로세스는 자기 page에 적힌 값이 직전에 쓴 값과 같은지 확인하고 1을 더한다.
// page를 디스크로 내보내는 중에 쓴 값이 사라지거나 다른 프로세스의 값이 섞이면 틀린 값이 나온다.

#include "kernel/types.h"
#include "kernel/riscv.h"
#include "user/user.h"

#define NPROC_TEST 3
#define NPAGE      400   // 프로세스 하나가 쓰는 page 수. 셋을 합치면 메모리보다 크다.
#define ROUNDS     15

static int
worker(int id)
{
  int wrong = 0;
  char *mem = sbrk(NPAGE * PGSIZE);
  if(mem == SBRK_ERROR)
    return 1;
  for(int i = 0; i < NPAGE; i++)
    *(int *)(mem + i * PGSIZE) = id * 1000000 + i * 100;

  for(int r = 0; r < ROUNDS; r++){
    for(int i = 0; i < NPAGE; i++){
      int *p = (int *)(mem + i * PGSIZE);
      if(*p != id * 1000000 + i * 100 + r)
        wrong++;
      *p = id * 1000000 + i * 100 + r + 1;
    }
    // 중간에 fork해서 복사와 종료도 함께 일어나게 한다.
    if(r % 5 == 4){
      int st, pid = fork();
      if(pid == 0){
        int bad = 0;
        for(int i = 0; i < NPAGE; i++)
          if(*(int *)(mem + i * PGSIZE) != id * 1000000 + i * 100 + r + 1)
            bad++;
        exit(bad);
      }
      wait(&st);
      if(st != 0){
        printf("worker %d: child saw %d wrong pages\n", id, st);
        wrong += st;
      }
    }
  }
  return wrong;
}

int
main(void)
{
  int total = 0, start = uptime();
  for(int id = 1; id <= NPROC_TEST; id++)
    if(fork() == 0)
      exit(worker(id));
  for(int i = 0; i < NPROC_TEST; i++){
    int st;
    wait(&st);
    printf("worker done: %d wrong pages\n", st);
    total += st;
  }
  printf("%s: concurrent swap, %d wrong pages (%d ticks)\n",
         total ? "FAIL" : "PASS", total, uptime() - start);
  exit(0);
}
