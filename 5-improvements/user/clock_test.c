// 프로젝트 5: 자주 쓰는 page를 얼마나 잘 지키는지 재는 테스트
//
// 매번 같은 page 200개를 읽으면서 새 page 200개를 추가해 메모리를 채운다.
// 잘 동작한다면 다시 쓰지 않는 새 page를 내보내고 자주 쓰는 page는 남겨야 한다.

#include "kernel/types.h"
#include "kernel/riscv.h"
#include "user/user.h"

#define HOT     200
#define COLD    200
#define CHURN   200
#define ROUNDS  20
#define BLKS_PER_PAGE 4   // swapstat()은 디스크 block 수를 센다

// volatile이 없으면 읽은 값을 쓰지 않는다고 보고 컴파일러가 읽기를 지운다.
static void
touch(char *base, int n)
{
  for(int i = 0; i < n; i++)
    (void)*(volatile char *)(base + i * PGSIZE);
}

int
main(void)
{
  int r0, w0, r1, w1, total = 0, wrong = 0;

  char *mem = sbrk((HOT + COLD) * PGSIZE);
  if(mem == SBRK_ERROR){
    printf("clock_test: sbrk failed\n");
    exit(1);
  }
  for(int i = 0; i < HOT + COLD; i++)
    mem[i * PGSIZE] = i % 100;

  swapstat(&r0, &w0);
  for(int round = 1; round <= ROUNDS; round++){
    touch(mem, HOT);
    char *churn = sbrk(CHURN * PGSIZE);
    if(churn == SBRK_ERROR){
      printf("clock_test: sbrk failed in round %d\n", round);
      exit(1);
    }
    for(int i = 0; i < CHURN; i++)
      churn[i * PGSIZE] = 1;
    touch(mem, HOT);

    swapstat(&r1, &w1);
    printf("round %d: swap-in %d, swap-out %d\n", round,
           (r1 - r0) / BLKS_PER_PAGE, (w1 - w0) / BLKS_PER_PAGE);
    total += (r1 - r0) / BLKS_PER_PAGE;
    r0 = r1;
    w0 = w1;
  }

  for(int i = 0; i < HOT + COLD; i++)
    if(mem[i * PGSIZE] != i % 100)
      wrong++;

  printf("total swap-in: %d pages\n", total);
  printf("%s: %d wrong pages\n", wrong ? "FAIL" : "PASS", wrong);
  exit(wrong != 0);
}
