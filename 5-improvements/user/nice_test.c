// 프로젝트 5: CPU를 nice 가중치에 맞게 나누는지 재는 테스트
//
// 두 프로세스를 같은 시각까지 함께 돌리고, 일한 양의 비율을 가중치의 비율과 비교한다.
// 마지막에는 오래 자다가 깨어난 프로세스가 CPU를 독차지하지 않는지 확인한다.

#include "kernel/types.h"
#include "user/user.h"

#define DURATION 500   // tick

static int
work_until(int end)
{
  int n = 0;
  while(uptime() < end){
    for(volatile int i = 0; i < 1000; i++)
      ;
    n++;
  }
  return n;
}

// 자식 둘을 돌린다. 첫 번째 자식은 sleep tick만큼 자고 나서 시작한다.
static void
run_pair(int nice_a, int nice_b, int sleep, int *a, int *b)
{
  int start = uptime() + 10 + sleep, end = start + DURATION;
  int pa = fork();
  if(pa == 0){
    setnice(getpid(), nice_a);
    if(sleep)
      pause(start - uptime());
    else
      work_until(start);
    exit(work_until(end));
  }
  int pb = fork();
  if(pb == 0){
    setnice(getpid(), nice_b);
    work_until(start);
    exit(work_until(end));
  }
  for(int i = 0; i < 2; i++){
    int st, pid = wait(&st);
    if(pid == pa) *a = st;
    if(pid == pb) *b = st;
  }
}

// 비율을 100배 한 정수로 비교한다. 20%까지는 오차로 본다.
static void
report(char *name, int a, int b, int expect)
{
  if(b == 0){
    printf("FAIL: %s the second process got no CPU\n", name);
    return;
  }
  int got = a * 100 / b;
  int ok = got >= expect * 80 / 100 && got <= expect * 120 / 100;
  printf("%s: %s %d.%d%d (expected %d.%d%d)\n", ok ? "PASS" : "FAIL", name,
         got / 100, got / 10 % 10, got % 10,
         expect / 100, expect / 10 % 10, expect % 10);
}

int
main(void)
{
  int a = 0, b = 0;

  run_pair(20, 20, 0, &a, &b);  report("nice 20 vs 20", a, b, 100);
  run_pair(20, 25, 0, &a, &b);  report("nice 20 vs 25", a, b, 306);    // 1024 / 335
  run_pair(10, 15, 0, &a, &b);  report("nice 10 vs 15", a, b, 306);    // 9548 / 3121
  run_pair(0, 5, 0, &a, &b);    report("nice 0 vs 5", a, b, 304);      // 88761 / 29154
  run_pair(10, 20, 0, &a, &b);  report("nice 10 vs 20", a, b, 932);    // 9548 / 1024
  run_pair(20, 20, 400, &a, &b); report("after sleep", a, b, 100);
  exit(0);
}
