// 프로젝트 5: getnice(), setnice(), waitpid()의 빠진 경우를 확인하는 테스트

#include "kernel/types.h"
#include "user/user.h"

static void
check(char *name, int ok)
{
  printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
}

int
main(void)
{
  // 빈 칸은 pid가 0이라서, 0을 넘기면 빈 칸이 뽑힐 수 있다.
  check("getnice(0)", getnice(0) == -1);
  check("setnice(0, 10)", setnice(0, 10) == -1);

  // 자식을 기다리는 프로세스를 kill하면 자식이 끝나기 전에 바로 끝나야 한다.
  int start = uptime();
  int parent = fork();
  if(parent == 0){
    int child = fork();
    if(child == 0){
      pause(200);
      exit(0);
    }
    waitpid(child);
    exit(0);
  }
  pause(20);
  kill(parent);
  wait(0);
  int t = uptime() - start;
  printf("killed parent exited after %d ticks\n", t);
  check("kill during waitpid", t < 100);
  exit(0);
}
